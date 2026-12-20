//  MindMapC.E.V. — 图片导入 API 实现（PNG / JPEG / SVG）
//
//  设计目标：把「导入图片」涉及的 OS API 调用（GDI+、WIC、Direct2D SVG）、
//  格式转换、Base64 内嵌、解码缓存与绘制全部集中在这一个 .cpp 中。
//  其它源文件只依赖 image_api.h 的少量函数；模型只保存 PNG Base64 与尺寸。
//
//  导入流程：
//    PNG/JPEG -> GDI+ 解码 -> 内存 PNG 编码 -> Base64
//    SVG      -> Direct2D SVG（ID2D1SvgDocument）光栅化 -> GDI+ Bitmap -> PNG -> Base64
//  这样 PNG/JPEG/SVG 在文档里统一成内嵌 PNG，JSON 可移植、渲染只需 GDI+。

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "image_api.h"

#include <d2d1_3.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace mm {
namespace {

const wchar_t kImageFilter[] =
    L"图片文件 (*.png;*.jpg;*.jpeg;*.svg)\0*.png;*.jpg;*.jpeg;*.svg\0"
    L"PNG 图片 (*.png)\0*.png\0"
    L"JPEG 图片 (*.jpg;*.jpeg)\0*.jpg;*.jpeg\0"
    L"SVG 矢量图 (*.svg)\0*.svg\0"
    L"所有文件 (*.*)\0*.*\0";

std::wstring LowerExt(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) return L"";
    std::wstring ext = path.substr(dot);
    for (auto& c : ext) c = (wchar_t)towlower(c);
    return ext;
}

std::wstring BaseName(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

bool ReadAllBytes(const std::wstring& path, std::vector<unsigned char>* out, std::wstring* err) {
    HANDLE f = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        if (err) *err = L"无法打开图片文件";
        return false;
    }
    LARGE_INTEGER size{};
    if (!::GetFileSizeEx(f, &size) || size.QuadPart <= 0) {
        ::CloseHandle(f);
        if (err) *err = L"图片文件为空或无法读取";
        return false;
    }
    const long long kMax = 64ll * 1024 * 1024;
    if (size.QuadPart > kMax) {
        ::CloseHandle(f);
        if (err) *err = L"图片文件过大（上限 64 MB）";
        return false;
    }
    out->resize((size_t)size.QuadPart);
    DWORD got = 0;
    bool ok = ::ReadFile(f, out->data(), (DWORD)out->size(), &got, nullptr) != 0 && got == out->size();
    ::CloseHandle(f);
    if (!ok) {
        if (err) *err = L"读取图片文件失败";
        return false;
    }
    return true;
}

bool GetPngEncoderClsid(CLSID* clsid) {
    UINT num = 0, size = 0;
    if (Gdiplus::GetImageEncodersSize(&num, &size) != Gdiplus::Ok || size == 0) return false;
    std::vector<BYTE> buf(size);
    auto* codecs = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    if (Gdiplus::GetImageEncoders(num, size, codecs) != Gdiplus::Ok) return false;
    for (UINT i = 0; i < num; ++i) {
        if (codecs[i].MimeType && wcscmp(codecs[i].MimeType, L"image/png") == 0) {
            *clsid = codecs[i].Clsid;
            return true;
        }
    }
    return false;
}

// 把 GDI+ Bitmap 编码为 PNG，再输出 Base64
bool BitmapToPngBase64(Gdiplus::Bitmap& bmp, std::wstring* outBase64, std::wstring* err) {
    CLSID png{};
    if (!GetPngEncoderClsid(&png)) {
        if (err) *err = L"系统中找不到 PNG 编码器";
        return false;
    }
    ComPtr<IStream> stream;
    HRESULT hr = ::CreateStreamOnHGlobal(nullptr, TRUE, &stream);
    if (FAILED(hr)) {
        if (err) *err = L"无法创建内存流";
        return false;
    }
    if (bmp.Save(stream.Get(), &png, nullptr) != Gdiplus::Ok) {
        if (err) *err = L"图片编码为 PNG 失败";
        return false;
    }
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart <= 0 ||
        stat.cbSize.QuadPart > 96ll * 1024 * 1024) {
        if (err) *err = L"PNG 编码结果异常";
        return false;
    }
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    std::vector<unsigned char> bytes((size_t)stat.cbSize.QuadPart);
    ULONG read = 0;
    if (FAILED(stream->Read(bytes.data(), (ULONG)bytes.size(), &read)) || read == 0) {
        if (err) *err = L"读取 PNG 内存数据失败";
        return false;
    }
    bytes.resize(read);
    *outBase64 = ImageApi_Base64Encode(bytes);
    return true;
}

void EnsureCom() {
    static std::once_flag once;
    std::call_once(once, [] {
        HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        (void)hr;  // 已初始化或不同线程模型都继续，Direct2D/WIC 仍可用
    });
}

// ---------------------------------------------------------------------------
//  SVG：轻量解析根节点尺寸后交给 Direct2D 的 SVG 渲染器（ID2D1SvgDocument）
// ---------------------------------------------------------------------------

