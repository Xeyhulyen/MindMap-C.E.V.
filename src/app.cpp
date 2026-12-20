// ============================================================================
//  窗口、交互、命令、文件、历史版本
// ============================================================================
#include "mm.h"
#include "image_api.h"
#include "extension_host.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <cwchar>

namespace mm {
namespace {

App* g_app = nullptr;
WNDPROC g_nodeOldProc = nullptr;
WNDPROC g_searchOldProc = nullptr;
HBRUSH g_searchBrush = nullptr;
HBRUSH g_nodeBrush = nullptr;
HFONT g_searchFont = nullptr;
HFONT g_nodeFont = nullptr;

const UINT_PTR kTimerTick = 1;
const UINT_PTR kTimerAuto = 2;
const UINT_PTR kTimerTip = 3;
const int kIdSearch = 1001;
const int kIdNodeEdit = 1002;

// 右键菜单命令
enum MenuId {
    MAddChild = 3001,
    MAddSibling,
    MEdit,
    MDelete,
    MCollapse,
    MUp,
    MDown,
    MPromote,
    MDemote,
    MCopy,
    MPaste,
    MDuplicate,
    MColor,
    MExport,
    MImportImage,
    MStartLink,
    MAddCenter,
    MMakeCenter,
    MResetCenter,
    MResetCurve,
    MResetEdge,
    MEditLink,
    MDeleteLink,
    MLinkColor,
    Lv1 = 4101,
    Lv2,
    Lv3,
    Lv4,
    Lv5,
    LvSame
};

const wchar_t kJsonFilter[] =
    L"思维导图文件 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
const wchar_t kPngFilter[] = L"PNG 图片 (*.png)\0*.png\0所有文件 (*.*)\0*.*\0";

float QueryDpi(HWND hwnd) {
    using Fn = UINT(WINAPI*)(HWND);
    static Fn fn = nullptr;
    static bool looked = false;
    if (!looked) {
        looked = true;
        fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    }
    if (fn) {
        UINT d = fn(hwnd);
        if (d >= 96) return (float)d / 96.0f;
    }
    HDC dc = GetDC(hwnd);
    int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(hwnd, dc);
    return (float)(dpi > 0 ? dpi : 96) / 96.0f;
}

void Invalidate(App& a) {
    if (a.hwnd) InvalidateRect(a.hwnd, nullptr, FALSE);
}

std::wstring WindowText(HWND h) {
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return L"";
    std::wstring s((size_t)len + 1, L'\0');
    int got = GetWindowTextW(h, s.data(), len + 1);
    s.resize(got > 0 ? (size_t)got : 0);
    return s;
}

void SetWindowTextStr(HWND h, const std::wstring& s) {
    SetWindowTextW(h, s.c_str());
}

bool CtrlDown() {
    return (GetKeyState(VK_CONTROL) & 0x8000) != 0;
}
bool ShiftDown() {
    return (GetKeyState(VK_SHIFT) & 0x8000) != 0;
}
bool AltDown() {
    return (GetKeyState(VK_MENU) & 0x8000) != 0;
}

// ---------------------------------------------------------------------------
//  编辑框
// ---------------------------------------------------------------------------
void SetNodeEditFont(App& a, float px) {
    px = std::max(11.0f, px);
    if (g_nodeFont) DeleteObject(g_nodeFont);
    g_nodeFont = CreateFontW(-(int)std::lround(px), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    SendMessageW(a.edit, WM_SETFONT, (WPARAM)g_nodeFont, TRUE);
}

void LayoutNodeEditor(App& a) {
    if (!a.editingId || !a.edit) return;
    Node* n = a.doc.NodeById(a.editingId);
    if (!n) return;
    Chrome c = ComputeChrome(a);
    View v = MakeView(a);
    RectF sr = ScreenRectOf(v, n->Rect());

    float pad = 6 * a.dpi;
    float w = std::max(sr.Width + pad * 2, 130 * a.dpi);
    float h = std::max(sr.Height + pad * 2, 36 * a.dpi);
    float x = std::clamp(sr.X - pad, c.canvas.X + 4, std::max(c.canvas.X + 4, c.canvas.X + c.canvas.Width - w - 4));
    float y = std::clamp(sr.Y - pad, c.canvas.Y + 4, std::max(c.canvas.Y + 4, c.canvas.Y + c.canvas.Height - h - 4));

    SetNodeEditFont(a, NodeFontSize(n->depth) * v.s);
    SetWindowPos(a.edit, HWND_TOP, (int)std::lround(x), (int)std::lround(y), (int)std::lround(w),
                 (int)std::lround(h), SWP_SHOWWINDOW | SWP_NOACTIVATE);
    SendMessageW(a.edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(6, 6));
}

void LayoutLinkEditor(App& a) {
    if (!a.editingLinkId || !a.edit) return;
    Link* link = a.doc.LinkById(a.editingLinkId);
    if (!link) return;
    LinkGeom gm = ComputeLinkGeom(a, *link, MakeView(a).s);
    Chrome c = ComputeChrome(a);

    float w = std::max(gm.label.Width + 24 * a.dpi, 190 * a.dpi);
    float h = 36 * a.dpi;
    PointF center = gm.visible ? PointF(gm.mid.X, gm.mid.Y)
                               : PointF(c.canvas.X + c.canvas.Width / 2, c.canvas.Y + c.canvas.Height / 2);
    float x = std::clamp(center.X - w / 2, c.canvas.X + 4,
                         std::max(c.canvas.X + 4, c.canvas.X + c.canvas.Width - w - 4));
    float y = std::clamp(center.Y - h / 2, c.canvas.Y + 4,
                         std::max(c.canvas.Y + 4, c.canvas.Y + c.canvas.Height - h - 4));

    SetNodeEditFont(a, 11.5f * a.dpi);
    SetWindowPos(a.edit, HWND_TOP, (int)std::lround(x), (int)std::lround(y), (int)std::lround(w),
                 (int)std::lround(h), SWP_SHOWWINDOW | SWP_NOACTIVATE);
    SendMessageW(a.edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(6, 6));
}

void CommitLinkEdit(App& a, bool cancel) {
    if (!a.editingLinkId) return;
    int id = a.editingLinkId;
    std::wstring text = cancel ? std::wstring() : Trim(WindowText(a.edit));
    for (auto& ch : text) {
        if (ch == L'\r' || ch == L'\n') ch = L' ';
    }
    a.editingLinkId = 0;
    if (a.edit) ShowWindow(a.edit, SW_HIDE);

    Link* link = a.doc.LinkById(id);
    if (link && !cancel && text != link->label) {
        std::wstring oldText = link->label;
        BeginUndo(a, L"编辑连线备注");
        link->label = text;
        a.doc.Touch();
        ExtensionHost_OnEditCommitted(a, 0, id, false, oldText, text);
    }
    a.statusHint.clear();
    if (GetFocus() == a.edit) SetFocus(a.hwnd);
    Invalidate(a);
}

// 子控件总是绘制在父窗口之上：全屏遮罩出现时需要隐藏搜索框，避免盖住面板
void SyncChildVisibility(App& a) {
    if (a.searchEdit) ShowWindow(a.searchEdit, a.showShortcuts ? SW_HIDE : SW_SHOW);
}

void PositionEditors(App& a) {
    if (!a.searchEdit) return;
    Chrome c = ComputeChrome(a);
    RectF r = c.searchEditRect;
    if (!a.search.empty()) r.Width -= 56 * a.dpi;
    r.Width = std::max(r.Width, 40.0f);
    SetWindowPos(a.searchEdit, nullptr, (int)std::lround(r.X), (int)std::lround(r.Y), (int)std::lround(r.Width),
                 (int)std::lround(r.Height), SWP_NOZORDER | SWP_NOACTIVATE);
    if (a.editingId) LayoutNodeEditor(a);
    if (a.editingLinkId) LayoutLinkEditor(a);
}

void ClearSearch(App& a) {    a.suppressSearch = true;
    if (a.searchEdit) SetWindowTextStr(a.searchEdit, L"");
    a.suppressSearch = false;
    a.search.clear();
    a.matches.clear();
    a.matchIndex = -1;
    PositionEditors(a);
    a.statusHint.clear();
    Invalidate(a);
}

// ---------------------------------------------------------------------------
//  视图动画
// ---------------------------------------------------------------------------
void StartViewAnim(App& a, float s, float ox, float oy) {
    a.animS0 = a.scale;
    a.animX0 = a.offX;
    a.animY0 = a.offY;
    a.animS1 = s;
    a.animX1 = ox;
    a.animY1 = oy;
    a.animStart = GetTickCount64();
    a.animating = true;
}

// ---------------------------------------------------------------------------
//  选择与导航
// ---------------------------------------------------------------------------
void ExpandAncestors(App& a, Node* n) {
    bool changed = false;
    for (Node* p = n ? n->parent : nullptr; p; p = p->parent) {
        if (p->collapsed) {
            p->collapsed = false;
            changed = true;
        }
    }
    if (changed) Relayout(a);
}

void Navigate(App& a, int vk) {
    Node* cur = a.doc.NodeById(a.selectedId);
    if (!cur) cur = a.doc.Root();
    if (!cur) return;
    Node* next = nullptr;
    if (vk == VK_UP || vk == VK_DOWN) {
        if (!cur->parent) {
            int idx = -1;
            for (int i = 0; i < (int)a.doc.centers.size(); ++i) {
                if (a.doc.centers[(size_t)i].get() == cur) {
                    idx = i;
                    break;
                }
            }
            int t = idx + (vk == VK_UP ? -1 : 1);
            if (idx >= 0 && t >= 0 && t < (int)a.doc.centers.size()) next = a.doc.centers[(size_t)t].get();
        } else {
            auto& sibs = cur->parent->children;
            int idx = -1;
            for (int i = 0; i < (int)sibs.size(); ++i)
                if (sibs[(size_t)i].get() == cur) idx = i;
            if (idx >= 0) {
                int t = idx + (vk == VK_UP ? -1 : 1);
                if (t >= 0 && t < (int)sibs.size()) next = sibs[(size_t)t].get();
            }
        }
    } else if (vk == VK_LEFT) {
        if (cur->leftSide && !cur->children.empty() && !cur->collapsed) next = cur->children.front().get();
        else next = cur->parent;
    } else if (vk == VK_RIGHT) {
        if (!cur->leftSide && !cur->children.empty() && !cur->collapsed) next = cur->children.front().get();
        else next = cur->parent;
    } else if (vk == VK_HOME) {
        next = a.doc.Root();
    }
    if (next && next != cur) {
        SelectNode(a, next->id, true);
        Invalidate(a);
    }
}

// ---------------------------------------------------------------------------
//  复制 / 粘贴
// ---------------------------------------------------------------------------
std::unique_ptr<Node> CloneTree(const Node* src, Document& doc) {
    auto n = std::make_unique<Node>();
    n->id = doc.nextId++;
    n->text = src->text;
    n->collapsed = src->collapsed;
    n->color = src->color;
    n->depth = src->depth;
    n->leftSide = src->leftSide;
    // 手动布局偏移与分支连线曲度（持久化字段，见 NodeToJson "ox/oy/edge"）
    n->offsetX = src->offsetX;
    n->offsetY = src->offsetY;
    n->customEdge = src->customEdge;
    n->e1x = src->e1x;
    n->e1y = src->e1y;
    n->e2x = src->e2x;
    n->e2y = src->e2y;
    // 图片节点：复制/粘贴与 Ctrl+D 必须保留内嵌图片数据与尺寸
    n->imageBase64 = src->imageBase64;
    n->imageName = src->imageName;
    n->imageFormat = src->imageFormat;
    n->imageW = src->imageW;
    n->imageH = src->imageH;
    n->imageDispW = src->imageDispW;
    n->imageDispH = src->imageDispH;
    for (const auto& c : src->children) {
        auto child = CloneTree(c.get(), doc);
        child->parent = n.get();
        n->children.push_back(std::move(child));
    }
    return n;
}

void SetClipboardText(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* p = GlobalLock(mem);
        if (p) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

}  // namespace

// ---------------------------------------------------------------------------
//  视图辅助
// ---------------------------------------------------------------------------
View MakeView(const App& app) {
    View v;
    v.s = app.scale * app.dpi;
    v.ox = app.offX;
    v.oy = app.offY;
    return v;
}

PointF ToScreen(const App& app, PointF world) {
    View v = MakeView(app);
    return v.Pt(world);
}

PointF ToWorld(const App& app, PointF screen) {
    View v = MakeView(app);
    return v.Inv(screen);
}

void FitView(App& a, bool animate) {
    Chrome c = ComputeChrome(a);
    RectF b = a.layout.bounds;
    if (b.Width <= 1 || b.Height <= 1 || c.canvas.Width < 40 || c.canvas.Height < 40) return;
    float sx = (c.canvas.Width - 100 * a.dpi) / b.Width;
    float sy = (c.canvas.Height - 100 * a.dpi) / b.Height;
    float s = std::min(sx, sy) / a.dpi;
    s = std::clamp(s, 0.15f, 1.0f);
    float cx = c.canvas.X + c.canvas.Width / 2;
    float cy = c.canvas.Y + c.canvas.Height / 2;
    float ox = cx - (b.X + b.Width / 2) * s * a.dpi;
    float oy = cy - (b.Y + b.Height / 2) * s * a.dpi;
    if (animate) {
        StartViewAnim(a, s, ox, oy);
    } else {
        a.scale = s;
        a.offX = ox;
        a.offY = oy;
        a.animating = false;
    }
    Invalidate(a);
}

void CenterOn(App& a, const RectF& worldRect, bool animate) {
    Chrome c = ComputeChrome(a);
    float s = a.scale * a.dpi;
    float ox = c.canvas.X + c.canvas.Width / 2 - (worldRect.X + worldRect.Width / 2) * s;
    float oy = c.canvas.Y + c.canvas.Height / 2 - (worldRect.Y + worldRect.Height / 2) * s;
    if (animate) StartViewAnim(a, a.scale, ox, oy);
    else {
        a.offX = ox;
        a.offY = oy;
    }
    Invalidate(a);
}

void ZoomAt(App& a, PointF anchor, float newScale, bool animate) {
    newScale = std::clamp(newScale, 0.15f, 4.0f);
    PointF world = ToWorld(a, anchor);
    float s2 = newScale * a.dpi;
    float nx = anchor.X - world.X * s2;
    float ny = anchor.Y - world.Y * s2;
    if (animate) {
        StartViewAnim(a, newScale, nx, ny);
    } else {
        a.scale = newScale;
        a.offX = nx;
        a.offY = ny;
        a.animating = false;
    }
    Invalidate(a);
}

void EnsureVisible(App& a, Node* n, bool animate) {
    if (!n) return;
    Chrome c = ComputeChrome(a);
    View v = MakeView(a);
    RectF sr = ScreenRectOf(v, n->Rect());
    RectF safe(c.canvas.X + 60 * a.dpi, c.canvas.Y + 60 * a.dpi, c.canvas.Width - 120 * a.dpi,
               c.canvas.Height - 120 * a.dpi);
    if (sr.X >= safe.X && sr.Y >= safe.Y && sr.X + sr.Width <= safe.X + safe.Width &&
        sr.Y + sr.Height <= safe.Y + safe.Height) {
        return;
    }
    CenterOn(a, n->Rect(), animate);
}

void SyncViewToDoc(App& a) {
    a.doc.viewScale = a.scale;
    a.doc.viewX = a.offX;
    a.doc.viewY = a.offY;
}

// ---------------------------------------------------------------------------
//  命中测试
// ---------------------------------------------------------------------------
Node* HitTestNode(const App& a, PointF screen) {
    PointF w = ToWorld(a, screen);
    Node* found = nullptr;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (n->Rect().Contains(w)) found = n;
        if (n->collapsed) return;
        for (auto& c : n->children) walk(c.get());
    };
    for (const auto& c : a.doc.centers) walk(c.get());
    return found;
}

Node* HitTestBadge(const App& a, PointF screen) {
    PointF w = ToWorld(a, screen);
    Node* found = nullptr;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n->children.empty()) {
            PointF c = BadgeCenter(n);
            float dx = w.X - c.X, dy = w.Y - c.Y;
            if (dx * dx + dy * dy <= 12.5f * 12.5f) found = n;
        }
        if (n->collapsed) return;
        for (auto& c : n->children) walk(c.get());
    };
    for (const auto& c : a.doc.centers) walk(c.get());
    return found;
}

