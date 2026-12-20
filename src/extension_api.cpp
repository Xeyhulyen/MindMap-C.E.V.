// ============================================================================
//  MindMapC.E.V. 扩展宿主实现（Extension ABI 1.0，x64 / __cdecl / UTF-8 / UI 线程）
//  - 独立源文件：加载 DLL、校验 ABI、注册命令/快捷键/Hook、菜单、文档桥、隐式撤销事务；
//  - 公开契约见 extension_api.h；作者指南见 docs/extension-api.md；
//  - 本文件单独以 /EHa 编译，回调边界 catch(...) 捕获 C++ 异常并隔离模块。
//  - 无沙箱、无限权：扩展与宿主同权限；访问冲突/栈溢出等硬故障不保证恢复（见 README）。
// ============================================================================
#include "mm.h"
#include "extension_host.h"
#include "extension_api.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace mm {
namespace {

// ---------------------------------------------------------------------------
//  常量与限额
// ---------------------------------------------------------------------------
constexpr size_t kMaxModules = 32;
constexpr size_t kMaxCommands = 256;
constexpr size_t kMaxCommandsPerModule = 64;
constexpr size_t kMaxHooks = 256;
constexpr size_t kMaxHooksPerModule = 32;
constexpr size_t kMaxPosts = 4096;
constexpr size_t kMaxText = 64 * 1024;
constexpr size_t kMaxPath = 32 * 1024;
constexpr size_t kMaxJson = 64 * 1024 * 1024;
constexpr size_t kMaxTitle = 128;
constexpr size_t kMaxName = 128;
constexpr size_t kMaxVersion = 48;
constexpr size_t kMaxDescription = 512;
constexpr size_t kMaxShortcutText = 64;
constexpr size_t kMaxToast = 4096;
constexpr size_t kMaxLogMessage = 4000;
constexpr size_t kMaxCallbackDepth = 24;
constexpr UINT kMenuIdBase = 0x7000;
constexpr UINT kMenuIdLast = 0x70FF;

constexpr uint32_t kModCtrl = 1u << 0;
constexpr uint32_t kModShift = 1u << 1;

// ---------------------------------------------------------------------------
//  数据结构
// ---------------------------------------------------------------------------
struct Module;
struct CommandRec;
struct HookRec;

struct Module {
    HMODULE hmod = nullptr;
    std::wstring path;
    std::wstring dir;
    std::string id, name, version, description;
    MmExtModule desc{};
    MmExtHost host{};
    bool active = false;
    bool faulted = false;
    bool ready = false;
    int loadIndex = 0;
    int hookCount = 0;
    int commandCount = 0;
};

struct CommandRec {
    Module* mod = nullptr;
    std::string localId, canonical, title, shortcutText;
    uint32_t flags = 0;
    int vk = 0;
    uint32_t mods = 0;
    bool hasShortcut = false;
    MmExtCommandEnabledFn enabled = nullptr;
    MmExtCommandInvokeFn invoke = nullptr;
    void* userData = nullptr;
    int running = 0;
};

struct HookRec {
    Module* mod = nullptr;
    uint32_t hookId = 0;
    uint32_t priority = MM_EXT_PRIORITY_DEFAULT;
    uint64_t seq = 0;
    MmExtHookFn fn = nullptr;
    void* userData = nullptr;
};

struct PostRec {
    Module* mod = nullptr;
    MmExtPostedFn fn = nullptr;
    void* userData = nullptr;
};

enum class FrameKind { Activate, Deactivate, Enabled, HookRO, HookWrite, Invoke, Posted };

// 每个进入扩展代码的回调对应一个 CallFrame；作用域/隐式事务都挂在栈顶 frame 上。
struct CallFrame {
    FrameKind kind = FrameKind::Enabled;
    Module* mod = nullptr;
    uint32_t hookId = 0;
    bool allowSpecial = false;   // Invoke / Posted：首次写入前可 execute_command / doc_save / doc_import_json
    bool execUsed = false;
    bool saveUsed = false;
    bool importUsed = false;
    bool abortRequested = false;
    bool txStarted = false;
    bool pendingChanged = false;
    int entrySel = 0;
    int entryLink = 0;
    std::wstring undoLabel;      // doc_set_undo_label 设置（仅首次写前有效）
    std::wstring defaultLabel;   // 默认撤销标签
    // 首次写前快照（回滚用）。Document 只可移动，用 JSON 快照（与 UndoStack 同口径）。
    std::wstring savedDocJson;
    std::wstring savedPath;
    bool savedDirty = false;
    UndoStack savedUndo;
};

struct BuiltinCmd {
    Cmd cmd;
    const char* name;
    bool executable;
};

// 内置命令规范 ID：mm:<name>。Extensions 为纯 UI 入口，不映射。
const BuiltinCmd kBuiltins[] = {
    {Cmd::New, "file.new", true},
    {Cmd::Open, "file.open", true},
    {Cmd::Save, "file.save", true},
    {Cmd::SaveAs, "file.save-as", true},
    {Cmd::ImportJson, "file.import-json", true},
    {Cmd::ExportPng, "file.export-png", true},
    {Cmd::ExportClipboard, "file.export-clipboard", true},
    {Cmd::ImportImage, "file.import-image", true},
    {Cmd::Undo, "edit.undo", true},
    {Cmd::Redo, "edit.redo", true},
    {Cmd::ZoomIn, "view.zoom-in", true},
    {Cmd::ZoomOut, "view.zoom-out", true},
    {Cmd::ZoomFit, "view.zoom-fit", true},
    {Cmd::ZoomReset, "view.zoom-reset", true},
    {Cmd::ToggleMinimap, "view.toggle-minimap", true},
    {Cmd::Center, "view.center", true},
    {Cmd::History, "view.history", true},
    {Cmd::Shortcuts, "view.shortcuts", true},
    {Cmd::AddChild, "node.add-child", true},
    {Cmd::AddSibling, "node.add-sibling", true},
    {Cmd::AddCenter, "node.add-center", true},
    {Cmd::AddLevelMenu, "node.add-level-menu", false},   // 仅可被 Hook 观测；execute → UNAVAILABLE
    {Cmd::EditNode, "node.edit", true},
    {Cmd::DeleteNode, "node.delete", true},
    {Cmd::CollapseNode, "node.collapse", true},
    {Cmd::Duplicate, "node.duplicate", true},
    {Cmd::Copy, "edit.copy", true},
    {Cmd::Paste, "edit.paste", true},
    {Cmd::MoveUp, "node.move-up", true},
    {Cmd::MoveDown, "node.move-down", true},
    {Cmd::Promote, "node.promote", true},
    {Cmd::Demote, "node.demote", true},
    {Cmd::ColorCycle, "node.color-cycle", true},
    {Cmd::LinkMode, "node.link-mode", true},
    {Cmd::MakeCenter, "node.make-center", true},
    {Cmd::EditLinkNote, "node.edit-link-note", true},
    {Cmd::CloseOverlay, "view.close-overlay", true},
    {Cmd::VersionSave, "history.save", true},
    {Cmd::VersionRecovery, "history.recovery", true},
    {Cmd::FocusSearch, "view.focus-search", true},
};

// ---------------------------------------------------------------------------
//  全局状态
// ---------------------------------------------------------------------------
App* g_app = nullptr;
DWORD g_uiThread = 0;
bool g_postsClosed = false;
bool g_pumping = false;
bool g_inExtWrite = false;
bool g_lastBuiltinVeto = false;
uint64_t g_rev = 1;
uint32_t g_pendingReasons = 0;
int g_nextLoadIndex = 0;
uint64_t g_nextHookSeq = 0;

thread_local std::string g_lastError;

std::vector<std::unique_ptr<Module>> g_modules;
std::vector<std::unique_ptr<Module>> g_zombies;   // 故障模块不卸载，保留映射到进程结束
std::vector<std::unique_ptr<CommandRec>> g_commands;
std::vector<std::unique_ptr<HookRec>> g_hooks;
std::deque<PostRec> g_posts;
SRWLOCK g_postLock = SRWLOCK_INIT;
std::vector<CallFrame> g_frames;

// ---------------------------------------------------------------------------
//  前向声明
// ---------------------------------------------------------------------------
int32_t Fail(Module* m, int32_t code, const std::string& msg);
void FaultModule(Module* m, const char* why);
int32_t RunExtensionCommand(App& app, CommandRec* c, bool evalEnabled);
bool EvalEnabled(App& app, CommandRec* c);
bool DispatchReadOnlyHooks(App& app, uint32_t hookId, MmExtEvent& ev, bool veto);
void DispatchWritableHooks(App& app, uint32_t hookId, MmExtEvent& ev, const std::wstring& defaultLabel);
void BeginExtTx(Module* m);
void SchedulePump(App& app);

// ---------------------------------------------------------------------------
//  UTF-8 / 字符串 / 路径 / 错误
// ---------------------------------------------------------------------------
void ClearErr() { g_lastError.clear(); }

int32_t Fail(Module* m, int32_t code, const std::string& msg) {
    (void)m;
    g_lastError = msg.empty() ? ("extension API error " + std::to_string(code)) : msg;
    return code;
}

bool Utf8ValidLen(const char* s, size_t maxBytes, size_t* outLen) {
    if (!s) return false;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    size_t n = 0;
    while (n <= maxBytes && p[n] != 0) ++n;
    if (n > maxBytes) return false;
    size_t i = 0;
    while (i < n) {
        unsigned char c = p[i];
        if (c < 0x80) { ++i; continue; }
        int extra = 0;
        uint32_t cp = 0;
        if (c >= 0xC2 && c <= 0xDF) { extra = 1; cp = c & 0x1Fu; }
        else if (c >= 0xE0 && c <= 0xEF) { extra = 2; cp = c & 0x0Fu; }
        else if (c >= 0xF0 && c <= 0xF4) { extra = 3; cp = c & 0x07u; }
        else return false;
        if (i + (size_t)extra >= n) return false;
        for (int j = 1; j <= extra; ++j) {
            unsigned char cc = p[i + (size_t)j];
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        if (extra == 1 && cp < 0x80) return false;
        if (extra == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) return false;
        if (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return false;
        i += (size_t)extra + 1;
    }
    if (outLen) *outLen = n;
    return true;
}

int32_t ReadTextArg(Module* m, const char* s, size_t limit, const char* what, std::string& out) {
    if (!s) return Fail(m, MM_EXT_ERR_INVALID_ARG, std::string(what) + " 不能为 NULL");
    size_t len = 0;
    if (!Utf8ValidLen(s, limit, &len))
        return Fail(m, MM_EXT_ERR_INVALID_ARG, std::string(what) + " 不是合法 UTF-8 或超过长度上限");
    out.assign(s, len);
    return MM_EXT_OK;
}

char* DupStr(const std::string& s) {
    char* p = static_cast<char*>(std::malloc(s.size() + 1));
    if (!p) return nullptr;
    if (!s.empty()) std::memcpy(p, s.data(), s.size());
    p[s.size()] = '\0';
    return p;
}

std::string TrimAscii(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::wstring ExeDir() {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    if (n == 0 || n >= MAX_PATH * 2) return L".";
    return DirName(std::wstring(buf, n));
}

std::wstring LogFilePath() { return JoinPath(AppDataDir(), L"extensions.log"); }

void LogLine(int level, const std::string& moduleId, const std::string& message) {
    if (level < 0 || level > 3) level = 2;
    static const char* kNames[] = {"ERROR", "WARN", "INFO", "DEBUG"};
    std::string msg;
    msg.reserve(message.size() + 8);
    for (char c : message) {
        if (c == '\r' || c == '\n') msg.push_back(' ');
        else msg.push_back(c);
    }
    if (msg.size() > kMaxLogMessage) {
        size_t cut = kMaxLogMessage;
        while (cut > 0 && ((unsigned char)msg[cut] & 0xC0) == 0x80) --cut;
        msg.resize(cut);
    }
    std::wstring dir = AppDataDir();
    EnsureDir(dir);
    HANDLE h = CreateFileW(LogFilePath().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::string line = "[" + Narrow(FormatStamp(NowMs())) + "] [" + kNames[level] + "]";
    line += " [" + (moduleId.empty() ? std::string("host") : moduleId) + "] " + msg + "\r\n";
    DWORD wrote = 0;
    WriteFile(h, line.data(), (DWORD)line.size(), &wrote, nullptr);
    CloseHandle(h);
}

std::wstring ModuleLabel(const Module* m) {
    if (!m) return L"扩展";
    return Widen(m->name.empty() ? m->id : m->name);
}

// ---------------------------------------------------------------------------
//  作用域 / 隐式事务
// ---------------------------------------------------------------------------
CallFrame* TopFrame() { return g_frames.empty() ? nullptr : &g_frames.back(); }

bool IsWritableFrame(const CallFrame* f) {
    return f && (f->kind == FrameKind::Invoke || f->kind == FrameKind::Posted || f->kind == FrameKind::HookWrite);
}

int32_t CheckUi(Module* m) {
    if (GetCurrentThreadId() != g_uiThread)
        return Fail(m, MM_EXT_ERR_WRONG_THREAD, "该 API 只能在 UI 线程调用（工作线程请用 post_to_ui）");
    if (!g_app) return Fail(m, MM_EXT_ERR_BUSY, "扩展宿主未初始化或已卸载");
    return 0;
}

int32_t CheckRead(Module* m) {
    int32_t r = CheckUi(m);
    if (r) return r;
    CallFrame* f = TopFrame();
    if (f && f->kind == FrameKind::Deactivate)
        return Fail(m, MM_EXT_ERR_READ_ONLY, "deactivate 仅允许内存与日志操作");
    return 0;
}

int32_t CheckWrite(Module* m) {
    int32_t r = CheckUi(m);
    if (r) return r;
    if (!IsWritableFrame(TopFrame()))
        return Fail(m, MM_EXT_ERR_READ_ONLY, "当前作用域只读（仅命令 invoke / post_to_ui / 可写 Hook 可改文档）");
    return 0;
}

size_t PushFrame(FrameKind kind, Module* m, bool allowSpecial, const std::wstring& defaultLabel) {
    CallFrame f;
    f.kind = kind;
    f.mod = m;
    f.allowSpecial = allowSpecial;
    f.defaultLabel = defaultLabel;
    f.entrySel = g_app ? g_app->selectedId : 0;
    f.entryLink = g_app ? g_app->selectedLinkId : 0;
    g_frames.push_back(std::move(f));
    return g_frames.size() - 1;
}

struct WriteScope {
    bool prev;
    WriteScope() : prev(g_inExtWrite) { g_inExtWrite = true; }
    ~WriteScope() { g_inExtWrite = prev; }
};

void BeginExtTx(Module* m) {
    (void)m;
    CallFrame* f = TopFrame();
    if (!f || !IsWritableFrame(f) || f->txStarted || !g_app) return;
    f->txStarted = true;
    f->savedDocJson = g_app->doc.ToJson(false);
    f->savedPath = g_app->doc.path;
    f->savedDirty = g_app->doc.dirty;
    f->savedUndo = g_app->undo;
    std::wstring label = f->undoLabel.empty() ? f->defaultLabel : f->undoLabel;
    if (label.empty()) label = L"扩展操作";
    BeginUndo(*g_app, label);   // 记录快照 + MarkDirty（通知交给本事务提交时入队）
}

// 返回 true 表示确有事务被回滚。
bool RollbackFrame(App& app, CallFrame& f) {
    if (f.txStarted) {
        Document restored;
        std::wstring err;
        if (restored.FromJson(f.savedDocJson, &err)) {
            restored.path = f.savedPath;
            restored.dirty = f.savedDirty;
            app.doc = std::move(restored);
        } else {
            LogLine(0, "host", "事务回滚快照解析失败：" + Narrow(err));
        }
        f.savedDocJson.clear();
        f.savedPath.clear();
        app.undo = std::move(f.savedUndo);
        f.txStarted = false;
        f.pendingChanged = false;
        app.selectedId = f.entrySel;
        app.selectedLinkId = f.entryLink;
        Relayout(app);
        UpdateTitle(app);
        if (app.hwnd) InvalidateRect(app.hwnd, nullptr, FALSE);
        return true;
    }
    if (app.selectedId != f.entrySel || app.selectedLinkId != f.entryLink) {
        app.selectedId = f.entrySel;
        app.selectedLinkId = f.entryLink;
        if (app.hwnd) InvalidateRect(app.hwnd, nullptr, FALSE);
    }
    return false;
}

bool CommitFrame(App& app, CallFrame& f) {
    if (!f.txStarted) return false;
    f.txStarted = false;
    f.savedDocJson.clear();
    f.savedPath.clear();
    f.savedUndo = UndoStack();
    Relayout(app);
    UpdateTitle(app);
    if (app.hwnd) InvalidateRect(app.hwnd, nullptr, FALSE);
    if (f.pendingChanged) {
        f.pendingChanged = false;
        g_pendingReasons |= MM_EXT_CHANGE_EXTENSION;
        SchedulePump(app);
    }
    return true;
}

// ---------------------------------------------------------------------------
//  故障隔离
// ---------------------------------------------------------------------------
void FaultModule(Module* m, const char* why) {
    if (!m || m->faulted) return;
    m->faulted = true;
    LogLine(0, m->id, std::string("模块已隔离（命令/快捷键/Hook 停用，不再调用 deactivate/FreeLibrary）：") + why);
    if (g_app) {
        SetToast(*g_app, L"扩展「" + ModuleLabel(m) + L"」发生异常，已停用；其余功能不受影响", 3800);
    }
}

// ---------------------------------------------------------------------------
//  Hook 派发
// ---------------------------------------------------------------------------
std::vector<HookRec*> GatherHooks(uint32_t hookId) {
    std::vector<HookRec*> list;
    for (auto& h : g_hooks) {
        if (h->hookId == hookId && h->mod && h->mod->active && !h->mod->faulted) list.push_back(h.get());
    }
    std::sort(list.begin(), list.end(), [](HookRec* a, HookRec* b) {
        if (a->priority != b->priority) return a->priority < b->priority;
        if (a->mod->loadIndex != b->mod->loadIndex) return a->mod->loadIndex < b->mod->loadIndex;
        return a->seq < b->seq;
    });
    return list;
}

// 只读 Hook：APP_READY/SHUTDOWN/COMMAND_BEFORE/DOCUMENT_CHANGED/DOCUMENT_BEFORE_SAVE。
// 返回 false 表示被否决（仅 veto=true 的 Hook；第一个非 0 短路）。异常/故障 = 弃权继续。
bool DispatchReadOnlyHooks(App& app, uint32_t hookId, MmExtEvent& ev, bool veto) {
    (void)app;
    std::vector<HookRec*> list = GatherHooks(hookId);
    for (HookRec* h : list) {
        Module* m = h->mod;
        if (!m || !m->active || m->faulted) continue;
        ev.structSize = (uint32_t)sizeof(MmExtEvent);
        ev.hookId = hookId;
        ev.docRevision = g_rev;
        ev.host = &m->host;
        size_t depth = PushFrame(FrameKind::HookRO, m, false, L"");
        g_frames[depth].hookId = hookId;
        int32_t rc = 0;
        bool threw = false;
        try {
            rc = h->fn(h->userData, hookId, &ev);
        } catch (...) {
            threw = true;
        }
        g_frames.resize(depth);
        if (threw) {
            FaultModule(m, "Hook 回调抛出异常（已按弃权处理）");
            continue;
        }
        if (veto) {
            if (rc != 0) {
                LogLine(2, m->id, "Hook 否决操作：hookId=" + std::to_string(hookId));
                return false;
            }
        } else if (rc != 0) {
            LogLine(1, m->id, "通知型 Hook 返回非零（已忽略）：hookId=" + std::to_string(hookId) + " rc=" + std::to_string(rc));
        }
    }
    return true;
}

// 可写 Hook：COMMAND_AFTER / EDIT_COMMITTED / DOCUMENT_AFTER_SAVE / DOCUMENT_AFTER_OPEN。
// 每个回调是独立隐式事务：成功提交（Relayout + 入队 CHANGED(EXTENSION)）；异常/非 OK/abort 回滚并记录。
void DispatchWritableHooks(App& app, uint32_t hookId, MmExtEvent& ev, const std::wstring& defaultLabel) {
    std::vector<HookRec*> list = GatherHooks(hookId);
    for (HookRec* h : list) {
        Module* m = h->mod;
        if (!m || !m->active || m->faulted) continue;
        ev.structSize = (uint32_t)sizeof(MmExtEvent);
        ev.hookId = hookId;
        ev.docRevision = g_rev;
        ev.host = &m->host;
        std::wstring lbl = defaultLabel.empty() ? (L"扩展：" + ModuleLabel(m)) : defaultLabel;
        size_t depth = PushFrame(FrameKind::HookWrite, m, false, lbl);
        g_frames[depth].hookId = hookId;
        int32_t rc = 0;
        bool threw = false;
        try {
            rc = h->fn(h->userData, hookId, &ev);
        } catch (...) {
            threw = true;
        }
        CallFrame& fr = g_frames[depth];
        bool abort = fr.abortRequested;
        if (threw) {
            RollbackFrame(app, fr);
            g_frames.pop_back();
            FaultModule(m, "可写 Hook 回调抛出异常（已回滚该回调写入）");
            continue;
        }
        if (rc != 0 || abort) {
            bool had = RollbackFrame(app, fr);
            g_frames.pop_back();
            LogLine(1, m->id, "可写 Hook 返回失败/中止并已回滚：hookId=" + std::to_string(hookId) + (had ? "（有写入）" : "（无写入）"));
            continue;
        }
        CommitFrame(app, fr);
        g_frames.pop_back();
    }
}

// ---------------------------------------------------------------------------
//  快捷键解析 / 保留表
// ---------------------------------------------------------------------------
int KeyNameToVk(const std::string& raw) {
    std::string k;
    k.reserve(raw.size());
    for (char c : raw) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        k.push_back(c);
    }
    if (k.size() == 1) {
        char c = k[0];
        if (c >= 'a' && c <= 'z') return c - 'a' + 'A';
        if (c >= '0' && c <= '9') return c;
    }
    if (k.size() >= 2 && k[0] == 'f') {
        int n = 0;
        bool digits = true;
        for (size_t i = 1; i < k.size(); ++i) {
            if (k[i] < '0' || k[i] > '9') { digits = false; break; }
            n = n * 10 + (k[i] - '0');
            if (n > 24) { digits = false; break; }
        }
        if (digits && n >= 1 && n <= 24) return VK_F1 + (n - 1);
        return 0;
    }
    if (k == "left") return VK_LEFT;
    if (k == "right") return VK_RIGHT;
    if (k == "up") return VK_UP;
    if (k == "down") return VK_DOWN;
    if (k == "home") return VK_HOME;
    if (k == "end") return VK_END;
    if (k == "pgup" || k == "pageup") return VK_PRIOR;
    if (k == "pgdn" || k == "pagedown") return VK_NEXT;
    if (k == "tab") return VK_TAB;
    if (k == "enter" || k == "return") return VK_RETURN;
    if (k == "esc" || k == "escape") return VK_ESCAPE;
    if (k == "space") return VK_SPACE;
    if (k == "delete" || k == "del") return VK_DELETE;
    if (k == "backspace" || k == "back") return VK_BACK;
    return 0;
}

bool IsAlwaysReservedKey(int vk) {
    switch (vk) {
        case VK_F1: case VK_F2: case VK_F3:
        case VK_TAB: case VK_RETURN: case VK_ESCAPE: case VK_SPACE:
        case VK_DELETE: case VK_BACK:
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        case VK_HOME:
            return true;
        default:
            return false;
    }
}

bool IsCtrlReservedKey(int vk) {
    switch (vk) {
        case 'N': case 'O': case 'S': case 'E': case 'I': case 'Z': case 'Y': case 'C':
        case 'V': case 'D': case 'F': case 'H': case 'M': case 'L': case '0': case '1':
        case VK_OEM_PLUS: case VK_ADD: case VK_OEM_MINUS: case VK_SUBTRACT:
            return true;
        default:
            return false;
    }
}

bool ParseShortcut(const std::string& text, int& vkOut, uint32_t& modsOut, std::string& why) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        size_t p = text.find('+', start);
        if (p == std::string::npos) { parts.push_back(text.substr(start)); break; }
        parts.push_back(text.substr(start, p - start));
        start = p + 1;
    }
    if (parts.empty()) { why = "快捷键为空"; return false; }
    for (auto& s : parts) s = TrimAscii(s);
    uint32_t mods = 0;
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        std::string k;
        for (char c : parts[i]) k.push_back((c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c);
        if (k == "ctrl" || k == "control") {
            if (mods & kModCtrl) { why = "Ctrl 重复"; return false; }
            mods |= kModCtrl;
        } else if (k == "shift") {
            if (mods & kModShift) { why = "Shift 重复"; return false; }
            mods |= kModShift;
        } else {
            why = "仅支持 Ctrl / Shift 修饰键";
            return false;
        }
    }
    int vk = KeyNameToVk(parts.back());
    if (vk == 0) { why = "无法识别的主键（支持 A-Z 0-9 F1-F24 方向键 Home End PgUp PgDn Tab Enter Esc Space Delete Backspace）"; return false; }
    bool bareF = (vk >= VK_F4 && vk <= VK_F12) && mods == 0;
    if ((mods & (kModCtrl | kModShift)) == 0 && !bareF) {
        why = "快捷键须含 Ctrl/Shift，或为裸 F4-F12";
        return false;
    }
    if (IsAlwaysReservedKey(vk)) { why = "快捷键与内置保留键冲突"; return false; }
    if ((mods & kModCtrl) && IsCtrlReservedKey(vk)) { why = "快捷键与内置保留键冲突"; return false; }
    if (mods == 0 && vk == 'L') { why = "快捷键与内置保留键冲突"; return false; }
    vkOut = vk;
    modsOut = mods;
    return true;
}

// ---------------------------------------------------------------------------
//  命令：启用判断 / 执行 / 菜单
// ---------------------------------------------------------------------------
bool EvalEnabled(App& app, CommandRec* c) {
    (void)app;
    if (!c || !c->mod || !c->mod->active || c->mod->faulted) return false;
    if (!c->enabled) return true;
    Module* m = c->mod;
    size_t depth = PushFrame(FrameKind::Enabled, m, false, L"");
    bool en = false;
    try {
        en = c->enabled(c->userData) != 0;
    } catch (...) {
        g_frames.resize(depth);
        FaultModule(m, "enabled 回调抛出异常");
        LogLine(0, m->id, "enabled 回调异常，命令已停用");
        return false;
    }
    g_frames.resize(depth);
    return en;
}

int32_t RunExtensionCommand(App& app, CommandRec* c, bool evalEnabled) {
    if (!c || !c->mod || !c->mod->active || c->mod->faulted) return MM_EXT_ERR_DISABLED;
    Module* m = c->mod;
    if (c->running > 0 || g_frames.size() >= kMaxCallbackDepth) return MM_EXT_ERR_BUSY;
    if (evalEnabled && !EvalEnabled(app, c)) return MM_EXT_ERR_DISABLED;

    std::string cmdId = c->canonical;
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_COMMAND_BEFORE;
    ev.docRevision = g_rev;
    ev.u.command.commandId = cmdId.c_str();
    ev.u.command.isExtension = 1;
    ev.u.command.reserved = 0;
    if (!DispatchReadOnlyHooks(app, MM_EXT_HOOK_COMMAND_BEFORE, ev, true)) {
        LogLine(2, "host", "命令被扩展 Hook 否决：" + c->canonical);
        SetToast(app, L"操作已被扩展取消", 2200);
        return MM_EXT_ERR_VETOED;
    }

    std::wstring defLabel = L"扩展：" + Widen(c->title.empty() ? m->name : c->title);
    size_t depth = PushFrame(FrameKind::Invoke, m, true, defLabel);
    c->running++;
    MmExtStatus st = MM_EXT_ERR_INTERNAL;
    bool threw = false;
    try {
        st = c->invoke(c->userData, c->canonical.c_str());
    } catch (...) {
        threw = true;
        st = MM_EXT_ERR_INTERNAL;
    }
    c->running--;
    CallFrame& fr = g_frames[depth];
    bool abort = fr.abortRequested;
    bool hadTx = fr.txStarted;
    if (threw) FaultModule(m, "命令回调抛出异常");
    if (threw || st != MM_EXT_OK || abort) {
        bool had = RollbackFrame(app, fr);
        g_frames.pop_back();
        if (had) {
            if (!m->faulted) SetToast(app, L"扩展操作失败，已回滚文档与撤销记录", 2600);
            LogLine(1, m->id, "命令失败，已回滚：" + c->canonical);
        } else {
            LogLine(1, m->id, "命令失败（未写入文档）：" + c->canonical);
            if (st != MM_EXT_OK && !m->faulted) {
                std::wstring wt = Widen(c->title);
                SetToast(app, L"扩展命令未完成：" + (wt.empty() ? ModuleLabel(m) : wt), 2400);
            }
        }
        if (st == MM_EXT_OK && abort) return MM_EXT_ERR_VETOED;
        return st == MM_EXT_OK ? MM_EXT_ERR_INTERNAL : st;
    }
    CommitFrame(app, fr);
    g_frames.pop_back();

    // 命令成功提交后派发 COMMAND_AFTER（可写，独立隐式事务）。
    ev.hookId = MM_EXT_HOOK_COMMAND_AFTER;
    ev.docRevision = g_rev;
    DispatchWritableHooks(app, MM_EXT_HOOK_COMMAND_AFTER, ev, L"");
    LogLine(2, "host", "命令完成：" + c->canonical + (hadTx ? "（已提交一条撤销记录）" : "（未写入文档）"));
    return MM_EXT_OK;
}

const BuiltinCmd* FindBuiltinByName(const std::string& name) {
    for (const auto& b : kBuiltins) {
        if (name == b.name) return &b;
    }
    return nullptr;
}

const BuiltinCmd* FindBuiltinByCmd(Cmd cmd) {
    for (const auto& b : kBuiltins) {
        if (b.cmd == cmd) return &b;
    }
    return nullptr;
}

CommandRec* FindCommand(const std::string& canonical) {
    for (auto& c : g_commands) {
        if (c->canonical == canonical) return c.get();
    }
    return nullptr;
}

HMENU BuildModuleMenu(App& app, Module* m) {
    if (!m || !m->active || m->faulted) return nullptr;
    HMENU sub = CreatePopupMenu();
    if (!sub) return nullptr;
    bool any = false;
    for (size_t i = 0; i < g_commands.size(); ++i) {
        CommandRec* c = g_commands[i].get();
        if (c->mod != m || (c->flags & MM_EXT_CMD_FLAG_HIDDEN)) continue;
        if (!m->active || m->faulted) break;
        bool en = EvalEnabled(app, c);
        if (m->faulted) break;
        std::wstring label = Widen(c->title);
        if (c->hasShortcut) label += L"\t" + Widen(c->shortcutText);
        UINT flags = MF_STRING | (en ? 0u : MF_GRAYED);
        AppendMenuW(sub, flags, (UINT_PTR)(kMenuIdBase + i), label.c_str());
        any = true;
    }
    if (!any) {
        DestroyMenu(sub);
        return nullptr;
    }
    return sub;
}

HMENU BuildRootMenu(App& app) {
    HMENU root = CreatePopupMenu();
    if (!root) return nullptr;
    bool any = false;
    for (auto& up : g_modules) {
        Module* m = up.get();
        HMENU sub = BuildModuleMenu(app, m);
        if (!sub) continue;
        std::wstring name = Widen(m->name.empty() ? m->id : m->name);
        if (!AppendMenuW(root, MF_POPUP, (UINT_PTR)sub, name.c_str())) {
            DestroyMenu(sub);
            continue;
        }
        any = true;
    }
    if (!any) {
        DestroyMenu(root);
        return nullptr;
    }
    return root;
}

// ---------------------------------------------------------------------------
//  宿主函数表实现
// ---------------------------------------------------------------------------
Module* M(void* ctx) { return reinterpret_cast<Module*>(ctx); }

void* MM_EXT_CALL Host_Alloc(void* ctx, size_t bytes) {
    (void)ctx;
    if (bytes == 0) bytes = 1;
    void* p = std::calloc(1, bytes);
    if (!p) g_lastError = "内存不足";
    return p;
}

void MM_EXT_CALL Host_FreeMem(void* ctx, void* ptr) {
    (void)ctx;
    std::free(ptr);
}

const char* MM_EXT_CALL Host_LastError(void* ctx) {
    (void)ctx;
    return g_lastError.c_str();
}

void MM_EXT_CALL Host_Log(void* ctx, int32_t level, const char* message) {
    Module* m = M(ctx);
    if (!m || !message) return;
    if (level < 0 || level > 3) level = 2;
    size_t len = 0;
    if (!Utf8ValidLen(message, kMaxLogMessage, &len)) {
        // 非法/超长日志：截断到安全前缀后记录，不抛错
        len = 0;
        while (len < kMaxLogMessage && message[len]) ++len;
        while (len > 0 && ((unsigned char)message[len] & 0xC0) == 0x80) --len;
    }
    LogLine((int)level, m->id, std::string(message, len));
}

char* MM_EXT_CALL Host_GetPath(void* ctx, uint32_t pathKind) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckUi(m);
    if (r) return nullptr;
    CallFrame* f = TopFrame();
    if (f && f->kind == FrameKind::Deactivate) {
        Fail(m, MM_EXT_ERR_READ_ONLY, "deactivate 仅允许内存与日志操作");
        return nullptr;
    }
    std::wstring path;
    switch (pathKind) {
        case MM_EXT_PATH_DATA: {
            path = JoinPath(JoinPath(AppDataDir(), L"extdata"), Widen(m->id));
            EnsureDir(path);
            break;
        }
        case MM_EXT_PATH_EXTENSION: path = m->dir; break;
        case MM_EXT_PATH_USER: path = AppDataDir(); break;
        case MM_EXT_PATH_APP: path = ExeDir(); break;
        default:
            Fail(m, MM_EXT_ERR_INVALID_ARG, "未知的 pathKind");
            return nullptr;
    }
    char* out = DupStr(Narrow(path));
    if (!out) Fail(m, MM_EXT_ERR_INTERNAL, "内存不足");
    return out;
}

int32_t MM_EXT_CALL Host_PostToUi(void* ctx, MmExtPostedFn fn, void* userData) {
    Module* m = M(ctx);
    if (!m) return MM_EXT_ERR_INVALID_ARG;
    if (!g_app || g_postsClosed) {
        return Fail(m, MM_EXT_ERR_BUSY, "宿主正在关闭，不能再投递 UI 任务");
    }
    if (!fn) return Fail(m, MM_EXT_ERR_INVALID_ARG, "post_to_ui 回调不能为 NULL");
    if (m->faulted || !m->active) return Fail(m, MM_EXT_ERR_BUSY, "模块已停用/隔离");
    AcquireSRWLockExclusive(&g_postLock);
    if (g_posts.size() >= kMaxPosts) {
        ReleaseSRWLockExclusive(&g_postLock);
        return Fail(m, MM_EXT_ERR_LIMIT, "post_to_ui 队列已满（上限 4096）");
    }
    PostRec p;
    p.mod = m;
    p.fn = fn;
    p.userData = userData;
    g_posts.push_back(p);
    ReleaseSRWLockExclusive(&g_postLock);
    HWND hwnd = g_app ? g_app->hwnd : nullptr;
    if (hwnd) PostMessageW(hwnd, MM_EXTENSION_WM_DISPATCH, 0, 0);
    return MM_EXT_OK;
}

bool validLocalId(const std::string& s) {
    if (s.empty() || s.size() > 48) return false;
    auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    if (!alnum(s[0])) return false;
    for (size_t i = 1; i < s.size(); ++i) {
        char c = s[i];
        if (!alnum(c) && c != '.' && c != '_' && c != '-') return false;
    }
    return true;
}

bool validModuleId(const std::string& s) {
    if (s.size() < 3 || s.size() > 64) return false;
    auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    if (!alnum(s[0])) return false;
    for (char c : s) {
        if (!alnum(c) && c != '.' && c != '-') return false;
    }
    if (s == "mm" || s.compare(0, 3, "mm.") == 0) return false;
    return true;
}

int32_t MM_EXT_CALL Host_RegisterCommand(void* ctx, const MmExtCommand* c) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckUi(m);
    if (r) return r;
    CallFrame* f = TopFrame();
    if (!f || f->kind != FrameKind::Activate || f->mod != m)
        return Fail(m, MM_EXT_ERR_READ_ONLY, "register_command 只能在 activate 回调中调用");
    if (!c) return Fail(m, MM_EXT_ERR_INVALID_ARG, "command 不能为 NULL");
    if (c->structSize < MM_EXT_COMMAND_V1_SIZE)
        return Fail(m, MM_EXT_ERR_INVALID_ARG, "MmExtCommand.structSize 过小（应设为 sizeof(MmExtCommand)）");
    if (c->flags & ~MM_EXT_CMD_FLAG_HIDDEN)
        return Fail(m, MM_EXT_ERR_INVALID_ARG, "MmExtCommand.flags 含未知位");
    if (!c->invoke) return Fail(m, MM_EXT_ERR_INVALID_ARG, "MmExtCommand.invoke 必填");

