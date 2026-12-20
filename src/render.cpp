// ============================================================================
//  GDI+ 渲染：画布、节点、连线、小地图、工具栏、历史面板、快捷键面板
// ============================================================================
#include "mm.h"
#include "image_api.h"
#include "extension_host.h"

#include <cstdio>
#include <map>

namespace mm {
namespace {

using namespace Gdiplus;

// ---------------------------------------------------------------------------
//  字体
// ---------------------------------------------------------------------------
FontFamily* UiFamily() {
    static FontFamily* family = nullptr;
    if (!family) {
        const wchar_t* names[] = {L"Microsoft YaHei UI", L"Microsoft YaHei", L"Segoe UI", L"Arial"};
        for (const wchar_t* n : names) {
            FontFamily* f = new FontFamily(n);
            if (f->IsAvailable()) {
                family = f;
                break;
            }
            delete f;
        }
        if (!family) family = new FontFamily(L"Arial");
    }
    return family;
}

Font* UiFont(float px, bool bold) {
    static std::map<int, Font*> cache;
    if (px < 1.0f) px = 1.0f;
    int key = (int)std::lround(px * 4.0f) * 2 + (bold ? 1 : 0);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    Font* f = new Font(UiFamily(), px, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    cache[key] = f;
    return f;
}

// ---------------------------------------------------------------------------
//  颜色与几何辅助
// ---------------------------------------------------------------------------
Color Alpha(Color c, int a) {
    return Color((BYTE)std::clamp(a, 0, 255), c.GetR(), c.GetG(), c.GetB());
}

Color Mix(Color a, Color b, float t) {
    auto lerp = [&](int x, int y) { return (int)std::lround(x + (y - x) * t); };
    return Color(255, (BYTE)lerp(a.GetR(), b.GetR()), (BYTE)lerp(a.GetG(), b.GetG()),
                 (BYTE)lerp(a.GetB(), b.GetB()));
}

Color Darken(Color c, float f) {
    return Color(c.GetA(), (BYTE)(c.GetR() * (1 - f)), (BYTE)(c.GetG() * (1 - f)),
                 (BYTE)(c.GetB() * (1 - f)));
}

Color Lighten(Color c, float f) {
    return Mix(c, Color(255, 255, 255, 255), f);
}

void AddRoundRect(GraphicsPath& path, RectF r, float rad) {
    float m = std::min(rad, std::min(r.Width, r.Height) / 2.0f);
    if (m <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    float d = m * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRound(Graphics& g, RectF r, float rad, Color c) {
    GraphicsPath p;
    AddRoundRect(p, r, rad);
    SolidBrush b(c);
    g.FillPath(&b, &p);
}

void StrokeRound(Graphics& g, RectF r, float rad, Color c, float width) {
    GraphicsPath p;
    AddRoundRect(p, r, rad);
    Pen pen(c, width);
    pen.SetLineJoin(LineJoinRound);
    g.DrawPath(&pen, &p);
}

void DrawShadow(Graphics& g, RectF r, float rad, float depth = 1.0f) {
    for (int i = 1; i <= 3; ++i) {
        float off = (1.0f + i * 1.6f) * depth;
        FillRound(g, RectF(r.X - i * 0.8f, r.Y + off, r.Width + i * 1.6f, r.Height), rad + i * 0.8f,
                  Color(i == 3 ? 6 : 10, 30, 40, 70));
    }
}

void FillRectC(Graphics& g, RectF r, Color c) {
    SolidBrush b(c);
    g.FillRectangle(&b, r);
}

void FillEllipseC(Graphics& g, RectF r, Color c) {
    SolidBrush b(c);
    g.FillEllipse(&b, r);
}

void StrokeLine(Graphics& g, PointF a, PointF b, Color c, float w) {
    Pen p(c, w);
    g.DrawLine(&p, a, b);
}

// ---------------------------------------------------------------------------
//  文本
// ---------------------------------------------------------------------------
void DrawTextStr(Graphics& g, const std::wstring& text, float px, bool bold, Color col, RectF box,
                 StringAlignment align = StringAlignmentNear, bool wrap = false, bool ellipsis = false) {
    if (text.empty() || px < 1.0f) return;
    StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetHotkeyPrefix(HotkeyPrefixNone);
    fmt.SetTrimming(ellipsis ? StringTrimmingEllipsisCharacter : StringTrimmingNone);
    if (!wrap) fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush brush(col);
    g.DrawString(text.c_str(), (INT)text.size(), UiFont(px, bold), box, &fmt, &brush);
}

float TextW(Graphics& g, const std::wstring& text, float px, bool bold) {
    if (text.empty()) return 0.0f;
    RectF out;
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    g.MeasureString(text.c_str(), (INT)text.size(), UiFont(px, bold), PointF(0, 0), &fmt, &out);
    return out.Width;
}

// ---------------------------------------------------------------------------
//  图标（矢量绘制，避免依赖图标字体）
// ---------------------------------------------------------------------------
void DrawIcon(Graphics& g, int icon, RectF b, Color c, float sw) {
    Pen pen(c, sw);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    pen.SetLineJoin(LineJoinRound);
    SolidBrush brush(c);
    float x = b.X, y = b.Y, w = b.Width, h = b.Height;
    float cx = x + w / 2, cy = y + h / 2;

    auto L = [&](float x1, float y1, float x2, float y2) { g.DrawLine(&pen, x1, y1, x2, y2); };
    auto R = [&](float rx, float ry, float rw, float rh, float rad) {
        GraphicsPath p;
        AddRoundRect(p, RectF(rx, ry, rw, rh), rad);
        g.DrawPath(&pen, &p);
    };

    switch (icon) {
        case IcNew: {
            float m = w * 0.16f;
            RectF page(x + m * 0.7f, y + m * 0.5f, w * 0.62f, h * 0.72f);
            GraphicsPath p;
            AddRoundRect(p, page, w * 0.08f);
            g.DrawPath(&pen, &p);
            FillRound(g, RectF(x + w * 0.28f, y + h * 0.24f, w * 0.26f, h * 0.05f), 1, c);
            FillRound(g, RectF(x + w * 0.28f, y + h * 0.40f, w * 0.26f, h * 0.05f), 1, c);
            // 加号
            float px = x + w * 0.74f, py = y + h * 0.70f, r = w * 0.20f;
            FillRound(g, RectF(px - r, py - r, r * 2, r * 2), r, Color(255, 255, 255, 255));
            L(px - r * 0.62f, py, px + r * 0.62f, py);
            L(px, py - r * 0.62f, px, py + r * 0.62f);
            break;
        }
        case IcOpen: {
            float m = w * 0.12f;
            GraphicsPath p;
            p.AddLine(x + m, y + h * 0.72f, x + m, y + h * 0.30f);
            p.AddLine(x + m, y + h * 0.30f, x + w * 0.40f, y + h * 0.30f);
            p.AddLine(x + w * 0.40f, y + h * 0.30f, x + w * 0.48f, y + h * 0.40f);
            p.AddLine(x + w * 0.48f, y + h * 0.40f, x + w - m, y + h * 0.40f);
            p.AddLine(x + w - m, y + h * 0.40f, x + w - m, y + h * 0.72f);
            p.AddLine(x + w - m, y + h * 0.72f, x + m, y + h * 0.72f);
            g.DrawPath(&pen, &p);
            break;
        }
        case IcSave: {
            float m = w * 0.14f;
            RectF box(x + m, y + m, w - 2 * m, h - 2 * m);
            GraphicsPath p;
            AddRoundRect(p, box, w * 0.10f);
            g.DrawPath(&pen, &p);
            FillRound(g, RectF(x + w * 0.33f, y + m, w * 0.34f, h * 0.26f), 1.5f, c);
            R(x + w * 0.30f, y + h * 0.52f, w * 0.40f, h * 0.24f, 2.0f);
            break;
        }
        case IcExport: {
            float m = w * 0.14f;
            L(x + m, y + h * 0.62f, x + m, y + h - m);
            L(x + m, y + h - m, x + w - m, y + h - m);
            L(x + w - m, y + h - m, x + w - m, y + h * 0.62f);
            L(cx, y + h * 0.52f, cx, y + m);
            L(cx - w * 0.17f, y + m + h * 0.17f, cx, y + m);
            L(cx + w * 0.17f, y + m + h * 0.17f, cx, y + m);
            break;
        }
        case IcUndo:
        case IcRedo: {
            bool redo = icon == IcRedo;
            float r = w * 0.34f;
            GraphicsPath p;
            float start = redo ? 0.0f : 180.0f;
            p.AddArc(cx - r, cy - r + h * 0.06f, r * 2, r * 2, start, 160.0f);
            g.DrawPath(&pen, &p);
            float ax = redo ? cx + r * 0.96f : cx - r * 0.96f;
            float ay = cy - h * 0.20f;
            L(ax, ay - h * 0.16f, ax, ay + h * 0.16f);
            L(ax - w * 0.10f, ay + h * 0.02f, ax, ay + h * 0.16f);
            break;
        }
        case IcZoomIn:
        case IcZoomOut: {
            float r = w * 0.28f;
            g.DrawEllipse(&pen, cx - r - w * 0.04f, cy - r - h * 0.06f, r * 2, r * 2);
            L(cx + r * 0.55f, cy + r * 0.55f, x + w * 0.90f, y + h * 0.90f);
            float bx = cx - w * 0.04f, by = cy - h * 0.06f;
            L(bx - r * 0.48f, by, bx + r * 0.48f, by);
            if (icon == IcZoomIn) L(bx, by - r * 0.48f, bx, by + r * 0.48f);
            break;
        }
        case IcFit: {
            float m = w * 0.16f;
            float len = w * 0.16f;
            L(x + m, y + m + len, x + m, y + m); L(x + m, y + m, x + m + len, y + m);
            L(x + w - m - len, y + m, x + w - m, y + m); L(x + w - m, y + m, x + w - m, y + m + len);
            L(x + m, y + h - m - len, x + m, y + h - m); L(x + m, y + h - m, x + m + len, y + h - m);
            L(x + w - m - len, y + h - m, x + w - m, y + h - m); L(x + w - m, y + h - m, x + w - m, y + h - m - len);
            break;
        }
        case IcMinimap: {
            float m = w * 0.14f;
            R(x + m, y + m, w - 2 * m, h - 2 * m, 2.2f);
            FillRound(g, RectF(x + w * 0.46f, y + h * 0.46f, w * 0.34f, h * 0.34f), 1.4f, c);
            break;
        }
        case IcHistory: {
            float r = w * 0.33f;
            g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);
            L(cx, cy - r * 0.62f, cx, cy);
            L(cx, cy, cx + r * 0.58f, cy + r * 0.12f);
            break;
        }
        case IcHelp: {
            float r = w * 0.36f;
            g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);
            DrawTextStr(g, L"?", h * 0.62f, true, c, RectF(cx - r, cy - r * 0.98f, r * 2, r * 2),
                        StringAlignmentCenter);
            break;
        }
        case IcSearch: {
            float r = w * 0.26f;
            g.DrawEllipse(&pen, cx - r - w * 0.05f, cy - r - h * 0.08f, r * 2, r * 2);
            L(cx + r * 0.55f, cy + r * 0.55f, x + w * 0.92f, y + h * 0.92f);
            break;
        }
        case IcAddChild: {
            float s = w * 0.20f;
            R(x + w * 0.08f, y + h * 0.14f, w * 0.44f, h * 0.26f, 2.4f);
            L(x + w * 0.30f, y + h * 0.40f, x + w * 0.30f, y + h * 0.70f);
            L(x + w * 0.30f, y + h * 0.70f, x + w * 0.52f, y + h * 0.70f);
            L(x + w * 0.72f, y + h * 0.58f, x + w * 0.72f, y + h * 0.84f);
            L(x + w * 0.59f, y + h * 0.71f, x + w * 0.85f, y + h * 0.71f);
            (void)s;
            break;
        }
        case IcAddSibling: {
            R(x + w * 0.10f, y + h * 0.38f, w * 0.38f, h * 0.26f, 2.4f);
            L(x + w * 0.66f, y + h * 0.51f, x + w * 0.90f, y + h * 0.51f);
            L(x + w * 0.78f, y + h * 0.39f, x + w * 0.90f, y + h * 0.51f);
            L(x + w * 0.78f, y + h * 0.63f, x + w * 0.90f, y + h * 0.51f);
            break;
        }
        case IcEdit: {
            GraphicsPath p;
            p.AddLine(x + w * 0.18f, y + h * 0.82f, x + w * 0.26f, y + h * 0.58f);
            p.AddLine(x + w * 0.26f, y + h * 0.58f, x + w * 0.72f, y + h * 0.12f);
            p.AddLine(x + w * 0.72f, y + h * 0.12f, x + w * 0.88f, y + h * 0.28f);
            p.AddLine(x + w * 0.88f, y + h * 0.28f, x + w * 0.42f, y + h * 0.74f);
            p.AddLine(x + w * 0.42f, y + h * 0.74f, x + w * 0.18f, y + h * 0.82f);
            g.DrawPath(&pen, &p);
            L(x + w * 0.30f, y + h * 0.66f, x + w * 0.40f, y + h * 0.76f);
            break;
        }
        case IcDelete: {
            float m = w * 0.18f;
            L(x + m, y + h * 0.26f, x + w - m, y + h * 0.26f);
            L(x + w * 0.38f, y + h * 0.26f, x + w * 0.42f, y + h * 0.14f);
            L(x + w * 0.42f, y + h * 0.14f, x + w * 0.58f, y + h * 0.14f);
            L(x + w * 0.58f, y + h * 0.14f, x + w * 0.62f, y + h * 0.26f);
            GraphicsPath p;
            p.AddLine(x + w * 0.26f, y + h * 0.26f, x + w * 0.31f, y + h * 0.86f);
            p.AddLine(x + w * 0.31f, y + h * 0.86f, x + w * 0.69f, y + h * 0.86f);
            p.AddLine(x + w * 0.69f, y + h * 0.86f, x + w * 0.74f, y + h * 0.26f);
            g.DrawPath(&pen, &p);
            L(x + w * 0.43f, y + h * 0.40f, x + w * 0.43f, y + h * 0.72f);
            L(x + w * 0.57f, y + h * 0.40f, x + w * 0.57f, y + h * 0.72f);
            break;
        }
        case IcCollapse: {
            L(x + w * 0.18f, y + h * 0.40f, cx, y + h * 0.60f);
            L(cx, y + h * 0.60f, x + w * 0.82f, y + h * 0.40f);
            L(x + w * 0.18f, y + h * 0.60f, cx, y + h * 0.80f);
            L(cx, y + h * 0.80f, x + w * 0.82f, y + h * 0.60f);
            break;
        }
        case IcCenter: {
            float r = w * 0.24f;
            g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);
            L(cx, y + h * 0.10f, cx, cy - r);
            L(cx, cy + r, cx, y + h * 0.90f);
            L(x + w * 0.10f, cy, cx - r, cy);
            L(cx + r, cy, x + w * 0.90f, cy);
            break;
        }
        case IcLevels: {
            float bw = w * 0.40f, bh = h * 0.15f;
            R(x + w * 0.08f, y + h * 0.14f, bw, bh, 2.0f);
            R(x + w * 0.20f, y + h * 0.40f, bw, bh, 2.0f);
            R(x + w * 0.32f, y + h * 0.66f, bw, bh, 2.0f);
            float px = x + w * 0.80f, py = y + h * 0.66f, r = w * 0.12f;
            L(px - r, py, px + r, py);
            L(px, py - r, px, py + r);
            break;
        }
        case IcLink: {            PointF a(x + w * 0.14f, y + h * 0.74f);
            PointF c1(x + w * 0.34f, y + h * 0.18f);
            PointF c2(x + w * 0.62f, y + h * 0.84f);
            PointF e(x + w * 0.88f, y + h * 0.28f);
            GraphicsPath p;
            p.AddBezier(a, c1, c2, e);
            g.DrawPath(&pen, &p);
            float dx = e.X - c2.X, dy = e.Y - c2.Y;
            float len = std::sqrt(dx * dx + dy * dy);
            if (len > 0.01f) {
                dx /= len;
                dy /= len;
                float nx = -dy, ny = dx;
                PointF tri[3] = {e, PointF(e.X - dx * w * 0.26f + nx * w * 0.14f,
                                            e.Y - dy * h * 0.26f + ny * h * 0.14f),
                                 PointF(e.X - dx * w * 0.26f - nx * w * 0.14f,
                                        e.Y - dy * h * 0.26f - ny * h * 0.14f)};
                SolidBrush b(c);
                g.FillPolygon(&b, tri, 3);
            }
            break;
        }
        case IcCenterPlus: {
            float bw = w * 0.34f, bh = h * 0.28f;
            R(x + w * 0.10f, y + h * 0.18f, bw, bh, 2.4f);
            R(x + w * 0.34f, y + h * 0.52f, bw, bh, 2.4f);
            float px = x + w * 0.80f, py = y + h * 0.30f, r = w * 0.13f;
            L(px - r, py, px + r, py);
            L(px, py - r, px, py + r);
            break;
        }
        case IcImage: {
            float m = w * 0.12f;
            GraphicsPath p;
            AddRoundRect(p, RectF(x + m, y + m, w - 2 * m, h - 2 * m), w * 0.12f);
            g.DrawPath(&pen, &p);
            g.FillEllipse(&brush, x + w * 0.58f, y + h * 0.26f, w * 0.13f, h * 0.13f);
            GraphicsPath mt;
            mt.AddLine(x + m + w * 0.06f, y + h * 0.70f, x + w * 0.40f, y + h * 0.48f);
            mt.AddLine(x + w * 0.40f, y + h * 0.48f, x + w * 0.56f, y + h * 0.62f);
            mt.AddLine(x + w * 0.56f, y + h * 0.62f, x + w * 0.70f, y + h * 0.52f);
            mt.AddLine(x + w * 0.70f, y + h * 0.52f, x + w - m - w * 0.05f, y + h * 0.68f);
            g.DrawPath(&pen, &mt);
            break;
        }
        case IcClose: {
            L(x + w * 0.24f, y + h * 0.24f, x + w * 0.76f, y + h * 0.76f);
            L(x + w * 0.76f, y + h * 0.24f, x + w * 0.24f, y + h * 0.76f);
            break;
        }
        default: break;
    }
}

// ---------------------------------------------------------------------------
//  文本度量实现（与绘制共用字体与换行规则）
// ---------------------------------------------------------------------------
class GdiplusMetrics : public TextMetrics {
public:
    GdiplusMetrics() {
        bmp_ = new Bitmap(8, 8, PixelFormat32bppARGB);
        g_ = new Graphics(bmp_);
        g_->SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    }
    ~GdiplusMetrics() override {
        delete g_;
        delete bmp_;
    }

