// ============================================================================
//  JSON、字符串与文件工具
// ============================================================================
#include "mm.h"

#include <shlobj.h>
#include <cwctype>
#include <cstdio>
#include <cstdlib>

namespace mm {

// ---------------------------------------------------------------------------
//  字符串
// ---------------------------------------------------------------------------
std::string Narrow(const std::wstring& s) {
    if (s.empty()) return std::string();
    int n = ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) {
        n = ::MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), nullptr, 0);
        std::wstring out((size_t)std::max(n, 0), L'\0');
        if (n > 0) ::MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), out.data(), n);
        return out;
    }
    std::wstring out((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n);
    return out;
}

std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n' || s[a] == 0x3000)) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n' || s[b - 1] == 0x3000)) --b;
    return s.substr(a, b - a);
}

std::wstring ToLower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)::towlower(c);
    return s;
}

bool IEquals(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    return ToLower(a) == ToLower(b);
}

bool IContains(const std::wstring& hay, const std::wstring& needle, int* pos) {
    if (needle.empty()) { if (pos) *pos = 0; return true; }
    std::wstring h = ToLower(hay), n = ToLower(needle);
    auto it = h.find(n);
    if (it == std::wstring::npos) return false;
    if (pos) *pos = (int)it;
    return true;
}

std::wstring Ellipsize(const std::wstring& s, int maxChars) {
    if (maxChars <= 0) return L"";
    if ((int)s.size() <= maxChars) return s;
    if (maxChars <= 2) return s.substr(0, (size_t)maxChars);
    return s.substr(0, (size_t)maxChars - 1) + L"…";
}

// ---------------------------------------------------------------------------
//  时间
// ---------------------------------------------------------------------------
long long NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

static std::tm LocalTm(long long ms) {
    time_t t = (time_t)(ms / 1000);
    std::tm tm{};
    localtime_s(&tm, &t);
    return tm;
}

std::wstring FormatStamp(long long ms) {
    std::tm tm = LocalTm(ms);
    wchar_t buf[64];
    swprintf_s(buf, L"%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
               tm.tm_hour, tm.tm_min);
    return buf;
}

std::wstring FormatClock(long long ms) {
    std::tm tm = LocalTm(ms);
    wchar_t buf[32];
    swprintf_s(buf, L"%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

std::wstring FormatRelTime(long long ms) {
    long long now = NowMs();
    long long diff = now - ms;
    if (diff < 60 * 1000) return L"刚刚";
    if (diff < 60 * 60 * 1000) return std::to_wstring(diff / 60000) + L" 分钟前";
    std::tm a = LocalTm(ms), b = LocalTm(now);
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) {
        wchar_t buf[32];
        swprintf_s(buf, L"今天 %02d:%02d", a.tm_hour, a.tm_min);
        return buf;
    }
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday - 1) {
        wchar_t buf[32];
        swprintf_s(buf, L"昨天 %02d:%02d", a.tm_hour, a.tm_min);
        return buf;
    }
    return FormatStamp(ms);
}

// ---------------------------------------------------------------------------
//  路径与文件
// ---------------------------------------------------------------------------
std::wstring FileName(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? path : path.substr(p + 1);
}

std::wstring DirName(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? std::wstring() : path.substr(0, p);
}

std::wstring FileStem(const std::wstring& path) {
    std::wstring name = FileName(path);
    size_t p = name.find_last_of(L'.');
    return p == std::wstring::npos ? name : name.substr(0, p);
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    wchar_t last = a.back();
    if (last == L'\\' || last == L'/') return a + b;
    return a + L"\\" + b;
}

std::wstring AbsolutePath(const std::wstring& path) {
    if (path.empty()) return path;
    wchar_t buf[MAX_PATH * 2];
    DWORD n = ::GetFullPathNameW(path.c_str(), MAX_PATH * 2, buf, nullptr);
    if (n == 0 || n >= MAX_PATH * 2) return path;
    return std::wstring(buf, n);
}