    std::string id, title, shortcut;
    size_t len = 0;
    if (!c->id || !Utf8ValidLen(c->id, 64, &len)) return Fail(m, MM_EXT_ERR_INVALID_ARG, "command.id 非法");
    id.assign(c->id, len);
    if (!validLocalId(id)) return Fail(m, MM_EXT_ERR_INVALID_ARG, "command.id 须匹配 [a-z0-9][a-z0-9._-]{0,47}");
    if (!c->title || !Utf8ValidLen(c->title, kMaxTitle, &len) || len == 0)
        return Fail(m, MM_EXT_ERR_INVALID_ARG, "command.title 必填且为 ≤128B 的 UTF-8");
    title.assign(c->title, len);
    if (c->shortcut) {
        if (!Utf8ValidLen(c->shortcut, kMaxShortcutText, &len))
            return Fail(m, MM_EXT_ERR_INVALID_ARG, "command.shortcut 非法或过长");
        shortcut = TrimAscii(std::string(c->shortcut, len));
    }
    if (m->commandCount >= (int)kMaxCommandsPerModule || g_commands.size() >= kMaxCommands)
        return Fail(m, MM_EXT_ERR_LIMIT, "命令数超过限额（每模块 64 / 全局 256）");

    std::string canonical = m->id + ":" + id;
    if (FindCommand(canonical)) return Fail(m, MM_EXT_ERR_DUPLICATE, "命令 ID 重复：" + canonical);