    Gdiplus::SizeF Measure(const std::wstring& text, float fontSize, float maxWidth) override {
        if (text.empty()) return Gdiplus::SizeF(0, fontSize * 1.4f);
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentNear);
        fmt.SetLineAlignment(StringAlignmentNear);
        fmt.SetHotkeyPrefix(HotkeyPrefixNone);
        fmt.SetFormatFlags(StringFormatFlagsMeasureTrailingSpaces);
        RectF layout(0, 0, std::max(maxWidth, 12.0f), 8000.0f);
        RectF out;
        bool bold = fontSize >= 19.5f;
        g_->MeasureString(text.c_str(), (INT)text.size(), UiFont(fontSize, bold), layout, &fmt, &out);
        return Gdiplus::SizeF(std::min(out.Width + 1.0f, maxWidth),
                              std::max(out.Height + 2.0f, fontSize * 1.35f));
    }

private:
    Bitmap* bmp_ = nullptr;
    Graphics* g_ = nullptr;
};

// ---------------------------------------------------------------------------
//  面板
// ---------------------------------------------------------------------------
void DrawBackdrop(Graphics& g, RectF canvas) {
    LinearGradientBrush bg(canvas, Color(255, 247, 249, 253), Color(255, 235, 239, 249),
                           LinearGradientModeVertical);
    g.FillRectangle(&bg, canvas);
}

void DrawGrid(Graphics& g, const App& a, const Theme& t, RectF canvas) {
    float spacing = 28.0f * a.scale * a.dpi;
    float step = spacing;
    while (step < 16.0f) step *= 2.0f;
    float ox = std::fmod(a.offX, step);
    if (ox < 0) ox += step;
    float oy = std::fmod(a.offY, step);
    if (oy < 0) oy += step;

    float dot = std::max(1.2f, 1.2f * a.dpi);
    SolidBrush brush(t.grid);
    int count = 0;
    for (float y = canvas.Y + oy; y < canvas.Y + canvas.Height; y += step) {
        for (float x = canvas.X + ox; x < canvas.X + canvas.Width; x += step) {
            g.FillRectangle(&brush, (REAL)x, (REAL)y, (REAL)dot, (REAL)dot);
            if (++count > 12000) return;
        }
    }
}

bool EdgeScreenGeometry(const App& a, const Node* child, const View& v, PointF& p0, PointF& p1, PointF& c1,
                        PointF& c2) {
    if (!child || !child->parent) return false;
    const Node* parent = child->parent;
    if (parent->collapsed) return false;

    PointF start, end;
    if (child->leftSide) {
        start = PointF(parent->x, parent->y + parent->h / 2);
        end = PointF(child->x + child->w, child->y + child->h / 2);
    } else {
        start = PointF(parent->x + parent->w, parent->y + parent->h / 2);
        end = PointF(child->x, child->y + child->h / 2);
    }
    p0 = v.Pt(start);
    p1 = v.Pt(end);
    if (child->customEdge) {
        c1 = v.Pt(PointF(start.X + child->e1x, start.Y + child->e1y));
        c2 = v.Pt(PointF(end.X + child->e2x, end.Y + child->e2y));
    } else {
        float mx = (p0.X + p1.X) / 2.0f;
        c1 = PointF(mx, p0.Y);
        c2 = PointF(mx, p1.Y);
    }
    (void)a;
    return true;
}

void DrawEdge(Graphics& g, const App& a, const View& v, Node* parent, Node* child) {
    PointF s, e, c1, c2;
    if (!EdgeScreenGeometry(a, child, v, s, e, c1, c2)) return;

    GraphicsPath path;
    path.AddBezier(s, c1, c2, e);

    Color col = a.theme.branch[std::clamp(child->color, 0, 5)];
    float width = std::clamp(2.1f * a.dpi * std::min(std::max(a.scale, 0.7f), 1.8f), 1.2f, 4.5f);
    Pen pen(Alpha(col, 118), width);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawPath(&pen, &path);
}

void DrawEdgeHandles(Graphics& g, const App& a) {
    if (a.selectedLinkId != 0) return;
    Node* child = a.doc.NodeById(a.selectedId);
    if (!child || !child->parent) return;
    PointF p0, p1, c1, c2;
    View v = MakeView(a);
    if (!EdgeScreenGeometry(a, child, v, p0, p1, c1, c2)) return;

    float d = a.dpi;
    Color col = a.theme.branch[std::clamp(child->color, 0, 5)];
    Pen guide(Alpha(col, 135), 1.1f * d);
    guide.SetDashStyle(DashStyleDash);
    g.DrawLine(&guide, p0, c1);
    g.DrawLine(&guide, p1, c2);

    auto drawHandle = [&](PointF p, bool hot) {
        float r = (hot ? 9.0f : 7.0f) * d;
        FillRound(g, RectF(p.X - r, p.Y - r, r * 2, r * 2), r, Color(255, 255, 255, 255));
        Pen pen(Alpha(col, 240), (hot ? 2.6f : 2.0f) * d);
        g.DrawEllipse(&pen, p.X - r, p.Y - r, r * 2, r * 2);
        SolidBrush dot(Alpha(col, 210));
        g.FillEllipse(&dot, p.X - 2.4f * d, p.Y - 2.4f * d, 4.8f * d, 4.8f * d);
    };
    drawHandle(c1, a.hoverEdgeHandle == 1);
    drawHandle(c2, a.hoverEdgeHandle == 2);
}

void DrawNode(Graphics& g, const App& a, const View& v, Node* n) {
    const Theme& t = a.theme;
    RectF wr = n->Rect();
    RectF r = ScreenRectOf(v, wr);
    float rad = std::max(3.0f, NodeRadius(n->depth) * v.s);
    Color branch = t.branch[std::clamp(n->color, 0, 5)];

    bool selected = !a.showShortcuts && a.search.empty() && n->id == a.selectedId;
    bool hovered = n->id == a.hoverId;
    bool isMatch = std::find(a.matches.begin(), a.matches.end(), n->id) != a.matches.end();
    bool isCurrent = isMatch && a.matchIndex >= 0 && a.matchIndex < (int)a.matches.size() &&
                     a.matches[(size_t)a.matchIndex] == n->id;
    bool dimmed = !a.search.empty() && !isMatch;

    DrawShadow(g, r, rad, std::clamp(v.s * 0.8f, 0.5f, 1.4f));

    if (n->depth == 0) {
        GraphicsPath p;
        AddRoundRect(p, r, rad);
        LinearGradientBrush bg(r, Color(255, 92, 140, 255), Color(255, 122, 92, 255),
                               LinearGradientModeForwardDiagonal);
        g.FillPath(&bg, &p);
        StrokeRound(g, r, rad, Color(70, 255, 255, 255), std::max(1.0f, 1.0f * v.s));
    } else if (n->depth == 1) {
        FillRound(g, r, rad, Mix(Color(255, 255, 255, 255), branch, 0.07f));
        StrokeRound(g, r, rad, Alpha(branch, dimmed ? 45 : 110), std::clamp(1.6f * v.s, 1.0f, 3.0f));
        float barW = std::max(2.5f, 3.0f * v.s);
        RectF bar(n->leftSide ? r.X + r.Width - barW : r.X, r.Y + rad * 0.5f, barW,
                  std::max(4.0f, r.Height - rad));
        FillRound(g, bar, barW / 2.0f, Alpha(branch, dimmed ? 70 : 210));
    } else {
        FillRound(g, r, rad, Color(dimmed ? 200 : 255, 255, 255, 255));
        StrokeRound(g, r, rad, dimmed ? Color(255, 232, 236, 245) : t.nodeBorder,
                    std::clamp(1.2f * v.s, 0.8f, 2.2f));
        float barW = std::max(2.0f, 2.4f * v.s);
        float barX = n->leftSide ? r.X + r.Width - barW - 1.0f : r.X + 1.0f;
        FillRound(g, RectF(barX, r.Y + rad * 0.55f, barW, std::max(4.0f, r.Height - rad * 1.1f)), barW / 2.0f,
                  Alpha(branch, dimmed ? 50 : 150));
    }

    if (isMatch) {
        FillRound(g, r, rad, Color(isCurrent ? 46 : 30, 255, 196, 60));
        StrokeRound(g, r, rad, isCurrent ? t.searchCur : Alpha(t.searchHit, 200),
                    std::clamp((isCurrent ? 2.4f : 1.8f) * v.s, 1.0f, 4.0f));
    }

    if (hovered && !selected) {
        StrokeRound(g, r, rad, Alpha(branch, 165), std::clamp(1.8f * v.s, 1.0f, 3.0f));
    }
    if (selected) {
        StrokeRound(g, RectF(r.X - 3.0f * v.s, r.Y - 3.0f * v.s, r.Width + 6.0f * v.s, r.Height + 6.0f * v.s),
                    rad + 3.0f * v.s, Alpha(t.accent, 55), 5.0f * v.s);
        StrokeRound(g, r, rad, t.accentDeep, std::clamp(2.2f * v.s, 1.4f, 4.0f));
    }
    if (a.linkMode && n->id == a.linkSourceId) {
        GraphicsPath p;
        AddRoundRect(p, RectF(r.X - 5 * v.s, r.Y - 5 * v.s, r.Width + 10 * v.s, r.Height + 10 * v.s),
                     rad + 5 * v.s);
        Pen pen(Alpha(t.accent, 230), std::max(1.6f, 2.0f * v.s));
        pen.SetDashStyle(DashStyleDash);
        g.DrawPath(&pen, &p);
    }
    if (n->id == a.dropId) {
        GraphicsPath p;
        AddRoundRect(p, RectF(r.X - 4, r.Y - 4, r.Width + 8, r.Height + 8), rad + 4);
        Pen pen(Alpha(t.accent, 220), std::max(1.6f, 1.8f * v.s));
        pen.SetDashStyle(DashStyleDash);
        g.DrawPath(&pen, &p);
    }

    // 导入图片节点：图片 + 文件名说明；普通节点仍画文字
    if (n->HasImage()) {
        float pad = (n->depth == 0 ? 12.0f : 8.0f) * v.s;
        float imgW = std::max(1.0f, n->imageDispW * v.s);
        float imgH = std::max(1.0f, n->imageDispH * v.s);
        if (imgW > r.Width - pad * 2) {
            float k = (r.Width - pad * 2) / imgW;
            imgW *= k;
            imgH *= k;
        }
        float x = r.X + (r.Width - imgW) / 2.0f;
        float y = r.Y + pad;
        RectF dst(x, y, imgW, imgH);
        ImageApi_Draw(g, n->imageBase64, dst, std::min(8.0f * v.s, rad));
        if (!n->text.empty()) {
            float capSize = std::max(9.0f, NodeFontSize(n->depth) * 0.72f);
            float capPx = capSize * v.s;
            if (capPx >= 7.0f) {
                float capH = 0.0f;
                if (a.tm) {
                    Gdiplus::SizeF cs = a.tm->Measure(n->text, capSize, std::max(120.0f, n->imageDispW));
                    capH = cs.Height * v.s + 3.0f * v.s;
                }
                RectF cr(r.X + pad, y + imgH + 2.0f * v.s, std::max(1.0f, r.Width - pad * 2),
                         std::max(12.0f * v.s, capH));
                Color col = n->depth == 0 ? Color(255, 255, 255, 255)
                                          : (dimmed ? Alpha(t.nodeText, 110) : t.nodeText);
                DrawTextStr(g, n->text, capPx, false, col, cr, StringAlignmentCenter, false, true);
            }
        }
    } else {
        float px = NodeFontSize(n->depth) * v.s;
        if (px >= 7.0f) {
            float padX = NodePadX(n->depth) * v.s;
            float padY = NodePadY(n->depth) * v.s;
            RectF tr(r.X + padX, r.Y + padY, std::max(1.0f, r.Width - padX * 2),
                     std::max(1.0f, r.Height - padY * 2));
            Color col =
                n->depth == 0 ? Color(255, 255, 255, 255) : (dimmed ? Alpha(t.nodeText, 110) : t.nodeText);
            if (n->text.empty()) {
                DrawTextStr(g, L"双击编辑", px * 0.92f, false, Alpha(t.nodeHint, dimmed ? 70 : 170), tr,
                            StringAlignmentCenter, false, true);
            } else {
                DrawTextStr(g, n->text, px, n->depth == 0, col, tr, StringAlignmentCenter, true);
            }
        }
    }

    // 折叠徽标
    if (!n->children.empty() && (n->collapsed || hovered || selected)) {
        float badgeR = 9.0f * v.s;
        PointF c = v.Pt(BadgeCenter(n));
        RectF br(c.X - badgeR, c.Y - badgeR, badgeR * 2, badgeR * 2);
        FillRound(g, br, badgeR, Color(245, 255, 255, 255));
        StrokeRound(g, br, badgeR, Alpha(branch, 190), std::max(1.0f, 1.3f * v.s));
        std::wstring label = n->collapsed ? std::to_wstring(n->ChildCount()) : L"–";
        DrawTextStr(g, label, std::max(8.0f, 10.5f * v.s), true, Alpha(branch, 235),
                    RectF(br.X, br.Y - badgeR * 0.1f, br.Width, br.Height), StringAlignmentCenter);
    }
}

// 导出图片时临时清除选中 / 搜索高亮，避免把界面状态画进图片
struct ExportStateGuard {
    App& a;
    int sel, hover, drop, idx, linkSel, linkHover;
    std::wstring search;
    std::vector<int> matches;