bool FindAttrPos(const std::string& tag, const char* key, size_t from, size_t* keyPos) {
    const size_t keyLen = std::strlen(key);
    size_t p = from;
    while ((p = tag.find(key, p)) != std::string::npos) {
        bool leftOk = p == 0 || tag[p - 1] == '<' || std::isspace((unsigned char)tag[p - 1]);
        size_t q = p + keyLen;
        while (q < tag.size() && std::isspace((unsigned char)tag[q])) ++q;
        if (leftOk && q < tag.size() && tag[q] == '=') {
            *keyPos = p;
            return true;
        }
        p += keyLen;
    }
    return false;
}

bool GetTagAttr(const std::string& tag, const char* key, std::string* value) {
    size_t p = 0;
    if (!FindAttrPos(tag, key, 0, &p)) return false;
    size_t q = p + std::strlen(key);
    while (q < tag.size() && std::isspace((unsigned char)tag[q])) ++q;
    if (q >= tag.size() || tag[q] != '=') return false;
    ++q;
    while (q < tag.size() && std::isspace((unsigned char)tag[q])) ++q;
    if (q >= tag.size()) return false;
    if (tag[q] == '"' || tag[q] == '\'') {
        char quote = tag[q++];
        size_t end = tag.find(quote, q);
        if (end == std::string::npos) return false;
        *value = tag.substr(q, end - q);
        return true;
    }
    size_t end = q;
    while (end < tag.size() && !std::isspace((unsigned char)tag[end]) && tag[end] != '>' && tag[end] != '/') ++end;
    *value = tag.substr(q, end - q);
    return end > q;
}

std::string RemoveTagAttr(const std::string& tag, const char* key) {
    std::string out = tag;
    size_t searchFrom = 0;
    while (true) {
        size_t p = 0;
        if (!FindAttrPos(out, key, searchFrom, &p)) break;
        size_t start = p;
        while (start > 0 && std::isspace((unsigned char)out[start - 1])) --start;
        size_t q = p + std::strlen(key);
        while (q < out.size() && std::isspace((unsigned char)out[q])) ++q;
        if (q >= out.size() || out[q] != '=') break;
        ++q;
        while (q < out.size() && std::isspace((unsigned char)out[q])) ++q;
        size_t end = q;
        if (q < out.size() && (out[q] == '"' || out[q] == '\'')) {
            char quote = out[q++];
            size_t close = out.find(quote, q);
            if (close == std::string::npos) break;
            end = close + 1;
        } else {
            while (end < out.size() && !std::isspace((unsigned char)out[end]) && out[end] != '>' && out[end] != '/') ++end;
        }
        out.erase(start, end - start);
        searchFrom = start;
    }
    return out;
}

std::string SetTagAttr(std::string tag, const char* key, const std::string& value) {
    tag = RemoveTagAttr(tag, key);
    size_t close = tag.rfind('>');
    if (close == std::string::npos) return tag;
    size_t at = close;
    if (at > 0 && tag[at - 1] == '/') --at;
    std::string piece = " ";
    piece += key;
    piece += "=\"";
    piece += value;
    piece += "\"";
    tag.insert(at, piece);
    return tag;
}

bool FindRootSvgTag(const std::string& xml, size_t* start, size_t* end) {
    size_t s = xml.find("<svg");
    if (s == std::string::npos) return false;
    size_t i = s + 4;
    while (i < xml.size()) {
        char c = xml[i];
        if (c == '"' || c == '\'') {
            char quote = c;
            ++i;
            while (i < xml.size() && xml[i] != quote) ++i;
            if (i >= xml.size()) return false;
            ++i;
            continue;
        }
        if (c == '>') {
            *start = s;
            *end = i;
            return true;
        }
        ++i;
    }
    return false;
}