    int vk = 0;
    uint32_t mods = 0;
    bool hasShortcut = false;
    if (!shortcut.empty()) {
        std::string why;
        if (!ParseShortcut(shortcut, vk, mods, why)) {
            bool conflict = why.find("冲突") != std::string::npos;
            return Fail(m, conflict ? MM_EXT_ERR_SHORTCUT_CONFLICT : MM_EXT_ERR_INVALID_ARG,
                        "快捷键被拒绝（" + shortcut + "）：" + why);
        }
        for (const auto& ex : g_commands) {
            if (ex->hasShortcut && ex->vk == vk && ex->mods == mods)
                return Fail(m, MM_EXT_ERR_SHORTCUT_CONFLICT, "快捷键与已注册扩展命令冲突：" + shortcut);
        }
        hasShortcut = true;
    }

    auto rec = std::make_unique<CommandRec>();
    rec->mod = m;
    rec->localId = id;
    rec->canonical = canonical;
    rec->title = title;
    rec->shortcutText = shortcut;
    rec->flags = c->flags;
    rec->vk = vk;
    rec->mods = mods;
    rec->hasShortcut = hasShortcut;
    rec->enabled = c->enabled;
    rec->invoke = c->invoke;
    rec->userData = c->userData;
    g_commands.push_back(std::move(rec));
    m->commandCount++;
    LogLine(2, m->id, "注册命令 " + canonical + (hasShortcut ? (" [" + shortcut + "]") : std::string()));
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_SubscribeHook(void* ctx, uint32_t hookId, uint32_t priority, MmExtHookFn fn, void* userData) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckUi(m);
    if (r) return r;
    CallFrame* f = TopFrame();
    if (!f || f->kind != FrameKind::Activate || f->mod != m)
        return Fail(m, MM_EXT_ERR_READ_ONLY, "subscribe_hook 只能在 activate 回调中调用");
    if (hookId < (uint32_t)MM_EXT_HOOK_APP_READY || hookId > (uint32_t)MM_EXT_HOOK_DOCUMENT_AFTER_OPEN)
        return Fail(m, MM_EXT_ERR_INVALID_ARG, "未知的 hookId");
    if (priority > 1000) return Fail(m, MM_EXT_ERR_INVALID_ARG, "Hook priority 须在 0..1000");
    if (!fn) return Fail(m, MM_EXT_ERR_INVALID_ARG, "Hook 回调不能为 NULL");
    if (m->hookCount >= (int)kMaxHooksPerModule || g_hooks.size() >= kMaxHooks)
        return Fail(m, MM_EXT_ERR_LIMIT, "Hook 数超过限额（每模块 32 / 全局 256）");
    auto rec = std::make_unique<HookRec>();
    rec->mod = m;
    rec->hookId = hookId;
    rec->priority = priority;
    rec->seq = g_nextHookSeq++;
    rec->fn = fn;
    rec->userData = userData;
    g_hooks.push_back(std::move(rec));
    m->hookCount++;
    return MM_EXT_OK;
}