    explicit ExportStateGuard(App& app)
        : a(app), sel(app.selectedId), hover(app.hoverId), drop(app.dropId), idx(app.matchIndex),
          linkSel(app.selectedLinkId), linkHover(app.hoverLinkId), search(app.search), matches(app.matches) {
        a.selectedId = 0;
        a.hoverId = 0;
        a.dropId = 0;
        a.matchIndex = -1;
        a.selectedLinkId = 0;
        a.hoverLinkId = 0;
        a.search.clear();
        a.matches.clear();
        a.showShortcuts = false;
    }
    ~ExportStateGuard() {
        a.selectedId = sel;
        a.hoverId = hover;
        a.dropId = drop;
        a.matchIndex = idx;
        a.selectedLinkId = linkSel;
        a.hoverLinkId = linkHover;
        a.search = search;
        a.matches = matches;
    }
};

}  // namespace

// ---------------------------------------------------------------------------
//  文本度量工厂
// ---------------------------------------------------------------------------
TextMetrics* CreateTextMetrics() {
    return new GdiplusMetrics();
}

PointF BadgeCenter(const Node* n) {
    float cy = n->y + n->h / 2.0f;
    if (n->leftSide) return PointF(n->x - 13.0f, cy);
    return PointF(n->x + n->w + 13.0f, cy);
}

