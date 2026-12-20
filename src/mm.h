// ============================================================================
//  MindMapC.E.V. —— Windows 原生思维导图编辑器
//  技术栈：C++20 / Win32 / GDI+（无第三方依赖）
//  模块：JSON、文档模型、自动布局、撤销栈、历史版本库、渲染、交互
// ============================================================================
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mm {

using Gdiplus::Color;
using Gdiplus::PointF;
using Gdiplus::RectF;

// ===========================================================================
//  通用工具
// ===========================================================================
std::string   Narrow(const std::wstring& s);
std::wstring  Widen(const std::string& s);
std::wstring  Trim(const std::wstring& s);
std::wstring  ToLower(std::wstring s);
bool          IEquals(const std::wstring& a, const std::wstring& b);
bool          IContains(const std::wstring& hay, const std::wstring& needle, int* pos = nullptr);
std::wstring  Ellipsize(const std::wstring& s, int maxChars);
long long     NowMs();
std::wstring  FormatStamp(long long ms);      // 2026-11-19 21:45
std::wstring  FormatClock(long long ms);      // 21:45:08
std::wstring  FormatRelTime(long long ms);    // 刚刚 / 3 分钟前 / 今天 14:32
std::wstring  FileStem(const std::wstring& path);
std::wstring  FileName(const std::wstring& path);
std::wstring  DirName(const std::wstring& path);
std::wstring  JoinPath(const std::wstring& a, const std::wstring& b);
std::wstring  AbsolutePath(const std::wstring& path);
bool          ReadTextFile(const std::wstring& path, std::wstring& out, std::wstring* err);
bool          WriteTextFile(const std::wstring& path, const std::wstring& text, std::wstring* err);
bool          EnsureDir(const std::wstring& path);
std::vector<std::wstring> ListFiles(const std::wstring& dir, const wchar_t* pattern);
bool          FileExists(const std::wstring& path);
std::wstring  AppDataDir();                   // %LOCALAPPDATA%\MindMapBuilder
uint64_t      Fnv1a(const std::wstring& s);
std::wstring  ColorToHex(const Color& c);

// ===========================================================================
//  JSON（极简实现：对象 / 数组 / 字符串 / 数字 / 布尔 / null）
// ===========================================================================
struct Json {
    enum Type { Null, Bool, Num, Str, Arr, Obj };

    Type type = Null;
    bool b = false;
    double num = 0.0;
    std::wstring str;
    std::vector<Json> arr;
    std::vector<std::pair<std::wstring, Json>> obj;

    static Json Object();
    static Json Array();
    static Json String(const std::wstring& v);
    static Json Number(double v);
    static Json Boolean(bool v);

    bool IsObj() const { return type == Obj; }
    bool IsArr() const { return type == Arr; }
    bool IsStr() const { return type == Str; }

    const Json* Get(const std::wstring& key) const;
    Json& Put(const std::wstring& key, Json value);
    std::wstring StrOr(const std::wstring& key, const std::wstring& def = L"") const;
    double NumOr(const std::wstring& key, double def = 0.0) const;
    bool BoolOr(const std::wstring& key, bool def = false) const;
};

std::wstring JsonDump(const Json& v, bool pretty);
bool         JsonRead(const std::wstring& text, Json& out, std::wstring* err);

// ===========================================================================
//  文档模型
// ===========================================================================
struct Node {
    int id = 0;
    std::wstring text;
    bool collapsed = false;
    int color = 0;                    // 分支配色索引
    Node* parent = nullptr;
    std::vector<std::unique_ptr<Node>> children;

    // ---- 布局缓存（世界坐标，逻辑像素）----
    float x = 0, y = 0, w = 0, h = 0;
    float contentH = 0;               // 子树纵向占用
    float offsetX = 0, offsetY = 0;   // 手动拖动偏移（任意节点；子树一起移动）
    // 与父节点之间的分支连线曲度（相对两端锚点的控制点偏移）
    bool customEdge = false;
    float e1x = 0, e1y = 0;
    float e2x = 0, e2y = 0;
    // 导入图片节点（PNG/JPEG/SVG 统一内嵌为 PNG Base64；由 image_api 管理）
    std::wstring imageBase64;
    std::wstring imageName;
    std::wstring imageFormat;          // 来源格式：png / jpeg / svg
    int imageW = 0, imageH = 0;        // 图片像素尺寸
    float imageDispW = 0, imageDispH = 0;  // 布局缓存的显示尺寸
    bool HasImage() const { return !imageBase64.empty(); }
    int depth = 0;
    bool leftSide = false;            // 位于根节点左侧

    int ChildCount() const { return (int)children.size(); }
    Node* ChildAt(int i) const;
    Node* AddChild(std::unique_ptr<Node> c);
    std::unique_ptr<Node> TakeChild(Node* c);
    bool IsAncestorOf(const Node* n) const;
    RectF Rect() const { return RectF(x, y, w, h); }
    PointF Center() const { return PointF(x + w / 2, y + h / 2); }
};

// 节点之间的自由连线：可跨分支、可带备注
struct Link {
    int id = 0;
    int from = 0;
    int to = 0;
    std::wstring label;
    int color = 0;
    // 手动曲度：两个控制点相对各自端点的偏移（世界坐标）
    bool customCurve = false;
    float t1x = 0, t1y = 0;
    float t2x = 0, t2y = 0;
};

struct Document {
    std::wstring title = L"思维导图";
    std::wstring path;                 // 为空表示未保存
    std::vector<std::unique_ptr<Node>> centers;   // 多个中心主题
    std::vector<Link> links;                       // 任意节点之间的箭头
    int nextId = 2;
    int nextLinkId = 1;
    bool dirty = false;
    std::wstring createdAt;
    std::wstring updatedAt;

    // 保存时记录视图，打开时恢复
    float viewScale = 1.0f;
    float viewX = 0.0f, viewY = 0.0f;

    Document();
    Node* Root() const { return centers.empty() ? nullptr : centers.front().get(); }
    int   CenterCount() const { return (int)centers.size(); }
    bool  IsCenter(const Node* n) const { return n != nullptr && n->parent == nullptr; }

    Node* NodeById(int id) const;
    Node* AddChild(Node* parent, const std::wstring& text);
    Node* AddCenter(const std::wstring& text);
    Node* AddSibling(Node* node, const std::wstring& text);
    bool  Erase(Node* node);                       // 至少保留一个中心主题
    bool  Reparent(Node* node, Node* newParent);   // 拖动改父级，自动防环
    bool  Promote(Node* node);                     // 升级一级（挂到祖父下，紧跟父节点）
    bool  Demote(Node* node);                      // 降级一级（挂到上一个同级节点下）
    bool  MakeCenter(Node* node);                  // 把普通节点提升为中心主题
    bool  ResetNodeOffset(Node* node);             // 清除任意节点的手动拖动偏移
    bool  ResetEdgeCurve(Node* node);              // 清除该节点与父节点连线的曲度
    bool  MoveAmongSiblings(Node* node, int delta);
    int   Count() const;

    Link* AddLink(int from, int to, const std::wstring& label = L"");
    Link* LinkById(int id);
    bool  EraseLink(int id);

    std::wstring ToJson(bool pretty = true) const;
    bool         FromJson(const std::wstring& text, std::wstring* err = nullptr);
    void         Touch();
};

// ===========================================================================
//  文本度量（布局与绘制共用同一套度量，保证换行一致）
// ===========================================================================
struct TextMetrics {
    virtual ~TextMetrics() {}
    virtual Gdiplus::SizeF Measure(const std::wstring& text, float fontSize, float maxWidth) = 0;
};

TextMetrics* CreateTextMetrics();
TextMetrics* CreateSimpleMetrics();   // 自测用的估算实现

// 节点视觉规格（逻辑像素）
inline float NodeFontSize(int depth) { return depth == 0 ? 21.0f : 15.0f; }
inline float NodePadX(int depth) { return depth == 0 ? 26.0f : 16.0f; }
inline float NodePadY(int depth) { return depth == 0 ? 18.0f : 11.0f; }
inline float NodeMaxTextW(int depth) { return depth == 0 ? 380.0f : 280.0f; }
inline float NodeRadius(int depth) { return depth == 0 ? 14.0f : 10.0f; }

// ===========================================================================
//  自动布局：左右双侧平衡分布 + 逐层堆叠
// ===========================================================================
struct Layout {
    static constexpr float HGap = 66.0f;
    static constexpr float VGap = 18.0f;

    RectF bounds;

    void Run(Document& doc, TextMetrics& tm);
};

// ===========================================================================
//  撤销 / 重做（快照式）
// ===========================================================================
struct UndoEntry {
    std::wstring label;
    std::wstring snapshot;
    int selectedId = 0;
};

struct UndoStack {
    std::vector<UndoEntry> undos;
    std::vector<UndoEntry> redos;
    static constexpr size_t kLimit = 150;

    void Record(const Document& doc, const std::wstring& label, int selectedId);
    bool Undo(Document& doc, int& selectedId, std::wstring* label);
    bool Redo(Document& doc, int& selectedId, std::wstring* label);
    bool CanUndo() const { return !undos.empty(); }
    bool CanRedo() const { return !redos.empty(); }
    std::wstring UndoLabel() const { return undos.empty() ? L"" : undos.back().label; }
    std::wstring RedoLabel() const { return redos.empty() ? L"" : redos.back().label; }
    void Clear() { undos.clear(); redos.clear(); }
};

// ===========================================================================
//  历史版本库
// ===========================================================================
struct VersionInfo {
    std::wstring file;
    std::wstring stamp;
    std::wstring label;
    long long ms = 0;
    int nodes = 0;
};

struct VersionStore {
    std::wstring baseDir;      // 根目录，默认 %LOCALAPPDATA%\MindMapBuilder
    std::wstring key;          // 文档标识

    VersionStore();
    void SetBaseDir(const std::wstring& dir) { baseDir = AbsolutePath(dir); }
    void Bind(const Document& doc);

    std::wstring Dir() const;
    std::wstring RecoveryFile() const;

    std::vector<VersionInfo> List() const;
    bool Save(const Document& doc, const std::wstring& label, VersionInfo* out = nullptr);
    bool Load(const VersionInfo& vi, Document& out) const;
    bool Erase(const VersionInfo& vi) const;

    bool WriteRecovery(const Document& doc) const;
    bool HasRecovery() const;
    bool ReadRecovery(Document& out) const;
    void ClearRecovery() const;
};

// ===========================================================================
//  主题
// ===========================================================================
struct Theme {
    Color bgTop, bgBottom, grid;
    Color header, headerLine, status, statusLine;
    Color card, cardBorder;
    Color text, textDim, textFaint;
    Color accent, accentDeep, accentSoft, accentText;
    Color shadow, danger, dangerSoft;
    Color nodeFill, nodeBorder, nodeText, nodeHint;
    Color searchHit, searchCur;
    Color branch[6];
};

Theme MakeTheme();

// ===========================================================================
//  视图变换
// ===========================================================================
struct View {
    float s = 1.0f;     // 世界 → 屏幕 缩放（含 DPI）
    float ox = 0.0f, oy = 0.0f;

    PointF Pt(PointF p) const { return PointF(p.X * s + ox, p.Y * s + oy); }
    PointF Inv(PointF p) const { return PointF((p.X - ox) / s, (p.Y - oy) / s); }
    float Len(float worldLen) const { return worldLen * s; }
};

inline RectF ScreenRectOf(const View& v, const RectF& r) {
    PointF tl = v.Pt(PointF(r.X, r.Y));
    return RectF(tl.X, tl.Y, r.Width * v.s, r.Height * v.s);
}

struct App;

// ===========================================================================
//  命令与界面骨架
// ===========================================================================
enum class Cmd : int {
    None = 0,
    New, Open, Save, SaveAs, ImportJson, ExportPng, ExportClipboard, ImportImage,
    Undo, Redo,
    ZoomIn, ZoomOut, ZoomFit, ZoomReset,
    ToggleMinimap, Center,
    History, Shortcuts,
    AddChild, AddSibling, AddLevelMenu, EditNode, DeleteNode, CollapseNode, Duplicate, Copy, Paste,
    MoveUp, MoveDown, Promote, Demote, ColorCycle,
    LinkMode, AddCenter, MakeCenter, EditLinkNote,
    CloseOverlay, VersionSave, VersionRecovery, FocusSearch,
    Extensions   // UI-only：工具栏「扩展」下拉入口（不映射内置命令 ID）
};

enum Icon {
    IcNew = 0, IcOpen, IcSave, IcExport, IcUndo, IcRedo, IcZoomIn, IcZoomOut, IcFit,
    IcMinimap, IcHistory, IcHelp, IcSearch, IcAddChild, IcAddSibling, IcEdit, IcDelete,
    IcCollapse, IcCenter, IcClose, IcDuplicate, IcCopy, IcPaste, IcLevels, IcLink, IcCenterPlus,
    IcImage
};

struct Button {
    Cmd cmd = Cmd::None;
    RectF rect;
    int icon = IcNew;
    std::wstring label;      // 可选文字（如 "100%"）
    std::wstring tip;
    bool enabled = true;
    bool toggled = false;
};

struct Chrome {
    RectF client, header, toolbar, canvas, status;
    RectF brandLogo, brandText, docChip, searchBox, searchEditRect;
    std::vector<Button> buttons;
    std::vector<RectF> dividers;      // 工具栏分组分隔线
    RectF minimap;
    bool minimapVisible = false;
    std::wstring docLabel;
};

struct HistRow {
    RectF row, restore, del;
    int index = 0;
};

struct HistUi {
    RectF panel, header, closeBtn, saveBtn, recoveryBtn, list, footer;
    std::vector<HistRow> rows;
    bool visible = false;
};

struct MinimapGeom {
    RectF panel, inner;
    RectF docBounds;
    float s = 1.0f;
    PointF ox;
    bool visible = false;

    PointF WorldToMini(PointF p) const { return PointF(p.X * s + ox.X, p.Y * s + ox.Y); }
    PointF MiniToWorld(PointF p) const { return PointF((p.X - ox.X) / s, (p.Y - ox.Y) / s); }
};

// ===========================================================================
//  应用状态
// ===========================================================================
struct App {
    HWND hwnd = nullptr;
    HINSTANCE inst = nullptr;
    float dpi = 1.0f;
    int cw = 0, ch = 0;

    Document doc;
    Theme theme;
    TextMetrics* tm = nullptr;
    Layout layout;
    UndoStack undo;
    VersionStore versions;
    std::vector<VersionInfo> versionList;
    bool versionListDirty = true;
    bool hasRecovery = false;

    // 视图
    float scale = 1.0f, offX = 0.0f, offY = 0.0f;
    bool animating = false;
    ULONGLONG animStart = 0;
    int animMs = 190;
    float animS0 = 1, animX0 = 0, animY0 = 0, animS1 = 1, animX1 = 0, animY1 = 0;

    // 选择 / 悬停
    int selectedId = 0;
    int selectedLinkId = 0;
    int hoverId = 0;
    int hoverLinkId = 0;
    int hoverButton = -1;
    ULONGLONG hoverButtonSince = 0;
    int dropId = 0;

    // 连线
    bool linkMode = false;
    int linkSourceId = 0;
    int editingLinkId = 0;
    int hoverLinkHandle = 0;   // 0 无 / 1 起点切线 / 2 终点切线
    int dragLinkHandle = 0;
    int dragLinkId = 0;
    int hoverEdgeHandle = 0;   // 父子分支连线手柄
    int dragEdgeHandle = 0;
    int dragEdgeChildId = 0;

    // 节点内联编辑
    HWND edit = nullptr;
    int editingId = 0;
    bool editIsNew = false;
    std::wstring editBefore;
    bool committingEdit = false;
    int editChainRootId = 0;   // “任意层级新建”创建的中间链根，取消时整条删除

    // 搜索
    HWND searchEdit = nullptr;
    std::wstring search;
    std::vector<int> matches;
    int matchIndex = -1;
    bool suppressSearch = false;

    // 拖拽
    int dragMode = 0;   // 0 无 / 1 平移 / 2 节点待定 / 3 节点拖动 / 4 小地图
    POINT dragAnchor{};
    float dragOffX = 0, dragOffY = 0;
    float dragCenterStartX = 0, dragCenterStartY = 0;
    float dragNodeStartX = 0, dragNodeStartY = 0;
    bool centerDragUndo = false;
    bool nodeDragUndo = false;
    int dragNodeId = 0;
    bool dragMoved = false;

    // 面板
    bool showHistory = false;
    bool showShortcuts = false;
    bool showMinimap = true;
    float historyScroll = 0;
    std::vector<HistRow> histRows;

    // Toast
    std::wstring toast;
    ULONGLONG toastStart = 0, toastEnd = 0;

    std::wstring statusHint;
    long long lastAutosave = 0;
    bool spaceHeld = false;
    std::wstring clipboardJson;

    // GDI 资源
    HDC backDC = nullptr;
    HBITMAP backBmp = nullptr;
    int backW = 0, backH = 0;
    HBRUSH whiteBrush = nullptr;
    HFONT editFont = nullptr;
    bool trackLeave = false;
};

// ---- 连线几何 ----
struct LinkGeom {
    bool visible = false;
    PointF p0, p1;      // 起点 / 终点（屏幕坐标）
    PointF c1, c2;      // 贝塞尔控制点
    PointF mid;         // 曲线中点
    PointF arrow;       // 箭头尖端（目标节点边框，避免被节点盖住）
    RectF label;        // 备注标签框
    int color = 0;
};

// 交互视图（内部使用 MakeView(app)）。
LinkGeom ComputeLinkGeom(const App& app, const Link& link, float uiScale);
// 显式视图：PNG 导出必须传入导出 View（s=2 + 平移），否则自由连线会错位到交互窗口坐标。
LinkGeom ComputeLinkGeom(const App& app, const Link& link, float uiScale, const View& view);
Link*    HitTestLink(const App& app, PointF screen);
int      HitTestLinkHandle(const App& app, PointF screen, int* linkId);
void     StartEditLink(App& app, Link* link);

struct EdgeGeom {
    bool visible = false;
    PointF p0, p1;
    PointF c1, c2;
    int color = 0;
};
EdgeGeom ComputeEdgeGeom(const App& app, const Node* child, float uiScale);
int      HitTestEdgeHandle(const App& app, PointF screen, int* childId);
Node*    HitTestTreeEdge(const App& app, PointF screen, float* tOut);

// ---- 生命周期 ----
void Initialize(App& app, HINSTANCE inst, HWND hwnd);
void Shutdown(App& app);
LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

// ---- 视图 ----
View   MakeView(const App& app);
PointF ToScreen(const App& app, PointF world);
PointF ToWorld(const App& app, PointF screen);
void   FitView(App& app, bool animate);
void   CenterOn(App& app, const RectF& worldRect, bool animate);
void   ZoomAt(App& app, PointF screenAnchor, float newScale, bool animate);
void   EnsureVisible(App& app, Node* node, bool animate);

// ---- 文档 ----
void Relayout(App& app);
void RenderTitle(App& app);
bool NewDocument(App& app);
bool OpenDocument(App& app);
bool LoadFile(App& app, const std::wstring& path);
bool ImportImageFromPath(App& app, const std::wstring& path);
bool SaveDocument(App& app, bool saveAs);
bool ExportPng(App& app, bool toClipboard);
void BeginUndo(App& app, const std::wstring& label);
void MarkDirty(App& app);
void UpdateTitle(App& app);

// ---- 交互 ----
Node* HitTestNode(const App& app, PointF screen);
Node* HitTestBadge(const App& app, PointF screen);
Node* HitTestNearestNode(const App& app, PointF screen);
void  SelectNode(App& app, int id, bool scroll);
void  StartEdit(App& app, Node* node, bool isNew);
void  CommitEdit(App& app, bool cancel);
void  AddNodeAtLevel(App& app, int level);
void  Command(App& app, Cmd cmd);
void  UpdateSearch(App& app, bool cycle);
void  SearchStep(App& app, int dir);
void  SetToast(App& app, const std::wstring& text, int ms = 2000);
void  FocusSearch(App& app);
void  ShowHistoryPanel(App& app, bool show);
void  RestoreVersion(App& app, int index);
void  SaveSnapshot(App& app);
void  DeleteVersion(App& app, int index);
void  UpdateVersionList(App& app);
void  SyncViewToDoc(App& app);
std::vector<int> SearchMatches(const Document& doc, const std::wstring& query);

// ---- 渲染 ----
void Paint(App& app, HDC hdc);
void DrawMap(Gdiplus::Graphics& g, const App& app, const View& view, const RectF& clip, bool exportMode);
Chrome ComputeChrome(const App& app);
MinimapGeom ComputeMinimap(const App& app);
HistUi ComputeHistory(const App& app);
RectF ShortcutsCard(const App& app);
int  HitButton(const Chrome& chrome, PointF pt);
PointF BadgeCenter(const Node* node);
bool SaveBitmapAsPng(Gdiplus::Bitmap& bmp, const std::wstring& path, std::wstring* err);
bool WritePngFile(App& app, const std::wstring& path, std::wstring* err);
bool CopyPngToClipboard(App& app, std::wstring* err);

}  // namespace mm