void MM_EXT_CALL Host_Toast(void* ctx, const char* text, uint32_t durationMs) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckUi(m);
    if (r) return;
    CallFrame* f = TopFrame();
    if (f && f->kind == FrameKind::Deactivate)
        return (void)Fail(m, MM_EXT_ERR_READ_ONLY, "deactivate 仅允许内存与日志操作");
    std::string s;
    r = ReadTextArg(m, text, kMaxToast, "toast.text", s);
    if (r) return;
    uint32_t ms = durationMs == 0 ? 2000u : durationMs;
    if (ms < 600u) ms = 600u;
    if (ms > 10000u) ms = 10000u;
    SetToast(*g_app, Widen(s), (int)ms);
}

int32_t MM_EXT_CALL Host_ExecuteCommand(void* ctx, const char* commandId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckUi(m);
    if (r) return r;
    CallFrame* f = TopFrame();
    if (!IsWritableFrame(f)) return Fail(m, MM_EXT_ERR_READ_ONLY, "execute_command 仅可在命令/投递回调中调用");
    if (f->kind == FrameKind::HookWrite)
        return Fail(m, MM_EXT_ERR_BUSY, "Hook 中不能调用 execute_command");
    if (!f->allowSpecial)
        return Fail(m, MM_EXT_ERR_READ_ONLY, "当前作用域不允许 execute_command");
    if (f->txStarted) return Fail(m, MM_EXT_ERR_BUSY, "本作用域已写入文档，不能再执行命令");
    if (f->execUsed) return Fail(m, MM_EXT_ERR_BUSY, "本次回调已调用过 execute_command（每次最多一次）");
    std::string id;
    r = ReadTextArg(m, commandId, 256, "commandId", id);
    if (r) return r;
    if (f->execUsed) return Fail(m, MM_EXT_ERR_BUSY, "本次回调已调用过 execute_command（每次最多一次）");
    f->execUsed = true;

    if (id.compare(0, 3, "mm:") == 0) {
        const BuiltinCmd* b = FindBuiltinByName(id.substr(3));
        if (!b) return Fail(m, MM_EXT_ERR_NOT_FOUND, "未知的内置命令：" + id);
        if (!b->executable) return Fail(m, MM_EXT_ERR_UNAVAILABLE, "该内置命令不能通过 execute_command 触发：" + id);
        g_lastBuiltinVeto = false;
        Command(*g_app, b->cmd);
        if (g_lastBuiltinVeto) return MM_EXT_ERR_VETOED;
        return MM_EXT_OK;
    }
    CommandRec* target = FindCommand(id);
    if (!target) return Fail(m, MM_EXT_ERR_NOT_FOUND, "未找到命令：" + id);
    if (!target->mod || !target->mod->active || target->mod->faulted)
        return Fail(m, MM_EXT_ERR_DISABLED, "目标命令所在模块已停用：" + id);
    if (!EvalEnabled(*g_app, target)) return Fail(m, MM_EXT_ERR_DISABLED, "目标命令当前被禁用：" + id);
    return RunExtensionCommand(*g_app, target, false);
}

// ---- 只读文档 ----
int32_t MM_EXT_CALL Host_DocGetInfo(void* ctx, MmExtDocInfo* out) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return r;
    if (!out) return Fail(m, MM_EXT_ERR_INVALID_ARG, "out 不能为 NULL");
    if (out->structSize < (uint32_t)sizeof(MmExtDocInfo))
        return Fail(m, MM_EXT_ERR_INVALID_ARG, "MmExtDocInfo.structSize 过小（应设为 sizeof(MmExtDocInfo)）");
    Document& d = g_app->doc;
    out->nodeCount = d.Count();
    out->linkCount = (int32_t)d.links.size();
    out->centerCount = (int32_t)d.centers.size();
    out->firstCenterId = d.Root() ? d.Root()->id : 0;
    out->selectedNodeId = d.NodeById(g_app->selectedId) ? g_app->selectedId : 0;
    out->selectedLinkId = d.LinkById(g_app->selectedLinkId) ? g_app->selectedLinkId : 0;
    out->dirty = d.dirty ? 1u : 0u;
    out->reserved = 0;
    out->revision = g_rev;
    return MM_EXT_OK;
}

void CollectNodeIds(const Node* n, std::vector<int32_t>& out) {
    out.push_back(n->id);
    for (const auto& c : n->children) CollectNodeIds(c.get(), out);
}

int32_t MM_EXT_CALL Host_DocListNodes(void* ctx, int32_t* ids, uint32_t capacity, uint32_t* outCount) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return r;
    if (!ids && capacity != 0) return Fail(m, MM_EXT_ERR_INVALID_ARG, "ids 为 NULL 时 capacity 必须为 0");
    std::vector<int32_t> all;
    for (const auto& c : g_app->doc.centers) CollectNodeIds(c.get(), all);
    if (outCount) *outCount = (uint32_t)all.size();
    if (!ids) return MM_EXT_OK;
    uint32_t n = (uint32_t)std::min<size_t>(capacity, all.size());
    for (uint32_t i = 0; i < n; ++i) ids[i] = all[i];
    return capacity >= all.size() ? MM_EXT_OK : MM_EXT_ERR_BUFFER_TOO_SMALL;
}

int32_t NextSiblingId(const Document& d, Node* n) {
    if (n->parent) {
        auto& s = n->parent->children;
        for (size_t i = 0; i + 1 < s.size(); ++i) {
            if (s[i].get() == n) return s[i + 1]->id;
        }
    } else {
        for (size_t i = 0; i + 1 < d.centers.size(); ++i) {
            if (d.centers[i].get() == n) return d.centers[i + 1]->id;
        }
    }
    return 0;
}

int32_t MM_EXT_CALL Host_DocGetNode(void* ctx, int32_t nodeId, MmExtNode* out) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return r;
    if (!out) return Fail(m, MM_EXT_ERR_INVALID_ARG, "out 不能为 NULL");
    if (out->structSize < (uint32_t)sizeof(MmExtNode))
        return Fail(m, MM_EXT_ERR_INVALID_ARG, "MmExtNode.structSize 过小（应设为 sizeof(MmExtNode)）");
    Document& d = g_app->doc;
    Node* n = d.NodeById(nodeId);
    if (!n) return Fail(m, MM_EXT_ERR_NOT_FOUND, "节点不存在（ID 可能已因撤销/打开而失效）：" + std::to_string(nodeId));
    out->id = n->id;
    out->parentId = n->parent ? n->parent->id : 0;
    out->firstChildId = n->children.empty() ? 0 : n->children.front()->id;
    out->nextSiblingId = NextSiblingId(d, n);
    out->childCount = (int32_t)n->children.size();
    out->depth = n->depth;
    out->color = n->color;
    out->collapsed = n->collapsed ? 1u : 0u;
    out->hasImage = n->HasImage() ? 1u : 0u;
    out->imageWidth = n->imageW;
    out->imageHeight = n->imageH;
    out->offsetX = n->offsetX;
    out->offsetY = n->offsetY;
    return MM_EXT_OK;
}