static PointF EvalBezier(PointF p0, PointF c1, PointF c2, PointF p1, float t) {
    float u = 1.0f - t;
    float b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
    return PointF(p0.X * b0 + c1.X * b1 + c2.X * b2 + p1.X * b3,
                  p0.Y * b0 + c1.Y * b1 + c2.Y * b2 + p1.Y * b3);
}

static float NearestCurveT(const LinkGeom& gm, PointF screen) {
    float bestT = 0.5f;
    float best = 1.0e18f;
    for (int i = 0; i <= 24; ++i) {
        float t = (float)i / 24.0f;
        PointF p = EvalBezier(gm.p0, gm.c1, gm.c2, gm.p1, t);
        float dx = p.X - screen.X;
        float dy = p.Y - screen.Y;
        float d = dx * dx + dy * dy;
        if (d < best) {
            best = d;
            bestT = t;
        }
    }
    return bestT;
}

Link* HitTestLink(const App& a, PointF screen) {
    float thresh = 6.0f * a.dpi;
    float ui = MakeView(a).s;
    for (auto it = a.doc.links.rbegin(); it != a.doc.links.rend(); ++it) {
        LinkGeom gm = ComputeLinkGeom(a, *it, ui);
        if (!gm.visible) continue;
        // 标签在低缩放下会隐藏；只有实际绘制时才把标签区域作为命中区
        if (11.5f * ui >= 7.0f && gm.label.Width >= 20 * ui && gm.label.Contains(screen))
            return const_cast<Link*>(&*it);
        for (int i = 1; i < 28; ++i) {
            PointF p = EvalBezier(gm.p0, gm.c1, gm.c2, gm.p1, i / 28.0f);
            float dx = p.X - screen.X, dy = p.Y - screen.Y;
            if (dx * dx + dy * dy <= thresh * thresh) return const_cast<Link*>(&*it);
        }
    }
    return nullptr;
}

int HitTestLinkHandle(const App& a, PointF screen, int* linkId) {
    if (linkId) *linkId = 0;
    if (!a.selectedLinkId) return 0;
    const Link* link = nullptr;
    for (const auto& l : a.doc.links) {
        if (l.id == a.selectedLinkId) {
            link = &l;
            break;
        }
    }
    if (!link) return 0;
    LinkGeom gm = ComputeLinkGeom(a, *link, a.dpi);
    if (!gm.visible) return 0;
    float r = 11.0f * a.dpi;
    auto hit = [&](PointF p) {
        float dx = p.X - screen.X;
        float dy = p.Y - screen.Y;
        return dx * dx + dy * dy <= r * r;
    };
    if (hit(gm.c1)) {
        if (linkId) *linkId = link->id;
        return 1;
    }
    if (hit(gm.c2)) {
        if (linkId) *linkId = link->id;
        return 2;
    }
    return 0;
}

int HitTestEdgeHandle(const App& a, PointF screen, int* childId) {
    if (childId) *childId = 0;
    if (a.selectedLinkId != 0 || a.selectedId == 0) return 0;
    Node* child = const_cast<Document&>(a.doc).NodeById(a.selectedId);
    if (!child || !child->parent) return 0;
    EdgeGeom eg = ComputeEdgeGeom(a, child, a.dpi);
    if (!eg.visible) return 0;
    float r = 11.0f * a.dpi;
    auto hit = [&](PointF p) {
        float dx = p.X - screen.X;
        float dy = p.Y - screen.Y;
        return dx * dx + dy * dy <= r * r;
    };
    if (hit(eg.c1)) {
        if (childId) *childId = child->id;
        return 1;
    }
    if (hit(eg.c2)) {
        if (childId) *childId = child->id;
        return 2;
    }
    return 0;
}

Node* HitTestTreeEdge(const App& a, PointF screen, float* tOut) {
    Node* best = nullptr;
    float bestD = 1.0e18f;
    float bestT = 0.5f;
    float threshold = 7.0f * a.dpi;
    threshold *= threshold;

    std::function<void(Node*)> walk = [&](Node* n) {
        for (auto& c : n->children) {
            EdgeGeom eg = ComputeEdgeGeom(a, c.get(), a.dpi);
            if (eg.visible) {
                for (int i = 0; i <= 20; ++i) {
                    float t = (float)i / 20.0f;
                    PointF p = EvalBezier(eg.p0, eg.c1, eg.c2, eg.p1, t);
                    float dx = p.X - screen.X;
                    float dy = p.Y - screen.Y;
                    float d = dx * dx + dy * dy;
                    if (d < bestD) {
                        bestD = d;
                        bestT = t;
                        best = c.get();
                    }
                }
            }
            if (!c->collapsed) walk(c.get());
        }
    };
    for (const auto& center : a.doc.centers) walk(center.get());
    if (!best || bestD > threshold) return nullptr;
    if (tOut) *tOut = bestT;
    return best;
}

Node* HitTestNearestNode(const App& a, PointF screen) {
    PointF p = ToWorld(a, screen);
    float best = 1.0e18f;
    Node* found = nullptr;
    std::function<void(Node*)> walk = [&](Node* n) {
        RectF r = n->Rect();
        float dx = 0.0f;
        if (p.X < r.X) dx = r.X - p.X;
        else if (p.X > r.X + r.Width) dx = p.X - (r.X + r.Width);
        float dy = 0.0f;
        if (p.Y < r.Y) dy = r.Y - p.Y;
        else if (p.Y > r.Y + r.Height) dy = p.Y - (r.Y + r.Height);
        float d = dx * dx + dy * dy;
        if (d < best) {
            best = d;
            found = n;
        }
        if (n->collapsed) return;
        for (auto& c : n->children) walk(c.get());
    };
    for (const auto& c : a.doc.centers) walk(c.get());
    return found;
}

// ---------------------------------------------------------------------------
//  选择 / 编辑
// ---------------------------------------------------------------------------
void SelectNode(App& a, int id, bool scroll) {
    a.selectedId = id;
    a.selectedLinkId = 0;
    Node* n = a.doc.NodeById(id);
    if (n && scroll) EnsureVisible(a, n, true);
    Invalidate(a);
}

void StartEdit(App& a, Node* n, bool isNew) {
    if (!n) return;
    if (a.editingLinkId) CommitLinkEdit(a, false);
    if (a.editingId && a.editingId != n->id) CommitEdit(a, false);
    a.selectedLinkId = 0;
    a.editingId = n->id;
    a.editIsNew = isNew;
    a.editBefore = n->text;
    if (isNew && n->text.empty()) n->text = L"新节点";
    a.suppressSearch = true;
    SetWindowTextStr(a.edit, n->text);
    a.suppressSearch = false;
    SendMessageW(a.edit, EM_SETSEL, 0, -1);
    SendMessageW(a.edit, EM_SETCUEBANNER, FALSE, 0);
    LayoutNodeEditor(a);
    SetFocus(a.edit);
    a.statusHint = L"编辑中 · Enter 完成 · Shift+Enter 换行 · Esc 取消 · Tab 新建子节点";
    Invalidate(a);
}

void CommitEdit(App& a, bool cancel) {
    if (a.editingLinkId) {
        CommitLinkEdit(a, cancel);
        return;
    }
    if (!a.editingId || a.committingEdit) return;
    a.committingEdit = true;

    int id = a.editingId;
    bool isNew = a.editIsNew;
    std::wstring before = a.editBefore;
    std::wstring text;
    if (!cancel) text = Trim(WindowText(a.edit));

    a.editingId = 0;
    a.editIsNew = false;
    if (a.edit) ShowWindow(a.edit, SW_HIDE);

    Node* n = a.doc.NodeById(id);
    if (n) {
        if (cancel || text.empty()) {
            if (isNew) {
                Node* victim = n;
                // “任意层级新建”会补出中间节点：取消时整条链一起撤掉
                if (a.editChainRootId) {
                    if (Node* chain = a.doc.NodeById(a.editChainRootId)) victim = chain;
                }
                Node* parent = victim->parent;
                if (a.doc.Erase(victim)) {
                    Relayout(a);
                    a.selectedId = parent ? parent->id : (a.doc.Root() ? a.doc.Root()->id : 0);
                }
            }
        } else if (text != before) {
            BeginUndo(a, isNew ? L"新建节点" : L"编辑文字");
            n->text = text;
            a.doc.Touch();
            Relayout(a);
            SelectNode(a, n->id, true);
            ExtensionHost_OnEditCommitted(a, n->id, 0, isNew, before, text);
        }
    }

    a.editChainRootId = 0;
    a.statusHint.clear();
    a.committingEdit = false;
    if (GetFocus() == a.edit) SetFocus(a.hwnd);
    Invalidate(a);
}

// ---------------------------------------------------------------------------
//  连线编辑
// ---------------------------------------------------------------------------
void StartEditLink(App& a, Link* link) {
    if (!link) return;
    if (a.editingId) CommitEdit(a, false);
    if (a.editingLinkId) CommitLinkEdit(a, false);
    a.editingLinkId = link->id;
    a.selectedLinkId = link->id;
    a.selectedId = 0;
    a.editBefore = link->label;
    a.suppressSearch = true;
    SetWindowTextStr(a.edit, link->label);
    a.suppressSearch = false;
    SendMessageW(a.edit, EM_SETSEL, 0, -1);
    SendMessageW(a.edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"给箭头写备注，可留空");
    LayoutLinkEditor(a);
    SetFocus(a.edit);
    a.statusHint = L"编辑连线备注 · Enter 保存 · Esc 取消";
    Invalidate(a);
}

// ---------------------------------------------------------------------------
//  搜索
// ---------------------------------------------------------------------------
static void RevealMatch(App& a) {
    if (a.matchIndex < 0 || a.matchIndex >= (int)a.matches.size()) return;
    Node* n = a.doc.NodeById(a.matches[(size_t)a.matchIndex]);
    if (!n) return;
    ExpandAncestors(a, n);
    Chrome c = ComputeChrome(a);
    View v = MakeView(a);
    RectF sr = ScreenRectOf(v, n->Rect());
    RectF safe(c.canvas.X + 60 * a.dpi, c.canvas.Y + 60 * a.dpi, c.canvas.Width - 120 * a.dpi,
               c.canvas.Height - 120 * a.dpi);
    bool visible = sr.X >= safe.X && sr.Y >= safe.Y && sr.X + sr.Width <= safe.X + safe.Width &&
                   sr.Y + sr.Height <= safe.Y + safe.Height;
    if (!visible) CenterOn(a, n->Rect(), true);
    a.selectedId = n->id;
    a.statusHint = L"F3 下一个 · Shift+F3 上一个 · Esc 清除搜索";
    Invalidate(a);
}

void FocusSearch(App& a) {
    if (!a.searchEdit) return;
    SetFocus(a.searchEdit);
    SendMessageW(a.searchEdit, EM_SETSEL, 0, -1);
    a.statusHint = L"输入关键字搜索节点 · Enter 下一个 · Esc 清除";
    Invalidate(a);
}

void UpdateSearch(App& a, bool cycle) {
    std::wstring q = Trim(a.search);
    a.matches = SearchMatches(a.doc, q);
    if (a.matches.empty()) {
        a.matchIndex = -1;
        a.statusHint = q.empty() ? L"" : L"没有找到匹配的节点";
        Invalidate(a);
        return;
    }
    if (cycle) {
        a.matchIndex = (a.matchIndex + 1) % (int)a.matches.size();
    } else {
        a.matchIndex = 0;
    }
    RevealMatch(a);
}

void SearchStep(App& a, int dir) {
    if (a.matches.empty()) {
        UpdateSearch(a, false);
        return;
    }
    int count = (int)a.matches.size();
    a.matchIndex = ((a.matchIndex + dir) % count + count) % count;
    RevealMatch(a);
}