bool FileExists(const std::wstring& path) {
    DWORD attr = ::GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool EnsureDir(const std::wstring& path) {
    if (path.empty()) return false;
    if (::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    int rc = ::SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    return rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS ||
           ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring AppDataDir() {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = ::GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH * 2);
    std::wstring base = (n > 0 && n < MAX_PATH * 2) ? std::wstring(buf, n) : std::wstring(L".");
    return JoinPath(base, L"MindMapBuilder");
}

uint64_t Fnv1a(const std::wstring& s) {
    uint64_t h = 1469598103934665603ull;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s.data());
    size_t bytes = s.size() * sizeof(wchar_t);
    for (size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

bool ReadTextFile(const std::wstring& path, std::wstring& out, std::wstring* err) {
    HANDLE f = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        if (err) *err = L"无法打开文件：" + path;
        return false;
    }
    LARGE_INTEGER size{};
    if (!::GetFileSizeEx(f, &size)) {
        ::CloseHandle(f);
        if (err) *err = L"无法读取文件大小";
        return false;
    }
    if (size.QuadPart > 64ll * 1024 * 1024) {
        ::CloseHandle(f);
        if (err) *err = L"文件过大（超过 64 MB）";
        return false;
    }
    std::string data((size_t)size.QuadPart, '\0');
    DWORD read = 0;
    if (!data.empty() && !::ReadFile(f, data.data(), (DWORD)data.size(), &read, nullptr)) {
        ::CloseHandle(f);
        if (err) *err = L"读取文件失败";
        return false;
    }
    data.resize(read);
    ::CloseHandle(f);

    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB &&
        (unsigned char)data[2] == 0xBF) {
        data.erase(0, 3);
    }
    if (data.size() >= 2 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xFE) {
        size_t chars = (data.size() - 2) / 2;
        out.assign(reinterpret_cast<const wchar_t*>(data.data() + 2), chars);
        return true;
    }
    out = Widen(data);
    return true;
}

bool WriteTextFile(const std::wstring& path, const std::wstring& text, std::wstring* err) {
    std::string data = Narrow(text);
    HANDLE f = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        if (err) *err = L"无法写入文件：" + path;
        return false;
    }
    DWORD written = 0;
    BOOL ok = ::WriteFile(f, data.data(), (DWORD)data.size(), &written, nullptr);
    ::CloseHandle(f);
    if (!ok || written != data.size()) {
        if (err) *err = L"写入文件失败，磁盘可能已满";
        return false;
    }
    return true;
}

std::vector<std::wstring> ListFiles(const std::wstring& dir, const wchar_t* pattern) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd{};
    std::wstring spec = JoinPath(dir, pattern);
    HANDLE h = ::FindFirstFileW(spec.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        out.push_back(JoinPath(dir, fd.cFileName));
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return out;
}

std::wstring ColorToHex(const Color& c) {
    wchar_t buf[16];
    swprintf_s(buf, L"#%02X%02X%02X", c.GetR(), c.GetG(), c.GetB());
    return buf;
}

// ---------------------------------------------------------------------------
//  JSON 值
// ---------------------------------------------------------------------------
Json Json::Object() { Json j; j.type = Obj; return j; }
Json Json::Array() { Json j; j.type = Arr; return j; }
Json Json::String(const std::wstring& v) { Json j; j.type = Str; j.str = v; return j; }
Json Json::Number(double v) { Json j; j.type = Num; j.num = v; return j; }
Json Json::Boolean(bool v) { Json j; j.type = Bool; j.b = v; return j; }