char* MM_EXT_CALL Host_DocNodeText(void* ctx, int32_t nodeId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return nullptr;
    Node* n = g_app->doc.NodeById(nodeId);
    if (!n) {
        Fail(m, MM_EXT_ERR_NOT_FOUND, "节点不存在：" + std::to_string(nodeId));
        return nullptr;
    }
    char* out = DupStr(Narrow(n->text));
    if (!out) Fail(m, MM_EXT_ERR_INTERNAL, "内存不足");
    return out;
}

int32_t MM_EXT_CALL Host_DocListLinks(void* ctx, int32_t* ids, uint32_t capacity, uint32_t* outCount) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return r;
    if (!ids && capacity != 0) return Fail(m, MM_EXT_ERR_INVALID_ARG, "ids 为 NULL 时 capacity 必须为 0");
    auto& links = g_app->doc.links;
    if (outCount) *outCount = (uint32_t)links.size();
    if (!ids) return MM_EXT_OK;
    uint32_t n = (uint32_t)std::min<size_t>(capacity, links.size());
    for (uint32_t i = 0; i < n; ++i) ids[i] = links[i].id;
    return capacity >= links.size() ? MM_EXT_OK : MM_EXT_ERR_BUFFER_TOO_SMALL;
}

int32_t MM_EXT_CALL Host_DocGetLink(void* ctx, int32_t linkId, MmExtLink* out) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return r;
    if (!out) return Fail(m, MM_EXT_ERR_INVALID_ARG, "out 不能为 NULL");
    if (out->structSize < (uint32_t)sizeof(MmExtLink))
        return Fail(m, MM_EXT_ERR_INVALID_ARG, "MmExtLink.structSize 过小（应设为 sizeof(MmExtLink)）");
    Link* l = g_app->doc.LinkById(linkId);
    if (!l) return Fail(m, MM_EXT_ERR_NOT_FOUND, "连线不存在：" + std::to_string(linkId));
    out->id = l->id;
    out->fromId = l->from;
    out->toId = l->to;
    out->color = l->color;
    out->customCurve = l->customCurve ? 1u : 0u;
    out->t1x = l->t1x;
    out->t1y = l->t1y;
    out->t2x = l->t2x;
    out->t2y = l->t2y;
    return MM_EXT_OK;
}

char* MM_EXT_CALL Host_DocLinkLabel(void* ctx, int32_t linkId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return nullptr;
    Link* l = g_app->doc.LinkById(linkId);
    if (!l) {
        Fail(m, MM_EXT_ERR_NOT_FOUND, "连线不存在：" + std::to_string(linkId));
        return nullptr;
    }
    char* out = DupStr(Narrow(l->label));
    if (!out) Fail(m, MM_EXT_ERR_INTERNAL, "内存不足");
    return out;
}

char* MM_EXT_CALL Host_DocGetTitle(void* ctx) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return nullptr;
    char* out = DupStr(Narrow(g_app->doc.title));
    if (!out) Fail(m, MM_EXT_ERR_INTERNAL, "内存不足");
    return out;
}

char* MM_EXT_CALL Host_DocGetPath(void* ctx) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return nullptr;
    char* out = DupStr(Narrow(g_app->doc.path));
    if (!out) Fail(m, MM_EXT_ERR_INTERNAL, "内存不足");
    return out;
}

char* MM_EXT_CALL Host_DocToJson(void* ctx, uint32_t pretty) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckRead(m);
    if (r) return nullptr;
    std::string js = Narrow(g_app->doc.ToJson(pretty != 0));
    if (js.size() > kMaxJson) {
        Fail(m, MM_EXT_ERR_LIMIT, "文档 JSON 超过 64MiB 上限");
        return nullptr;
    }
    char* out = DupStr(js);
    if (!out) Fail(m, MM_EXT_ERR_INTERNAL, "内存不足");
    return out;
}