// ---------------------------------------------------------------------------
//  撤销 / 版本
// ---------------------------------------------------------------------------
void MarkDirty(App& a) {
    a.doc.dirty = true;
    a.doc.updatedAt = FormatStamp(NowMs());
    UpdateTitle(a);
    ExtensionHost_NotifyDocumentChanged(a);   // 扩展作用域内首次写入由扩展事务提交时入队
}

void BeginUndo(App& a, const std::wstring& label) {
    a.undo.Record(a.doc, label, a.selectedId);
    MarkDirty(a);
}

void UpdateVersionList(App& a) {
    a.versionList = a.versions.List();
    a.versionListDirty = false;
    a.hasRecovery = a.versions.HasRecovery();
}

void SaveSnapshot(App& a) {
    CommitEdit(a, false);
    SyncViewToDoc(a);
    std::wstring label = L"手动快照 · " + FormatClock(NowMs()).substr(0, 5);
    if (a.versions.Save(a.doc, label)) {
        UpdateVersionList(a);
        SetToast(a, L"已保存历史版本");
    } else {
        SetToast(a, L"保存历史版本失败");
    }
    Invalidate(a);
}

void RestoreVersion(App& a, int index) {
    if (index < 0 || index >= (int)a.versionList.size()) return;
    VersionInfo vi = a.versionList[(size_t)index];
    Document d;
    if (!a.versions.Load(vi, d)) {
        MessageBoxW(a.hwnd, L"该版本文件已损坏或无法读取。", L"恢复失败", MB_OK | MB_ICONERROR);
        return;
    }
    BeginUndo(a, L"恢复历史版本");
    d.path = a.doc.path;
    d.title = a.doc.title;
    d.dirty = true;
    a.doc = std::move(d);
    a.selectedId = a.doc.Root() ? a.doc.Root()->id : 0;
    a.selectedLinkId = 0;
    Relayout(a);
    FitView(a, true);
    UpdateTitle(a);
    SetToast(a, L"已恢复 " + FormatRelTime(vi.ms) + L" 的版本，可 Ctrl+Z 撤销");
    Invalidate(a);
}

void DeleteVersion(App& a, int index) {
    if (index < 0 || index >= (int)a.versionList.size()) return;
    VersionInfo vi = a.versionList[(size_t)index];
    if (MessageBoxW(a.hwnd, (L"删除 " + FormatStamp(vi.ms) + L" 的历史版本？此操作不可撤销。").c_str(),
                    L"删除历史版本", MB_YESNO | MB_ICONWARNING) != IDYES) {
        return;
    }
    a.versions.Erase(vi);
    UpdateVersionList(a);
    SetToast(a, L"已删除该历史版本");
    Invalidate(a);
}

void ShowHistoryPanel(App& a, bool show) {
    if (show) UpdateVersionList(a);
    a.showHistory = show;
    if (show) a.showShortcuts = false;
    a.statusHint = show ? L"点击「恢复」载入历史版本 · Esc 关闭" : L"";
    Invalidate(a);
}

// ---------------------------------------------------------------------------
//  文档
// ---------------------------------------------------------------------------
bool ConfirmDiscard(App& a) {
    if (!a.doc.dirty) return true;
    CommitEdit(a, false);
    std::wstring name = a.doc.path.empty() ? a.doc.title : FileName(a.doc.path);
    std::wstring msg = L"「" + name + L"」有未保存的更改，要保存吗？";
    int r = MessageBoxW(a.hwnd, msg.c_str(), L"MindMapC.E.V.", MB_YESNOCANCEL | MB_ICONWARNING);
    if (r == IDYES) return SaveDocument(a, false);
    if (r == IDNO) return true;
    return false;
}

bool SaveDocument(App& a, bool saveAs) {
    CommitEdit(a, false);
    bool wasDirty = a.doc.dirty;
    std::wstring path = a.doc.path;

    if (path.empty() || saveAs) {
        wchar_t buf[MAX_PATH * 2] = {};
        if (!path.empty()) wcscpy_s(buf, FileName(path).c_str());
        else wcscpy_s(buf, (a.doc.title.empty() ? L"未命名思维导图" : a.doc.title).c_str());

        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = a.hwnd;
        ofn.lpstrFilter = kJsonFilter;
        ofn.lpstrFile = buf;
        ofn.nMaxFile = MAX_PATH * 2;
        ofn.lpstrDefExt = L"json";
        ofn.lpstrTitle = L"保存 MindMapC.E.V. 文件";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&ofn)) return false;
        path = buf;
    }

    SyncViewToDoc(a);
    // 路径确定后、写出前：DOCUMENT_BEFORE_SAVE 可否决（否决则不写文件、不触发 AFTER_SAVE）
    if (!ExtensionHost_OnBeforeSave(a, path)) return false;
    a.doc.path = path;
    a.doc.title = FileStem(path);
    std::wstring err;
    if (!WriteTextFile(path, a.doc.ToJson(true), &err)) {
        ExtensionHost_OnAfterSave(a, path, false);
        MessageBoxW(a.hwnd, err.c_str(), L"保存失败", MB_OK | MB_ICONERROR);
        return false;
    }
    a.doc.dirty = false;
    a.versions.Bind(a.doc);
    if (wasDirty) a.versions.Save(a.doc, L"保存");
    a.versions.ClearRecovery();
    a.hasRecovery = false;
    UpdateVersionList(a);
    UpdateTitle(a);
    a.lastAutosave = NowMs();
    SetToast(a, wasDirty ? L"已保存 · 已生成历史版本" : L"已保存");
    Invalidate(a);
    ExtensionHost_OnAfterSave(a, path, true);
    return true;
}

bool LoadFile(App& a, const std::wstring& path) {
    std::wstring text, err;
    if (!ReadTextFile(path, text, &err)) {
        MessageBoxW(a.hwnd, (L"无法读取文件：\n" + path).c_str(), L"打开失败", MB_OK | MB_ICONERROR);
        return false;
    }
    Document d;
    if (!d.FromJson(text, &err)) {
        MessageBoxW(a.hwnd, (L"文件格式不正确：\n" + err).c_str(), L"打开失败", MB_OK | MB_ICONERROR);
        return false;
    }
    CommitEdit(a, true);
    a.undo.Clear();
    a.doc = std::move(d);
    a.doc.path = path;
    a.doc.title = FileStem(path);
    a.doc.dirty = false;
    a.versions.Bind(a.doc);
    a.selectedId = a.doc.Root() ? a.doc.Root()->id : 0;
    a.selectedLinkId = 0;
    a.search.clear();
    a.matches.clear();
    a.matchIndex = -1;
    a.suppressSearch = true;
    if (a.searchEdit) SetWindowTextStr(a.searchEdit, L"");
    a.suppressSearch = false;
    a.editingId = 0;
    if (a.edit) ShowWindow(a.edit, SW_HIDE);
    Relayout(a);
    FitView(a, false);
    UpdateVersionList(a);
    UpdateTitle(a);
    SetToast(a, L"已打开 " + FileName(path));
    Invalidate(a);
    ExtensionHost_OnAfterOpen(a, path, MM_EXT_OPEN_FILE);
    ExtensionHost_NotifyDocumentChanged(a, MM_EXT_CHANGE_OPEN);
    return true;
}

bool OpenDocument(App& a) {
    if (!ConfirmDiscard(a)) return false;
    wchar_t buf[MAX_PATH * 2] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = a.hwnd;
    ofn.lpstrFilter = kJsonFilter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrDefExt = L"json";
    ofn.lpstrTitle = L"打开 MindMapC.E.V. 文件";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    return LoadFile(a, buf);
}

bool NewDocument(App& a) {
    if (!ConfirmDiscard(a)) return false;
    CommitEdit(a, true);
    a.undo.Clear();
    a.doc = Document();
    a.doc.path.clear();
    a.doc.title = L"思维导图";
    a.versions.Bind(a.doc);
    a.selectedId = a.doc.Root() ? a.doc.Root()->id : 0;
    a.selectedLinkId = 0;
    a.search.clear();
    a.matches.clear();
    a.matchIndex = -1;
    a.suppressSearch = true;
    if (a.searchEdit) SetWindowTextStr(a.searchEdit, L"");
    a.suppressSearch = false;
    a.showHistory = false;
    Relayout(a);
    FitView(a, false);
    UpdateVersionList(a);
    UpdateTitle(a);
    SetToast(a, L"已新建空白导图");
    Invalidate(a);
    ExtensionHost_OnAfterOpen(a, L"", MM_EXT_OPEN_NEW);
    ExtensionHost_NotifyDocumentChanged(a, MM_EXT_CHANGE_OPEN);
    return true;
}