const Json* Json::Get(const std::wstring& key) const {
    if (type != Obj) return nullptr;
    for (const auto& kv : obj)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

Json& Json::Put(const std::wstring& key, Json value) {
    if (type != Obj) { type = Obj; obj.clear(); }
    for (auto& kv : obj) {
        if (kv.first == key) { kv.second = std::move(value); return kv.second; }
    }
    obj.emplace_back(key, std::move(value));
    return obj.back().second;
}

std::wstring Json::StrOr(const std::wstring& key, const std::wstring& def) const {
    const Json* v = Get(key);
    if (v && v->type == Str) return v->str;
    return def;
}

double Json::NumOr(const std::wstring& key, double def) const {
    const Json* v = Get(key);
    if (v && v->type == Num) return v->num;
    return def;
}

bool Json::BoolOr(const std::wstring& key, bool def) const {
    const Json* v = Get(key);
    if (v && v->type == Bool) return v->b;
    return def;
}

// ---------------------------------------------------------------------------
//  JSON 序列化
// ---------------------------------------------------------------------------
static void DumpString(const std::wstring& s, std::wstring& out) {
    out += L'"';
    for (wchar_t c : s) {
        switch (c) {
            case L'"': out += L"\\\""; break;
            case L'\\': out += L"\\\\"; break;
            case L'\n': out += L"\\n"; break;
            case L'\r': out += L"\\r"; break;
            case L'\t': out += L"\\t"; break;
            case L'\b': out += L"\\b"; break;
            case L'\f': out += L"\\f"; break;
            default:
                if (c < 0x20) {
                    wchar_t buf[8];
                    swprintf_s(buf, L"\\u%04X", (unsigned)c);
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    out += L'"';
}

static void DumpNumber(double v, std::wstring& out) {
    wchar_t buf[64];
    if (std::isfinite(v) && v == std::floor(v) && std::fabs(v) < 9.0e15) {
        swprintf_s(buf, L"%.0f", v);
    } else if (std::isfinite(v)) {
        swprintf_s(buf, L"%.10g", v);
    } else {
        swprintf_s(buf, L"0");
    }
    out += buf;
}

static void DumpValue(const Json& v, std::wstring& out, bool pretty, int indent) {
    auto newline = [&](int lvl) {
        if (!pretty) return;
        out += L"\n";
        out.append((size_t)lvl * 2, L' ');
    };
    switch (v.type) {
        case Json::Null: out += L"null"; break;
        case Json::Bool: out += v.b ? L"true" : L"false"; break;
        case Json::Num: DumpNumber(v.num, out); break;
        case Json::Str: DumpString(v.str, out); break;
        case Json::Arr: {
            if (v.arr.empty()) { out += L"[]"; break; }
            out += L'[';
            for (size_t i = 0; i < v.arr.size(); ++i) {
                if (i) out += L',';
                newline(indent + 1);
                DumpValue(v.arr[i], out, pretty, indent + 1);
            }
            newline(indent);
            out += L']';
            break;
        }
        case Json::Obj: {
            if (v.obj.empty()) { out += L"{}"; break; }
            out += L'{';
            for (size_t i = 0; i < v.obj.size(); ++i) {
                if (i) out += L',';
                newline(indent + 1);
                DumpString(v.obj[i].first, out);
                out += pretty ? L": " : L":";
                DumpValue(v.obj[i].second, out, pretty, indent + 1);
            }
            newline(indent);
            out += L'}';
            break;
        }
    }
}

std::wstring JsonDump(const Json& v, bool pretty) {
    std::wstring out;
    DumpValue(v, out, pretty, 0);
    return out;
}

// ---------------------------------------------------------------------------
//  JSON 解析
// ---------------------------------------------------------------------------
namespace {

struct Parser {
    const std::wstring& s;
    size_t i = 0;
    std::wstring err;

    explicit Parser(const std::wstring& text) : s(text) {}

    bool Fail(const wchar_t* msg) {
        if (err.empty()) {
            err = msg;
            err += L"（位置 ";
            err += std::to_wstring(i);
            err += L"）";
        }
        return false;
    }

    void SkipWs() {
        while (i < s.size()) {
            wchar_t c = s[i];
            if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') ++i;
            else break;
        }
    }

    bool Parse(Json& out) {
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        if (i != s.size()) return Fail(L"文件末尾存在多余内容");
        return true;
    }

    bool ParseValue(Json& out) {
        SkipWs();
        if (i >= s.size()) return Fail(L"内容不完整");
        wchar_t c = s[i];
        if (c == L'{') return ParseObject(out);
        if (c == L'[') return ParseArray(out);
        if (c == L'"') { out.type = Json::Str; return ParseString(out.str); }
        if (c == L't' || c == L'f') return ParseBool(out);
        if (c == L'n') return ParseNull(out);
        return ParseNumber(out);
    }

    bool ParseObject(Json& out) {
        out = Json::Object();
        ++i;  // '{'
        SkipWs();
        if (i < s.size() && s[i] == L'}') { ++i; return true; }
        while (true) {
            SkipWs();
            if (i >= s.size() || s[i] != L'"') return Fail(L"对象的键必须是字符串");
            std::wstring key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (i >= s.size() || s[i] != L':') return Fail(L"缺少冒号");
            ++i;
            Json value;
            if (!ParseValue(value)) return false;
            out.obj.emplace_back(std::move(key), std::move(value));
            SkipWs();
            if (i < s.size() && s[i] == L',') { ++i; continue; }
            if (i < s.size() && s[i] == L'}') { ++i; return true; }
            return Fail(L"对象缺少逗号或右花括号");
        }
    }

    bool ParseArray(Json& out) {
        out = Json::Array();
        ++i;  // '['
        SkipWs();
        if (i < s.size() && s[i] == L']') { ++i; return true; }
        while (true) {
            Json value;
            if (!ParseValue(value)) return false;
            out.arr.push_back(std::move(value));
            SkipWs();
            if (i < s.size() && s[i] == L',') { ++i; continue; }
            if (i < s.size() && s[i] == L']') { ++i; return true; }
            return Fail(L"数组缺少逗号或右方括号");
        }
    }

    bool ParseString(std::wstring& out) {
        out.clear();
        if (i >= s.size() || s[i] != L'"') return Fail(L"缺少字符串引号");
        ++i;
        while (i < s.size()) {
            wchar_t c = s[i++];
            if (c == L'"') return true;
            if (c == L'\\') {
                if (i >= s.size()) return Fail(L"转义序列不完整");
                wchar_t e = s[i++];
                switch (e) {
                    case L'"': out += L'"'; break;
                    case L'\\': out += L'\\'; break;
                    case L'/': out += L'/'; break;
                    case L'b': out += L'\b'; break;
                    case L'f': out += L'\f'; break;
                    case L'n': out += L'\n'; break;
                    case L'r': out += L'\r'; break;
                    case L't': out += L'\t'; break;
                    case L'u': {
                        uint32_t cp = 0;
                        if (!Hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (i + 1 < s.size() && s[i] == L'\\' && s[i + 1] == L'u') {
                                i += 2;
                                uint32_t lo = 0;
                                if (!Hex4(lo)) return false;
                                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                                } else {
                                    return Fail(L"代理对不合法");
                                }
                            } else {
                                return Fail(L"代理对不完整");
                            }
                        }
                        if (sizeof(wchar_t) == 2 && cp > 0xFFFF) {
                            cp -= 0x10000;
                            out += (wchar_t)(0xD800 + (cp >> 10));
                            out += (wchar_t)(0xDC00 + (cp & 0x3FF));
                        } else {
                            out += (wchar_t)cp;
                        }
                        break;
                    }
                    default: return Fail(L"未知转义字符");
                }
            } else if (c < 0x20) {
                return Fail(L"字符串中存在未转义的控制字符");
            } else {
                out += c;
            }
        }
        return Fail(L"字符串未闭合");
    }

    bool Hex4(uint32_t& v) {
        v = 0;
        for (int k = 0; k < 4; ++k) {
            if (i >= s.size()) return Fail(L"\\u 转义不完整");
            wchar_t c = s[i++];
            int d = 0;
            if (c >= L'0' && c <= L'9') d = c - L'0';
            else if (c >= L'a' && c <= L'f') d = c - L'a' + 10;
            else if (c >= L'A' && c <= L'F') d = c - L'A' + 10;
            else return Fail(L"\\u 转义含非法字符");
            v = (v << 4) | (uint32_t)d;
        }
        return true;
    }

    bool ParseBool(Json& out) {
        if (s.compare(i, 4, L"true") == 0) { out.type = Json::Bool; out.b = true; i += 4; return true; }
        if (s.compare(i, 5, L"false") == 0) { out.type = Json::Bool; out.b = false; i += 5; return true; }
        return Fail(L"非法字面量");
    }

    bool ParseNull(Json& out) {
        if (s.compare(i, 4, L"null") == 0) { out.type = Json::Null; i += 4; return true; }
        return Fail(L"非法字面量");
    }

    bool ParseNumber(Json& out) {
        size_t start = i;
        if (i < s.size() && (s[i] == L'-' || s[i] == L'+')) ++i;
        bool digits = false;
        while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') { ++i; digits = true; }
        if (i < s.size() && s[i] == L'.') {
            ++i;
            while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') { ++i; digits = true; }
        }
        if (!digits) return Fail(L"非法数字");
        if (i < s.size() && (s[i] == L'e' || s[i] == L'E')) {
            ++i;
            if (i < s.size() && (s[i] == L'+' || s[i] == L'-')) ++i;
            bool expDigits = false;
            while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') { ++i; expDigits = true; }
            if (!expDigits) return Fail(L"指数部分不完整");
        }
        std::wstring token = s.substr(start, i - start);
        out.type = Json::Num;
        out.num = wcstod(token.c_str(), nullptr);
        return true;
    }
};

}  // namespace

bool JsonRead(const std::wstring& text, Json& out, std::wstring* err) {
    Parser p(text);
    if (!p.Parse(out)) {
        if (err) *err = p.err.empty() ? L"JSON 解析失败" : p.err;
        return false;
    }
    return true;
}

}  // namespace mm