void ParseNumbers(const std::string& text, std::vector<float>* out) {
    const char* p = text.c_str();
    while (*p) {
        while (*p && !(std::isdigit((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.')) ++p;
        if (!*p) break;
        char* end = nullptr;
        double v = std::strtod(p, &end);
        if (end == p) {
            ++p;
            continue;
        }
        out->push_back((float)v);
        p = end;
    }
}

float ParseLength(const std::string& text) {
    char* end = nullptr;
    double v = std::strtod(text.c_str(), &end);
    return end == text.c_str() ? 0.0f : (float)v;
}

struct SvgPlan {
    std::string xml;
    int targetW = 512;
    int targetH = 512;
    float vbX = 0, vbY = 0, vbW = 512, vbH = 512;
    float scaleX = 1, scaleY = 1;
};

bool PrepareSvg(const std::vector<unsigned char>& bytes, SvgPlan* plan, std::wstring* err) {
    std::string xml(bytes.begin(), bytes.end());
    if (xml.size() >= 3 && (unsigned char)xml[0] == 0xEF && (unsigned char)xml[1] == 0xBB &&
        (unsigned char)xml[2] == 0xBF) {
        xml.erase(0, 3);
    }
    size_t rs = 0, re = 0;
    if (!FindRootSvgTag(xml, &rs, &re)) {
        if (err) *err = L"不是有效的 SVG 文件（缺少 <svg> 根节点）";
        return false;
    }
    std::string tag = xml.substr(rs, re - rs + 1);

    // 原始尺寸/比例：优先 viewBox，其次 width/height
    std::string vb, ws, hs;
    bool hasVB = GetTagAttr(tag, "viewBox", &vb) || GetTagAttr(tag, "viewbox", &vb);
    float vbX = 0, vbY = 0, vbW = 0, vbH = 0, w = 0, h = 0;
    if (hasVB) {
        std::vector<float> nums;
        ParseNumbers(vb, &nums);
        if (nums.size() >= 4 && nums[2] > 0 && nums[3] > 0) {
            vbX = nums[0];
            vbY = nums[1];
            vbW = nums[2];
            vbH = nums[3];
        } else {
            hasVB = false;
        }
    }
    if (GetTagAttr(tag, "width", &ws)) w = ParseLength(ws);
    if (GetTagAttr(tag, "height", &hs)) h = ParseLength(hs);

    float aspectW = 0, aspectH = 0;
    if (hasVB) {
        aspectW = vbW;
        aspectH = vbH;
    } else if (w > 0 && h > 0) {
        aspectW = w;
        aspectH = h;
    } else if (w > 0) {
        aspectW = w;
        aspectH = w;
    } else if (h > 0) {
        aspectW = h;
        aspectH = h;
    } else {
        aspectW = 512;
        aspectH = 512;
    }
    if (aspectW <= 0 || aspectH <= 0) {
        aspectW = 512;
        aspectH = 512;
    }

    const float maxDim = 1024.0f;
    float scale = std::min(maxDim / aspectW, maxDim / aspectH);
    if (scale <= 0) scale = 1;
    int tw = (int)std::lround(aspectW * scale);
    int th = (int)std::lround(aspectH * scale);
    tw = std::clamp(tw, 16, 2048);
    th = std::clamp(th, 16, 2048);

    // 统一根节点视口：明确 width/height=目标像素；没有 viewBox 时补一个，
    // 避免 24×24 的小图标被直接画在 1024 画布左上角。
    std::string newTag = tag;
    newTag = SetTagAttr(newTag, "width", std::to_string(tw));
    newTag = SetTagAttr(newTag, "height", std::to_string(th));
    if (!hasVB) {
        float baseW = w > 0 ? w : aspectW;
        float baseH = h > 0 ? h : aspectH;
        char buf[96] = {};
        std::snprintf(buf, sizeof(buf), "0 0 %.4f %.4f", baseW, baseH);
        newTag = SetTagAttr(newTag, "viewBox", buf);
    }
    xml.replace(rs, re - rs + 1, newTag);
    plan->xml = std::move(xml);
    plan->targetW = tw;
    plan->targetH = th;
    plan->vbX = hasVB ? vbX : 0.0f;
    plan->vbY = hasVB ? vbY : 0.0f;
    plan->vbW = hasVB ? vbW : (w > 0 ? w : aspectW);
    plan->vbH = hasVB ? vbH : (h > 0 ? h : aspectH);
    if (plan->vbW <= 0) plan->vbW = (float)tw;
    if (plan->vbH <= 0) plan->vbH = (float)th;
    plan->scaleX = (float)tw / plan->vbW;
    plan->scaleY = (float)th / plan->vbH;
    return true;
}

// Direct2D 的 SVG 渲染器不支持 <text> 元素；这里用 GDI+ 做一层轻量文字叠加，
// 覆盖常见的根层级 <text>/<tspan> 文本（x/y、font-size、fill、text-anchor、粗体）。
struct SvgTextItem {
    std::wstring text;
    float x = 0, y = 0;
    float fontSize = 16;
    uint32_t argb = 0xFF000000;
    int anchor = 0;  // 0 start / 1 middle / 2 end
    int weight = 400;
    std::wstring family;
};

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}

std::string TrimCopy(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string LowerCopy(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string DecodeXmlEntities(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '&') {
            size_t semi = in.find(';', i + 1);
            if (semi != std::string::npos && semi - i <= 10) {
                std::string ent = in.substr(i + 1, semi - i - 1);
                std::string rep;
                if (ent == "amp") rep = "&";
                else if (ent == "lt") rep = "<";
                else if (ent == "gt") rep = ">";
                else if (ent == "quot") rep = "\"";
                else if (ent == "apos") rep = "'";
                else if (!ent.empty() && ent[0] == '#') {
                    long cp = 0;
                    if (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')) cp = std::strtol(ent.c_str() + 2, nullptr, 16);
                    else cp = std::strtol(ent.c_str() + 1, nullptr, 10);
                    if (cp > 0 && cp < 0x110000) {
                        wchar_t wbuf[3] = {};
                        if (cp >= 0x10000) {
                            cp -= 0x10000;
                            wbuf[0] = (wchar_t)(0xD800 + (cp >> 10));
                            wbuf[1] = (wchar_t)(0xDC00 + (cp & 0x3FF));
                        } else {
                            wbuf[0] = (wchar_t)cp;
                        }
                        rep = std::string();
                        // 直接用 UTF-8 表示，交给后续 Utf8ToWide
                        wchar_t* p = wbuf;
                        int need = ::WideCharToMultiByte(CP_UTF8, 0, p, -1, nullptr, 0, nullptr, nullptr);
                        if (need > 1) {
                            std::string u8((size_t)need, '\0');
                            ::WideCharToMultiByte(CP_UTF8, 0, p, -1, u8.data(), need, nullptr, nullptr);
                            // WideCharToMultiByte 会写入结尾 NUL，截掉它
                            u8.resize((size_t)need - 1);
                            out += u8;
                        }
                        i = semi;
                        continue;
                    }
                }
                if (!rep.empty()) {
                    out += rep;
                    i = semi;
                    continue;
                }
            }
        }
        out += in[i];
    }
    return out;
}

bool ParseSvgColor(const std::string& raw, uint32_t* argb) {
    std::string s = LowerCopy(TrimCopy(raw));
    if (s.empty() || s == "none" || s == "transparent" || s.rfind("url(", 0) == 0) return false;
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    if (s[0] == '#') {
        std::string h = s.substr(1);
        if (h.size() == 3 || h.size() == 4) {
            int r = hexVal(h[0]), g = hexVal(h[1]), b = hexVal(h[2]);
            int a = h.size() == 4 ? hexVal(h[3]) : 15;
            if (r < 0 || g < 0 || b < 0 || a < 0) return false;
            *argb = (uint32_t)((a * 17) << 24 | (r * 17) << 16 | (g * 17) << 8 | (b * 17));
            return true;
        }
        if (h.size() == 6 || h.size() == 8) {
            int vals[8];
            for (size_t i = 0; i < h.size(); ++i) {
                vals[i] = hexVal(h[i]);
                if (vals[i] < 0) return false;
            }
            uint32_t r = (uint32_t)(vals[0] * 16 + vals[1]);
            uint32_t g = (uint32_t)(vals[2] * 16 + vals[3]);
            uint32_t b = (uint32_t)(vals[4] * 16 + vals[5]);
            uint32_t a = h.size() == 8 ? (uint32_t)(vals[6] * 16 + vals[7]) : 255;
            *argb = (a << 24) | (r << 16) | (g << 8) | b;
            return true;
        }
        return false;
    }
    if (s.rfind("rgb(", 0) == 0 || s.rfind("rgba(", 0) == 0) {
        size_t lp = s.find('('), rp = s.find(')');
        if (lp == std::string::npos || rp == std::string::npos) return false;
        std::string body = s.substr(lp + 1, rp - lp - 1);
        for (auto& c : body) {
            if (c == ',') c = ' ';
        }
        std::vector<float> nums;
        ParseNumbers(body, &nums);
        if (nums.size() < 3) return false;
        auto clampByte = [](float v) { return (uint32_t)std::clamp((int)std::lround(v), 0, 255); };
        uint32_t r = clampByte(nums[0]);
        uint32_t g = clampByte(nums[1]);
        uint32_t b = clampByte(nums[2]);
        uint32_t a = nums.size() >= 4 ? clampByte(nums[3] * 255.0f) : 255;
        *argb = (a << 24) | (r << 16) | (g << 8) | b;
        return true;
    }
    static const struct { const char* name; uint32_t rgb; } kNames[] = {
        {"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF0000}, {"green", 0x008000},
        {"blue", 0x0000FF}, {"yellow", 0xFFFF00}, {"orange", 0xFFA500}, {"gray", 0x808080},
        {"grey", 0x808080}, {"purple", 0x800080}, {"pink", 0xFFC0CB}, {"cyan", 0x00FFFF},
        {"magenta", 0xFF00FF}, {"navy", 0x000080}, {"teal", 0x008080}, {"brown", 0xA52A2A},
        {"silver", 0xC0C0C0}, {"gold", 0xFFD700}, {"darkgray", 0xA9A9A9}, {"lightgray", 0xD3D3D3},
    };
    for (const auto& n : kNames) {
        if (s == n.name) {
            *argb = 0xFF000000u | n.rgb;
            return true;
        }
    }
    return false;
}

bool StyleGet(const std::string& style, const char* key, std::string* value) {
    size_t pos = 0;
    std::string k = LowerCopy(key);
    while (pos <= style.size()) {
        size_t semi = style.find(';', pos);
        std::string decl = style.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
        size_t colon = decl.find(':');
        if (colon != std::string::npos) {
            std::string dk = LowerCopy(TrimCopy(decl.substr(0, colon)));
            if (dk == k) {
                *value = TrimCopy(decl.substr(colon + 1));
                return true;
            }
        }
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
    return false;
}

int ParseWeight(const std::string& raw) {
    std::string s = LowerCopy(TrimCopy(raw));
    if (s == "bold" || s == "bolder") return 700;
    if (s == "normal" || s == "lighter") return 400;
    int v = std::atoi(s.c_str());
    return v > 0 ? v : 400;
}

std::wstring FirstFamily(const std::string& raw) {
    std::string s = TrimCopy(raw);
    size_t comma = s.find(',');
    if (comma != std::string::npos) s = s.substr(0, comma);
    s = TrimCopy(s);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        s = s.substr(1, s.size() - 2);
    }
    std::string low = LowerCopy(s);
    if (low == "sans-serif" || low == "system-ui" || low == "ui-sans-serif") return L"Segoe UI";
    if (low == "serif") return L"Times New Roman";
    if (low == "monospace") return L"Consolas";
    return Utf8ToWide(s);
}

void CollectSvgTexts(const std::string& xml, std::vector<SvgTextItem>* out) {
    size_t pos = 0;
    while ((pos = xml.find("<text", pos)) != std::string::npos) {
        char after = pos + 5 < xml.size() ? xml[pos + 5] : '\0';
        if (after != ' ' && after != '>' && after != '\t' && after != '\r' && after != '\n') {
            pos += 5;
            continue;
        }
        size_t tagEnd = pos;
        while (tagEnd < xml.size() && xml[tagEnd] != '>') ++tagEnd;
        if (tagEnd >= xml.size()) break;
        std::string tag = xml.substr(pos, tagEnd - pos + 1);
        size_t close = xml.find("</text>", tagEnd + 1);
        if (close == std::string::npos) {
            // 自闭合 <text .../>
            if (tag.size() >= 2 && tag[tag.size() - 2] == '/') {
                pos = tagEnd + 1;
                continue;
            }
            break;
        }
        std::string content = xml.substr(tagEnd + 1, close - tagEnd - 1);
        pos = close + 7;

        std::string plain;
        bool inTag = false;
        for (char c : content) {
            if (c == '<') { inTag = true; continue; }
            if (c == '>') { inTag = false; continue; }
            if (!inTag) plain += c;
        }
        plain = TrimCopy(DecodeXmlEntities(plain));
        if (plain.empty()) continue;

        SvgTextItem item;
        item.text = Utf8ToWide(plain);
        std::string v, style;
        if (GetTagAttr(tag, "style", &style)) {
            if (StyleGet(style, "fill", &v)) {
                uint32_t c = 0;
                if (ParseSvgColor(v, &c)) item.argb = c;
            }
            if (StyleGet(style, "font-size", &v)) item.fontSize = ParseLength(v);
            if (StyleGet(style, "font-weight", &v)) item.weight = ParseWeight(v);
            if (StyleGet(style, "font-family", &v)) item.family = FirstFamily(v);
            if (StyleGet(style, "text-anchor", &v)) {
                std::string a = LowerCopy(TrimCopy(v));
                item.anchor = a == "middle" ? 1 : (a == "end" ? 2 : 0);
            }
            if (StyleGet(style, "opacity", &v)) {
                float o = std::clamp((float)std::atof(v.c_str()), 0.0f, 1.0f);
                item.argb = (item.argb & 0x00FFFFFFu) | ((uint32_t)std::lround(((item.argb >> 24) & 0xFF) * o) << 24);
            }
            if (StyleGet(style, "fill-opacity", &v)) {
                float o = std::clamp((float)std::atof(v.c_str()), 0.0f, 1.0f);
                item.argb = (item.argb & 0x00FFFFFFu) | ((uint32_t)std::lround(((item.argb >> 24) & 0xFF) * o) << 24);
            }
        }
        if (GetTagAttr(tag, "x", &v)) {
            std::vector<float> nums;
            ParseNumbers(v, &nums);
            if (!nums.empty()) item.x = nums[0];
        }
        if (GetTagAttr(tag, "y", &v)) {
            std::vector<float> nums;
            ParseNumbers(v, &nums);
            if (!nums.empty()) item.y = nums[0];
        }
        if (GetTagAttr(tag, "font-size", &v)) item.fontSize = ParseLength(v);
        if (GetTagAttr(tag, "font-weight", &v)) item.weight = ParseWeight(v);
        if (GetTagAttr(tag, "font-family", &v)) item.family = FirstFamily(v);
        if (GetTagAttr(tag, "text-anchor", &v)) {
            std::string a = LowerCopy(TrimCopy(v));
            item.anchor = a == "middle" ? 1 : (a == "end" ? 2 : 0);
        }
        if (GetTagAttr(tag, "fill", &v)) {
            if (LowerCopy(TrimCopy(v)) == "none") continue;
            uint32_t c = 0;
            if (ParseSvgColor(v, &c)) item.argb = c;
        }
        if (GetTagAttr(tag, "opacity", &v)) {
            float o = std::clamp((float)std::atof(v.c_str()), 0.0f, 1.0f);
            item.argb = (item.argb & 0x00FFFFFFu) | ((uint32_t)std::lround(((item.argb >> 24) & 0xFF) * o) << 24);
        }
        if (GetTagAttr(tag, "fill-opacity", &v)) {
            float o = std::clamp((float)std::atof(v.c_str()), 0.0f, 1.0f);
            item.argb = (item.argb & 0x00FFFFFFu) | ((uint32_t)std::lround(((item.argb >> 24) & 0xFF) * o) << 24);
        }
        if (item.fontSize <= 0) item.fontSize = 16;
        out->push_back(std::move(item));
    }
}

void DrawSvgTextOverlay(Gdiplus::Graphics& g, const std::string& xml, const SvgPlan& plan) {
    std::vector<SvgTextItem> items;
    CollectSvgTexts(xml, &items);
    if (items.empty()) return;
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    for (const auto& it : items) {
        float x = (it.x - plan.vbX) * plan.scaleX;
        float y = (it.y - plan.vbY) * plan.scaleY;
        float px = it.fontSize * plan.scaleY;
        if (px < 1.0f || px > 4096.0f) continue;
        std::wstring familyName = it.family.empty() ? L"Segoe UI" : it.family;
        Gdiplus::FontFamily family(familyName.c_str());
        Gdiplus::FontFamily fallback(L"Segoe UI");
        Gdiplus::FontFamily* use = family.IsAvailable() ? &family : &fallback;
        Gdiplus::Font font(use, px, it.weight >= 600 ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                           Gdiplus::UnitPixel);
        if (font.GetLastStatus() != Gdiplus::Ok) continue;
        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(it.anchor == 1 ? Gdiplus::StringAlignmentCenter
                                        : (it.anchor == 2 ? Gdiplus::StringAlignmentFar : Gdiplus::StringAlignmentNear));
        fmt.SetLineAlignment(Gdiplus::StringAlignmentNear);
        Gdiplus::RectF bounds;
        g.MeasureString(it.text.c_str(), (INT)it.text.size(), &font, Gdiplus::PointF(0, 0), &fmt, &bounds);
        float drawX = x;
        if (it.anchor == 1) drawX -= bounds.Width / 2.0f;
        else if (it.anchor == 2) drawX -= bounds.Width;
        float drawY = y - px * 0.82f;
        uint32_t argb = it.argb;
        Gdiplus::SolidBrush brush(Gdiplus::Color((BYTE)((argb >> 24) & 0xFF), (BYTE)((argb >> 16) & 0xFF),
                                                 (BYTE)((argb >> 8) & 0xFF), (BYTE)(argb & 0xFF)));
        g.DrawString(it.text.c_str(), (INT)it.text.size(), &font, Gdiplus::PointF(drawX, drawY), &fmt, &brush);
    }
}

bool RasterizeSvg(const SvgPlan& plan, std::wstring* outBase64, std::wstring* err) {
    EnsureCom();

    ComPtr<ID2D1Factory7> factory;
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory7), nullptr,
                                   reinterpret_cast<void**>(factory.GetAddressOf()));
    if (FAILED(hr) || !factory) {
        if (err) *err = L"Direct2D 初始化失败（需要 Windows 10 1703 及以上）";
        return false;
    }

    ComPtr<ID3D11Device> d3d;
    D3D_FEATURE_LEVEL level{};
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                           nullptr, 0, D3D11_SDK_VERSION, &d3d, &level, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                               nullptr, 0, D3D11_SDK_VERSION, &d3d, &level, nullptr);
    }
    if (FAILED(hr) || !d3d) {
        if (err) *err = L"Direct3D 初始化失败，无法渲染 SVG";
        return false;
    }

    ComPtr<IDXGIDevice> dxgi;
    if (FAILED(d3d.As(&dxgi))) {
        if (err) *err = L"无法获取 Direct3D 设备接口";
        return false;
    }
    ComPtr<ID2D1Device> d2dDevice;
    if (FAILED(factory->CreateDevice(dxgi.Get(), &d2dDevice)) || !d2dDevice) {
        if (err) *err = L"Direct2D 设备创建失败";
        return false;
    }
    ComPtr<ID2D1DeviceContext> ctx;
    if (FAILED(d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &ctx)) || !ctx) {
        if (err) *err = L"Direct2D 上下文创建失败";
        return false;
    }
    ComPtr<ID2D1DeviceContext5> ctx5;
    if (FAILED(ctx.As(&ctx5)) || !ctx5) {
        if (err) *err = L"Direct2D SVG 接口不可用（需要 Windows 10 1703 及以上）";
        return false;
    }

    D2D1_SIZE_U pxSize{(UINT32)plan.targetW, (UINT32)plan.targetH};
    D2D1_BITMAP_PROPERTIES1 props{};
    props.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET;
    props.pixelFormat = D2D1_PIXEL_FORMAT{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED};
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;
    ComPtr<ID2D1Bitmap1> target;
    hr = ctx->CreateBitmap(pxSize, nullptr, 0, &props, &target);
    if (FAILED(hr) || !target) {
        if (err) *err = L"无法创建 Direct2D 渲染目标";
        return false;
    }
    ctx->SetTarget(target.Get());

    ComPtr<IStream> stream;
    stream.Attach(::SHCreateMemStream(reinterpret_cast<const BYTE*>(plan.xml.data()), (UINT)plan.xml.size()));
    if (!stream) {
        if (err) *err = L"无法创建 SVG 数据流";
        return false;
    }
    ComPtr<ID2D1SvgDocument> svg;
    D2D1_SIZE_F viewport{(float)plan.targetW, (float)plan.targetH};
    hr = ctx5->CreateSvgDocument(stream.Get(), viewport, &svg);
    if (FAILED(hr) || !svg) {
        if (err) *err = L"SVG 解析失败：文件可能包含不支持或格式错误的元素";
        return false;
    }

    ctx->BeginDraw();
    ctx->Clear(D2D1_COLOR_F{0.0f, 0.0f, 0.0f, 0.0f});
    ctx5->DrawSvgDocument(svg.Get());
    hr = ctx->EndDraw();
    if (FAILED(hr)) {
        if (err) *err = L"SVG 渲染失败";
        return false;
    }
    ctx->SetTarget(nullptr);
    ctx->Flush(nullptr, nullptr);

    // 读回像素：用 CPU_READ 位图从渲染目标复制，再 Map（不依赖 WIC 目标绑定）
    D2D1_BITMAP_PROPERTIES1 readProps{};
    readProps.bitmapOptions = D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
    readProps.pixelFormat = D2D1_PIXEL_FORMAT{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED};
    readProps.dpiX = 96.0f;
    readProps.dpiY = 96.0f;
    ComPtr<ID2D1Bitmap1> readback;
    hr = ctx->CreateBitmap(pxSize, nullptr, 0, &readProps, &readback);
    if (FAILED(hr) || !readback) {
        if (err) *err = L"无法创建位图读回缓冲";
        return false;
    }
    hr = readback->CopyFromBitmap(nullptr, target.Get(), nullptr);
    if (FAILED(hr)) {
        if (err) *err = L"无法读回 SVG 渲染结果";
        return false;
    }
    D2D1_MAPPED_RECT mapped{};
    hr = readback->Map(D2D1_MAP_OPTIONS_READ, &mapped);
    if (FAILED(hr) || !mapped.bits) {
        if (err) *err = L"无法访问 SVG 像素数据";
        return false;
    }
    Gdiplus::Bitmap bmp(plan.targetW, plan.targetH, (INT)mapped.pitch, PixelFormat32bppPARGB, mapped.bits);
    bool saved = false;
    if (bmp.GetLastStatus() != Gdiplus::Ok) {
        if (err) *err = L"SVG 像素转换为位图失败";
    } else {
        // 复制一份再做 <text> 叠加，避免写入只读的 D2D 映射内存
        Gdiplus::Bitmap composed(plan.targetW, plan.targetH, PixelFormat32bppPARGB);
        if (composed.GetLastStatus() == Gdiplus::Ok) {
            Gdiplus::Graphics g(&composed);
            g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
            g.DrawImage(&bmp, 0, 0, plan.targetW, plan.targetH);
            g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
            DrawSvgTextOverlay(g, plan.xml, plan);
            saved = BitmapToPngBase64(composed, outBase64, err);
        } else {
            saved = BitmapToPngBase64(bmp, outBase64, err);
        }
    }
    readback->Unmap();
    return saved;
}