// ---------------------------------------------------------------------------
//  自由连线
// ---------------------------------------------------------------------------
namespace {

bool NodeVisibleInDocument(const Document& doc, int id) {
    Node* n = doc.NodeById(id);
    if (!n) return false;
    for (Node* p = n->parent; p; p = p->parent) {
        if (p->collapsed) return false;
    }
    return true;
}

PointF RectBorderPoint(const RectF& r, PointF towards, float pad) {
    PointF c(r.X + r.Width / 2, r.Y + r.Height / 2);
    float dx = towards.X - c.X;
    float dy = towards.Y - c.Y;
    if (std::fabs(dx) < 0.001f && std::fabs(dy) < 0.001f) return c;
    float tx = (r.Width / 2) / std::max(std::fabs(dx), 0.001f);
    float ty = (r.Height / 2) / std::max(std::fabs(dy), 0.001f);
    float t = std::min(tx, ty);
    PointF hit(c.X + dx * t, c.Y + dy * t);
    float len = std::sqrt(dx * dx + dy * dy);
    return PointF(hit.X + dx / len * pad, hit.Y + dy / len * pad);
}

PointF BezierAt(PointF p0, PointF c1, PointF c2, PointF p1, float t) {
    float u = 1.0f - t;
    float b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
    return PointF(p0.X * b0 + c1.X * b1 + c2.X * b2 + p1.X * b3,
                  p0.Y * b0 + c1.Y * b1 + c2.Y * b2 + p1.Y * b3);
}

void DrawLinkCurves(Graphics& g, const App& a, float ui, const View& view) {
    for (const auto& link : a.doc.links) {
        LinkGeom gm = ComputeLinkGeom(a, link, ui, view);
        if (!gm.visible) continue;
        bool sel = link.id == a.selectedLinkId;
        bool hover = link.id == a.hoverLinkId;
        Color col = a.theme.branch[std::clamp(link.color, 0, 5)];
        float d = ui;
        float w = (sel ? 3.0f : (hover ? 2.5f : 2.0f)) * d;

        if (sel) {
            Pen glow(Alpha(col, 55), w + 6 * d);
            glow.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            g.DrawBezier(&glow, gm.p0, gm.c1, gm.c2, gm.p1);
        }
        Pen pen(Alpha(col, sel ? 240 : 175), w);
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawBezier(&pen, gm.p0, gm.c1, gm.c2, gm.p1);

        PointF dir(gm.arrow.X - gm.c2.X, gm.arrow.Y - gm.c2.Y);
        float len = std::sqrt(dir.X * dir.X + dir.Y * dir.Y);
        if (len < 0.01f) {
            dir = PointF(gm.p1.X - gm.c2.X, gm.p1.Y - gm.c2.Y);
            len = std::sqrt(dir.X * dir.X + dir.Y * dir.Y);
        }
        if (len < 0.01f) continue;
        dir = PointF(dir.X / len, dir.Y / len);
        PointF nrm(-dir.Y, dir.X);
        float al = 11 * d, aw = 6.5f * d;
        PointF tri[3] = {
            gm.arrow,
            PointF(gm.arrow.X - dir.X * al + nrm.X * aw, gm.arrow.Y - dir.Y * al + nrm.Y * aw),
            PointF(gm.arrow.X - dir.X * al - nrm.X * aw, gm.arrow.Y - dir.Y * al - nrm.Y * aw)};
        SolidBrush brush(Alpha(col, 235));
        g.FillPolygon(&brush, tri, 3);
    }
}

void DrawLinkLabels(Graphics& g, const App& a, float ui, const View& view) {
    for (const auto& link : a.doc.links) {
        bool sel = link.id == a.selectedLinkId;
        if (link.label.empty() && !sel) continue;
        float d = ui;
        float textPx = 11.5f * d;
        if (link.label.empty()) textPx = 9.5f * d;
        if (textPx < 7.0f) continue;  // 与节点文字一致：缩放过小时隐藏备注，防止漂移/重叠
        LinkGeom gm = ComputeLinkGeom(a, link, ui, view);
        if (!gm.visible) continue;
        Color col = a.theme.branch[std::clamp(link.color, 0, 5)];
        RectF lr = gm.label;
        if (lr.Width < 14 * d) {
            lr = RectF(gm.mid.X - 12 * d, gm.mid.Y - 11 * d, 24 * d, 22 * d);
        }
        FillRound(g, lr, 7 * d, Color(250, 255, 255, 255));
        StrokeRound(g, lr, 7 * d, Alpha(col, sel ? 220 : 130), sel ? 1.6f : 1.0f);
        if (link.label.empty()) {
            DrawTextStr(g, L"备注", 9.5f * d, false, Alpha(a.theme.textFaint, 200), lr, StringAlignmentCenter);
        } else {
            DrawTextStr(g, link.label, 11.5f * d, false, a.theme.text, lr, StringAlignmentCenter, false, true);
        }
    }
}

void DrawLinkHandles(Graphics& g, const App& a) {
    const Link* link = nullptr;
    for (const auto& l : a.doc.links) {
        if (l.id == a.selectedLinkId) {
            link = &l;
            break;
        }
    }
    if (!link) return;
    LinkGeom gm = ComputeLinkGeom(a, *link, a.dpi, MakeView(a));
    if (!gm.visible) return;

    float d = a.dpi;
    Color col = a.theme.branch[std::clamp(link->color, 0, 5)];

    Pen guide(Alpha(col, 135), 1.1f * d);
    guide.SetDashStyle(DashStyleDash);
    g.DrawLine(&guide, gm.p0, gm.c1);
    g.DrawLine(&guide, gm.p1, gm.c2);

    auto drawHandle = [&](PointF p, bool hot) {
        float r = (hot ? 9.0f : 7.0f) * d;
        FillRound(g, RectF(p.X - r, p.Y - r, r * 2, r * 2), r, Color(255, 255, 255, 255));
        Pen pen(Alpha(col, 240), (hot ? 2.6f : 2.0f) * d);
        g.DrawEllipse(&pen, p.X - r, p.Y - r, r * 2, r * 2);
        SolidBrush dot(Alpha(col, 210));
        g.FillEllipse(&dot, p.X - 2.4f * d, p.Y - 2.4f * d, 4.8f * d, 4.8f * d);
    };
    drawHandle(gm.c1, a.hoverLinkHandle == 1);
    drawHandle(gm.c2, a.hoverLinkHandle == 2);
}

}  // namespace

LinkGeom ComputeLinkGeom(const App& a, const Link& link, float uiScale) {
    return ComputeLinkGeom(a, link, uiScale, MakeView(a));
}

LinkGeom ComputeLinkGeom(const App& a, const Link& link, float uiScale, const View& v) {
    LinkGeom gm;
    gm.color = link.color;
    Node* from = a.doc.NodeById(link.from);
    Node* to = a.doc.NodeById(link.to);
    if (!from || !to) return gm;
    if (!NodeVisibleInDocument(a.doc, link.from) || !NodeVisibleInDocument(a.doc, link.to)) return gm;

    PointF fc = from->Center(), tc = to->Center();
    float cdx = tc.X - fc.X, cdy = tc.Y - fc.Y;
    float cdist = std::sqrt(cdx * cdx + cdy * cdy);
    if (cdist < 1.0f) return gm;

    PointF p0w = RectBorderPoint(from->Rect(), tc, 6.0f);
    PointF p1w = RectBorderPoint(to->Rect(), fc, 10.0f);

    PointF d(p1w.X - p0w.X, p1w.Y - p0w.Y);
    float len = std::sqrt(d.X * d.X + d.Y * d.Y);
    if (len < 0.01f) return gm;

    PointF c1w, c2w;
    if (link.customCurve) {
        // 用户拖动的两个切线控制点（相对各自端点）
        c1w = PointF(p0w.X + link.t1x, p0w.Y + link.t1y);
        c2w = PointF(p1w.X + link.t2x, p1w.Y + link.t2y);
    } else {
        auto pointInDocNodes = [&](PointF p, float pad) {
            std::function<bool(Node*)> walk = [&](Node* n) -> bool {
                RectF r = n->Rect();
                r.Inflate(pad, pad);
                if (r.Contains(p)) return true;
                if (n->collapsed) return false;
                for (auto& c : n->children) {
                    if (walk(c.get())) return true;
                }
                return false;
            };
            for (const auto& c : a.doc.centers) {
                if (walk(c.get())) return true;
            }
            return false;
        };

        PointF nrm(-d.Y / len, d.X / len);
        float bend = std::min(150.0f, len * 0.24f * (0.85f + 0.12f * (float)(link.id % 4)));
        PointF baseMid((p0w.X + p1w.X) / 2, (p0w.Y + p1w.Y) / 2);
        PointF midA(baseMid.X + nrm.X * bend, baseMid.Y + nrm.Y * bend);
        PointF midB(baseMid.X - nrm.X * bend, baseMid.Y - nrm.Y * bend);

        auto controlsFor = [&](PointF mid, PointF& c1, PointF& c2) {
            c1 = PointF(p0w.X + (mid.X - p0w.X) * 0.9f, p0w.Y + (mid.Y - p0w.Y) * 0.9f);
            c2 = PointF(p1w.X + (mid.X - p1w.X) * 0.9f, p1w.Y + (mid.Y - p1w.Y) * 0.9f);
        };
        auto countHits = [&](PointF mid) {
            PointF c1, c2;
            controlsFor(mid, c1, c2);
            int hits = 0;
            for (int i = 2; i <= 18; ++i) {
                PointF p = BezierAt(p0w, c1, c2, p1w, i / 20.0f);
                if (pointInDocNodes(p, 3.0f)) ++hits;
            }
            return hits;
        };

        int hitsA = countHits(midA);
        int hitsB = countHits(midB);
        PointF midw = (hitsA < hitsB) ? midA : (hitsB < hitsA ? midB : (link.id % 2 ? midA : midB));
        controlsFor(midw, c1w, c2w);
    }

    gm.p0 = v.Pt(p0w);
    gm.p1 = v.Pt(p1w);
    gm.c1 = v.Pt(c1w);
    gm.c2 = v.Pt(c2w);
    // 箭头尖端放在目标节点边框上：p1 为曲线进入节点内部 10 单位的收尾点，
    // 若直接把箭头画在 p1 会被后绘制的节点覆盖（导出时尤其明显）。 
    gm.arrow = v.Pt(RectBorderPoint(to->Rect(), fc, 0.0f));
    float tLabel = (link.id % 3 == 0) ? 0.62f : (link.id % 3 == 1 ? 0.38f : 0.5f);
    gm.mid = BezierAt(gm.p0, gm.c1, gm.c2, gm.p1, tLabel);

    // 备注尺寸与位置：沿法线找一个整块标签都不压节点的位置
    float labelW = 16 * uiScale;
    float labelH = 16 * uiScale;
    if (!link.label.empty()) {
        float fs = 11.5f * uiScale;
        Gdiplus::SizeF sz(link.label.size() * fs * 0.9f, fs * 1.4f);
        if (a.tm) sz = a.tm->Measure(link.label, fs, 260.0f * uiScale);
        labelW = std::max(30.0f, sz.Width + 18 * uiScale);
        labelH = std::max(22.0f, sz.Height + 6 * uiScale);
    }

    {
        PointF tanA = BezierAt(gm.p0, gm.c1, gm.c2, gm.p1, std::max(0.02f, tLabel - 0.06f));
        PointF tanB = BezierAt(gm.p0, gm.c1, gm.c2, gm.p1, std::min(0.98f, tLabel + 0.06f));
        PointF tan(tanB.X - tanA.X, tanB.Y - tanA.Y);
        float tlen = std::sqrt(tan.X * tan.X + tan.Y * tan.Y);
        PointF nrm(0.0f, -1.0f);
        if (tlen > 0.01f) nrm = PointF(-tan.Y / tlen, tan.X / tlen);

        auto labelHitsNodes = [&](RectF lr) {
            std::function<bool(Node*)> walk = [&](Node* n) -> bool {
                RectF r = ScreenRectOf(v, n->Rect());
                r.Inflate(4 * uiScale, 4 * uiScale);
                if (r.IntersectsWith(lr)) return true;
                if (n->collapsed) return false;
                for (auto& c : n->children) {
                    if (walk(c.get())) return true;
                }
                return false;
            };
            for (const auto& c : a.doc.centers) {
                if (walk(c.get())) return true;
            }
            return false;
        };

        auto rectAt = [&](PointF c) {
            return RectF(c.X - labelW / 2, c.Y - labelH / 2, labelW, labelH);
        };

        int index = 0;
        for (const auto& l : a.doc.links) {
            if (l.id == link.id) break;
            ++index;
        }
        float side = (index % 2 == 0) ? -1.0f : 1.0f;
        float baseOff = side * (26.0f + 16.0f * (float)(index / 2));
        const float offsets[] = {0.0f, 20.0f, -20.0f, 44.0f, -44.0f, 70.0f, -70.0f};

        PointF chosen = gm.mid;
        bool found = false;
        for (float off : offsets) {
            PointF cand(gm.mid.X + nrm.X * (baseOff + off) * uiScale,
                        gm.mid.Y + nrm.Y * (baseOff + off) * uiScale);
            if (!labelHitsNodes(rectAt(cand))) {
                chosen = cand;
                found = true;
                break;
            }
        }
        if (!found) {
            chosen = PointF(gm.mid.X + nrm.X * (baseOff + 96.0f) * uiScale,
                            gm.mid.Y + nrm.Y * (baseOff + 96.0f) * uiScale);
        }
        gm.mid = chosen;
        gm.label = rectAt(chosen);
    }
    gm.visible = true;
    return gm;
}