bool ExportPng(App& a, bool toClipboard) {
    CommitEdit(a, false);
    std::wstring err;
    if (toClipboard) {
        if (CopyPngToClipboard(a, &err)) {
            SetToast(a, L"已复制为图片，可直接粘贴到文档中");
        } else {
            MessageBoxW(a.hwnd, err.c_str(), L"复制失败", MB_OK | MB_ICONERROR);
        }
        return true;
    }

    wchar_t buf[MAX_PATH * 2] = {};
    std::wstring name = a.doc.title.empty() ? L"思维导图" : a.doc.title;
    wcscpy_s(buf, (name + L".png").c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = a.hwnd;
    ofn.lpstrFilter = kPngFilter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrDefExt = L"png";
    ofn.lpstrTitle = L"导出为 PNG 图片";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return false;

    if (!WritePngFile(a, buf, &err)) {
        MessageBoxW(a.hwnd, err.c_str(), L"导出失败", MB_OK | MB_ICONERROR);
        return false;
    }
    SetToast(a, L"已导出 2× 高清 PNG：" + FileName(buf));
    return true;
}

void UpdateTitle(App& a) {
    if (!a.hwnd) return;
    std::wstring name = a.doc.path.empty() ? L"未命名" : FileName(a.doc.path);
    if (name.empty()) name = L"未命名";
    std::wstring t = (a.doc.dirty ? L"● " : L"") + name + L" — MindMapC.E.V.";
    SetWindowTextW(a.hwnd, t.c_str());
}

void Relayout(App& a) {
    if (!a.tm) return;
    a.layout.Run(a.doc, *a.tm);
    Invalidate(a);
}

void SetToast(App& a, const std::wstring& text, int ms) {
    a.toast = text;
    a.toastStart = GetTickCount64();
    a.toastEnd = a.toastStart + (ULONGLONG)std::max(ms, 600);
    Invalidate(a);
}

// 把图片导入为“图片节点”：挂在当前选中节点下（没有节点时挂到根节点），
// 图片数据统一由 image_api 转为内嵌 PNG Base64。
bool ImportImageFromPath(App& a, const std::wstring& path) {
    if (!ImageApi_IsSupportedFile(path)) {
        MessageBoxW(a.hwnd, L"仅支持导入 PNG、JPEG（.jpg/.jpeg）和 SVG 图片。", L"导入图片",
                    MB_OK | MB_ICONWARNING);
        return false;
    }
    ImageImportData img;
    std::wstring err;
    if (!ImageApi_ImportFile(path, &img, &err)) {
        MessageBoxW(a.hwnd, (L"无法导入图片：\n" + (err.empty() ? path : err)).c_str(), L"导入图片失败",
                    MB_OK | MB_ICONERROR);
        return false;
    }
    CommitEdit(a, false);
    BeginUndo(a, L"导入图片");
    Node* parent = a.doc.NodeById(a.selectedId);
    if (!parent) parent = a.doc.Root();
    if (!parent) parent = a.doc.AddCenter(img.name);
    if (parent->collapsed) parent->collapsed = false;
    std::wstring caption = img.name.empty() ? L"图片" : img.name;
    if (caption.size() > 40) caption = Ellipsize(caption, 40);
    Node* node = a.doc.AddChild(parent, caption);
    if (!node) {
        a.undo.undos.pop_back();
        return false;
    }
    node->imageBase64 = std::move(img.pngBase64);
    node->imageName = img.name;
    node->imageFormat = img.format;
    node->imageW = img.width;
    node->imageH = img.height;
    a.doc.Touch();
    a.selectedId = node->id;
    a.selectedLinkId = 0;
    Relayout(a);
    EnsureVisible(a, node, true);
    UpdateTitle(a);
    SetToast(a, L"已导入图片「" + Ellipsize(img.name, 18) + L"」");
    Invalidate(a);
    return true;
}

bool ImportImageInteractive(App& a) {
    std::wstring path;
    if (!ImageApi_PickFile(a.hwnd, &path)) return false;
    return ImportImageFromPath(a, path);
}

// ---------------------------------------------------------------------------
//  命令
// ---------------------------------------------------------------------------
namespace {

void ToggleCollapse(App& a, Node* n) {
    if (!n || n->children.empty()) return;
    BeginUndo(a, n->collapsed ? L"展开分支" : L"折叠分支");
    n->collapsed = !n->collapsed;
    a.doc.Touch();
    Relayout(a);
    if (n->collapsed) SelectNode(a, n->id, true);
    Invalidate(a);
}

void AddChildNode(App& a) {
    Node* parent = a.doc.NodeById(a.selectedId);
    if (!parent) parent = a.doc.Root();
    if (!parent) return;
    BeginUndo(a, L"新建子节点");
    if (parent->collapsed) parent->collapsed = false;
    Node* n = a.doc.AddChild(parent, L"新节点");
    Relayout(a);
    a.selectedId = n->id;
    EnsureVisible(a, n, false);
    StartEdit(a, n, true);
}

void AddCenterNode(App& a) {
    CommitEdit(a, false);
    BeginUndo(a, L"新建中心主题");
    Node* c = a.doc.AddCenter(L"新中心主题");
    if (!c) {
        a.undo.undos.pop_back();
        return;
    }
    Relayout(a);
    a.selectedId = c->id;
    a.selectedLinkId = 0;
    EnsureVisible(a, c, false);
    StartEdit(a, c, true);
    SetToast(a, L"已新建中心主题 · Enter 可继续新增中心", 2400);
}

void AddSiblingNode(App& a) {
    Node* node = a.doc.NodeById(a.selectedId);
    if (!node) {
        AddChildNode(a);
        return;
    }
    if (!node->parent) {          // 中心主题的“同级”即新的中心主题
        AddCenterNode(a);
        return;
    }
    BeginUndo(a, L"新建同级节点");
    Node* n = a.doc.AddSibling(node, L"新节点");
    if (!n) return;
    Relayout(a);
    a.selectedId = n->id;
    EnsureVisible(a, n, false);
    StartEdit(a, n, true);
}

void DeleteSelected(App& a) {
    Node* n = a.doc.NodeById(a.selectedId);
    if (!n) return;
    if (!n->parent && a.doc.centers.size() <= 1) {
        SetToast(a, L"至少保留一个中心主题");
        return;
    }
    int count = 0;
    std::function<void(Node*)> countAll = [&](Node* x) {
        ++count;
        for (auto& c : x->children) countAll(c.get());
    };
    countAll(n);
    Node* parent = n->parent;
    BeginUndo(a, L"删除节点");
    if (!a.doc.Erase(n)) {
        a.undo.undos.pop_back();
        SetToast(a, L"至少保留一个中心主题");
        return;
    }
    Relayout(a);
    a.selectedLinkId = 0;
    if (parent) {
        a.selectedId = parent->id;
        EnsureVisible(a, parent, true);
    } else {
        a.selectedId = a.doc.Root() ? a.doc.Root()->id : 0;
    }
    SetToast(a, count > 1 ? (L"已删除 " + std::to_wstring(count) + L" 个节点 · Ctrl+Z 撤销")
                          : L"已删除节点 · Ctrl+Z 撤销");
    Invalidate(a);
}

void DeleteSelectedLink(App& a) {
    Link* link = a.doc.LinkById(a.selectedLinkId);
    if (!link) return;
    BeginUndo(a, L"删除连线");
    a.doc.EraseLink(link->id);
    a.selectedLinkId = 0;
    SetToast(a, L"已删除连线 · Ctrl+Z 撤销");
    Invalidate(a);
}

void ResetLinkCurve(App& a, Link* link) {
    if (!link || !link->customCurve) return;
    BeginUndo(a, L"重置连线曲度");
    link->customCurve = false;
    link->t1x = link->t1y = 0;
    link->t2x = link->t2y = 0;
    a.doc.Touch();
    Invalidate(a);
    SetToast(a, L"已恢复自动曲线");
}

void ResetEdgeCurve(App& a, Node* child) {
    if (!child || !child->customEdge) return;
    BeginUndo(a, L"重置分支连线曲度");
    a.doc.ResetEdgeCurve(child);
    Invalidate(a);
    SetToast(a, L"已恢复自动分支连线");
}

void HandleLinkClick(App& a, Node* n) {
    if (!n) {
        a.linkSourceId = 0;
        SetToast(a, L"连线模式：先点击起点节点");
        Invalidate(a);
        return;
    }
    if (a.linkSourceId == 0) {
        a.linkSourceId = n->id;
        a.selectedId = n->id;
        a.selectedLinkId = 0;
        a.statusHint = L"连线模式：再点击目标节点（Esc 退出）";
        SetToast(a, L"起点：" + Ellipsize(n->text, 12) + L" · 请点击目标节点");
        Invalidate(a);
        return;
    }
    if (a.linkSourceId == n->id) {
        SetToast(a, L"起点和终点不能是同一个节点");
        return;
    }

    BeginUndo(a, L"新建连线");
    Link* link = a.doc.AddLink(a.linkSourceId, n->id, L"");
    if (!link) {
        a.undo.undos.pop_back();
        SetToast(a, L"无法创建这条连线");
        return;
    }
    int id = link->id;
    a.selectedLinkId = id;
    a.selectedId = 0;
    a.linkMode = false;
    a.linkSourceId = 0;
    a.statusHint.clear();
    Relayout(a);
    StartEditLink(a, a.doc.LinkById(id));
    SetToast(a, L"已连线 · 输入备注后 Enter 保存（可留空）", 2800);
    Invalidate(a);
}

void DuplicateSelected(App& a) {
    Node* n = a.doc.NodeById(a.selectedId);
    if (!n || !n->parent) return;   // 中心主题用“复制/粘贴”处理
    BeginUndo(a, L"复制分支");
    auto clone = CloneTree(n, a.doc);
    clone->parent = n->parent;
    Node* cloned = clone.get();
    auto& sibs = n->parent->children;
    for (auto it = sibs.begin(); it != sibs.end(); ++it) {
        if (it->get() == n) {
            sibs.insert(it + 1, std::move(clone));
            break;
        }
    }
    Relayout(a);
    SelectNode(a, cloned->id, true);
    SetToast(a, L"已复制分支");
    Invalidate(a);
}

void CopySelected(App& a) {
    Node* n = a.doc.NodeById(a.selectedId);
    if (!n) return;
    Document tmp;
    tmp.centers.clear();
    auto copy = CloneTree(n, tmp);
    // 保留根节点自己的分支曲度：NodeToJson 仅在 parent != nullptr 时写 "edge"。
    // tmp 只用于生成剪贴板 JSON，不参与遍历/布局；该 parent 指针不会在 tmp 内被解引用。
    copy->parent = n->parent;
    tmp.centers.push_back(std::move(copy));
    tmp.nextId = a.doc.nextId;
    a.clipboardJson = tmp.ToJson(false);
    SetClipboardText(n->text);
    SetToast(a, L"已复制分支，可在其他节点上 Ctrl+V 粘贴");
}

void PasteBranch(App& a) {
    if (a.clipboardJson.empty()) {
        SetToast(a, L"剪贴板中没有可粘贴的分支");
        return;
    }
    Document tmp;
    std::wstring err;
    if (!tmp.FromJson(a.clipboardJson, &err) || !tmp.Root()) {
        SetToast(a, L"剪贴板内容已失效");
        return;
    }
    // 中心主题的 JSON 反序列化（CenterFromJson）不读取 "edge"；剪贴板根节点实际是某个分支，
    // 这里从剪贴板 JSON 取回它的分支曲度，粘贴时恢复到新根节点上。
    bool rootEdge = false;
    float re1x = 0, re1y = 0, re2x = 0, re2y = 0;
    {
        Json cj;
        if (JsonRead(a.clipboardJson, cj, nullptr) && cj.IsObj()) {
            const Json* rootJ = nullptr;
            if (const Json* cs = cj.Get(L"centers"); cs && cs->IsArr() && !cs->arr.empty()) rootJ = &cs->arr[0];
            else rootJ = cj.Get(L"root");
            if (rootJ) {
                if (const Json* edge = rootJ->Get(L"edge"); edge && edge->IsObj()) {
                    rootEdge = true;
                    re1x = (float)edge->NumOr(L"t1x", 0.0);
                    re1y = (float)edge->NumOr(L"t1y", 0.0);
                    re2x = (float)edge->NumOr(L"t2x", 0.0);
                    re2y = (float)edge->NumOr(L"t2y", 0.0);
                }
            }
        }
    }
    Node* parent = a.doc.NodeById(a.selectedId);
    if (!parent) parent = a.doc.Root();
    if (!parent) return;
    BeginUndo(a, L"粘贴分支");
    if (parent->collapsed) parent->collapsed = false;
    auto clone = CloneTree(tmp.Root(), a.doc);
    Node* added = clone.get();
    if (rootEdge) {
        clone->customEdge = true;
        clone->e1x = re1x;
        clone->e1y = re1y;
        clone->e2x = re2x;
        clone->e2y = re2y;
    }
    clone->parent = parent;
    parent->children.push_back(std::move(clone));
    a.doc.Touch();
    Relayout(a);
    SelectNode(a, added->id, true);
    SetToast(a, L"已粘贴分支");
    Invalidate(a);
}

void CycleColor(App& a) {
    if (a.selectedLinkId) {
        if (Link* link = a.doc.LinkById(a.selectedLinkId)) {
            BeginUndo(a, L"切换连线颜色");
            link->color = (link->color + 1) % 6;
            a.doc.Touch();
            Invalidate(a);
        }
        return;
    }
    Node* n = a.doc.NodeById(a.selectedId);
    if (!n) return;
    BeginUndo(a, L"切换配色");
    int nc = (n->color + 1) % 6;
    std::function<void(Node*)> apply = [&](Node* x) {
        x->color = nc;
        for (auto& c : x->children) apply(c.get());
    };
    apply(n);
    a.doc.Touch();
    Invalidate(a);
}

void DoUndo(App& a) {
    std::wstring label;
    int sel = a.selectedId;
    if (!a.undo.Undo(a.doc, sel, &label)) {
        SetToast(a, L"没有可撤销的操作");
        return;
    }
    a.selectedId = sel;
    a.selectedLinkId = 0;
    Relayout(a);
    if (Node* n = a.doc.NodeById(a.selectedId)) EnsureVisible(a, n, true);
    UpdateTitle(a);
    SetToast(a, L"已撤销：" + label);
    Invalidate(a);
}

void DoRedo(App& a) {
    std::wstring label;
    int sel = a.selectedId;
    if (!a.undo.Redo(a.doc, sel, &label)) {
        SetToast(a, L"没有可重做的操作");
        return;
    }
    a.selectedId = sel;
    a.selectedLinkId = 0;
    Relayout(a);
    if (Node* n = a.doc.NodeById(a.selectedId)) EnsureVisible(a, n, true);
    UpdateTitle(a);
    SetToast(a, L"已重做：" + label);
    Invalidate(a);
}

void RestoreRecovery(App& a) {
    Document d;
    if (!a.versions.ReadRecovery(d)) {
        SetToast(a, L"没有可恢复的自动保存");
        return;
    }
    BeginUndo(a, L"恢复自动保存");
    d.path = a.doc.path;
    d.title = a.doc.title;
    d.dirty = true;
    a.doc = std::move(d);
    a.selectedId = a.doc.Root() ? a.doc.Root()->id : 0;
    a.selectedLinkId = 0;
    Relayout(a);
    FitView(a, true);
    UpdateTitle(a);
    SetToast(a, L"已恢复自动保存的内容");
    Invalidate(a);
}

}  // namespace

// 在选中节点下创建“第 level 级”节点：level>1 时自动补齐中间层级
void AddNodeAtLevel(App& a, int level) {
    level = std::clamp(level, 1, 6);
    if (level <= 1) {
        Command(a, Cmd::AddChild);
        return;
    }
    CommitEdit(a, false);
    Node* parent = a.doc.NodeById(a.selectedId);
    if (!parent) parent = a.doc.Root();
    if (!parent) return;

    BeginUndo(a, L"新建第 " + std::to_wstring(level) + L" 级节点");
    if (parent->collapsed) parent->collapsed = false;

    Node* chainRoot = nullptr;
    Node* cursor = parent;
    for (int i = 1; i < level; ++i) {
        Node* mid = a.doc.AddChild(cursor, L"新节点");
        if (!chainRoot) chainRoot = mid;
        cursor = mid;
    }
    Node* target = a.doc.AddChild(cursor, L"新节点");
    Relayout(a);
    a.selectedId = target->id;
    a.editChainRootId = chainRoot ? chainRoot->id : 0;
    EnsureVisible(a, target, false);
    StartEdit(a, target, true);
    SetToast(a, L"已添加第 " + std::to_wstring(level) + L" 级节点 · Esc 可取消整条链", 2600);
}

void Command(App& a, Cmd cmd) {
    if (cmd == Cmd::None) return;
    if (cmd != Cmd::EditNode) CommitEdit(a, false);
    // 扩展 Hook：COMMAND_BEFORE 在提交编辑后、分发前；可否决。Extensions 为纯 UI 入口，不派发。
    const bool extHookable = cmd != Cmd::Extensions;
    if (extHookable && !ExtensionHost_OnBeforeCommand(a, cmd)) return;
    Chrome c = ComputeChrome(a);
    PointF center(c.canvas.X + c.canvas.Width / 2, c.canvas.Y + c.canvas.Height / 2);

    switch (cmd) {
        case Cmd::New: NewDocument(a); break;
        case Cmd::Open: OpenDocument(a); break;
        case Cmd::Save: SaveDocument(a, false); break;
        case Cmd::SaveAs: SaveDocument(a, true); break;
        case Cmd::ImportJson: OpenDocument(a); break;
        case Cmd::ExportPng: ExportPng(a, false); break;
        case Cmd::ExportClipboard: ExportPng(a, true); break;
        case Cmd::ImportImage: ImportImageInteractive(a); break;
        case Cmd::Undo: DoUndo(a); break;
        case Cmd::Redo: DoRedo(a); break;
        case Cmd::ZoomIn: ZoomAt(a, center, a.scale * 1.25f, true); break;
        case Cmd::ZoomOut: ZoomAt(a, center, a.scale / 1.25f, true); break;
        case Cmd::ZoomFit: FitView(a, true); break;
        case Cmd::ZoomReset: ZoomAt(a, center, 1.0f, true); break;
        case Cmd::ToggleMinimap:
            a.showMinimap = !a.showMinimap;
            SetToast(a, a.showMinimap ? L"小地图已开启" : L"小地图已隐藏");
            Invalidate(a);
            break;
        case Cmd::Center:
            if (Node* n = a.doc.NodeById(a.selectedId)) CenterOn(a, n->Rect(), true);
            break;
        case Cmd::History: ShowHistoryPanel(a, !a.showHistory); break;
        case Cmd::Shortcuts:
            a.showShortcuts = !a.showShortcuts;
            if (a.showShortcuts) a.showHistory = false;
            SyncChildVisibility(a);
            Invalidate(a);
            break;
        case Cmd::AddChild: AddChildNode(a); break;
        case Cmd::AddSibling: AddSiblingNode(a); break;
        case Cmd::AddCenter: AddCenterNode(a); break;
        case Cmd::MakeCenter:
            if (Node* n = a.doc.NodeById(a.selectedId)) {
                if (!n->parent) {
                    SetToast(a, L"该节点已经是中心主题");
                    break;
                }
                BeginUndo(a, L"设为中心主题");
                if (a.doc.MakeCenter(n)) {
                    Relayout(a);
                    a.selectedId = n->id;
                    EnsureVisible(a, n, true);
                    SetToast(a, L"已把该分支设为中心主题");
                } else {
                    a.undo.undos.pop_back();
                }
            }
            break;
        case Cmd::LinkMode:
            a.linkMode = !a.linkMode;
            a.linkSourceId = 0;
            a.statusHint = a.linkMode ? L"连线模式：先点起点，再点终点（Esc 退出）" : L"";
            SetToast(a, a.linkMode ? L"连线模式：依次点击起点与终点" : L"已退出连线模式");
            Invalidate(a);
            break;
        case Cmd::EditLinkNote:
            if (Link* link = a.doc.LinkById(a.selectedLinkId)) StartEditLink(a, link);
            break;
        case Cmd::EditNode:
            if (a.selectedLinkId) {
                if (Link* link = a.doc.LinkById(a.selectedLinkId)) StartEditLink(a, link);
            } else if (Node* n = a.doc.NodeById(a.selectedId)) {
                StartEdit(a, n, false);
            }
            break;
        case Cmd::DeleteNode:
            if (a.selectedLinkId) DeleteSelectedLink(a);
            else DeleteSelected(a);
            break;
        case Cmd::CollapseNode:
            if (Node* n = a.doc.NodeById(a.selectedId)) ToggleCollapse(a, n);
            break;
        case Cmd::Duplicate: DuplicateSelected(a); break;
        case Cmd::Copy: CopySelected(a); break;
        case Cmd::Paste: PasteBranch(a); break;
        case Cmd::MoveUp:
        case Cmd::MoveDown:
            if (Node* n = a.doc.NodeById(a.selectedId)) {
                BeginUndo(a, L"调整节点顺序");
                if (a.doc.MoveAmongSiblings(n, cmd == Cmd::MoveUp ? -1 : 1)) {
                    Relayout(a);
                    EnsureVisible(a, n, true);
                } else {
                    a.undo.undos.pop_back();
                }
            }
            break;
        case Cmd::ColorCycle: CycleColor(a); break;
        case Cmd::Promote:
        case Cmd::Demote:
            if (Node* n = a.doc.NodeById(a.selectedId)) {
                bool up = cmd == Cmd::Promote;
                BeginUndo(a, up ? L"升级节点" : L"降级节点");
                bool ok = up ? a.doc.Promote(n) : a.doc.Demote(n);
                if (ok) {
                    Relayout(a);
                    a.selectedId = n->id;
                    EnsureVisible(a, n, true);
                    SetToast(a, up ? L"已升级一级" : L"已降级到上一个同级节点下");
                } else {
                    a.undo.undos.pop_back();
                    SetToast(a, up ? L"已经是第一级，无法继续升级" : L"没有上一个同级节点，无法降级");
                }
            }
            break;
        case Cmd::AddLevelMenu:
            break;
        case Cmd::CloseOverlay:
            if (a.showShortcuts) a.showShortcuts = false;
            else if (a.showHistory) ShowHistoryPanel(a, false);
            else ClearSearch(a);
            break;
        case Cmd::VersionSave: SaveSnapshot(a); break;
        case Cmd::VersionRecovery: RestoreRecovery(a); break;
        case Cmd::FocusSearch: FocusSearch(a); break;
        default: break;
    }
    if (extHookable) ExtensionHost_OnAfterCommand(a, cmd);
}

// ---------------------------------------------------------------------------
//  子类化：节点编辑框 / 搜索框
// ---------------------------------------------------------------------------
namespace {

LRESULT CALLBACK NodeEditProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    App* a = g_app;
    if (a && msg == WM_KEYDOWN) {
        bool shift = ShiftDown();
        if (w == VK_RETURN && !shift) {
            CommitEdit(*a, false);
            return 0;
        }
        if (w == VK_ESCAPE) {
            CommitEdit(*a, true);
            return 0;
        }
        if (w == VK_TAB) {
            bool wasLink = a->editingLinkId != 0;
            CommitEdit(*a, false);
            if (!wasLink) Command(*a, Cmd::AddChild);
            return 0;
        }
    }
    if (a && msg == WM_KILLFOCUS && (a->editingId || a->editingLinkId)) {
        CommitEdit(*a, false);
    }
    if (a && msg == WM_CHAR && w == VK_TAB) return 0;
    return CallWindowProcW(g_nodeOldProc, h, msg, w, l);
}

LRESULT CALLBACK SearchEditProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    App* a = g_app;
    if (a && msg == WM_KEYDOWN) {
        if (w == VK_RETURN) {
            SearchStep(*a, 1);
            return 0;
        }
        if (w == VK_ESCAPE) {
            ClearSearch(*a);
            SetFocus(a->hwnd);
            return 0;
        }
        if (w == VK_TAB) {
            SetFocus(a->hwnd);
            return 0;
        }
        if (w == VK_F3) {
            SearchStep(*a, ShiftDown() ? -1 : 1);
            return 0;
        }
    }
    return CallWindowProcW(g_searchOldProc, h, msg, w, l);
}