// ---------------------------------------------------------------------------
//  解码缓存
// ---------------------------------------------------------------------------
std::mutex g_cacheMutex;
std::unordered_map<uint64_t, std::shared_ptr<Gdiplus::Bitmap>> g_cache;

uint64_t HashText(const std::wstring& s) {
    uint64_t h = 1469598103934665603ull;
    for (wchar_t c : s) {
        uint32_t v = (uint32_t)c;
        for (int i = 0; i < 4; ++i) {
            h ^= (uint8_t)(v >> (i * 8));
            h *= 1099511628211ull;
        }
    }
    h ^= (uint64_t)s.size();
    return h;
}

void AddRoundRectPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float rad) {
    float d = rad * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

}  // namespace

std::wstring ImageApi_Base64Encode(const std::vector<unsigned char>& bytes) {
    static const wchar_t* kTable = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::wstring out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < bytes.size()) {
        uint32_t v = ((uint32_t)bytes[i] << 16) | ((uint32_t)bytes[i + 1] << 8) | bytes[i + 2];
        out += kTable[(v >> 18) & 63];
        out += kTable[(v >> 12) & 63];
        out += kTable[(v >> 6) & 63];
        out += kTable[v & 63];
        i += 3;
    }
    if (i + 1 == bytes.size()) {
        uint32_t v = (uint32_t)bytes[i] << 16;
        out += kTable[(v >> 18) & 63];
        out += kTable[(v >> 12) & 63];
        out += L"==";
    } else if (i + 2 == bytes.size()) {
        uint32_t v = ((uint32_t)bytes[i] << 16) | ((uint32_t)bytes[i + 1] << 8);
        out += kTable[(v >> 18) & 63];
        out += kTable[(v >> 12) & 63];
        out += kTable[(v >> 6) & 63];
        out += L"=";
    }
    return out;
}