// ---------------------------------------------------------------------------
//  地图绘制（屏幕与导出共用）
// ---------------------------------------------------------------------------
void DrawMap(Graphics& g, const App& a, const View& view, const RectF& clip, bool exportMode) {
    if (a.doc.centers.empty()) return;

    GraphicsState state = g.Save();
    if (!exportMode) g.SetClip(clip);

    // 树形连线
    std::function<void(Node*)> edges = [&](Node* n) {
        if (n->collapsed) return;
        for (auto& c : n->children) {
            DrawEdge(g, a, view, n, c.get());
            edges(c.get());
        }
    };
    for (auto& center : a.doc.centers) edges(center.get());

    // 自由连线（曲线在节点下层，备注在节点上层）
    DrawLinkCurves(g, a, exportMode ? view.s : a.dpi, view);

    // 节点
    std::function<void(Node*)> nodes = [&](Node* n) {
        RectF sr = ScreenRectOf(view, n->Rect());
        bool visible = exportMode || sr.IntersectsWith(clip) ||
                       RectF(clip.X - 80, clip.Y - 80, clip.Width + 160, clip.Height + 160).IntersectsWith(sr);
        if (visible) DrawNode(g, a, view, n);
        if (n->collapsed) return;
        for (auto& c : n->children) nodes(c.get());
    };
    for (auto& center : a.doc.centers) nodes(center.get());

    // 备注随缩放比例一起缩放（过小时隐藏），避免缩小时标签保持巨大并四处跳动
    DrawLinkLabels(g, a, view.s, view);
    if (!exportMode) {
        if (a.selectedLinkId != 0) DrawLinkHandles(g, a);
        DrawEdgeHandles(g, a);
    }

    if (!exportMode && a.search.empty() && a.doc.Count() == 1 && a.doc.Root()) {
        Node* r = a.doc.Root();
        PointF c = view.Pt(PointF(r->x + r->w / 2, r->y + r->h + 46));
        DrawTextStr(g, L"按 Tab 新建第一个分支 · 双击空白处会挂到最近节点下",
                    12.0f * a.dpi, false, Alpha(a.theme.textFaint, 225),
                    RectF(c.X - 300 * a.dpi, c.Y - 14 * a.dpi, 600 * a.dpi, 28 * a.dpi),
                    StringAlignmentCenter);
    }

    g.Restore(state);
}

// ---------------------------------------------------------------------------
//  界面布局
// ---------------------------------------------------------------------------
Chrome ComputeChrome(const App& a) {
    Chrome c;
    const float d = a.dpi;
    c.client = RectF(0, 0, (float)a.cw, (float)a.ch);
    float headerH = 58 * d;
    float toolbarH = 52 * d;
    float statusH = 28 * d;
    c.header = RectF(0, 0, (float)a.cw, headerH);
    c.toolbar = RectF(0, headerH, (float)a.cw, toolbarH);
    c.status = RectF(0, (float)a.ch - statusH, (float)a.cw, statusH);
    c.canvas = RectF(0, headerH + toolbarH, (float)a.cw,
                     std::max(0.0f, (float)a.ch - headerH - toolbarH - statusH));

    c.brandLogo = RectF(18 * d, (headerH - 32 * d) / 2, 32 * d, 32 * d);
    c.brandText = RectF(58 * d, 0, 160 * d, headerH);

    float right = (float)a.cw - 16 * d;
    float btn = 34 * d;
    float by = (headerH - btn) / 2;
    Button help;
    help.cmd = Cmd::Shortcuts;
    help.icon = IcHelp;
    help.rect = RectF(right - btn, by, btn, btn);
    help.tip = L"快捷键一览  F1";
    right -= btn + 6 * d;
    Button hist;
    hist.cmd = Cmd::History;
    hist.icon = IcHistory;
    hist.rect = RectF(right - btn, by, btn, btn);
    hist.tip = L"历史版本  Ctrl+H";
    hist.toggled = a.showHistory;
    right -= btn + 12 * d;

    float searchW = std::clamp((float)a.cw * 0.24f, 190 * d, 300 * d);
    c.searchBox = RectF(right - searchW, by, searchW, btn);
    c.searchEditRect = RectF(c.searchBox.X + 32 * d, c.searchBox.Y + 4 * d, c.searchBox.Width - 40 * d,
                             c.searchBox.Height - 8 * d);

    float chipX = 212 * d;
    float chipW = std::min(250 * d, c.searchBox.X - chipX - 24 * d);
    if (chipW < 120 * d) chipW = 0;
    c.docChip = RectF(chipX, (headerH - 28 * d) / 2, chipW, 28 * d);
    c.docLabel = a.doc.title.empty() ? L"未命名" : a.doc.title;

    c.buttons.push_back(help);
    c.buttons.push_back(hist);

    // 工具栏
    bool compact = (float)a.cw < 1180 * d;
    float bs = (compact ? 30 : 36) * d;
    float gap = (compact ? 2 : 4) * d;
    float ty = headerH + (toolbarH - bs) / 2;
    float x = 16 * d;
    auto add = [&](Cmd cmd, int icon, const std::wstring& tip, bool enabled = true, bool toggled = false,
                   const std::wstring& label = L"", float width = 0) {
        Button b;
        b.cmd = cmd;
        b.icon = icon;
        b.tip = tip;
        b.enabled = enabled;
        b.toggled = toggled;
        b.label = label;
        float w = width > 0 ? width * d * (compact ? 0.86f : 1.0f)
                            : (label.empty() ? bs : (compact ? 46 : 56) * d);
        b.rect = RectF(x, ty, w, bs);
        x += w + gap;
        c.buttons.push_back(b);
    };
    auto divider = [&]() {
        x += (compact ? 4 : 7) * d;
        c.dividers.push_back(RectF(x, ty + 6 * d, 1, bs - 12 * d));
        x += (compact ? 5 : 9) * d;
    };

    add(Cmd::New, IcNew, L"新建  Ctrl+N");
    add(Cmd::Open, IcOpen, L"打开  Ctrl+O");
    add(Cmd::Save, IcSave, L"保存  Ctrl+S", true);
    add(Cmd::ExportPng, IcExport, L"导出 PNG  Ctrl+E");
    add(Cmd::ImportImage, IcImage, L"导入图片（PNG / JPEG / SVG）  Ctrl+Shift+I");
    divider();
    add(Cmd::Undo, IcUndo, a.undo.CanUndo() ? (L"撤销 " + a.undo.UndoLabel() + L"  Ctrl+Z") : L"撤销  Ctrl+Z",
        a.undo.CanUndo());
    add(Cmd::Redo, IcRedo, a.undo.CanRedo() ? (L"重做 " + a.undo.RedoLabel() + L"  Ctrl+Y") : L"重做  Ctrl+Y",
        a.undo.CanRedo());
    divider();
    add(Cmd::ZoomOut, IcZoomOut, L"缩小  Ctrl+-");
    add(Cmd::ZoomReset, IcFit, L"恢复 100%  Ctrl+1", true, false, L"100%");
    add(Cmd::ZoomIn, IcZoomIn, L"放大  Ctrl+=");
    add(Cmd::ZoomFit, IcFit, L"适应窗口  Ctrl+0");
    divider();
    add(Cmd::AddChild, IcAddChild, L"新建子节点  Tab");
    add(Cmd::AddSibling, IcAddSibling, L"新建同级节点  Enter");
    add(Cmd::AddLevelMenu, IcLevels, L"添加任意层级节点  Ctrl+Enter");
    add(Cmd::LinkMode, IcLink, L"连线模式：依次点击起点和终点  L", true, a.linkMode);
    add(Cmd::AddCenter, IcCenterPlus, L"新建中心主题  Ctrl+Shift+N");
    add(Cmd::EditNode, IcEdit,
        a.selectedLinkId ? L"编辑连线备注  F2" : L"编辑节点  F2",
        a.selectedId != 0 || a.selectedLinkId != 0);
    bool canDelete = false;
    if (a.selectedLinkId) {
        canDelete = true;
    } else if (Node* sn = a.doc.NodeById(a.selectedId)) {
        canDelete = sn->parent != nullptr || a.doc.centers.size() > 1;
    }
    add(Cmd::DeleteNode, IcDelete,
        a.selectedLinkId ? L"删除连线  Del / Backspace" : L"删除节点（含子树）  Del / Backspace", canDelete);
    add(Cmd::CollapseNode, IcCollapse, L"折叠 / 展开  Space",
        a.selectedId != 0 && a.doc.NodeById(a.selectedId) && !a.doc.NodeById(a.selectedId)->children.empty());
    divider();
    add(Cmd::ToggleMinimap, IcMinimap, L"小地图  Ctrl+M", true, a.showMinimap);
    add(Cmd::Center, IcCenter, L"居中显示选中节点  Ctrl+L", a.selectedId != 0);
    // 仅当至少有一个可见（非 HIDDEN 且未故障）的扩展命令时，在工具栏末尾追加文字按钮「扩展」
    if (ExtensionHost_HasCommands(a)) {
        divider();
        add(Cmd::Extensions, IcLevels, L"扩展命令（由已安装扩展提供）", true, false, L"扩展", 58);
    }

    // 小地图
    c.minimapVisible = a.showMinimap;
    if (a.showMinimap && c.canvas.Width > 560 * d && c.canvas.Height > 340 * d) {
        float mw = 210 * d, mh = 138 * d;
        c.minimap = RectF(c.canvas.X + c.canvas.Width - mw - 16 * d,
                          c.canvas.Y + c.canvas.Height - mh - 16 * d, mw, mh);
    } else {
        c.minimapVisible = false;
    }
    return c;
}