// ---------------------------------------------------------------------------
//  “添加任意层级”菜单
// ---------------------------------------------------------------------------
void ShowAddLevelMenu(App& a, POINT screen) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, Lv1, L"第 1 级 · 子节点\tTab");
    AppendMenuW(menu, MF_STRING, Lv2, L"第 2 级 · 孙节点（自动补 1 个上级）");
    AppendMenuW(menu, MF_STRING, Lv3, L"第 3 级 · 曾孙节点（自动补 2 个上级）");
    AppendMenuW(menu, MF_STRING, Lv4, L"第 4 级节点（自动补 3 个上级）");
    AppendMenuW(menu, MF_STRING, Lv5, L"第 5 级节点（自动补 4 个上级）");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, LvSame, L"同级节点\tEnter");

    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, a.hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd >= Lv1 && cmd <= Lv5) {
        AddNodeAtLevel(a, cmd - Lv1 + 1);
    } else if (cmd == LvSame) {
        Command(a, Cmd::AddSibling);
    }
}

void ShowLinkMenu(App& a, POINT screen) {
    Link* link = a.doc.LinkById(a.selectedLinkId);
    if (!link) return;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, MEditLink, L"编辑备注…\tF2");
    AppendMenuW(menu, MF_STRING, MLinkColor, L"切换连线颜色\tCtrl+Shift+C");
    AppendMenuW(menu, MF_STRING | (link->customCurve ? 0 : MF_GRAYED), MResetCurve,
                L"重置连线曲度（自动曲线）");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, MDeleteLink, L"删除连线\tDel / Backspace");
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, a.hwnd, nullptr);
    DestroyMenu(menu);
    switch (cmd) {
        case MEditLink: Command(a, Cmd::EditLinkNote); break;
        case MLinkColor: Command(a, Cmd::ColorCycle); break;
        case MResetCurve:
            if (Link* l = a.doc.LinkById(a.selectedLinkId)) ResetLinkCurve(a, l);
            break;
        case MDeleteLink: Command(a, Cmd::DeleteNode); break;
        default: break;
    }
}

void ShowCanvasMenu(App& a, POINT screen) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, MAddCenter, L"新建中心主题\tCtrl+Shift+N");
    AppendMenuW(menu, MF_STRING | (a.clipboardJson.empty() ? MF_GRAYED : 0), MPaste,
                L"粘贴分支\tCtrl+V");
    AppendMenuW(menu, MF_STRING, MImportImage, L"导入图片…\tCtrl+Shift+I");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (a.linkMode ? MF_CHECKED : 0), MStartLink, L"连线模式\tL");
    ExtensionHost_AppendContextMenu(a, menu);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, a.hwnd, nullptr);
    DestroyMenu(menu);
    if (ExtensionHost_HandleMenuCommand(a, cmd)) return;
    switch (cmd) {
        case MAddCenter: Command(a, Cmd::AddCenter); break;
        case MPaste: Command(a, Cmd::Paste); break;
        case MImportImage: Command(a, Cmd::ImportImage); break;
        case MStartLink: Command(a, Cmd::LinkMode); break;
        default: break;
    }
}

// ---------------------------------------------------------------------------
//  右键菜单
// ---------------------------------------------------------------------------
void ShowContextMenu(App& a, POINT screen) {
    Node* n = a.doc.NodeById(a.selectedId);
    HMENU menu = CreatePopupMenu();
    bool hasNode = n != nullptr;
    bool notCenter = hasNode && n->parent != nullptr;
    bool canDelete = hasNode && (notCenter || a.doc.centers.size() > 1);
    AppendMenuW(menu, MF_STRING | (hasNode ? 0 : MF_GRAYED), MAddChild, L"新建子节点\tTab");
    AppendMenuW(menu, MF_STRING | (hasNode ? 0 : MF_GRAYED), MAddSibling,
                L"新建同级节点\tEnter");

    HMENU addMenu = CreatePopupMenu();
    AppendMenuW(addMenu, MF_STRING | (hasNode ? 0 : MF_GRAYED), Lv1, L"第 1 级 · 子节点");
    AppendMenuW(addMenu, MF_STRING | (hasNode ? 0 : MF_GRAYED), Lv2, L"第 2 级节点（自动补上级）");
    AppendMenuW(addMenu, MF_STRING | (hasNode ? 0 : MF_GRAYED), Lv3, L"第 3 级节点（自动补上级）");
    AppendMenuW(addMenu, MF_STRING | (hasNode ? 0 : MF_GRAYED), Lv4, L"第 4 级节点（自动补上级）");
    AppendMenuW(addMenu, MF_STRING | (hasNode ? 0 : MF_GRAYED), Lv5, L"第 5 级节点（自动补上级）");
    AppendMenuW(addMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(addMenu, MF_STRING | (hasNode ? 0 : MF_GRAYED), LvSame, L"同级节点");
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)addMenu, L"添加任意层级");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (hasNode ? 0 : MF_GRAYED), MEdit, L"编辑文字\tF2");
    AppendMenuW(menu, MF_STRING | (canDelete ? 0 : MF_GRAYED), MDelete,
                L"删除节点\tDel / Backspace");
    AppendMenuW(menu, MF_STRING | (hasNode && n->children.size() ? 0 : MF_GRAYED), MCollapse,
                n && n->collapsed ? L"展开分支\tSpace" : L"折叠分支\tSpace");
    AppendMenuW(menu, MF_STRING | (notCenter ? 0 : MF_GRAYED), MUp, L"上移同级节点\tCtrl+↑");
    AppendMenuW(menu, MF_STRING | (notCenter ? 0 : MF_GRAYED), MDown, L"下移同级节点\tCtrl+↓");
    AppendMenuW(menu, MF_STRING | (notCenter ? 0 : MF_GRAYED), MPromote, L"升级一级\tCtrl+Shift+←");
    AppendMenuW(menu, MF_STRING | (notCenter ? 0 : MF_GRAYED), MDemote, L"降级一级\tCtrl+Shift+→");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (hasNode ? 0 : MF_GRAYED), MStartLink, L"从此节点连线…\tL");
    AppendMenuW(menu, MF_STRING, MAddCenter, L"新建中心主题\tCtrl+Shift+N");
    AppendMenuW(menu, MF_STRING | (notCenter ? 0 : MF_GRAYED), MMakeCenter, L"设为中心主题");
    if (hasNode) {
        bool moved = std::fabs(n->offsetX) > 0.01f || std::fabs(n->offsetY) > 0.01f;
        AppendMenuW(menu, MF_STRING | (moved ? 0 : MF_GRAYED), MResetCenter,
                    L"重置节点位置（自动排列）");
    }
    if (hasNode && n->parent) {
        AppendMenuW(menu, MF_STRING | (n->customEdge ? 0 : MF_GRAYED), MResetEdge,
                    L"重置上级连线曲度（自动曲线）");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (hasNode ? 0 : MF_GRAYED), MCopy, L"复制分支\tCtrl+C");
    AppendMenuW(menu, MF_STRING | (a.clipboardJson.empty() ? MF_GRAYED : 0), MPaste,
                L"粘贴分支\tCtrl+V");
    AppendMenuW(menu, MF_STRING | (notCenter ? 0 : MF_GRAYED), MDuplicate, L"复制整个分支\tCtrl+D");
    AppendMenuW(menu, MF_STRING | (hasNode ? 0 : MF_GRAYED), MColor, L"切换分支配色\tCtrl+Shift+C");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, MImportImage, L"导入图片…\tCtrl+Shift+I");
    AppendMenuW(menu, MF_STRING, MExport, L"导出为 PNG 图片…\tCtrl+E");

    ExtensionHost_AppendContextMenu(a, menu);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, a.hwnd, nullptr);
    DestroyMenu(menu);
    if (ExtensionHost_HandleMenuCommand(a, cmd)) return;
    switch (cmd) {
        case MAddChild: Command(a, Cmd::AddChild); break;
        case MAddSibling: Command(a, Cmd::AddSibling); break;
        case MEdit: Command(a, Cmd::EditNode); break;
        case MDelete: Command(a, Cmd::DeleteNode); break;
        case MCollapse: Command(a, Cmd::CollapseNode); break;
        case MUp: Command(a, Cmd::MoveUp); break;
        case MDown: Command(a, Cmd::MoveDown); break;
        case MPromote: Command(a, Cmd::Promote); break;
        case MDemote: Command(a, Cmd::Demote); break;
        case MCopy: Command(a, Cmd::Copy); break;
        case MPaste: Command(a, Cmd::Paste); break;
        case MDuplicate: Command(a, Cmd::Duplicate); break;
        case MColor: Command(a, Cmd::ColorCycle); break;
        case MImportImage: Command(a, Cmd::ImportImage); break;
        case MExport: Command(a, Cmd::ExportPng); break;
        case MStartLink:
            if (Node* sel = a.doc.NodeById(a.selectedId)) {
                a.linkMode = true;
                a.linkSourceId = sel->id;
                a.statusHint = L"连线模式：再点击目标节点（Esc 退出）";
                SetToast(a, L"已选择起点，请点击目标节点");
                Invalidate(a);
            }
            break;
        case MAddCenter: Command(a, Cmd::AddCenter); break;
        case MMakeCenter: Command(a, Cmd::MakeCenter); break;
        case MResetCenter:
            if (Node* node = a.doc.NodeById(a.selectedId)) {
                BeginUndo(a, L"重置节点位置");
                if (a.doc.ResetNodeOffset(node)) {
                    Relayout(a);
                    EnsureVisible(a, node, true);
                    SetToast(a, L"已恢复自动排列");
                } else {
                    a.undo.undos.pop_back();
                }
            }
            break;
        case MResetEdge:
            if (Node* node = a.doc.NodeById(a.selectedId)) ResetEdgeCurve(a, node);
            break;
        case Lv1: case Lv2: case Lv3: case Lv4: case Lv5:
            AddNodeAtLevel(a, cmd - Lv1 + 1);
            break;
        case LvSame: Command(a, Cmd::AddSibling); break;
        default: break;
    }
}

}  // namespace