bool ImageApi_Base64Decode(const std::wstring& text, std::vector<unsigned char>* out) {
    if (!out) return false;
    out->clear();
    auto val = [](wchar_t c) -> int {
        if (c >= L'A' && c <= L'Z') return c - L'A';
        if (c >= L'a' && c <= L'z') return c - L'a' + 26;
        if (c >= L'0' && c <= L'9') return c - L'0' + 52;
        if (c == L'+') return 62;
        if (c == L'/') return 63;
        return -1;
    };
    uint32_t acc = 0;
    int bits = 0;
    for (wchar_t c : text) {
        if (c == L'\r' || c == L'\n' || c == L' ' || c == L'\t') continue;
        if (c == L'=') break;
        int v = val(c);
        if (v < 0) return false;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out->push_back((unsigned char)((acc >> bits) & 0xFF));
        }
    }
    return !out->empty();
}

bool ImageApi_IsSupportedFile(const std::wstring& path) {
    std::wstring ext = LowerExt(path);
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".svg";
}

bool ImageApi_PickFile(HWND owner, std::wstring* outPath) {
    wchar_t buf[MAX_PATH * 2] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = kImageFilter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrTitle = L"导入图片（PNG / JPEG / SVG）";
    ofn.lpstrDefExt = L"png";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    if (outPath) *outPath = buf;
    return true;
}