int HitButton(const Chrome& c, PointF pt) {
    for (int i = 0; i < (int)c.buttons.size(); ++i) {
        if (c.buttons[(size_t)i].rect.Contains(pt)) return i;
    }
    return -1;
}

// ---------------------------------------------------------------------------
//  小地图
// ---------------------------------------------------------------------------
MinimapGeom ComputeMinimap(const App& a) {
    MinimapGeom m;
    if (!a.showMinimap) return m;
    Chrome c = ComputeChrome(a);
    if (!c.minimapVisible) return m;
    m.panel = c.minimap;
    m.inner = RectF(m.panel.X + 10 * a.dpi, m.panel.Y + 10 * a.dpi, m.panel.Width - 20 * a.dpi,
                    m.panel.Height - 20 * a.dpi);
    m.docBounds = a.layout.bounds;
    if (m.docBounds.Width <= 0 || m.docBounds.Height <= 0) return m;
    float sx = m.inner.Width / m.docBounds.Width;
    float sy = m.inner.Height / m.docBounds.Height;
    m.s = std::min({sx, sy, 0.42f});
    m.ox = PointF(m.inner.X + (m.inner.Width - m.docBounds.Width * m.s) / 2 - m.docBounds.X * m.s,
                  m.inner.Y + (m.inner.Height - m.docBounds.Height * m.s) / 2 - m.docBounds.Y * m.s);
    m.visible = true;
    return m;
}

// ---------------------------------------------------------------------------
//  历史版本面板
// ---------------------------------------------------------------------------
HistUi ComputeHistory(const App& a) {
    HistUi h;
    if (!a.showHistory) return h;
    const float d = a.dpi;
    Chrome c = ComputeChrome(a);
    float w = 348 * d;
    h.panel = RectF(c.canvas.X + c.canvas.Width - w, c.canvas.Y, w, c.canvas.Height);
    h.header = RectF(h.panel.X, h.panel.Y, h.panel.Width, 60 * d);
    h.closeBtn = RectF(h.panel.X + h.panel.Width - 44 * d, h.panel.Y + 14 * d, 30 * d, 30 * d);
    h.saveBtn = RectF(h.panel.X + 18 * d, h.panel.Y + 76 * d, 118 * d, 34 * d);
    h.recoveryBtn = RectF(h.panel.X + 146 * d, h.panel.Y + 76 * d, 118 * d, 34 * d);
    h.list = RectF(h.panel.X, h.panel.Y + 124 * d, h.panel.Width, h.panel.Height - 124 * d - 64 * d);
    h.footer = RectF(h.panel.X + 18 * d, h.panel.Y + h.panel.Height - 56 * d, h.panel.Width - 36 * d, 44 * d);

    float rowH = 62 * d;
    float y = h.list.Y - a.historyScroll;
    for (int i = 0; i < (int)a.versionList.size(); ++i) {
        RectF row(h.panel.X + 10 * d, y, h.panel.Width - 20 * d, rowH - 6 * d);
        if (row.Y + row.Height > h.list.Y - 4 && row.Y < h.list.Y + h.list.Height + 4) {
            HistRow r;
            r.row = row;
            r.index = i;
            r.del = RectF(row.X + row.Width - 36 * d, row.Y + row.Height / 2 - 14 * d, 28 * d, 28 * d);
            r.restore = RectF(row.X + row.Width - 118 * d, row.Y + row.Height / 2 - 15 * d, 70 * d, 30 * d);
            h.rows.push_back(r);
        }
        y += rowH;
    }
    h.visible = true;
    return h;
}

RectF ShortcutsCard(const App& a) {
    float d = a.dpi;
    float w = std::min(880 * d, (float)a.cw - 60 * d);
    float h = std::min(560 * d, (float)a.ch - 70 * d);
    return RectF(((float)a.cw - w) / 2, ((float)a.ch - h) / 2, w, h);
}