// ---------------------------------------------------------------------------
//  子类化安装
// ---------------------------------------------------------------------------
namespace {

void InstallSubclasses(App& a) {
    g_nodeOldProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(a.edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(NodeEditProc)));
    g_searchOldProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(a.searchEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SearchEditProc)));
}

HFONT MakeUiFont(float px, int weight) {
    return CreateFontW(-(int)std::lround(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                       L"Microsoft YaHei UI");
}

}  // namespace

// ---------------------------------------------------------------------------
//  初始化 / 清理
// ---------------------------------------------------------------------------
void Initialize(App& a, HINSTANCE inst, HWND hwnd) {
    g_app = &a;
    a.inst = inst;
    a.hwnd = hwnd;
    a.dpi = QueryDpi(hwnd);
    a.theme = MakeTheme();
    a.tm = CreateTextMetrics();
    {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        a.cw = rc.right - rc.left;
        a.ch = rc.bottom - rc.top;
    }

    a.doc = Document();
    a.doc.title = L"思维导图";
    a.versions.Bind(a.doc);

    a.searchEdit = CreateWindowExW(0, L"EDIT", L"",
                                   WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_CLIPSIBLINGS, 0, 0, 10, 10,
                                   hwnd, (HMENU)(INT_PTR)kIdSearch, inst, nullptr);
    a.edit = CreateWindowExW(0, L"EDIT", L"",
                             WS_CHILD | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_CLIPSIBLINGS, 0, 0,
                             10, 10, hwnd, (HMENU)(INT_PTR)kIdNodeEdit, inst, nullptr);
    if (a.searchEdit) {
        SendMessageW(a.searchEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"搜索节点  Ctrl+F");
        SendMessageW(a.searchEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(2, 2));
    }
    InstallSubclasses(a);

    g_searchBrush = CreateSolidBrush(RGB(245, 247, 252));
    g_nodeBrush = CreateSolidBrush(RGB(255, 255, 255));
    if (g_searchFont) DeleteObject(g_searchFont);
    g_searchFont = MakeUiFont(12.5f * a.dpi, FW_NORMAL);
    if (a.searchEdit) SendMessageW(a.searchEdit, WM_SETFONT, (WPARAM)g_searchFont, TRUE);

    a.selectedId = a.doc.Root() ? a.doc.Root()->id : 0;
    Relayout(a);
    FitView(a, false);
    PositionEditors(a);
    a.lastAutosave = NowMs();
    UpdateVersionList(a);
    if (a.hasRecovery) SetToast(a, L"发现上次未保存的恢复数据，可在「历史版本」中恢复", 3200);

    SetTimer(hwnd, kTimerTick, 16, nullptr);
    SetTimer(hwnd, kTimerAuto, 20000, nullptr);
    DragAcceptFiles(hwnd, TRUE);
    UpdateTitle(a);
}

void Shutdown(App& a) {
    // 先关闸并卸载扩展（APP_SHUTDOWN → 逆序 deactivate → FreeLibrary），再释放 UI 资源
    ExtensionHost_UnloadAll(a);
    if (a.hwnd) {
        KillTimer(a.hwnd, kTimerTick);
        KillTimer(a.hwnd, kTimerAuto);
        DragAcceptFiles(a.hwnd, FALSE);
    }
    if (a.backDC) DeleteDC(a.backDC);
    if (a.backBmp) DeleteObject(a.backBmp);
    a.backBmp = nullptr;
    a.backDC = nullptr;
    if (g_searchFont) DeleteObject(g_searchFont);
    if (g_nodeFont) DeleteObject(g_nodeFont);
    g_searchFont = nullptr;
    g_nodeFont = nullptr;
    if (g_searchBrush) DeleteObject(g_searchBrush);
    if (g_nodeBrush) DeleteObject(g_nodeBrush);
    g_searchBrush = nullptr;
    g_nodeBrush = nullptr;
    delete a.tm;
    a.tm = nullptr;
    g_app = nullptr;
}

// ---------------------------------------------------------------------------
//  窗口过程
// ---------------------------------------------------------------------------
namespace {

void OnPaintWindow(App& a) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(a.hwnd, &ps);
    Paint(a, hdc);
    EndPaint(a.hwnd, &ps);
}