void ImageApi_DisplaySize(int imageW, int imageH, int depth, float* outW, float* outH) {
    float maxW = 250.0f, maxH = 170.0f;
    if (depth == 0) {
        maxW = 360.0f;
        maxH = 240.0f;
    } else if (depth >= 2) {
        maxW = 200.0f;
        maxH = 140.0f;
    }
    float iw = (float)std::max(1, imageW);
    float ih = (float)std::max(1, imageH);
    float s = std::min(maxW / iw, maxH / ih);
    if (!(s > 0.0f)) s = 1.0f;
    if (outW) *outW = std::max(24.0f, iw * s);
    if (outH) *outH = std::max(18.0f, ih * s);
}

bool ImageApi_ImportFile(const std::wstring& path, ImageImportData* out, std::wstring* err) {
    if (!out) return false;
    *out = ImageImportData{};
    out->name = BaseName(path);
    std::wstring ext = LowerExt(path);
    if (ext == L".svg") {
        std::vector<unsigned char> bytes;
        if (!ReadAllBytes(path, &bytes, err)) return false;
        SvgPlan plan;
        if (!PrepareSvg(bytes, &plan, err)) return false;
        std::wstring b64;
        if (!RasterizeSvg(plan, &b64, err)) return false;
        out->format = L"svg";
        out->width = plan.targetW;
        out->height = plan.targetH;
        out->pngBase64 = std::move(b64);
        return true;
    }
    if (ext == L".png" || ext == L".jpg" || ext == L".jpeg") {
        Gdiplus::Bitmap bmp(path.c_str());
        if (bmp.GetLastStatus() != Gdiplus::Ok || bmp.GetWidth() == 0 || bmp.GetHeight() == 0) {
            if (err) *err = L"无法解码图片（文件损坏或格式不受支持）";
            return false;
        }
        if (bmp.GetWidth() > 16384 || bmp.GetHeight() > 16384) {
            if (err) *err = L"图片尺寸过大（单边上限 16384 像素）";
            return false;
        }
        out->format = (ext == L".png") ? L"png" : L"jpeg";
        out->width = (int)bmp.GetWidth();
        out->height = (int)bmp.GetHeight();
        std::wstring b64;
        if (!BitmapToPngBase64(bmp, &b64, err)) return false;
        out->pngBase64 = std::move(b64);
        return true;
    }
    if (err) *err = L"仅支持 PNG、JPEG（.jpg/.jpeg）和 SVG 图片";
    return false;
}