// ---------------------------------------------------------------------------
//  绘制：画布
// ---------------------------------------------------------------------------
namespace {

void DrawMinimapPanel(Graphics& g, const App& a) {
    MinimapGeom m = ComputeMinimap(a);
    if (!m.visible) return;
    const Theme& t = a.theme;
    DrawShadow(g, m.panel, 12 * a.dpi, 1.2f);
    FillRound(g, m.panel, 12 * a.dpi, Color(248, 255, 255, 255));
    StrokeRound(g, m.panel, 12 * a.dpi, Alpha(t.cardBorder, 230), 1.0f);

    {
        std::function<void(Node*)> draw = [&](Node* n) {
            PointF p = m.WorldToMini(PointF(n->x, n->y));
            float nw = std::max(2.0f, n->w * m.s);
            float nh = std::max(1.6f, n->h * m.s);
            Color col = n->depth == 0 ? t.accentDeep
                                      : Alpha(t.branch[std::clamp(n->color, 0, 5)], n->depth == 1 ? 200 : 130);
            FillRound(g, RectF(p.X, p.Y, nw, nh), 1.5f, col);
            if (n->collapsed) return;
            for (auto& c : n->children) draw(c.get());
        };
        for (const auto& center : a.doc.centers) draw(center.get());
    }

    View v = MakeView(a);
    Chrome c = ComputeChrome(a);
    PointF tl = v.Inv(PointF(c.canvas.X, c.canvas.Y));
    PointF br = v.Inv(PointF(c.canvas.X + c.canvas.Width, c.canvas.Y + c.canvas.Height));
    PointF p0 = m.WorldToMini(tl);
    PointF p1 = m.WorldToMini(br);
    RectF vp(p0.X, p0.Y, p1.X - p0.X, p1.Y - p0.Y);
    vp.Intersect(RectF(m.inner.X - 2, m.inner.Y - 2, m.inner.Width + 4, m.inner.Height + 4));
    if (vp.Width > 1 && vp.Height > 1) {
        FillRound(g, vp, 3.0f, Alpha(t.accent, 26));
        StrokeRound(g, vp, 3.0f, Alpha(t.accent, 190), 1.4f);
    }
}

void DrawHeader(Graphics& g, const App& a, const Chrome& c) {
    const Theme& t = a.theme;
    const float d = a.dpi;
    FillRectC(g, c.header, t.header);

    // 品牌 logo
    RectF logo = c.brandLogo;
    LinearGradientBrush lg(logo, Color(255, 96, 148, 255), Color(255, 130, 92, 255),
                           LinearGradientModeForwardDiagonal);
    GraphicsPath lp;
    AddRoundRect(lp, logo, 10 * d);
    g.FillPath(&lg, &lp);

    // logo 内的小节点图
    {
        Pen pen(Color(235, 255, 255, 255), 1.6f * d);
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        PointF p0(logo.X + 10 * d, logo.Y + 22 * d);
        PointF p1(logo.X + 17 * d, logo.Y + 11 * d);
        PointF p2(logo.X + 24 * d, logo.Y + 19 * d);
        g.DrawLine(&pen, p0, p1);
        g.DrawLine(&pen, p1, p2);
        SolidBrush wb(Color(255, 255, 255, 255));
        g.FillEllipse(&wb, p0.X - 2.4f * d, p0.Y - 2.4f * d, 4.8f * d, 4.8f * d);
        g.FillEllipse(&wb, p1.X - 2.4f * d, p1.Y - 2.4f * d, 4.8f * d, 4.8f * d);
        g.FillEllipse(&wb, p2.X - 2.4f * d, p2.Y - 2.4f * d, 4.8f * d, 4.8f * d);
    }

    DrawTextStr(g, L"MindMapC.E.V.", 14.5f * d, true, t.text,
                RectF(c.brandText.X, c.brandText.Y, c.brandText.Width, c.brandText.Height));

    // 文档名胶囊
    if (c.docChip.Width > 0) {
        FillRound(g, c.docChip, 8 * d, Color(255, 244, 246, 251));
        StrokeRound(g, c.docChip, 8 * d, t.cardBorder, 1.0f);
        float dotW = a.doc.dirty ? 14 * d : 0;
        RectF textRect(c.docChip.X + 12 * d, c.docChip.Y, c.docChip.Width - 24 * d - dotW, c.docChip.Height);
        DrawTextStr(g, c.docLabel, 12.5f * d, false, t.textDim, textRect, StringAlignmentNear, false, true);
        if (a.doc.dirty) {
            float cy = c.docChip.Y + c.docChip.Height / 2;
            FillEllipseC(g, RectF(c.docChip.X + c.docChip.Width - 16 * d, cy - 3.2f * d, 6.4f * d, 6.4f * d),
                         Color(255, 255, 168, 76));
        }
    }

    // 搜索框
    FillRound(g, c.searchBox, 10 * d, Color(255, 245, 247, 252));
    StrokeRound(g, c.searchBox, 10 * d, t.cardBorder, 1.0f);
    DrawIcon(g, IcSearch, RectF(c.searchBox.X + 10 * d, c.searchBox.Y + 9 * d, 16 * d, 16 * d),
             Alpha(a.search.empty() ? t.textFaint : t.accent, 220), 1.7f * d);

    // 搜索框内的文字由子控件 EDIT 绘制；这里再画一层，保证离屏截图也有内容
    {
        float rightGuard = a.search.empty() ? 12 * d : 66 * d;
        RectF textRect(c.searchBox.X + 34 * d, c.searchBox.Y + 5 * d,
                       std::max(20.0f, c.searchBox.Width - 34 * d - rightGuard), c.searchBox.Height - 10 * d);
        if (a.search.empty()) {
            DrawTextStr(g, L"搜索节点  Ctrl+F", 12.0f * d, false, Alpha(t.textFaint, 210), textRect,
                        StringAlignmentNear, false, true);
        } else {
            DrawTextStr(g, a.search, 12.5f * d, false, t.text, textRect, StringAlignmentNear, false, true);
        }
    }

    if (!a.search.empty()) {
        float chipW = 54 * d;
        RectF chip(c.searchBox.X + c.searchBox.Width - chipW - 6 * d, c.searchBox.Y + 6 * d, chipW, 22 * d);
        FillRound(g, chip, 11 * d, a.matches.empty() ? Color(255, 246, 237, 239) : t.accentSoft);
        std::wstring label = a.matches.empty()
                                 ? L"无匹配"
                                 : (std::to_wstring(a.matchIndex + 1) + L"/" + std::to_wstring(a.matches.size()));
        DrawTextStr(g, label, 10.5f * d, true,
                    a.matches.empty() ? t.danger : t.accentText,
                    RectF(chip.X, chip.Y, chip.Width, chip.Height), StringAlignmentCenter);
    }

    // 头部按钮
    for (int i = 0; i < (int)c.buttons.size(); ++i) {
        const Button& b = c.buttons[(size_t)i];
        if (b.cmd != Cmd::History && b.cmd != Cmd::Shortcuts) continue;
        bool hover = a.hoverButton == i;
        if (b.toggled || hover) FillRound(g, b.rect, 9 * d, hover ? Color(255, 237, 241, 250) : t.accentSoft);
        DrawIcon(g, b.icon, RectF(b.rect.X + (b.rect.Width - 18 * d) / 2, b.rect.Y + (b.rect.Height - 18 * d) / 2,
                                  18 * d, 18 * d),
                 b.toggled ? t.accentDeep : t.textDim, 1.7f * d);
    }

    StrokeLine(g, PointF(0, c.header.Height - 0.5f), PointF((float)a.cw, c.header.Height - 0.5f),
               t.headerLine, 1.0f);
}

void DrawToolbar(Graphics& g, const App& a, const Chrome& c) {
    const Theme& t = a.theme;
    const float d = a.dpi;
    FillRectC(g, c.toolbar, Color(255, 250, 251, 254));
    StrokeLine(g, PointF(0, c.toolbar.Y + c.toolbar.Height - 0.5f),
               PointF((float)a.cw, c.toolbar.Y + c.toolbar.Height - 0.5f), t.headerLine, 1.0f);

    for (const auto& dv : c.dividers) {
        StrokeLine(g, PointF(dv.X, dv.Y), PointF(dv.X, dv.Y + dv.Height), Color(255, 232, 236, 245), 1.0f);
    }

    for (int i = 0; i < (int)c.buttons.size(); ++i) {
        const Button& b = c.buttons[(size_t)i];
        if (b.cmd == Cmd::History || b.cmd == Cmd::Shortcuts) continue;
        bool hover = b.enabled && a.hoverButton == i;
        float rad = 9 * d;
        if (b.toggled) {
            FillRound(g, b.rect, rad, t.accentSoft);
        } else if (hover) {
            FillRound(g, b.rect, rad, Color(255, 236, 240, 250));
        }
        Color fg = !b.enabled ? Color(160, 150, 158, 176) : (b.toggled ? t.accentDeep : Color(255, 74, 82, 100));
        if (b.label.empty()) {
            float s = std::min(18 * d, b.rect.Height * 0.52f);
            DrawIcon(g, b.icon, RectF(b.rect.X + (b.rect.Width - s) / 2, b.rect.Y + (b.rect.Height - s) / 2, s, s),
                     fg, 1.75f * d);
        } else {
            DrawTextStr(g, b.label, 11.5f * d, true, fg, b.rect, StringAlignmentCenter);
        }
    }
}

void DrawStatus(Graphics& g, const App& a, const Chrome& c) {
    const Theme& t = a.theme;
    const float d = a.dpi;
    FillRectC(g, c.status, t.status);
    StrokeLine(g, PointF(0, c.status.Y + 0.5f), PointF((float)a.cw, c.status.Y + 0.5f), t.statusLine, 1.0f);

    std::wstring hint = a.statusHint;
    if (hint.empty()) hint = L"Tab 子节点 · Enter 同级 · L 连线 · F2 编辑 · Del 删除 · Ctrl+滚轮 缩放";
    DrawTextStr(g, hint, 11.5f * d, false, t.textFaint,
                RectF(18 * d, c.status.Y, c.status.Width * 0.55f, c.status.Height), StringAlignmentNear, false,
                true);

    std::wstring right;
    if (!a.search.empty()) {
        right = L"匹配 " + std::to_wstring(a.matches.size()) + L" 个节点";
        if (!a.matches.empty()) right += L"  ·  " + std::to_wstring(a.matchIndex + 1) + L"/" +
                                             std::to_wstring(a.matches.size());
        right += L"   ·   ";
    }
    right += L"节点 " + std::to_wstring(a.doc.Count());
    right += L"   ·   " + std::to_wstring((int)std::lround(a.scale * 100)) + L"%";
    right += L"   ·   ";
    right += a.doc.dirty ? L"未保存" : (a.doc.path.empty() ? L"未命名" : L"已保存");
    Color dot = a.doc.dirty ? Color(255, 250, 166, 66) : Color(255, 61, 180, 116);
    float tw = TextW(g, right, 11.5f * d, false);
    RectF textRect(c.status.X + c.status.Width - 34 * d - tw, c.status.Y, tw + 4 * d, c.status.Height);
    DrawTextStr(g, right, 11.5f * d, false, t.textDim, textRect, StringAlignmentFar);
    FillEllipseC(g, RectF(c.status.X + c.status.Width - 26 * d, c.status.Y + c.status.Height / 2 - 3.2f * d,
                          6.4f * d, 6.4f * d),
                 dot);
}

void DrawHistory(Graphics& g, const App& a) {
    if (!a.showHistory) return;
    const Theme& t = a.theme;
    const float d = a.dpi;
    HistUi h = ComputeHistory(a);
    if (!h.visible) return;

    FillRound(g, h.panel, 0, Color(252, 255, 255, 255));
    StrokeLine(g, PointF(h.panel.X + 0.5f, h.panel.Y), PointF(h.panel.X + 0.5f, h.panel.Y + h.panel.Height),
               t.headerLine, 1.0f);

    DrawTextStr(g, L"历史版本", 16 * d, true, t.text,
                RectF(h.panel.X + 20 * d, h.panel.Y + 14 * d, 160 * d, 30 * d));
    DrawTextStr(g, L"每次保存自动生成快照", 11 * d, false, t.textFaint,
                RectF(h.panel.X + 20 * d, h.panel.Y + 42 * d, 220 * d, 18 * d));
    DrawIcon(g, IcClose, RectF(h.closeBtn.X + 7 * d, h.closeBtn.Y + 7 * d, 16 * d, 16 * d), t.textDim, 1.8f * d);

    // 按钮
    bool saveHover = false;
    POINT mp;
    if (GetCursorPos(&mp)) {
        ScreenToClient(a.hwnd, &mp);
        saveHover = h.saveBtn.Contains(PointF((float)mp.x, (float)mp.y));
    }
    FillRound(g, h.saveBtn, 8 * d, saveHover ? t.accentDeep : t.accent);
    DrawTextStr(g, L"保存快照", 12 * d, true, Color(255, 255, 255, 255), h.saveBtn, StringAlignmentCenter);

    bool recover = a.hasRecovery;
    FillRound(g, h.recoveryBtn, 8 * d, recover ? Color(255, 243, 246, 253) : Color(255, 247, 248, 251));
    StrokeRound(g, h.recoveryBtn, 8 * d, t.cardBorder, 1.0f);
    DrawTextStr(g, L"恢复自动保存", 11.5f * d, false, recover ? t.textDim : t.textFaint, h.recoveryBtn,
                StringAlignmentCenter);

    // 列表
    GraphicsState st = g.Save();
    g.SetClip(h.list);
    if (a.versionList.empty()) {
        DrawTextStr(g, L"还没有历史版本", 13 * d, false, t.textFaint,
                    RectF(h.list.X, h.list.Y + 40 * d, h.list.Width, 24 * d), StringAlignmentCenter);
        DrawTextStr(g, L"按 Ctrl+S 保存或点击「保存快照」", 11 * d, false, t.textFaint,
                    RectF(h.list.X, h.list.Y + 66 * d, h.list.Width, 20 * d), StringAlignmentCenter);
    }
    for (const auto& r : h.rows) {
        const VersionInfo& vi = a.versionList[(size_t)r.index];
        FillRound(g, r.row, 9 * d, Color(255, 249, 250, 253));
        DrawTextStr(g, FormatRelTime(vi.ms), 12.5f * d, true, t.text,
                    RectF(r.row.X + 12 * d, r.row.Y + 6 * d, 150 * d, 22 * d));
        DrawTextStr(g, vi.label + L" · " + std::to_wstring(vi.nodes) + L" 节点", 10.5f * d, false, t.textFaint,
                    RectF(r.row.X + 12 * d, r.row.Y + 30 * d, 170 * d, 18 * d));
        FillRound(g, r.restore, 7 * d, t.accentSoft);
        DrawTextStr(g, L"恢复", 11 * d, true, t.accentText, r.restore, StringAlignmentCenter);
        DrawIcon(g, IcDelete, RectF(r.del.X + 6 * d, r.del.Y + 6 * d, 16 * d, 16 * d), Alpha(t.danger, 190),
                 1.5f * d);
    }
    g.Restore(st);

    DrawTextStr(g, L"版本保存在本机（可随时恢复，不影响当前编辑）", 10 * d, false, t.textFaint,
                RectF(h.footer.X, h.footer.Y, h.footer.Width, 20 * d), StringAlignmentNear, false, true);
}

struct KeyRow {
    const wchar_t* keys;
    const wchar_t* desc;
};
struct KeyGroup {
    const wchar_t* name;
    std::vector<KeyRow> rows;
};

void DrawShortcuts(Graphics& g, const App& a) {
    if (!a.showShortcuts) return;
    const Theme& t = a.theme;
    const float d = a.dpi;
    FillRectC(g, RectF(0, 0, (float)a.cw, (float)a.ch), Color(120, 18, 24, 40));

    RectF card = ShortcutsCard(a);
    DrawShadow(g, card, 18 * d, 2.2f);
    FillRound(g, card, 18 * d, t.card);

    DrawTextStr(g, L"快捷键", 20 * d, true, t.text, RectF(card.X + 32 * d, card.Y + 22 * d, 200 * d, 34 * d));
    DrawTextStr(g, L"熟练之后可以完全不用鼠标", 11.5f * d, false, t.textFaint,
                RectF(card.X + 32 * d, card.Y + 52 * d, 300 * d, 20 * d));
    DrawIcon(g, IcClose, RectF(card.X + card.Width - 48 * d, card.Y + 24 * d, 18 * d, 18 * d), t.textDim,
             1.8f * d);

    static const std::vector<KeyGroup> groups = {
        {L"文件",
         {{L"Ctrl+N", L"新建导图"},
          {L"Ctrl+O", L"打开 JSON 文件"},
          {L"Ctrl+S", L"保存（生成历史版本）"},
          {L"Ctrl+Shift+S", L"另存为"},
          {L"Ctrl+E", L"导出 PNG 图片"},
          {L"Ctrl+Shift+E", L"复制为图片到剪贴板"},
          {L"Ctrl+Shift+I", L"导入 PNG/JPEG/SVG"}}},
        {L"编辑",
         {{L"Ctrl+Z", L"撤销"},
          {L"Ctrl+Y", L"重做"},
          {L"Ctrl+C / V", L"复制 / 粘贴分支"},
          {L"Ctrl+D", L"复制整个分支"},
          {L"Ctrl+Shift+C", L"切换分支配色"}}},
        {L"节点",
         {{L"Tab", L"新建子节点（任意深度）"},
          {L"Enter", L"新建同级 / 新中心主题"},
          {L"Ctrl+Enter", L"添加任意层级节点"},
          {L"F2 / 双击", L"编辑节点或连线备注"},
          {L"Delete", L"删除节点（含子树）/ 连线"},
          {L"Space", L"折叠 / 展开"},
          {L"Ctrl+↑ / ↓", L"上移 / 下移同级节点"},
          {L"Ctrl+Shift+←", L"升级一级（外移）"},
          {L"Ctrl+Shift+→", L"降级一级（内移）"},
          {L"L", L"连线模式（起点 → 终点）"},
          {L"Ctrl+Shift+N", L"新建中心主题"},
          {L"Ctrl+Shift+M", L"把分支设为中心主题"},
          {L"方向键", L"在节点间移动选择"}}},
        {L"视图",
         {{L"Ctrl+滚轮", L"以鼠标为中心缩放"},
          {L"Ctrl+= / -", L"放大 / 缩小"},
          {L"Ctrl+0", L"适应窗口"},
          {L"Ctrl+1", L"恢复 100%"},
          {L"Ctrl+M", L"显示 / 隐藏小地图"},
          {L"Ctrl+L", L"居中显示选中节点"},
          {L"拖动空白处", L"平移画布"}}},
        {L"搜索与版本",
         {{L"Ctrl+F", L"聚焦搜索框"},
          {L"F3 / Shift+F3", L"下一个 / 上一个匹配"},
          {L"Esc", L"清除搜索 / 关闭面板"},
          {L"Ctrl+H", L"历史版本面板"},
          {L"F1", L"打开本快捷键面板"}}}};

    // 三列布局：0-1 / 2 / 3-4
    static const int colOf[5] = {0, 0, 1, 2, 2};
    float colW = (card.Width - 64 * d) / 3.0f;
    float y0 = card.Y + 90 * d;
    float rowH = 26.5f * d;
    for (int col = 0; col < 3; ++col) {
        float x = card.X + 32 * d + col * colW;
        float y = y0;
        for (int gi = 0; gi < (int)groups.size(); ++gi) {
            if (colOf[gi] != col) continue;
            const KeyGroup& grp = groups[(size_t)gi];
            DrawTextStr(g, grp.name, 11 * d, true, t.accentText, RectF(x, y, colW - 18 * d, 22 * d));
            y += 24 * d;
            for (const auto& row : grp.rows) {
                float kw = std::min(TextW(g, row.keys, 10 * d, true) + 16 * d, 104 * d);
                RectF chip(x, y + 1.5f * d, kw, rowH - 6 * d);
                FillRound(g, chip, 6 * d, Color(255, 242, 245, 251));
                StrokeRound(g, chip, 6 * d, Color(255, 230, 234, 243), 1.0f);
                DrawTextStr(g, row.keys, 10 * d, true, t.text, chip, StringAlignmentCenter);
                DrawTextStr(g, row.desc, 10.8f * d, false, t.textDim,
                            RectF(x + kw + 8 * d, y, colW - kw - 22 * d, rowH), StringAlignmentNear, false, true);
                y += rowH;
            }
            y += 9 * d;
        }
    }

    DrawTextStr(g, L"提示：拖动任意节点可自由摆放；选中箭头或节点后，拖动两端圆点可调整连线曲度。",
                10.5f * d, false, t.textFaint,
                RectF(card.X + 32 * d, card.Y + card.Height - 38 * d, card.Width - 64 * d, 24 * d),
                StringAlignmentNear, false, true);
}

void DrawToast(Graphics& g, const App& a) {
    if (a.toast.empty()) return;
    ULONGLONG now = GetTickCount64();
    if (now >= a.toastEnd) return;
    float d = a.dpi;
    Chrome c = ComputeChrome(a);
    float life = (float)(a.toastEnd - a.toastStart);
    float elapsed = (float)(now - a.toastStart);
    float alpha = 1.0f;
    if (elapsed < 140.0f) alpha = elapsed / 140.0f;
    if (life - elapsed < 260.0f) alpha = std::max(0.0f, (life - elapsed) / 260.0f);

    float w = TextW(g, a.toast, 12.5f * d, false) + 44 * d;
    float h = 38 * d;
    RectF pill(c.canvas.X + (c.canvas.Width - w) / 2, c.canvas.Y + c.canvas.Height - h - 26 * d, w, h);
    int al = (int)(alpha * 235);
    DrawShadow(g, pill, h / 2, 1.0f);
    FillRound(g, pill, h / 2, Color(al, 32, 38, 53));
    DrawTextStr(g, a.toast, 12.5f * d, false, Color((int)(alpha * 255), 255, 255, 255), pill,
                StringAlignmentCenter);
}

void DrawTooltip(Graphics& g, const App& a, const Chrome& c) {
    if (a.showHistory || a.showShortcuts) return;
    if (a.hoverButton < 0 || a.hoverButton >= (int)c.buttons.size()) return;
    if (GetTickCount64() - a.hoverButtonSince < 550) return;
    const Button& b = c.buttons[(size_t)a.hoverButton];
    if (b.tip.empty()) return;
    float d = a.dpi;
    float w = TextW(g, b.tip, 11.5f * d, false) + 24 * d;
    float h = 27 * d;
    float x = std::clamp(b.rect.X + b.rect.Width / 2 - w / 2, 8.0f, (float)a.cw - w - 8);
    float y = b.rect.Y + b.rect.Height + 8 * d;
    FillRound(g, RectF(x, y, w, h), 7 * d, Color(242, 34, 40, 56));
    DrawTextStr(g, b.tip, 11.5f * d, false, Color(255, 245, 247, 252), RectF(x, y, w, h),
                StringAlignmentCenter);
}

}  // namespace