void StepAnimation(App& a) {
    if (!a.animating) return;
    ULONGLONG now = GetTickCount64();
    float t = (float)(now - a.animStart) / (float)std::max(1, a.animMs);
    if (t >= 1.0f) {
        a.scale = a.animS1;
        a.offX = a.animX1;
        a.offY = a.animY1;
        a.animating = false;
    } else {
        float e = 1.0f - std::pow(1.0f - t, 3.0f);
        a.scale = a.animS0 + (a.animS1 - a.animS0) * e;
        a.offX = a.animX0 + (a.animX1 - a.animX0) * e;
        a.offY = a.animY0 + (a.animY1 - a.animY0) * e;
    }
    Invalidate(a);
}

}  // namespace

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    App* a = g_app;
    if (!a) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_CREATE:
            return 0;

        case WM_SIZE: {
            a->cw = LOWORD(lParam);
            a->ch = HIWORD(lParam);
            PositionEditors(*a);
            Invalidate(*a);
            return 0;
        }

        case WM_DPICHANGED: {
            a->dpi = (float)HIWORD(wParam) / 96.0f;
            RECT* rc = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            if (g_searchFont) DeleteObject(g_searchFont);
            g_searchFont = MakeUiFont(12.5f * a->dpi, FW_NORMAL);
            if (a->searchEdit) SendMessageW(a->searchEdit, WM_SETFONT, (WPARAM)g_searchFont, TRUE);
            PositionEditors(*a);
            Invalidate(*a);
            return 0;
        }

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = (LONG)(900 * a->dpi);
            mmi->ptMinTrackSize.y = (LONG)(500 * a->dpi);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            OnPaintWindow(*a);
            return 0;

        case WM_MOUSEMOVE: {
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (!a->trackLeave) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                a->trackLeave = true;
            }

            if (a->dragMode == 1) {
                a->offX = a->dragOffX + (float)(pt.x - a->dragAnchor.x);
                a->offY = a->dragOffY + (float)(pt.y - a->dragAnchor.y);
                Invalidate(*a);
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                return 0;
            }
            if (a->dragMode == 8 || a->dragMode == 9) {
                Node* child = a->doc.NodeById(a->dragEdgeChildId);
                if (child && child->parent) {
                    if (a->dragMode == 9) {
                        int dx = pt.x - a->dragAnchor.x;
                        int dy = pt.y - a->dragAnchor.y;
                        if (!a->dragMoved && dx * dx + dy * dy < 9) return 0;
                        if (!a->dragMoved) {
                            a->dragMoved = true;
                            BeginUndo(*a, L"调整分支连线曲度");
                            if (!child->customEdge) {
                                EdgeGeom eg = ComputeEdgeGeom(*a, child, a->dpi);
                                View v = MakeView(*a);
                                PointF p0 = v.Inv(eg.p0);
                                PointF p1 = v.Inv(eg.p1);
                                PointF c1 = v.Inv(eg.c1);
                                PointF c2 = v.Inv(eg.c2);
                                child->e1x = c1.X - p0.X;
                                child->e1y = c1.Y - p0.Y;
                                child->e2x = c2.X - p1.X;
                                child->e2y = c2.Y - p1.Y;
                                child->customEdge = true;
                                a->doc.Touch();
                            }
                        }
                    }
                    EdgeGeom eg = ComputeEdgeGeom(*a, child, a->dpi);
                    View v = MakeView(*a);
                    PointF p0 = v.Inv(eg.p0);
                    PointF p1 = v.Inv(eg.p1);
                    PointF m = ToWorld(*a, PointF((float)pt.x, (float)pt.y));
                    auto clampTan = [](float& x, float& y) {
                        float len = std::sqrt(x * x + y * y);
                        if (len > 3000.0f) {
                            x *= 3000.0f / len;
                            y *= 3000.0f / len;
                        }
                    };
                    if (a->dragEdgeHandle == 1) {
                        child->e1x = m.X - p0.X;
                        child->e1y = m.Y - p0.Y;
                        clampTan(child->e1x, child->e1y);
                    } else {
                        child->e2x = m.X - p1.X;
                        child->e2y = m.Y - p1.Y;
                        clampTan(child->e2x, child->e2y);
                    }
                    child->customEdge = true;
                    a->doc.Touch();
                    Invalidate(*a);
                }
                SetCursor(LoadCursorW(nullptr, IDC_CROSS));
                return 0;
            }
            if (a->dragMode == 7) {
                Link* link = a->doc.LinkById(a->dragLinkId);
                if (link) {
                    int dx = pt.x - a->dragAnchor.x;
                    int dy = pt.y - a->dragAnchor.y;
                    if (!a->dragMoved && dx * dx + dy * dy < 9) return 0;
                    if (!a->dragMoved) {
                        a->dragMoved = true;
                        BeginUndo(*a, L"调整连线曲度");
                        if (!link->customCurve) {
                            LinkGeom gm = ComputeLinkGeom(*a, *link, a->dpi);
                            View v = MakeView(*a);
                            PointF p0 = v.Inv(gm.p0);
                            PointF p1 = v.Inv(gm.p1);
                            PointF c1 = v.Inv(gm.c1);
                            PointF c2 = v.Inv(gm.c2);
                            link->t1x = c1.X - p0.X;
                            link->t1y = c1.Y - p0.Y;
                            link->t2x = c2.X - p1.X;
                            link->t2y = c2.Y - p1.Y;
                            link->customCurve = true;
                            a->doc.Touch();
                        }
                    }
                    LinkGeom gm = ComputeLinkGeom(*a, *link, a->dpi);
                    View v = MakeView(*a);
                    PointF p0 = v.Inv(gm.p0);
                    PointF p1 = v.Inv(gm.p1);
                    PointF m = ToWorld(*a, PointF((float)pt.x, (float)pt.y));
                    auto clampTan = [](float& x, float& y) {
                        float len = std::sqrt(x * x + y * y);
                        if (len > 4000.0f) {
                            x *= 4000.0f / len;
                            y *= 4000.0f / len;
                        }
                    };
                    if (a->dragLinkHandle == 1) {
                        link->t1x = m.X - p0.X;
                        link->t1y = m.Y - p0.Y;
                        clampTan(link->t1x, link->t1y);
                    } else {
                        link->t2x = m.X - p1.X;
                        link->t2y = m.Y - p1.Y;
                        clampTan(link->t2x, link->t2y);
                    }
                    link->customCurve = true;
                    a->doc.Touch();
                    Invalidate(*a);
                }
                SetCursor(LoadCursorW(nullptr, IDC_CROSS));
                return 0;
            }
            if (a->dragMode == 6) {
                Link* link = a->doc.LinkById(a->dragLinkId);
                if (link) {
                    LinkGeom gm = ComputeLinkGeom(*a, *link, a->dpi);
                    View v = MakeView(*a);
                    PointF p0 = v.Inv(gm.p0);
                    PointF p1 = v.Inv(gm.p1);
                    PointF m = ToWorld(*a, PointF((float)pt.x, (float)pt.y));
                    auto clampTan = [](float& x, float& y) {
                        float len = std::sqrt(x * x + y * y);
                        if (len > 4000.0f) {
                            x *= 4000.0f / len;
                            y *= 4000.0f / len;
                        }
                    };
                    if (a->dragLinkHandle == 1) {
                        link->t1x = m.X - p0.X;
                        link->t1y = m.Y - p0.Y;
                        clampTan(link->t1x, link->t1y);
                    } else {
                        link->t2x = m.X - p1.X;
                        link->t2y = m.Y - p1.Y;
                        clampTan(link->t2x, link->t2y);
                    }
                    link->customCurve = true;
                    a->doc.Touch();
                    Invalidate(*a);
                }
                SetCursor(LoadCursorW(nullptr, IDC_CROSS));
                return 0;
            }
            if (a->dragMode == 5) {
                Node* center = a->doc.NodeById(a->dragNodeId);
                if (center && !center->parent) {
                    float s = a->scale * a->dpi;
                    float dx = (float)(pt.x - a->dragAnchor.x) / s;
                    float dy = (float)(pt.y - a->dragAnchor.y) / s;
                    if (std::fabs(dx) > 0.01f || std::fabs(dy) > 0.01f) {
                        if (!a->centerDragUndo) {
                            BeginUndo(*a, L"移动中心主题");
                            a->centerDragUndo = true;
                        }
                        center->offsetX = a->dragCenterStartX + dx;
                        center->offsetY = a->dragCenterStartY + dy;
                        a->doc.Touch();
                        Relayout(*a);
                    }
                }
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                return 0;
            }
            if (a->dragMode == 2 || a->dragMode == 3) {
                int dx = pt.x - a->dragAnchor.x, dy = pt.y - a->dragAnchor.y;
                if (a->dragMode == 2 && (dx * dx + dy * dy) > 25) {
                    a->dragMode = 3;
                    a->dragMoved = true;
                }
                if (a->dragMode == 3) {
                    Node* dragged = a->doc.NodeById(a->dragNodeId);
                    if (dragged && dragged->parent) {
                        float s = a->scale * a->dpi;
                        float wx = (float)dx / s;
                        float wy = (float)dy / s;
                        if (std::fabs(wx) > 0.01f || std::fabs(wy) > 0.01f) {
                            if (!a->nodeDragUndo) {
                                BeginUndo(*a, L"移动节点");
                                a->nodeDragUndo = true;
                            }
                            dragged->offsetX = a->dragNodeStartX + wx;
                            dragged->offsetY = a->dragNodeStartY + wy;
                            a->doc.Touch();
                            Relayout(*a);
                        }
                    }
                    Node* target = HitTestNode(*a, PointF((float)pt.x, (float)pt.y));
                    int newDrop = 0;
                    if (dragged && target && target != dragged && !dragged->IsAncestorOf(target)) {
                        newDrop = target->id;
                    }
                    if (newDrop != a->dropId) {
                        a->dropId = newDrop;
                        Invalidate(*a);
                    }
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                }
                return 0;
            }
            if (a->dragMode == 4) {
                MinimapGeom m = ComputeMinimap(*a);
                if (m.visible) {
                    PointF world = m.MiniToWorld(PointF((float)pt.x, (float)pt.y));
                    Chrome c = ComputeChrome(*a);
                    float s = a->scale * a->dpi;
                    a->offX = c.canvas.X + c.canvas.Width / 2 - world.X * s;
                    a->offY = c.canvas.Y + c.canvas.Height / 2 - world.Y * s;
                    Invalidate(*a);
                }
                return 0;
            }

            Chrome c = ComputeChrome(*a);
            int btn = HitButton(c, PointF((float)pt.x, (float)pt.y));
            if (btn != a->hoverButton) {
                a->hoverButton = btn;
                a->hoverButtonSince = GetTickCount64();
                if (btn >= 0 && c.buttons[(size_t)btn].enabled) {
                    SetTimer(hwnd, kTimerTip, 600, nullptr);
                } else {
                    KillTimer(hwnd, kTimerTip);
                }
                Invalidate(*a);
            }

            int hover = 0;
            Node* n = HitTestNode(*a, PointF((float)pt.x, (float)pt.y));
            if (n) hover = n->id;
            if (hover != a->hoverId) {
                a->hoverId = hover;
                Invalidate(*a);
            }

            int hoverLink = 0;
            if (!a->linkMode) {
                if (Link* l = HitTestLink(*a, PointF((float)pt.x, (float)pt.y))) hoverLink = l->id;
            }
            if (hoverLink != a->hoverLinkId) {
                a->hoverLinkId = hoverLink;
                Invalidate(*a);
            }

            int hoverHandle = 0;
            if (!a->linkMode && a->selectedLinkId) {
                int handleLinkId = 0;
                hoverHandle = HitTestLinkHandle(*a, PointF((float)pt.x, (float)pt.y), &handleLinkId);
            }
            if (hoverHandle != a->hoverLinkHandle) {
                a->hoverLinkHandle = hoverHandle;
                Invalidate(*a);
            }

            int hoverEdge = 0;
            if (!a->linkMode && a->selectedLinkId == 0 && a->selectedId) {
                int edgeChildId = 0;
                hoverEdge = HitTestEdgeHandle(*a, PointF((float)pt.x, (float)pt.y), &edgeChildId);
            }
            if (hoverEdge != a->hoverEdgeHandle) {
                a->hoverEdgeHandle = hoverEdge;
                Invalidate(*a);
            }

            if (btn >= 0) SetCursor(LoadCursorW(nullptr, IDC_HAND));
            else if (a->linkMode) SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            else if (hoverHandle) SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            else if (hoverEdge) SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            else if (hoverLink) SetCursor(LoadCursorW(nullptr, IDC_HAND));
            else if (n) SetCursor(LoadCursorW(nullptr, n->parent ? IDC_HAND : IDC_SIZEALL));
            else SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return 0;
        }

        case WM_MOUSELEAVE:
            a->trackLeave = false;
            a->hoverId = 0;
            a->hoverLinkId = 0;
            a->hoverLinkHandle = 0;
            a->hoverEdgeHandle = 0;
            a->hoverButton = -1;
            KillTimer(hwnd, kTimerTip);
            Invalidate(*a);
            return 0;

        case WM_LBUTTONDOWN: {
            SetFocus(hwnd);
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            PointF p((float)pt.x, (float)pt.y);

            if (a->showShortcuts) {
                RectF card = ShortcutsCard(*a);
                RectF closeR(card.X + card.Width - 56 * a->dpi, card.Y + 16 * a->dpi, 40 * a->dpi, 40 * a->dpi);
                if (closeR.Contains(p) || !card.Contains(p)) {
                    a->showShortcuts = false;
                    SyncChildVisibility(*a);
                    Invalidate(*a);
                }
                return 0;
            }

            if (a->showHistory) {
                HistUi h = ComputeHistory(*a);
                if (h.closeBtn.Contains(p)) {
                    ShowHistoryPanel(*a, false);
                    return 0;
                }
                if (!h.panel.Contains(p)) {
                    ShowHistoryPanel(*a, false);
                    return 0;
                }
                if (h.saveBtn.Contains(p)) {
                    SaveSnapshot(*a);
                    return 0;
                }
                if (h.recoveryBtn.Contains(p)) {
                    RestoreRecovery(*a);
                    return 0;
                }
                for (const auto& r : h.rows) {
                    if (r.restore.Contains(p)) {
                        RestoreVersion(*a, r.index);
                        return 0;
                    }
                    if (r.del.Contains(p)) {
                        DeleteVersion(*a, r.index);
                        return 0;
                    }
                    if (r.row.Contains(p)) {
                        // 单击整行也用于恢复提示
                        SetToast(*a, L"点击「恢复」载入该版本");
                        return 0;
                    }
                }
                return 0;
            }

            Chrome c = ComputeChrome(*a);
            int btn = HitButton(c, p);
            if (btn >= 0) {
                const Button& b = c.buttons[(size_t)btn];
                if (b.enabled) {
                    if (b.cmd == Cmd::AddLevelMenu) {
                        POINT sp{(LONG)b.rect.X, (LONG)(b.rect.Y + b.rect.Height + 2)};
                        ClientToScreen(hwnd, &sp);
                        ShowAddLevelMenu(*a, sp);
                    } else if (b.cmd == Cmd::Extensions) {
                        POINT sp{(LONG)b.rect.X, (LONG)(b.rect.Y + b.rect.Height + 2)};
                        ClientToScreen(hwnd, &sp);
                        ExtensionHost_ShowMenu(*a, sp);
                    } else {
                        Command(*a, b.cmd);
                    }
                }
                return 0;
            }
            if (c.searchBox.Contains(p)) {
                FocusSearch(*a);
                return 0;
            }

            CommitEdit(*a, false);
            c = ComputeChrome(*a);

            if (a->showMinimap) {
                MinimapGeom m = ComputeMinimap(*a);
                if (m.visible && m.panel.Contains(p)) {
                    SetCapture(hwnd);
                    a->dragMode = 4;
                    PointF world = m.MiniToWorld(p);
                    RectF b = a->layout.bounds;
                    world.X = std::clamp(world.X, b.X - 30, b.X + b.Width + 30);
                    world.Y = std::clamp(world.Y, b.Y - 30, b.Y + b.Height + 30);
                    float s = a->scale * a->dpi;
                    a->offX = c.canvas.X + c.canvas.Width / 2 - world.X * s;
                    a->offY = c.canvas.Y + c.canvas.Height / 2 - world.Y * s;
                    Invalidate(*a);
                    return 0;
                }
            }

            if (a->linkMode) {
                Node* target = HitTestNode(*a, p);
                HandleLinkClick(*a, target);
                return 0;
            }

            int handleLinkId = 0;
            int handle = HitTestLinkHandle(*a, p, &handleLinkId);
            if (handle) {
                Link* link = a->doc.LinkById(handleLinkId);
                if (link) {
                    BeginUndo(*a, L"调整连线曲度");
                    if (!link->customCurve) {
                        LinkGeom gm = ComputeLinkGeom(*a, *link, a->dpi);
                        View v = MakeView(*a);
                        PointF p0 = v.Inv(gm.p0);
                        PointF p1 = v.Inv(gm.p1);
                        PointF c1 = v.Inv(gm.c1);
                        PointF c2 = v.Inv(gm.c2);
                        link->t1x = c1.X - p0.X;
                        link->t1y = c1.Y - p0.Y;
                        link->t2x = c2.X - p1.X;
                        link->t2y = c2.Y - p1.Y;
                        link->customCurve = true;
                        a->doc.Touch();
                    }
                    a->dragMode = 6;
                    a->dragLinkId = link->id;
                    a->dragLinkHandle = handle;
                    a->dragAnchor = pt;
                    SetCapture(hwnd);
                    a->statusHint = L"拖动控制点调整连线曲度 · 双击控制点可重置";
                    Invalidate(*a);
                    return 0;
                }
            }

            if (Link* link = HitTestLink(*a, p)) {
                a->selectedLinkId = link->id;
                a->selectedId = 0;
                a->dragMode = 7;
                a->dragLinkId = link->id;
                a->dragMoved = false;
                a->dragAnchor = pt;
                LinkGeom gm = ComputeLinkGeom(*a, *link, a->dpi);
                a->dragLinkHandle = NearestCurveT(gm, p) < 0.5f ? 1 : 2;
                SetCapture(hwnd);
                a->statusHint = L"拖动曲线或两端圆点调整曲度 · 双击圆点可重置";
                Invalidate(*a);
                return 0;
            }

            int edgeChildId = 0;
            int edgeHandle = HitTestEdgeHandle(*a, p, &edgeChildId);
            if (edgeHandle) {
                Node* child = a->doc.NodeById(edgeChildId);
                if (child && child->parent) {
                    BeginUndo(*a, L"调整分支连线曲度");
                    if (!child->customEdge) {
                        EdgeGeom eg = ComputeEdgeGeom(*a, child, a->dpi);
                        View v = MakeView(*a);
                        PointF p0 = v.Inv(eg.p0);
                        PointF p1 = v.Inv(eg.p1);
                        PointF c1 = v.Inv(eg.c1);
                        PointF c2 = v.Inv(eg.c2);
                        child->e1x = c1.X - p0.X;
                        child->e1y = c1.Y - p0.Y;
                        child->e2x = c2.X - p1.X;
                        child->e2y = c2.Y - p1.Y;
                        child->customEdge = true;
                        a->doc.Touch();
                    }
                    a->dragMode = 8;
                    a->dragEdgeChildId = child->id;
                    a->dragEdgeHandle = edgeHandle;
                    a->dragAnchor = pt;
                    SetCapture(hwnd);
                    a->statusHint = L"拖动圆点调整上下级连线曲度 · 双击圆点可重置";
                    Invalidate(*a);
                    return 0;
                }
            }

            if (Node* badge = HitTestBadge(*a, p)) {
                ToggleCollapse(*a, badge);
                return 0;
            }

            if (Node* n = HitTestNode(*a, p)) {
                a->selectedId = n->id;
                a->selectedLinkId = 0;
                if (n->parent) {          // 普通节点：拖动可自由摆放，落到别的节点上则改父级
                    a->dragMode = 2;
                    a->dragNodeId = n->id;
                    a->dragMoved = false;
                    a->dragAnchor = pt;
                    a->dragOffX = a->offX;
                    a->dragOffY = a->offY;
                    a->dragNodeStartX = n->offsetX;
                    a->dragNodeStartY = n->offsetY;
                    a->nodeDragUndo = false;
                    SetCapture(hwnd);
                } else {                  // 中心主题：拖动整体摆放
                    a->dragMode = 5;
                    a->dragNodeId = n->id;
                    a->dragAnchor = pt;
                    a->dragCenterStartX = n->offsetX;
                    a->dragCenterStartY = n->offsetY;
                    a->centerDragUndo = false;
                    SetCapture(hwnd);
                }
                Invalidate(*a);
                return 0;
            }

            float edgeT = 0.5f;
            if (Node* edgeChild = HitTestTreeEdge(*a, p, &edgeT)) {
                a->selectedId = edgeChild->id;
                a->selectedLinkId = 0;
                a->dragMode = 9;
                a->dragEdgeChildId = edgeChild->id;
                a->dragEdgeHandle = edgeT < 0.5f ? 1 : 2;
                a->dragMoved = false;
                a->dragAnchor = pt;
                SetCapture(hwnd);
                a->statusHint = L"拖动曲线或圆点调整上下级连线曲度";
                Invalidate(*a);
                return 0;
            }

            a->selectedId = 0;
            a->selectedLinkId = 0;
            a->dragMode = 1;
            a->dragAnchor = pt;
            a->dragOffX = a->offX;
            a->dragOffY = a->offY;
            SetCapture(hwnd);
            Invalidate(*a);
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            PointF p((float)pt.x, (float)pt.y);
            if (a->showHistory || a->showShortcuts) return 0;
            if (a->linkMode) return 0;
            Chrome c = ComputeChrome(*a);
            if (!c.canvas.Contains(p)) return 0;
            int handleLinkId = 0;
            if (HitTestLinkHandle(*a, p, &handleLinkId)) {
                if (Link* l = a->doc.LinkById(handleLinkId)) ResetLinkCurve(*a, l);
                return 0;
            }
            int edgeChildId = 0;
            if (HitTestEdgeHandle(*a, p, &edgeChildId)) {
                if (Node* c = a->doc.NodeById(edgeChildId)) ResetEdgeCurve(*a, c);
                return 0;
            }
            if (Link* link = HitTestLink(*a, p)) {
                a->selectedLinkId = link->id;
                a->selectedId = 0;
                a->dragMode = 0;
                StartEditLink(*a, link);
            } else if (Node* n = HitTestNode(*a, p)) {
                a->selectedId = n->id;
                a->selectedLinkId = 0;
                a->dragMode = 0;
                StartEdit(*a, n, false);
            } else {
                a->selectedLinkId = 0;
                Node* nearest = HitTestNearestNode(*a, p);
                if (nearest) {
                    a->selectedId = nearest->id;
                    AddChildNode(*a);
                    SetToast(*a, L"已添加到最近节点「" + Ellipsize(nearest->text, 12) + L"」下");
                } else {
                    AddChildNode(*a);
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (a->dragMode == 8 || a->dragMode == 9) {
                if (a->dragMode == 8 || a->dragMoved) SetToast(*a, L"已调整上下级连线曲度 · Ctrl+Z 撤销");
                a->dragMode = 0;
                a->dragEdgeHandle = 0;
                a->dragEdgeChildId = 0;
                a->dragMoved = false;
                ReleaseCapture();
                Invalidate(*a);
                return 0;
            }
            if (a->dragMode == 7) {
                if (a->dragMoved) SetToast(*a, L"已调整连线曲度 · Ctrl+Z 撤销");
                a->dragMode = 0;
                a->dragLinkHandle = 0;
                a->dragLinkId = 0;
                a->dragMoved = false;
                ReleaseCapture();
                Invalidate(*a);
                return 0;
            }
            if (a->dragMode == 6) {
                SetToast(*a, L"已调整连线曲度 · 双击手柄或右键可重置");
                a->dragMode = 0;
                a->dragLinkHandle = 0;
                a->dragLinkId = 0;
                a->hoverLinkHandle = 0;
                ReleaseCapture();
                Invalidate(*a);
                return 0;
            }
            if (a->dragMode == 5) {
                if (a->centerDragUndo) SetToast(*a, L"已移动中心主题 · Ctrl+Z 撤销");
                a->centerDragUndo = false;
                a->dragMode = 0;
                a->dragNodeId = 0;
                ReleaseCapture();
                Invalidate(*a);
                return 0;
            }
            if (a->dragMode == 3) {
                Node* dragged = a->doc.NodeById(a->dragNodeId);
                Node* target = a->dropId ? a->doc.NodeById(a->dropId) : nullptr;
                bool reparent = dragged && dragged->parent && target && target != dragged && target != dragged->parent &&
                                !dragged->IsAncestorOf(target);
                if (reparent) {
                    if (!a->nodeDragUndo) {
                        BeginUndo(*a, L"移动节点");
                        a->nodeDragUndo = true;
                    }
                    // 改父级时撤销拖动预览偏移，交给自动布局重新摆放
                    dragged->offsetX = a->dragNodeStartX;
                    dragged->offsetY = a->dragNodeStartY;
                    if (a->doc.Reparent(dragged, target)) {
                        if (target->collapsed) target->collapsed = false;
                        Relayout(*a);
                        a->selectedId = dragged->id;
                        SetToast(*a, L"已移动到「" + Ellipsize(target->text, 12) + L"」下");
                    } else {
                        Relayout(*a);
                    }
                } else if (dragged) {
                    bool moved = std::fabs(dragged->offsetX - a->dragNodeStartX) > 0.5f ||
                                 std::fabs(dragged->offsetY - a->dragNodeStartY) > 0.5f;
                    if (target == dragged->parent) {
                        // 落回原父节点：取消本次移动
                        dragged->offsetX = a->dragNodeStartX;
                        dragged->offsetY = a->dragNodeStartY;
                        Relayout(*a);
                    } else if (moved) {
                        SetToast(*a, L"已移动节点 · Ctrl+Z 撤销");
                    }
                }
                a->dropId = 0;
                a->nodeDragUndo = false;
            }
            if (a->dragMode != 0) {
                a->dragMode = 0;
                a->dragNodeId = 0;
                ReleaseCapture();
                Invalidate(*a);
            }
            a->dragMoved = false;
            return 0;
        }

        case WM_MBUTTONDOWN: {
            SetFocus(hwnd);
            a->dragMode = 1;
            a->dragAnchor = POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            a->dragOffX = a->offX;
            a->dragOffY = a->offY;
            SetCapture(hwnd);
            return 0;
        }

        case WM_MBUTTONUP:
            if (a->dragMode == 1) {
                a->dragMode = 0;
                ReleaseCapture();
            }
            return 0;

        case WM_RBUTTONUP: {
            if (a->dragMoved) {
                a->dragMoved = false;
                return 0;
            }
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            PointF p((float)pt.x, (float)pt.y);
            if (a->showHistory || a->showShortcuts) return 0;
            Chrome c = ComputeChrome(*a);
            if (!c.canvas.Contains(p)) return 0;

            CommitEdit(*a, false);
            POINT screen = pt;
            ClientToScreen(hwnd, &screen);
            if (Link* link = HitTestLink(*a, p)) {
                a->selectedLinkId = link->id;
                a->selectedId = 0;
                ShowLinkMenu(*a, screen);
            } else if (Node* n = HitTestNode(*a, p)) {
                a->selectedId = n->id;
                a->selectedLinkId = 0;
                ShowContextMenu(*a, screen);
            } else {
                a->selectedId = 0;
                a->selectedLinkId = 0;
                ShowCanvasMenu(*a, screen);
            }
            Invalidate(*a);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            if (a->showHistory) {
                HistUi h = ComputeHistory(*a);
                if (h.panel.Contains(PointF((float)pt.x, (float)pt.y))) {
                    float rowH = 62 * a->dpi;
                    float total = rowH * (float)a->versionList.size();
                    float maxScroll = std::max(0.0f, total - h.list.Height);
                    a->historyScroll = std::clamp(a->historyScroll - delta / 120.0f * 52 * a->dpi, 0.0f, maxScroll);
                    Invalidate(*a);
                    return 0;
                }
            }
            if (a->showShortcuts) return 0;

            if (CtrlDown()) {
                CommitEdit(*a, false);
                PointF p((float)pt.x, (float)pt.y);
                float factor = std::pow(1.12f, delta / 120.0f);
                ZoomAt(*a, p, a->scale * factor, false);
            } else {
                CommitEdit(*a, false);
                UINT keys = GET_KEYSTATE_WPARAM(wParam);
                if (keys & MK_SHIFT) a->offX += delta / 120.0f * 64 * a->dpi;
                else a->offY += delta / 120.0f * 64 * a->dpi;
                a->animating = false;
                Invalidate(*a);
            }
            return 0;
        }

        case MM_EXTENSION_WM_DISPATCH:
            // CHANGED 合并派发 + post_to_ui 队列（扩展宿主投递，等价于下一 UI 队列轮次）
            ExtensionHost_Pump(*a);
            return 0;

        case WM_KEYDOWN: {
            bool ctrl = CtrlDown();
            bool shift = ShiftDown();
            // 扩展快捷键优先匹配：与内置保留键不冲突（注册时已拒绝），且仅主窗有焦点、
            // 无覆盖层/内联编辑、非自动重复、Alt/Win 未按下时生效；禁用项不消费按键。
            if (!a->showHistory && !a->showShortcuts && !a->editingId && !a->editingLinkId &&
                (lParam & (1LL << 30)) == 0 && GetFocus() == hwnd && !AltDown() &&
                !(GetKeyState(VK_LWIN) & 0x8000) && !(GetKeyState(VK_RWIN) & 0x8000) &&
                ExtensionHost_TryShortcut(*a, (int)wParam, ctrl, shift)) {
                return 0;
            }
            switch (wParam) {
                case VK_F1:
                    Command(*a, Cmd::Shortcuts);
                    return 0;
                case VK_F2:
                    Command(*a, Cmd::EditNode);
                    return 0;
                case VK_F3:
                    if (!a->search.empty()) SearchStep(*a, shift ? -1 : 1);
                    return 0;
                case VK_ESCAPE:
                    if (a->showShortcuts) {
                        a->showShortcuts = false;
                    } else if (a->showHistory) {
                        ShowHistoryPanel(*a, false);
                    } else if (a->linkMode) {
                        a->linkMode = false;
                        a->linkSourceId = 0;
                        a->statusHint.clear();
                        SetToast(*a, L"已退出连线模式");
                    } else if (a->selectedLinkId) {
                        a->selectedLinkId = 0;
                        a->statusHint.clear();
                    } else if (!a->search.empty()) {
                        ClearSearch(*a);
                    }
                    SyncChildVisibility(*a);
                    Invalidate(*a);
                    return 0;
                case VK_TAB:
                    Command(*a, Cmd::AddChild);
                    return 0;
                case VK_RETURN:
                    if (ctrl) {
                        POINT sp{0, 0};
                        if (Node* n = a->doc.NodeById(a->selectedId)) {
                            View v = MakeView(*a);
                            PointF p = v.Pt(n->Center());
                            sp = POINT{(LONG)p.X, (LONG)p.Y};
                            ClientToScreen(hwnd, &sp);
                        } else {
                            GetCursorPos(&sp);
                        }
                        ShowAddLevelMenu(*a, sp);
                    } else {
                        Command(*a, Cmd::AddSibling);
                    }
                    return 0;
                case VK_DELETE:
                case VK_BACK:
                    Command(*a, Cmd::DeleteNode);
                    return 0;
                case VK_SPACE:
                    Command(*a, Cmd::CollapseNode);
                    return 0;
                case VK_LEFT:
                case VK_RIGHT:
                case VK_UP:
                case VK_DOWN:
                    if (ctrl && shift && (wParam == VK_LEFT || wParam == VK_RIGHT)) {
                        Command(*a, wParam == VK_LEFT ? Cmd::Promote : Cmd::Demote);
                    } else if (ctrl && (wParam == VK_UP || wParam == VK_DOWN)) {
                        Command(*a, wParam == VK_UP ? Cmd::MoveUp : Cmd::MoveDown);
                    } else {
                        Navigate(*a, (int)wParam);
                    }
                    return 0;
                case VK_HOME:
                    Navigate(*a, VK_HOME);
                    return 0;
                default: break;
            }

            if (!ctrl && !shift && wParam == 'L') {
                Command(*a, Cmd::LinkMode);
                return 0;
            }

            if (ctrl) {
                switch (wParam) {
                    case 'N': Command(*a, shift ? Cmd::AddCenter : Cmd::New); return 0;
                    case 'O': Command(*a, Cmd::Open); return 0;
                    case 'S': Command(*a, shift ? Cmd::SaveAs : Cmd::Save); return 0;
                    case 'E': Command(*a, shift ? Cmd::ExportClipboard : Cmd::ExportPng); return 0;
                    case 'I':
                        if (shift) Command(*a, Cmd::ImportImage);
                        return 0;
                    case 'Z': Command(*a, shift ? Cmd::Redo : Cmd::Undo); return 0;
                    case 'Y': Command(*a, Cmd::Redo); return 0;
                    case 'C': Command(*a, shift ? Cmd::ColorCycle : Cmd::Copy); return 0;
                    case 'V': Command(*a, Cmd::Paste); return 0;
                    case 'D': Command(*a, Cmd::Duplicate); return 0;
                    case 'F': Command(*a, Cmd::FocusSearch); return 0;
                    case 'H': Command(*a, Cmd::History); return 0;
                    case 'M': Command(*a, shift ? Cmd::MakeCenter : Cmd::ToggleMinimap); return 0;
                    case 'L': Command(*a, Cmd::Center); return 0;
                    case '0': Command(*a, Cmd::ZoomFit); return 0;
                    case '1': Command(*a, Cmd::ZoomReset); return 0;
                    case VK_OEM_PLUS:
                    case VK_ADD: Command(*a, Cmd::ZoomIn); return 0;
                    case VK_OEM_MINUS:
                    case VK_SUBTRACT: Command(*a, Cmd::ZoomOut); return 0;
                    default: break;
                }
            }
            return 0;
        }

        case WM_TIMER: {
            if (wParam == kTimerTick) {
                if (a->animating) StepAnimation(*a);
                if (!a->toast.empty()) {
                    ULONGLONG now = GetTickCount64();
                    if (now >= a->toastEnd) {
                        a->toast.clear();
                        Invalidate(*a);
                    } else if (now - a->toastStart < 200 || a->toastEnd - now < 320) {
                        Invalidate(*a);
                    }
                }
            } else if (wParam == kTimerAuto) {
                if (a->doc.dirty && NowMs() - a->lastAutosave > 45000) {
                    if (a->versions.WriteRecovery(a->doc)) {
                        a->lastAutosave = NowMs();
                        a->hasRecovery = true;
                    }
                }
            } else if (wParam == kTimerTip) {
                KillTimer(hwnd, kTimerTip);
                Invalidate(*a);
            }
            return 0;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == kIdSearch && code == EN_CHANGE && !a->suppressSearch) {
                std::wstring text = WindowText(a->searchEdit);
                if (text != a->search) {
                    a->search = text;
                    PositionEditors(*a);
                    UpdateSearch(*a, false);
                }
                return 0;
            }
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)wParam;
            HWND ctl = (HWND)lParam;
            SetTextColor(dc, RGB(30, 36, 50));
            if (GetDlgCtrlID(ctl) == kIdSearch) {
                SetBkColor(dc, RGB(245, 247, 252));
                return (LRESULT)g_searchBrush;
            }
            SetBkColor(dc, RGB(255, 255, 255));
            return (LRESULT)g_nodeBrush;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                return TRUE;
            }
            break;

        case WM_DROPFILES: {
            HDROP drop = (HDROP)wParam;
            wchar_t path[MAX_PATH * 2] = {};
            if (DragQueryFileW(drop, 0, path, MAX_PATH * 2) > 0) {
                std::wstring p = path;
                std::wstring lower = ToLower(p);
                if (ImageApi_IsSupportedFile(p)) {
                    ImportImageFromPath(*a, p);
                } else if (lower.size() > 5 && lower.substr(lower.size() - 5) == L".json") {
                    if (ConfirmDiscard(*a)) LoadFile(*a, p);
                } else {
                    SetToast(*a, L"只支持拖入 .json 导图或 PNG/JPEG/SVG 图片");
                }
            }
            DragFinish(drop);
            return 0;
        }

        case WM_CLOSE:
            if (!ConfirmDiscard(*a)) return 0;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace mm
