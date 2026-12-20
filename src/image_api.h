//  MindMapC.E.V. — 图片导入 API（独立模块）
//  所有图片格式识别、解码、SVG 光栅化、Base64、缓存与绘制都集中在这里，
//  其它源文件只通过本头文件中的少量函数使用图片能力。
#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <string>
#include <vector>

namespace mm {

struct ImageImportData {
    std::wstring name;       // 原始文件名（用于图片节点标题）
    std::wstring format;     // 来源格式：png / jpeg / svg
    std::wstring pngBase64;  // 统一转为 PNG 后的 Base64，嵌入 JSON 与渲染缓存
    int width = 0;           // 原始像素宽/高（SVG 为光栅化后的尺寸）
    int height = 0;
};

// 是否是可导入的图片扩展名（.png / .jpg / .jpeg / .svg，大小写不敏感）
bool ImageApi_IsSupportedFile(const std::wstring& path);
// 弹出图片选择对话框；取消返回 false
bool ImageApi_PickFile(HWND owner, std::wstring* outPath);
// 读取并转换为内嵌 PNG（PNG/JPEG 由 GDI+ 解码，SVG 由 Direct2D SVG 光栅化）
bool ImageApi_ImportFile(const std::wstring& path, ImageImportData* out, std::wstring* err);

// 图片节点在画布上的显示尺寸（逻辑像素，按节点深度限制最大边）
void ImageApi_DisplaySize(int imageW, int imageH, int depth, float* outW, float* outH);
// 在 Graphics 上绘制内嵌图片（带圆角裁剪与解码缓存）
void ImageApi_Draw(Gdiplus::Graphics& g, const std::wstring& pngBase64, const Gdiplus::RectF& dst,
                   float radius);
void ImageApi_ClearCache();

// Base64（JSON 内嵌图片使用）
std::wstring ImageApi_Base64Encode(const std::vector<unsigned char>& bytes);
bool ImageApi_Base64Decode(const std::wstring& text, std::vector<unsigned char>* out);

}  // namespace mm