void ImageApi_Draw(Gdiplus::Graphics& g, const std::wstring& pngBase64, const Gdiplus::RectF& dst,
                   float radius) {
    if (pngBase64.empty() || dst.Width <= 0 || dst.Height <= 0) return;
    uint64_t key = HashText(pngBase64);
    std::shared_ptr<Gdiplus::Bitmap> bmp;
    {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        auto it = g_cache.find(key);
        if (it != g_cache.end()) bmp = it->second;
    }
    if (!bmp) {
        std::vector<unsigned char> bytes;
        if (!ImageApi_Base64Decode(pngBase64, &bytes) || bytes.empty()) return;
        ComPtr<IStream> stream;
        if (FAILED(::CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return;
        ULONG written = 0;
        if (FAILED(stream->Write(bytes.data(), (ULONG)bytes.size(), &written))) return;
        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        auto decoded = std::make_shared<Gdiplus::Bitmap>(stream.Get(), FALSE);
        if (!decoded || decoded->GetLastStatus() != Gdiplus::Ok) return;
        bmp = decoded;
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        if (g_cache.size() >= 64) g_cache.clear();
        g_cache[key] = bmp;
    }

    Gdiplus::GraphicsState state = g.Save();
    if (radius > 0.01f) {
        Gdiplus::GraphicsPath clip;
        AddRoundRectPath(clip, dst, radius);
        g.SetClip(&clip, Gdiplus::CombineModeReplace);
    }
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.DrawImage(bmp.get(), dst.X, dst.Y, dst.Width, dst.Height);
    g.Restore(state);
}

void ImageApi_ClearCache() {
    std::lock_guard<std::mutex> lock(g_cacheMutex);
    g_cache.clear();
}

}  // namespace mm