// ---------------------------------------------------------------------------
//  主绘制
// ---------------------------------------------------------------------------
void Paint(App& a, HDC hdc) {
    if (!hdc || a.cw <= 0 || a.ch <= 0) return;
    if (!a.backDC || a.backW != a.cw || a.backH != a.ch) {
        if (a.backDC) {
            DeleteDC(a.backDC);
            a.backDC = nullptr;
        }
        if (a.backBmp) {
            DeleteObject(a.backBmp);
            a.backBmp = nullptr;
        }
        a.backDC = CreateCompatibleDC(hdc);
        a.backBmp = CreateCompatibleBitmap(hdc, a.cw, a.ch);
        SelectObject(a.backDC, a.backBmp);
        a.backW = a.cw;
        a.backH = a.ch;
    }

    Graphics g(a.backDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetInterpolationMode(InterpolationModeHighQualityBilinear);

    Chrome c = ComputeChrome(a);
    const Theme& t = a.theme;

    LinearGradientBrush bg(RectF(0, 0, (float)a.cw, (float)a.ch), t.bgTop, t.bgBottom,
                           LinearGradientModeForwardDiagonal);
    g.FillRectangle(&bg, (REAL)0, (REAL)0, (REAL)a.cw, (REAL)a.ch);

    DrawBackdrop(g, c.canvas);
    GraphicsState st = g.Save();
    g.SetClip(c.canvas);
    DrawGrid(g, a, t, c.canvas);
    g.Restore(st);

    View view = MakeView(a);
    DrawMap(g, a, view, c.canvas, false);
    DrawMinimapPanel(g, a);

    DrawHeader(g, a, c);
    DrawToolbar(g, a, c);
    DrawStatus(g, a, c);

    if (a.showHistory) DrawHistory(g, a);
    if (a.showShortcuts) DrawShortcuts(g, a);
    DrawToast(g, a);
    DrawTooltip(g, a, c);

    BitBlt(hdc, 0, 0, a.cw, a.ch, a.backDC, 0, 0, SRCCOPY);
}

// ---------------------------------------------------------------------------
//  PNG 编码
// ---------------------------------------------------------------------------
bool SaveBitmapAsPng(Bitmap& bmp, const std::wstring& path, std::wstring* err) {
    CLSID clsid{};
    UINT num = 0, size = 0;
    if (GetImageEncodersSize(&num, &size) != Ok || size == 0) {
        if (err) *err = L"无法初始化 PNG 编码器";
        return false;
    }
    std::vector<BYTE> buf(size);
    auto* codecs = reinterpret_cast<ImageCodecInfo*>(buf.data());
    if (GetImageEncoders(num, size, codecs) != Ok) {
        if (err) *err = L"无法枚举图像编码器";
        return false;
    }
    bool found = false;
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(codecs[i].MimeType, L"image/png") == 0) {
            clsid = codecs[i].Clsid;
            found = true;
            break;
        }
    }
    if (!found) {
        if (err) *err = L"系统中找不到 PNG 编码器";
        return false;
    }
    if (bmp.Save(path.c_str(), &clsid, nullptr) != Ok) {
        if (err) *err = L"图片保存失败：" + path;
        return false;
    }
    return true;
}

bool WritePngFile(App& a, const std::wstring& path, std::wstring* err) {
    RectF b = a.layout.bounds;
    if (b.Width <= 0 || b.Height <= 0) {
        if (err) *err = L"没有可导出的内容";
        return false;
    }
    b.Inflate(60, 60);
    float s = 2.0f;
    const float maxDim = 12000.0f;
    s = std::min(s, std::min(maxDim / b.Width, maxDim / b.Height));
    s = std::max(s, 0.3f);
    int w = std::max(32, (int)std::ceil(b.Width * s));
    int h = std::max(32, (int)std::ceil(b.Height * s));

    Bitmap bmp(w, h, PixelFormat32bppARGB);
    bmp.SetResolution(144.0f, 144.0f);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    LinearGradientBrush bgGrad(RectF(0, 0, (float)w, (float)h), a.theme.bgTop, a.theme.bgBottom,
                               LinearGradientModeForwardDiagonal);
    g.FillRectangle(&bgGrad, 0, 0, w, h);

    View v;
    v.s = s;
    v.ox = -b.X * s;
    v.oy = -b.Y * s;
    {
        ExportStateGuard guard(a);
        DrawMap(g, a, v, RectF(0, 0, (float)w, (float)h), true);
    }
    return SaveBitmapAsPng(bmp, path, err);
}

bool CopyPngToClipboard(App& a, std::wstring* err) {
    RectF b = a.layout.bounds;
    if (b.Width <= 0) {
        if (err) *err = L"没有可复制的内容";
        return false;
    }
    b.Inflate(40, 40);
    float s = std::min(2.0f, std::min(6000.0f / b.Width, 6000.0f / b.Height));
    int w = std::max(16, (int)std::ceil(b.Width * s));
    int h = std::max(16, (int)std::ceil(b.Height * s));
    Bitmap bmp(w, h, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(255, 255, 255, 255));
    View v;
    v.s = s;
    v.ox = -b.X * s;
    v.oy = -b.Y * s;
    {
        ExportStateGuard guard(a);
        DrawMap(g, a, v, RectF(0, 0, (float)w, (float)h), true);
    }

    HBITMAP hbm = nullptr;
    if (bmp.GetHBITMAP(Color(255, 255, 255, 255), &hbm) != Ok || !hbm) {
        if (err) *err = L"图像转换失败";
        return false;
    }
    if (!OpenClipboard(a.hwnd)) {
        DeleteObject(hbm);
        if (err) *err = L"无法打开剪贴板";
        return false;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_BITMAP, hbm)) {
        CloseClipboard();
        DeleteObject(hbm);
        if (err) *err = L"写入剪贴板失败";
        return false;
    }
    CloseClipboard();
    return true;
}

EdgeGeom ComputeEdgeGeom(const App& a, const Node* child, float uiScale) {
    EdgeGeom gm;
    (void)uiScale;
    if (!child || !child->parent || child->parent->collapsed) return gm;
    View v = MakeView(a);
    if (!EdgeScreenGeometry(a, child, v, gm.p0, gm.p1, gm.c1, gm.c2)) return gm;
    gm.visible = true;
    gm.color = child->color;
    return gm;
}

}  // namespace mm