// ---- 写文档（隐式事务）----
int32_t MM_EXT_CALL Host_DocAddChild(void* ctx, int32_t parentId, const char* text, int32_t* outId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    std::string s;
    r = ReadTextArg(m, text, kMaxText, "text", s);
    if (r) return r;
    Node* parent = g_app->doc.NodeById(parentId);
    if (!parent) return Fail(m, MM_EXT_ERR_NOT_FOUND, "父节点不存在：" + std::to_string(parentId));
    WriteScope ws;
    BeginExtTx(m);
    bool wasCollapsed = parent->collapsed;
    if (wasCollapsed) parent->collapsed = false;
    Node* n = g_app->doc.AddChild(parent, Widen(s));
    if (!n) return Fail(m, MM_EXT_ERR_INTERNAL, "创建子节点失败");
    if (outId) *outId = n->id;
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocAddCenter(void* ctx, const char* text, int32_t* outId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    std::string s;
    r = ReadTextArg(m, text, kMaxText, "text", s);
    if (r) return r;
    WriteScope ws;
    BeginExtTx(m);
    Node* n = g_app->doc.AddCenter(Widen(s));
    if (!n) return Fail(m, MM_EXT_ERR_INTERNAL, "创建中心主题失败");
    if (outId) *outId = n->id;
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocAddSibling(void* ctx, int32_t siblingId, const char* text, int32_t* outId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    std::string s;
    r = ReadTextArg(m, text, kMaxText, "text", s);
    if (r) return r;
    Node* sibling = g_app->doc.NodeById(siblingId);
    if (!sibling) return Fail(m, MM_EXT_ERR_NOT_FOUND, "同级参照节点不存在：" + std::to_string(siblingId));
    WriteScope ws;
    BeginExtTx(m);
    if (sibling->parent && sibling->parent->collapsed) sibling->parent->collapsed = false;
    Node* n = g_app->doc.AddSibling(sibling, Widen(s));
    if (!n) return Fail(m, MM_EXT_ERR_INTERNAL, "创建同级节点失败");
    if (outId) *outId = n->id;
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocSetText(void* ctx, int32_t nodeId, const char* text) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    std::string s;
    r = ReadTextArg(m, text, kMaxText, "text", s);
    if (r) return r;
    Node* n = g_app->doc.NodeById(nodeId);
    if (!n) return Fail(m, MM_EXT_ERR_NOT_FOUND, "节点不存在：" + std::to_string(nodeId));
    std::wstring w = Widen(s);
    if (n->text == w) return MM_EXT_OK;
    WriteScope ws;
    BeginExtTx(m);
    n->text = std::move(w);
    g_app->doc.Touch();
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocDeleteNode(void* ctx, int32_t nodeId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    Document& d = g_app->doc;
    Node* n = d.NodeById(nodeId);
    if (!n) return Fail(m, MM_EXT_ERR_NOT_FOUND, "节点不存在：" + std::to_string(nodeId));
    int32_t parentId = n->parent ? n->parent->id : 0;
    if (!n->parent && d.centers.size() <= 1)
        return Fail(m, MM_EXT_ERR_INVALID_ARG, "只能保留一个中心主题：不能删除唯一的中心主题");
    WriteScope ws;
    BeginExtTx(m);
    bool ok = d.Erase(n);
    if (!ok) return Fail(m, MM_EXT_ERR_INTERNAL, "删除节点失败");
    if (g_app->selectedLinkId && !d.LinkById(g_app->selectedLinkId)) g_app->selectedLinkId = 0;
    if (g_app->selectedId == nodeId || !d.NodeById(g_app->selectedId)) {
        int32_t fallback = parentId && d.NodeById(parentId) ? parentId : (d.Root() ? d.Root()->id : 0);
        g_app->selectedId = fallback;
    }
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocReparent(void* ctx, int32_t nodeId, int32_t newParentId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    Document& d = g_app->doc;
    Node* n = d.NodeById(nodeId);
    Node* np = d.NodeById(newParentId);
    if (!n) return Fail(m, MM_EXT_ERR_NOT_FOUND, "节点不存在：" + std::to_string(nodeId));
    if (!np) return Fail(m, MM_EXT_ERR_NOT_FOUND, "新父节点不存在：" + std::to_string(newParentId));
    if (!n->parent) return Fail(m, MM_EXT_ERR_INVALID_ARG, "中心主题不能改父级");
    if (n == np || n->IsAncestorOf(np)) return Fail(m, MM_EXT_ERR_INVALID_ARG, "不能把节点挂到自己或自己的后代下");
    if (n->parent == np) return Fail(m, MM_EXT_ERR_INVALID_ARG, "新父节点就是当前父节点");
    WriteScope ws;
    BeginExtTx(m);
    if (np->collapsed) np->collapsed = false;
    if (!d.Reparent(n, np)) return Fail(m, MM_EXT_ERR_INTERNAL, "改父级失败");
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocSetCollapsed(void* ctx, int32_t nodeId, uint32_t collapsed) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    Node* n = g_app->doc.NodeById(nodeId);
    if (!n) return Fail(m, MM_EXT_ERR_NOT_FOUND, "节点不存在：" + std::to_string(nodeId));
    bool c = collapsed != 0;
    if (n->collapsed == c) return MM_EXT_OK;
    WriteScope ws;
    BeginExtTx(m);
    n->collapsed = c;
    g_app->doc.Touch();
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocAddLink(void* ctx, int32_t fromId, int32_t toId, const char* label, int32_t* outLinkId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    std::string s;
    if (label) {
        r = ReadTextArg(m, label, kMaxText, "label", s);
        if (r) return r;
    }
    Document& d = g_app->doc;
    if (fromId == toId) return Fail(m, MM_EXT_ERR_INVALID_ARG, "连线起点与终点不能是同一节点");
    if (!d.NodeById(fromId)) return Fail(m, MM_EXT_ERR_NOT_FOUND, "起点节点不存在：" + std::to_string(fromId));
    if (!d.NodeById(toId)) return Fail(m, MM_EXT_ERR_NOT_FOUND, "终点节点不存在：" + std::to_string(toId));
    WriteScope ws;
    BeginExtTx(m);
    Link* l = d.AddLink(fromId, toId, Widen(s));
    if (!l) return Fail(m, MM_EXT_ERR_INTERNAL, "创建连线失败");
    if (outLinkId) *outLinkId = l->id;
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocSetLinkLabel(void* ctx, int32_t linkId, const char* label) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    std::string s;
    if (label) {
        r = ReadTextArg(m, label, kMaxText, "label", s);
        if (r) return r;
    }
    Link* l = g_app->doc.LinkById(linkId);
    if (!l) return Fail(m, MM_EXT_ERR_NOT_FOUND, "连线不存在：" + std::to_string(linkId));
    std::wstring w = Widen(s);
    if (l->label == w) return MM_EXT_OK;
    WriteScope ws;
    BeginExtTx(m);
    l->label = std::move(w);
    g_app->doc.Touch();
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocDeleteLink(void* ctx, int32_t linkId) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    if (!g_app->doc.LinkById(linkId)) return Fail(m, MM_EXT_ERR_NOT_FOUND, "连线不存在：" + std::to_string(linkId));
    WriteScope ws;
    BeginExtTx(m);
    if (!g_app->doc.EraseLink(linkId)) return Fail(m, MM_EXT_ERR_INTERNAL, "删除连线失败");
    if (g_app->selectedLinkId == linkId) g_app->selectedLinkId = 0;
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocSetUndoLabel(void* ctx, const char* label) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    std::string s;
    if (label) {
        r = ReadTextArg(m, label, 200, "label", s);
        if (r) return r;
    }
    CallFrame* f = TopFrame();
    if (!f) return Fail(m, MM_EXT_ERR_READ_ONLY, "当前无写入作用域");
    if (f->txStarted) return Fail(m, MM_EXT_ERR_BUSY, "撤销事务已开始：doc_set_undo_label 只能在首次写前调用");
    f->undoLabel = Widen(s);
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocAbortEdit(void* ctx) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    CallFrame* f = TopFrame();
    if (f) f->abortRequested = true;
    return MM_EXT_OK;
}

bool IsSpecialAllowed(const CallFrame* f, FrameKind wanted, bool used, Module* m) {
    // 供 doc_save / doc_import_json 复用：仅 Invoke/Posted，首次写前，每回调一次。
    (void)wanted;
    (void)used;
    (void)m;
    return f && f->allowSpecial && (f->kind == FrameKind::Invoke || f->kind == FrameKind::Posted);
}

int32_t MM_EXT_CALL Host_DocImportJson(void* ctx, const char* jsonUtf8) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckUi(m);
    if (r) return r;
    CallFrame* f = TopFrame();
    if (!IsWritableFrame(f)) return Fail(m, MM_EXT_ERR_READ_ONLY, "doc_import_json 仅可在命令/投递回调中调用");
    if (f->kind == FrameKind::HookWrite) return Fail(m, MM_EXT_ERR_BUSY, "Hook 中不能导入文档");
    if (!f->allowSpecial || (f->kind != FrameKind::Invoke && f->kind != FrameKind::Posted))
        return Fail(m, MM_EXT_ERR_READ_ONLY, "doc_import_json 仅可在命令/投递回调中调用");
    if (f->txStarted) return Fail(m, MM_EXT_ERR_BUSY, "本作用域已写入文档，不能再导入");
    if (f->importUsed) return Fail(m, MM_EXT_ERR_BUSY, "本次回调已调用过 doc_import_json");
    std::string js;
    r = ReadTextArg(m, jsonUtf8, kMaxJson, "jsonUtf8", js);
    if (r) return r;
    f->importUsed = true;

    Document d;
    std::wstring err;
    if (!d.FromJson(Widen(js), &err))
        return Fail(m, MM_EXT_ERR_PARSE, "JSON 解析失败：" + Narrow(err));

    App& a = *g_app;
    if (a.editingId || a.editingLinkId) CommitEdit(a, true);
    a.undo.Clear();
    a.doc = std::move(d);
    a.doc.path.clear();
    a.doc.dirty = true;
    a.versions.Bind(a.doc);
    a.selectedId = a.doc.Root() ? a.doc.Root()->id : 0;
    a.selectedLinkId = 0;
    a.search.clear();
    a.matches.clear();
    a.matchIndex = -1;
    a.suppressSearch = true;
    if (a.searchEdit) SetWindowTextW(a.searchEdit, L"");
    a.suppressSearch = false;
    a.editingId = 0;
    if (a.edit) ShowWindow(a.edit, SW_HIDE);
    Relayout(a);
    FitView(a, false);
    UpdateVersionList(a);
    UpdateTitle(a);
    if (a.hwnd) InvalidateRect(a.hwnd, nullptr, FALSE);
    SetToast(a, L"已导入扩展提供的文档（不可撤销）");

    std::string emptyPath;
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_DOCUMENT_AFTER_OPEN;
    ev.docRevision = ++g_rev;
    ev.u.open.path = emptyPath.c_str();
    ev.u.open.kind = MM_EXT_OPEN_IMPORT;
    ev.u.open.reserved = 0;
    DispatchWritableHooks(a, MM_EXT_HOOK_DOCUMENT_AFTER_OPEN, ev, L"");
    g_pendingReasons |= MM_EXT_CHANGE_OPEN;
    SchedulePump(a);
    LogLine(2, "host", "doc_import_json 已整体替换文档");
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocSave(void* ctx, const char* pathUtf8) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckUi(m);
    if (r) return r;
    CallFrame* f = TopFrame();
    if (!IsWritableFrame(f)) return Fail(m, MM_EXT_ERR_READ_ONLY, "doc_save 仅可在命令/投递回调中调用");
    if (f->kind == FrameKind::HookWrite) return Fail(m, MM_EXT_ERR_BUSY, "Hook 中不能保存文档（先改后存请用 post_to_ui）");
    if (!f->allowSpecial || (f->kind != FrameKind::Invoke && f->kind != FrameKind::Posted))
        return Fail(m, MM_EXT_ERR_READ_ONLY, "doc_save 仅可在命令/投递回调中调用");
    if (f->txStarted) return Fail(m, MM_EXT_ERR_BUSY, "本作用域已写入文档，不能保存（写入提交后再保存）");
    if (f->saveUsed) return Fail(m, MM_EXT_ERR_BUSY, "本次回调已调用过 doc_save");
    std::string ps;
    if (pathUtf8) {
        r = ReadTextArg(m, pathUtf8, kMaxPath, "pathUtf8", ps);
        if (r) return r;
    }
    App& a = *g_app;
    std::wstring savePath;
    if (!ps.empty()) {
        savePath = Widen(ps);
        if (!savePath.empty() && savePath[0] != L'\\' && !(savePath.size() > 1 && savePath[1] == L':'))
            savePath = AbsolutePath(savePath);
    } else {
        savePath = a.doc.path;
    }
    if (savePath.empty()) return Fail(m, MM_EXT_ERR_NO_PATH, "文档尚未保存过，且未提供保存路径");
    f->saveUsed = true;

    std::string pathU = Narrow(savePath);
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_DOCUMENT_BEFORE_SAVE;
    ev.docRevision = g_rev;
    ev.u.save.path = pathU.c_str();
    ev.u.save.ok = 0;
    ev.u.save.reserved = 0;
    if (!DispatchReadOnlyHooks(a, MM_EXT_HOOK_DOCUMENT_BEFORE_SAVE, ev, true)) {
        LogLine(2, "host", "doc_save 被 DOCUMENT_BEFORE_SAVE Hook 否决：" + pathU);
        SetToast(a, L"保存已被扩展取消", 2400);
        return MM_EXT_ERR_VETOED;
    }

    bool wasDirty = a.doc.dirty;
    SyncViewToDoc(a);
    std::wstring werr;
    bool ok = WriteTextFile(savePath, a.doc.ToJson(true), &werr);
    if (ok) {
        a.doc.path = savePath;
        a.doc.title = FileStem(savePath);
        a.doc.dirty = false;
        a.versions.Bind(a.doc);
        if (wasDirty) a.versions.Save(a.doc, L"保存");
        a.versions.ClearRecovery();
        a.hasRecovery = false;
        UpdateVersionList(a);
        UpdateTitle(a);
        a.lastAutosave = NowMs();
        SetToast(a, L"已保存");
        if (a.hwnd) InvalidateRect(a.hwnd, nullptr, FALSE);
    } else {
        LogLine(0, m->id, "doc_save 写入失败：" + pathU + "（" + Narrow(werr) + "）");
    }

    ev.hookId = MM_EXT_HOOK_DOCUMENT_AFTER_SAVE;
    ev.docRevision = g_rev;
    ev.u.save.path = pathU.c_str();
    ev.u.save.ok = ok ? 1 : 0;
    DispatchWritableHooks(a, MM_EXT_HOOK_DOCUMENT_AFTER_SAVE, ev, L"");
    if (!ok) {
        SetToast(a, L"保存失败：" + FileName(savePath), 2600);
        return Fail(m, MM_EXT_ERR_IO, "写入文件失败：" + Narrow(werr));
    }
    LogLine(2, m->id, "doc_save 成功：" + pathU);
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_DocExportPng(void* ctx, const char* pathUtf8) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    std::string ps;
    r = ReadTextArg(m, pathUtf8, kMaxPath, "pathUtf8", ps);
    if (r) return r;
    if (ps.empty()) return Fail(m, MM_EXT_ERR_INVALID_ARG, "导出路径不能为空");
    std::wstring path = Widen(ps);
    if (!path.empty() && path[0] != L'\\' && !(path.size() > 1 && path[1] == L':')) path = AbsolutePath(path);
    App& a = *g_app;
    Relayout(a);   // 导出使用 layout.bounds；写事务未提交时也先保证布局最新
    std::wstring err;
    if (!WritePngFile(a, path, &err))
        return Fail(m, MM_EXT_ERR_IO, "PNG 导出失败：" + Narrow(err));
    LogLine(2, m->id, "doc_export_png 成功：" + Narrow(path));
    return MM_EXT_OK;
}

// ---- 视图（仅可写作用域）----
int32_t MM_EXT_CALL Host_ViewSelectNode(void* ctx, int32_t nodeId, uint32_t flags) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    Node* n = g_app->doc.NodeById(nodeId);
    if (!n) return Fail(m, MM_EXT_ERR_NOT_FOUND, "节点不存在：" + std::to_string(nodeId));
    g_app->selectedId = nodeId;
    g_app->selectedLinkId = 0;
    if (flags & MM_EXT_SELECT_REVEAL) EnsureVisible(*g_app, n, false);
    if (g_app->hwnd) InvalidateRect(g_app->hwnd, nullptr, FALSE);
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_ViewSelectLink(void* ctx, int32_t linkId, uint32_t flags) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    Link* l = g_app->doc.LinkById(linkId);
    if (!l) return Fail(m, MM_EXT_ERR_NOT_FOUND, "连线不存在：" + std::to_string(linkId));
    g_app->selectedLinkId = linkId;
    g_app->selectedId = 0;
    if (flags & MM_EXT_SELECT_REVEAL) {
        Node* from = g_app->doc.NodeById(l->from);
        Node* to = g_app->doc.NodeById(l->to);
        if (from && to) {
            RectF a = from->Rect();
            RectF b = to->Rect();
            float x0 = std::min(a.X, b.X), y0 = std::min(a.Y, b.Y);
            float x1 = std::max(a.X + a.Width, b.X + b.Width), y1 = std::max(a.Y + a.Height, b.Y + b.Height);
            CenterOn(*g_app, RectF(x0, y0, std::max(1.0f, x1 - x0), std::max(1.0f, y1 - y0)), false);
        }
    }
    if (g_app->hwnd) InvalidateRect(g_app->hwnd, nullptr, FALSE);
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL Host_ViewRefresh(void* ctx, uint32_t flags) {
    ClearErr();
    Module* m = M(ctx);
    int32_t r = CheckWrite(m);
    if (r) return r;
    App& a = *g_app;
    if (flags & MM_EXT_REFRESH_FIT) {
        FitView(a, false);
    } else if (flags & MM_EXT_REFRESH_REVEAL_SELECTION) {
        if (Node* n = a.doc.NodeById(a.selectedId)) EnsureVisible(a, n, false);
        else if (Link* l = a.doc.LinkById(a.selectedLinkId)) {
            Node* from = a.doc.NodeById(l->from);
            Node* to = a.doc.NodeById(l->to);
            if (from && to) {
                RectF ra = from->Rect(), rb = to->Rect();
                float x0 = std::min(ra.X, rb.X), y0 = std::min(ra.Y, rb.Y);
                float x1 = std::max(ra.X + ra.Width, rb.X + rb.Width), y1 = std::max(ra.Y + ra.Height, rb.Y + rb.Height);
                CenterOn(a, RectF(x0, y0, std::max(1.0f, x1 - x0), std::max(1.0f, y1 - y0)), false);
            }
        }
    }
    if (a.hwnd) InvalidateRect(a.hwnd, nullptr, FALSE);
    return MM_EXT_OK;
}

// ---------------------------------------------------------------------------
//  加载：宿主函数表初始化 / 模块校验 / LoadLibraryEx
// ---------------------------------------------------------------------------
void InitHostTable(Module* m) {
    std::memset(&m->host, 0, sizeof(m->host));
    MmExtHost& h = m->host;
    h.structSize = (uint32_t)sizeof(MmExtHost);
    h.abiMajor = MM_EXT_ABI_MAJOR;
    h.abiMinor = MM_EXT_ABI_MINOR;
    h.hostCtx = m;
    h.mainWindow = g_app ? (void*)g_app->hwnd : nullptr;
    h.alloc = &Host_Alloc;
    h.free_mem = &Host_FreeMem;
    h.last_error = &Host_LastError;
    h.log = &Host_Log;
    h.get_path = &Host_GetPath;
    h.post_to_ui = &Host_PostToUi;
    h.register_command = &Host_RegisterCommand;
    h.subscribe_hook = &Host_SubscribeHook;
    h.toast = &Host_Toast;
    h.execute_command = &Host_ExecuteCommand;
    h.doc_get_info = &Host_DocGetInfo;
    h.doc_list_nodes = &Host_DocListNodes;
    h.doc_get_node = &Host_DocGetNode;
    h.doc_node_text = &Host_DocNodeText;
    h.doc_list_links = &Host_DocListLinks;
    h.doc_get_link = &Host_DocGetLink;
    h.doc_link_label = &Host_DocLinkLabel;
    h.doc_get_title = &Host_DocGetTitle;
    h.doc_get_path = &Host_DocGetPath;
    h.doc_to_json = &Host_DocToJson;
    h.doc_add_child = &Host_DocAddChild;
    h.doc_add_center = &Host_DocAddCenter;
    h.doc_add_sibling = &Host_DocAddSibling;
    h.doc_set_text = &Host_DocSetText;
    h.doc_delete_node = &Host_DocDeleteNode;
    h.doc_reparent = &Host_DocReparent;
    h.doc_set_collapsed = &Host_DocSetCollapsed;
    h.doc_add_link = &Host_DocAddLink;
    h.doc_set_link_label = &Host_DocSetLinkLabel;
    h.doc_delete_link = &Host_DocDeleteLink;
    h.doc_set_undo_label = &Host_DocSetUndoLabel;
    h.doc_abort_edit = &Host_DocAbortEdit;
    h.doc_import_json = &Host_DocImportJson;
    h.doc_save = &Host_DocSave;
    h.doc_export_png = &Host_DocExportPng;
    h.view_select_node = &Host_ViewSelectNode;
    h.view_select_link = &Host_ViewSelectLink;
    h.view_refresh = &Host_ViewRefresh;
}

bool ValidateModuleDesc(const MmExtModule* d, Module& m, std::string& why) {
    if (d->structSize < MM_EXT_MODULE_V1_SIZE) { why = "MmExtModule.structSize 过小（需要 >= sizeof(MmExtModule)）"; return false; }
    if (d->abiMajor != MM_EXT_ABI_MAJOR) { why = "abiMajor=" + std::to_string(d->abiMajor) + "，宿主仅支持 1"; return false; }
    if (d->abiMinor > MM_EXT_ABI_MINOR) { why = "abiMinor=" + std::to_string(d->abiMinor) + " 高于宿主 1.0"; return false; }
    if (d->minHostMinor > MM_EXT_ABI_MINOR) { why = "minHostMinor=" + std::to_string(d->minHostMinor) + " 高于宿主 1.0"; return false; }
    if (!d->activate) { why = "activate 回调为空"; return false; }
    if (!d->id) { why = "id 为空"; return false; }
    size_t len = 0;
    if (!Utf8ValidLen(d->id, 64, &len)) { why = "id 非法 UTF-8 或过长"; return false; }
    m.id.assign(d->id, len);
    if (!validModuleId(m.id)) { why = "id 不合法（须匹配 [a-z0-9][a-z0-9.-]{2,63}，且不得为 mm / mm.*）"; return false; }
    if (!d->name || !Utf8ValidLen(d->name, kMaxName, &len) || len == 0) { why = "name 为空/非法或超过 128B"; return false; }
    m.name.assign(d->name, len);
    if (!d->version || !Utf8ValidLen(d->version, kMaxVersion, &len)) { why = "version 为空/非法或超过 48B"; return false; }
    m.version.assign(d->version, len);
    if (d->description) {
        if (!Utf8ValidLen(d->description, kMaxDescription, &len)) { why = "description 非法或超过 512B"; return false; }
        m.description.assign(d->description, len);
    }
    m.desc = *d;
    m.desc.structSize = (uint32_t)sizeof(MmExtModule);
    m.desc.id = m.id.c_str();
    m.desc.name = m.name.c_str();
    m.desc.version = m.version.c_str();
    m.desc.description = m.description.empty() ? nullptr : m.description.c_str();
    return true;
}

void RemoveModuleRegs(Module* m) {
    if (!m) return;
    g_commands.erase(std::remove_if(g_commands.begin(), g_commands.end(),
                                    [&](const std::unique_ptr<CommandRec>& c) { return c->mod == m; }),
                     g_commands.end());
    g_hooks.erase(std::remove_if(g_hooks.begin(), g_hooks.end(),
                                 [&](const std::unique_ptr<HookRec>& h) { return h->mod == m; }),
                  g_hooks.end());
    m->commandCount = 0;
    m->hookCount = 0;
}

void LoadOne(App& app, const std::wstring& file) {
    std::wstring name = FileName(file);
    if (g_modules.size() >= kMaxModules) {
        LogLine(0, "host", "跳过 " + Narrow(name) + "：模块数已达上限 32");
        return;
    }
    HMODULE hm = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hm) {
        LogLine(0, "host", "跳过 " + Narrow(name) + "：LoadLibraryExW 失败（错误码 " + std::to_string((unsigned long)GetLastError()) + "）");
        return;
    }
    auto mod = std::make_unique<Module>();
    mod->hmod = hm;
    mod->path = file;
    mod->dir = DirName(file);
    mod->loadIndex = g_nextLoadIndex++;
    InitHostTable(mod.get());

    using GetModuleFn = MmExtStatus(MM_EXT_CALL*)(uint32_t, uint32_t, const MmExtHost*, const MmExtModule**);
    GetModuleFn fn = reinterpret_cast<GetModuleFn>(GetProcAddress(hm, MM_EXT_ENTRY_NAME));
    if (!fn) {
        LogLine(0, "host", "跳过 " + Narrow(name) + "：缺少导出入口 " + MM_EXT_ENTRY_NAME);
        FreeLibrary(hm);
        return;
    }
    const MmExtModule* desc = nullptr;
    MmExtStatus st = MM_EXT_ERR_INTERNAL;
    bool entryThrew = false;
    try {
        st = fn(MM_EXT_ABI_MAJOR, MM_EXT_ABI_MINOR, &mod->host, &desc);
    } catch (...) {
        entryThrew = true;
    }
    if (entryThrew) {
        LogLine(0, "host", "跳过 " + Narrow(name) + "：MindMapExt_GetModule 抛出异常（保留映射，不卸载）");
        return;
    }
    if (st != MM_EXT_OK || !desc) {
        LogLine(0, "host", "跳过 " + Narrow(name) + "：MindMapExt_GetModule 返回 " + std::to_string(st));
        FreeLibrary(hm);
        return;
    }
    std::string why;
    if (!ValidateModuleDesc(desc, *mod, why)) {
        LogLine(0, "host", "跳过 " + Narrow(name) + "：" + why);
        FreeLibrary(hm);
        return;
    }
    for (const auto& existing : g_modules) {
        if (existing->id == mod->id) {
            LogLine(0, "host", "跳过 " + Narrow(name) + "：模块 id 重复（先加载者生效）：" + mod->id);
            FreeLibrary(hm);
            return;
        }
    }
    Module* m = mod.get();
    g_modules.push_back(std::move(mod));

    size_t depth = PushFrame(FrameKind::Activate, m, false, L"");
    MmExtStatus ast = MM_EXT_ERR_INTERNAL;
    bool actThrew = false;
    try {
        ast = m->desc.activate(m->desc.userData, &m->host);
    } catch (...) {
        actThrew = true;
    }
    g_frames.resize(depth);
    if (actThrew) {
        FaultModule(m, "activate 回调抛出异常");
        LogLine(0, "host", "模块 activate 异常，已隔离并保留映射：" + m->id);
        return;
    }
    if (ast != MM_EXT_OK) {
        LogLine(0, "host", "模块 " + m->id + " activate 返回 " + std::to_string(ast) + "，回滚注册并卸载");
        RemoveModuleRegs(m);
        if (m->faulted) return;   // 激活期间已故障：保留映射
        for (auto it = g_modules.begin(); it != g_modules.end(); ++it) {
            if (it->get() == m) { g_modules.erase(it); break; }
        }
        FreeLibrary(hm);
        return;
    }
    m->active = true;
    LogLine(2, m->id, "已加载 " + m->name + " " + m->version + "（" + std::to_string(m->commandCount) + " 条命令，" +
                          std::to_string(m->hookCount) + " 个 Hook）");
}

void LoadDir(App& app, const std::wstring& dir, const wchar_t* origin) {
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        LogLine(2, "host", "扩展目录不存在（" + Narrow(origin) + "）：" + Narrow(dir));
        return;
    }
    std::vector<std::wstring> files = ListFiles(dir, L"*.dll");
    std::sort(files.begin(), files.end(), [](const std::wstring& a, const std::wstring& b) {
        return ToLower(FileName(a)) < ToLower(FileName(b));
    });
    for (const auto& f : files) LoadOne(app, f);
}

void SchedulePump(App& app) {
    if (app.hwnd) PostMessageW(app.hwnd, MM_EXTENSION_WM_DISPATCH, 0, 0);
}

bool PopPost(PostRec& out) {
    bool ok = false;
    AcquireSRWLockExclusive(&g_postLock);
    if (!g_posts.empty()) {
        out = g_posts.front();
        g_posts.pop_front();
        ok = true;
    }
    ReleaseSRWLockExclusive(&g_postLock);
    return ok;
}

void DispatchChanged(App& app) {
    if (!g_pendingReasons) return;
    uint32_t reasons = g_pendingReasons;
    g_pendingReasons = 0;
    g_rev++;
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_DOCUMENT_CHANGED;
    ev.docRevision = g_rev;
    ev.u.document.reasons = reasons;
    ev.u.document.reserved = 0;
    DispatchReadOnlyHooks(app, MM_EXT_HOOK_DOCUMENT_CHANGED, ev, false);
}

void PumpInternal(App& app) {
    if (g_pumping) return;
    g_pumping = true;
    int spins = 0;
    for (;;) {
        if (g_pendingReasons) DispatchChanged(app);
        PostRec p{};
        if (!PopPost(p)) break;
        if (!p.mod || !p.mod->active || p.mod->faulted || !p.fn) continue;
        size_t depth = PushFrame(FrameKind::Posted, p.mod, true, L"扩展：" + ModuleLabel(p.mod));
        bool threw = false;
        try {
            p.fn(p.userData, &p.mod->host);
        } catch (...) {
            threw = true;
        }
        CallFrame& fr = g_frames[depth];
        if (threw) {
            RollbackFrame(app, fr);
            g_frames.pop_back();
            FaultModule(p.mod, "post_to_ui 回调抛出异常（已回滚本次写入）");
        } else if (fr.abortRequested) {
            RollbackFrame(app, fr);
            g_frames.pop_back();
        } else {
            CommitFrame(app, fr);
            g_frames.pop_back();
        }
        if (++spins > 100000) break;
    }
    g_pumping = false;
}

}  // namespace

// ===========================================================================
//  内部胶水接口（extension_host.h）
// ===========================================================================
void ExtensionHost_LoadAll(App& app, const std::wstring& explicitDir, bool noExtensions, bool autoLoad) {
    if (g_app) return;
    g_app = &app;
    g_uiThread = GetCurrentThreadId();
    g_postsClosed = false;
    g_inExtWrite = false;
    g_pendingReasons = 0;
    g_frames.clear();
    g_frames.reserve(32);
    g_rev = 1;
    if (noExtensions) return;   // 完全跳过：不发现、不加载、不写日志
    if (!explicitDir.empty()) {
        std::wstring dir = AbsolutePath(explicitDir);
        LogLine(2, "host", "扩展宿主加载（仅 --extensions-dir）：" + Narrow(dir));
        LoadDir(app, dir, L"--extensions-dir");
    } else if (autoLoad) {
        LogLine(2, "host", "扩展宿主自动发现：用户扩展目录 + <exe>\\extensions");
        LoadDir(app, JoinPath(AppDataDir(), L"extensions"), L"user");
        LoadDir(app, JoinPath(ExeDir(), L"extensions"), L"exe");
    } else {
        // 无界面/测试模式且未显式指定目录：不自动加载，也不写日志。
        return;
    }
    LogLine(2, "host", "扩展加载阶段结束：成功 " +
                           std::to_string(std::count_if(g_modules.begin(), g_modules.end(),
                                                        [](const std::unique_ptr<Module>& m) { return m->active && !m->faulted; })) +
                           " 个模块，跳过/失败见上文");
}

void ExtensionHost_Ready(App& app) {
    if (!g_app || g_modules.empty()) return;
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_APP_READY;
    ev.docRevision = g_rev;
    ev.host = nullptr;
    DispatchReadOnlyHooks(app, MM_EXT_HOOK_APP_READY, ev, false);
    int readyCount = 0;
    for (auto& up : g_modules) {
        if (up->active && !up->faulted) {
            up->ready = true;
            ++readyCount;
        }
    }
    LogLine(2, "host", "APP_READY 已派发（就绪模块 " + std::to_string(readyCount) + " 个）");
}

void ExtensionHost_UnloadAll(App& app) {
    (void)app;
    if (!g_app) return;
    if (!g_modules.empty()) {
        g_postsClosed = true;
        {
            AcquireSRWLockExclusive(&g_postLock);
            g_posts.clear();
            ReleaseSRWLockExclusive(&g_postLock);
        }
        g_pendingReasons = 0;
        MmExtEvent ev{};
        ev.structSize = (uint32_t)sizeof(MmExtEvent);
        ev.hookId = MM_EXT_HOOK_APP_SHUTDOWN;
        ev.docRevision = g_rev;
        DispatchReadOnlyHooks(*g_app, MM_EXT_HOOK_APP_SHUTDOWN, ev, false);

        int deactivated = 0;
        for (int i = (int)g_modules.size() - 1; i >= 0; --i) {
            Module* m = g_modules[(size_t)i].get();
            if (!m->active || m->faulted) continue;
            size_t depth = PushFrame(FrameKind::Deactivate, m, false, L"");
            bool threw = false;
            if (m->desc.deactivate) {
                try {
                    m->desc.deactivate(m->desc.userData);
                } catch (...) {
                    threw = true;
                }
            }
            g_frames.resize(depth);
            m->active = false;
            if (threw) FaultModule(m, "deactivate 回调抛出异常");
            else ++deactivated;
        }
        g_commands.clear();
        g_hooks.clear();
        int freed = 0;
        for (int i = (int)g_modules.size() - 1; i >= 0; --i) {
            Module* m = g_modules[(size_t)i].get();
            if (m->faulted) continue;
            if (m->hmod) {
                FreeLibrary(m->hmod);
                m->hmod = nullptr;
                ++freed;
            }
        }
        for (auto& up : g_modules) {
            if (up->faulted) g_zombies.push_back(std::move(up));
        }
        g_modules.clear();
        LogLine(2, "host", "扩展宿主已卸载：deactivate " + std::to_string(deactivated) + " 个模块，FreeLibrary " +
                               std::to_string(freed) + " 个 DLL" +
                               (g_zombies.empty() ? std::string() : "；已隔离模块保留映射 " + std::to_string(g_zombies.size()) + " 个"));
    }
    g_pendingReasons = 0;
    g_postsClosed = false;
    g_app = nullptr;
}

void ExtensionHost_Pump(App& app) {
    if (!g_app || g_modules.empty()) {
        g_pendingReasons = 0;
        return;
    }
    PumpInternal(app);
}

bool ExtensionHost_HasCommands(const App& app) {
    (void)app;
    if (!g_app || g_modules.empty()) return false;
    for (const auto& c : g_commands) {
        if ((c->flags & MM_EXT_CMD_FLAG_HIDDEN) == 0 && c->mod && c->mod->active && !c->mod->faulted) return true;
    }
    return false;
}

bool ExtensionHost_TryShortcut(App& app, int vk, bool ctrl, bool shift) {
    if (!g_app || g_modules.empty() || vk == 0) return false;
    uint32_t mods = (ctrl ? kModCtrl : 0u) | (shift ? kModShift : 0u);
    for (const auto& up : g_commands) {
        CommandRec* c = up.get();
        if (!c->hasShortcut || c->vk != vk || c->mods != mods) continue;
        if (!c->mod || !c->mod->active || c->mod->faulted) continue;
        if (!EvalEnabled(app, c)) return false;   // 禁用：不消费按键
        RunExtensionCommand(app, c, false);
        return true;
    }
    return false;
}

bool ExtensionHost_OnBeforeCommand(App& app, Cmd cmd) {
    if (!g_app || g_modules.empty()) return true;
    if (cmd == Cmd::None || cmd == Cmd::Extensions) return true;
    const BuiltinCmd* def = FindBuiltinByCmd(cmd);
    if (!def) return true;
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_COMMAND_BEFORE;
    ev.docRevision = g_rev;
    ev.u.command.commandId = def->name;
    ev.u.command.isExtension = 0;
    ev.u.command.reserved = 0;
    g_lastBuiltinVeto = false;
    bool ok = DispatchReadOnlyHooks(app, MM_EXT_HOOK_COMMAND_BEFORE, ev, true);
    if (!ok) {
        g_lastBuiltinVeto = true;
        SetToast(app, L"操作已被扩展取消", 2200);
        LogLine(2, "host", std::string("内置命令被 Hook 否决：mm:") + def->name);
    }
    return ok;
}

void ExtensionHost_OnAfterCommand(App& app, Cmd cmd) {
    if (!g_app || g_modules.empty()) return;
    if (cmd == Cmd::None || cmd == Cmd::Extensions) return;
    const BuiltinCmd* def = FindBuiltinByCmd(cmd);
    if (!def) return;
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_COMMAND_AFTER;
    ev.docRevision = g_rev;
    ev.u.command.commandId = def->name;
    ev.u.command.isExtension = 0;
    ev.u.command.reserved = 0;
    DispatchWritableHooks(app, MM_EXT_HOOK_COMMAND_AFTER, ev, L"");
}

void ExtensionHost_OnEditCommitted(App& app, int nodeId, int linkId, bool isNew, const std::wstring& oldText,
                                   const std::wstring& newText) {
    if (!g_app || g_modules.empty()) return;
    std::string oldU = Narrow(oldText);
    std::string newU = Narrow(newText);
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_EDIT_COMMITTED;
    ev.docRevision = g_rev;
    ev.u.edit.nodeId = nodeId;
    ev.u.edit.linkId = linkId;
    ev.u.edit.isNew = isNew ? 1u : 0u;
    ev.u.edit.reserved = 0;
    ev.u.edit.oldText = oldU.c_str();
    ev.u.edit.newText = newU.c_str();
    DispatchWritableHooks(app, MM_EXT_HOOK_EDIT_COMMITTED, ev, L"");
}

bool ExtensionHost_OnBeforeSave(App& app, const std::wstring& path) {
    if (!g_app || g_modules.empty()) return true;
    std::string pathU = Narrow(path);
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_DOCUMENT_BEFORE_SAVE;
    ev.docRevision = g_rev;
    ev.u.save.path = pathU.c_str();
    ev.u.save.ok = 0;
    ev.u.save.reserved = 0;
    bool ok = DispatchReadOnlyHooks(app, MM_EXT_HOOK_DOCUMENT_BEFORE_SAVE, ev, true);
    if (!ok) {
        SetToast(app, L"保存已被扩展取消", 2400);
        LogLine(2, "host", "保存被 Hook 否决：" + pathU);
    }
    return ok;
}

void ExtensionHost_OnAfterSave(App& app, const std::wstring& path, bool ok) {
    if (!g_app || g_modules.empty()) return;
    std::string pathU = Narrow(path);
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_DOCUMENT_AFTER_SAVE;
    ev.docRevision = g_rev;
    ev.u.save.path = pathU.c_str();
    ev.u.save.ok = ok ? 1 : 0;
    ev.u.save.reserved = 0;
    DispatchWritableHooks(app, MM_EXT_HOOK_DOCUMENT_AFTER_SAVE, ev, L"");
}

void ExtensionHost_OnAfterOpen(App& app, const std::wstring& path, int kind) {
    if (!g_app || g_modules.empty()) return;
    std::string pathU = Narrow(path);
    MmExtEvent ev{};
    ev.structSize = (uint32_t)sizeof(MmExtEvent);
    ev.hookId = MM_EXT_HOOK_DOCUMENT_AFTER_OPEN;
    ev.docRevision = g_rev;
    ev.u.open.path = pathU.c_str();
    ev.u.open.kind = (uint32_t)kind;
    ev.u.open.reserved = 0;
    DispatchWritableHooks(app, MM_EXT_HOOK_DOCUMENT_AFTER_OPEN, ev, L"");
}

void ExtensionHost_NotifyDocumentChanged(App& app, uint32_t reasons) {
    if (!g_app || g_modules.empty()) return;
    g_rev++;
    if (g_inExtWrite && IsWritableFrame(TopFrame())) {
        TopFrame()->pendingChanged = true;
        return;
    }
    g_pendingReasons |= (reasons ? reasons : MM_EXT_CHANGE_OTHER);
    SchedulePump(app);
}

void ExtensionHost_ShowMenu(App& app, POINT screen) {
    if (!g_app || g_modules.empty()) return;
    CommitEdit(app, false);
    HMENU root = BuildRootMenu(app);
    if (!root) return;
    int cmd = (int)TrackPopupMenu(root, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, app.hwnd, nullptr);
    DestroyMenu(root);
    if (cmd != 0) ExtensionHost_HandleMenuCommand(app, cmd);
}

void ExtensionHost_AppendContextMenu(App& app, HMENU menu) {
    if (!g_app || g_modules.empty() || !menu) return;
    HMENU root = BuildRootMenu(app);
    if (!root) return;
    if (!AppendMenuW(menu, MF_SEPARATOR, 0, nullptr) ||
        !AppendMenuW(menu, MF_POPUP, (UINT_PTR)root, L"扩展")) {
        DestroyMenu(root);
    }
}

bool ExtensionHost_HandleMenuCommand(App& app, int cmd) {
    if (cmd < (int)kMenuIdBase || cmd > (int)kMenuIdLast) return false;
    if (!g_app || g_modules.empty()) return true;
    size_t idx = (size_t)(cmd - (int)kMenuIdBase);
    if (idx >= g_commands.size()) return true;
    CommandRec* c = g_commands[idx].get();
    if (!c || !c->mod || !c->mod->active || c->mod->faulted) return true;
    RunExtensionCommand(app, c, true);
    return true;
}

int ExtensionHost_RunCommandById(App& app, const std::string& canonicalId) {
    if (!g_app) return MM_EXT_ERR_NOT_FOUND;
    if (canonicalId.compare(0, 3, "mm:") == 0) {
        const BuiltinCmd* b = FindBuiltinByName(canonicalId.substr(3));
        if (!b) {
            LogLine(1, "host", "--run-ext-command：未知内置命令 " + canonicalId);
            return MM_EXT_ERR_NOT_FOUND;
        }
        if (!b->executable) {
            LogLine(1, "host", "--run-ext-command：内置命令不可执行 " + canonicalId);
            return MM_EXT_ERR_UNAVAILABLE;
        }
        g_lastBuiltinVeto = false;
        Command(app, b->cmd);
        return g_lastBuiltinVeto ? MM_EXT_ERR_VETOED : MM_EXT_OK;
    }
    CommandRec* c = FindCommand(canonicalId);
    if (!c) {
        LogLine(1, "host", "--run-ext-command：未找到命令 " + canonicalId + "（扩展是否已加载？）");
        return MM_EXT_ERR_NOT_FOUND;
    }
    int st = RunExtensionCommand(app, c, true);
    if (st != MM_EXT_OK) LogLine(1, "host", "--run-ext-command：命令 " + canonicalId + " 返回 " + std::to_string(st));
    return st;
}

int ExtensionHost_CommandCount() {
    return (int)g_commands.size();
}

}  // namespace mm
