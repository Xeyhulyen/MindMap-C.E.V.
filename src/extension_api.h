/* MindMapC.E.V. Extension ABI 1.0 — public, pure C.  File: src/extension_api.h
 * 扩展定义 MM_EXTENSION_BUILD 后包含；不要包含 mm.h / windows.h / STL。
 * x64 Windows；字符串 UTF-8 + NUL；跨边界均为 C POD；语义见 docs/extension-api.md 与
 * docs/extension-api-design.md。只追加字段/函数：破坏性改动必须升 MM_EXT_ABI_MAJOR。
 *
 * 版本握手：宿主 MM_EXT_ABI_MAJOR/MINOR = 1/0；扩展的 abiMajor==宿主 major，
 * abiMinor<=宿主 minor，且 minHostMinor<=宿主 minor，否则入口返回 MM_EXT_ERR_ABI。
 */
#ifndef MINDMAP_EXTENSION_API_H
#define MINDMAP_EXTENSION_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(_WIN32) || !defined(_WIN64)
#  error "MindMapC.E.V. Extension ABI 1.0 requires x64 Windows"
#endif
#if defined(MM_EXTENSION_BUILD)
#  define MM_EXT_EXPORT __declspec(dllexport)
#else
#  define MM_EXT_EXPORT
#endif
#define MM_EXT_CALL __cdecl

#define MM_EXT_ABI_MAJOR 1u
#define MM_EXT_ABI_MINOR 0u
#define MM_EXT_ENTRY_NAME "MindMapExt_GetModule"

/* 限额（宿主常量，字节数不含 NUL）：模块 32；命令 64/模块、256 总；Hook 32/模块、256 总；
 * post 4096；文字 64KiB；路径 32KiB；JSON 64MiB；超限返回 LIMIT/INVALID_ARG。 */

typedef int32_t MmExtStatus;
enum {
    MM_EXT_OK = 0,
    MM_EXT_VETO = 1,                    /* 仅否决型 Hook：任何非 0 均为否决 */
    MM_EXT_ERR_UNKNOWN = -1,            MM_EXT_ERR_INVALID_ARG = -2,
    MM_EXT_ERR_ABI = -3,                MM_EXT_ERR_NOT_FOUND = -4,
    MM_EXT_ERR_DUPLICATE = -5,          MM_EXT_ERR_SHORTCUT_CONFLICT = -6,
    MM_EXT_ERR_READ_ONLY = -7,          MM_EXT_ERR_BUSY = -8,
    MM_EXT_ERR_WRONG_THREAD = -9,       MM_EXT_ERR_LIMIT = -10,
    MM_EXT_ERR_IO = -11,                MM_EXT_ERR_PARSE = -12,
    MM_EXT_ERR_NO_PATH = -13,           MM_EXT_ERR_VETOED = -14,
    MM_EXT_ERR_DISABLED = -15,          MM_EXT_ERR_UNAVAILABLE = -16,
    MM_EXT_ERR_INTERNAL = -17,          MM_EXT_ERR_BUFFER_TOO_SMALL = -18
};

typedef struct MmExtHost MmExtHost;     /* 函数表定义见下 */

/* host->get_path */
enum { MM_EXT_PATH_DATA = 0, MM_EXT_PATH_EXTENSION = 1, MM_EXT_PATH_USER = 2, MM_EXT_PATH_APP = 3 };
/* document.changed 的 reasons 位掩码 */
enum {
    MM_EXT_CHANGE_EDIT = 1u << 0, MM_EXT_CHANGE_EXTENSION = 1u << 1,
    MM_EXT_CHANGE_OPEN = 1u << 2, MM_EXT_CHANGE_OTHER = 1u << 3
};
/* document.afterOpen 的 kind */
enum { MM_EXT_OPEN_FILE = 1, MM_EXT_OPEN_NEW = 2, MM_EXT_OPEN_IMPORT = 3 };
/* view_select_* / view_refresh flags */
enum { MM_EXT_SELECT_REVEAL = 1u << 0 };
enum { MM_EXT_REFRESH_FIT = 1u << 0, MM_EXT_REFRESH_REVEAL_SELECTION = 1u << 1 };
/* log levels */
enum { MM_EXT_LOG_ERROR = 0, MM_EXT_LOG_WARN = 1, MM_EXT_LOG_INFO = 2, MM_EXT_LOG_DEBUG = 3 };
/* command flags / hook priority */
enum { MM_EXT_CMD_FLAG_HIDDEN = 1u << 0 };
enum { MM_EXT_PRIORITY_DEFAULT = 100 };   /* subscribe_hook: 0..1000，越小越先 */

/* Hook ids */
enum {
    MM_EXT_HOOK_APP_READY = 1,              MM_EXT_HOOK_APP_SHUTDOWN = 2,
    MM_EXT_HOOK_COMMAND_BEFORE = 3,         MM_EXT_HOOK_COMMAND_AFTER = 4,
    MM_EXT_HOOK_EDIT_COMMITTED = 5,         MM_EXT_HOOK_DOCUMENT_CHANGED = 6,
    MM_EXT_HOOK_DOCUMENT_BEFORE_SAVE = 7,   MM_EXT_HOOK_DOCUMENT_AFTER_SAVE = 8,
    MM_EXT_HOOK_DOCUMENT_AFTER_OPEN = 9
};

/* 只读数据视图：调用方先设 structSize = sizeof(...)（可更大，宿主只写已知前缀） */
typedef struct MmExtDocInfo {
    uint32_t structSize;
    int32_t  nodeCount, linkCount, centerCount, firstCenterId;
    int32_t  selectedNodeId, selectedLinkId;
    uint32_t dirty, reserved;
    uint64_t revision;                  /* 单调修订号；仅用于失效判断 */
} MmExtDocInfo;

typedef struct MmExtNode {
    uint32_t structSize;
    int32_t  id, parentId, firstChildId, nextSiblingId, childCount;
    int32_t  depth, color;              /* depth：中心=0；布局后才准确 */
    uint32_t collapsed, hasImage;
    int32_t  imageWidth, imageHeight;
    float    offsetX, offsetY;
} MmExtNode;

typedef struct MmExtLink {
    uint32_t structSize;
    int32_t  id, fromId, toId, color;
    uint32_t customCurve;
    float    t1x, t1y, t2x, t2y;
} MmExtLink;

typedef struct MmExtCommandEvent { const char* commandId; uint32_t isExtension, reserved; } MmExtCommandEvent;
typedef struct MmExtEditEvent {
    int32_t nodeId, linkId; uint32_t isNew, reserved; const char* oldText; const char* newText;
} MmExtEditEvent;
typedef struct MmExtSaveEvent { const char* path; int32_t ok; uint32_t reserved; } MmExtSaveEvent;
typedef struct MmExtOpenEvent { const char* path; uint32_t kind, reserved; } MmExtOpenEvent;
typedef struct MmExtDocumentEvent { uint32_t reasons, reserved; } MmExtDocumentEvent;

typedef struct MmExtEvent {
    uint32_t structSize;                /* 宿主填 sizeof(MmExtEvent) */
    uint32_t hookId;
    uint64_t docRevision;
    const MmExtHost* host;
    union {
        MmExtCommandEvent command; MmExtEditEvent edit; MmExtSaveEvent save;
        MmExtOpenEvent open; MmExtDocumentEvent document;
    } u;
} MmExtEvent;

typedef int32_t  (MM_EXT_CALL *MmExtHookFn)(void* userData, uint32_t hookId, const MmExtEvent* event);
typedef void     (MM_EXT_CALL *MmExtPostedFn)(void* userData, const MmExtHost* host);
typedef uint32_t (MM_EXT_CALL *MmExtCommandEnabledFn)(void* userData); /* 0 禁用 / 非 0 启用 */
typedef MmExtStatus (MM_EXT_CALL *MmExtCommandInvokeFn)(void* userData, const char* commandId);

typedef struct MmExtCommand {
    uint32_t structSize;                /* = sizeof(MmExtCommand) */
    uint32_t flags;                     /* MM_EXT_CMD_FLAG_* */
    const char* id;                     /* 本地 id：[a-z0-9][a-z0-9._-]{0,47} */
    const char* title;                  /* 菜单文本，UTF-8 ≤128B */
    const char* shortcut;               /* 可选，如 "Ctrl+Shift+U"；NULL/"" = 无快捷键 */
    MmExtCommandEnabledFn enabled;      /* 可选；只读、快速 */
    MmExtCommandInvokeFn invoke;        /* 必填 */
    void* userData;
} MmExtCommand;
#define MM_EXT_COMMAND_V1_SIZE ((uint32_t)sizeof(MmExtCommand))

typedef struct MmExtModule {
    uint32_t structSize;                /* = sizeof(MmExtModule) */
    uint32_t abiMajor, abiMinor, minHostMinor;
    const char* id;                     /* 全局唯一；[a-z0-9][a-z0-9.-]{2,63}；不得为 mm 或 mm.* */
    const char* name;                   /* 显示名，≤128B */
    const char* version;                /* ≤48B */
    const char* description;            /* 可选，≤512B */
    void* userData;
    MmExtStatus (MM_EXT_CALL *activate)(void* userData, const MmExtHost* host); /* 必填 */
    void (MM_EXT_CALL *deactivate)(void* userData);                            /* 可选 */
} MmExtModule;
#define MM_EXT_MODULE_V1_SIZE ((uint32_t)sizeof(MmExtModule))

/* 宿主函数表：前 4 字段跨 major 稳定；第一个参数恒为 host->hostCtx（每个模块各有一份表）。
 * 除 post_to_ui/log/alloc/free_mem/last_error 外均仅 UI 线程；所有权/作用域见 docs/extension-api.md。 */
struct MmExtHost {
    uint32_t structSize, abiMajor, abiMinor, reserved0;
    void* hostCtx;
    void* mainWindow;                   /* 主窗口 HWND；仅作 owner，勿销毁/子类化 */

    void*       (MM_EXT_CALL *alloc)(void* ctx, size_t bytes);
    void        (MM_EXT_CALL *free_mem)(void* ctx, void* ptr);
    const char* (MM_EXT_CALL *last_error)(void* ctx);
    void        (MM_EXT_CALL *log)(void* ctx, int32_t level, const char* message);
    char*       (MM_EXT_CALL *get_path)(void* ctx, uint32_t pathKind);
    int32_t     (MM_EXT_CALL *post_to_ui)(void* ctx, MmExtPostedFn fn, void* userData);

    int32_t     (MM_EXT_CALL *register_command)(void* ctx, const MmExtCommand* command);
    int32_t     (MM_EXT_CALL *subscribe_hook)(void* ctx, uint32_t hookId, uint32_t priority,
                                              MmExtHookFn fn, void* userData);

    void        (MM_EXT_CALL *toast)(void* ctx, const char* text, uint32_t durationMs);
    int32_t     (MM_EXT_CALL *execute_command)(void* ctx, const char* commandId);

    int32_t     (MM_EXT_CALL *doc_get_info)(void* ctx, MmExtDocInfo* out);
    int32_t     (MM_EXT_CALL *doc_list_nodes)(void* ctx, int32_t* ids, uint32_t capacity, uint32_t* outCount);
    int32_t     (MM_EXT_CALL *doc_get_node)(void* ctx, int32_t nodeId, MmExtNode* out);
    char*       (MM_EXT_CALL *doc_node_text)(void* ctx, int32_t nodeId);
    int32_t     (MM_EXT_CALL *doc_list_links)(void* ctx, int32_t* ids, uint32_t capacity, uint32_t* outCount);
    int32_t     (MM_EXT_CALL *doc_get_link)(void* ctx, int32_t linkId, MmExtLink* out);
    char*       (MM_EXT_CALL *doc_link_label)(void* ctx, int32_t linkId);
    char*       (MM_EXT_CALL *doc_get_title)(void* ctx);
    char*       (MM_EXT_CALL *doc_get_path)(void* ctx);
    char*       (MM_EXT_CALL *doc_to_json)(void* ctx, uint32_t pretty);

    int32_t     (MM_EXT_CALL *doc_add_child)(void* ctx, int32_t parentId, const char* text, int32_t* outId);
    int32_t     (MM_EXT_CALL *doc_add_center)(void* ctx, const char* text, int32_t* outId);
    int32_t     (MM_EXT_CALL *doc_add_sibling)(void* ctx, int32_t siblingId, const char* text, int32_t* outId);
    int32_t     (MM_EXT_CALL *doc_set_text)(void* ctx, int32_t nodeId, const char* text);
    int32_t     (MM_EXT_CALL *doc_delete_node)(void* ctx, int32_t nodeId);
    int32_t     (MM_EXT_CALL *doc_reparent)(void* ctx, int32_t nodeId, int32_t newParentId);
    int32_t     (MM_EXT_CALL *doc_set_collapsed)(void* ctx, int32_t nodeId, uint32_t collapsed);
    int32_t     (MM_EXT_CALL *doc_add_link)(void* ctx, int32_t fromId, int32_t toId,
                                            const char* label, int32_t* outLinkId);
    int32_t     (MM_EXT_CALL *doc_set_link_label)(void* ctx, int32_t linkId, const char* label);
    int32_t     (MM_EXT_CALL *doc_delete_link)(void* ctx, int32_t linkId);
    int32_t     (MM_EXT_CALL *doc_set_undo_label)(void* ctx, const char* label);
    int32_t     (MM_EXT_CALL *doc_abort_edit)(void* ctx);
    int32_t     (MM_EXT_CALL *doc_import_json)(void* ctx, const char* jsonUtf8);
    int32_t     (MM_EXT_CALL *doc_save)(void* ctx, const char* pathUtf8);
    int32_t     (MM_EXT_CALL *doc_export_png)(void* ctx, const char* pathUtf8);

    int32_t     (MM_EXT_CALL *view_select_node)(void* ctx, int32_t nodeId, uint32_t flags);
    int32_t     (MM_EXT_CALL *view_select_link)(void* ctx, int32_t linkId, uint32_t flags);
    int32_t     (MM_EXT_CALL *view_refresh)(void* ctx, uint32_t flags);
};
#define MM_EXT_HOST_V1_SIZE ((uint32_t)sizeof(MmExtHost))

/* 导出入口：成功写 *outModule；ABI 不兼容返回 MM_EXT_ERR_ABI。x64 下名称不修饰、不用序号。 */
MM_EXT_EXPORT MmExtStatus MM_EXT_CALL MindMapExt_GetModule(
    uint32_t hostAbiMajor, uint32_t hostAbiMinor,
    const MmExtHost* host, const MmExtModule** outModule);

#ifdef __cplusplus
}  /* extern "C" */
#endif
#endif /* MINDMAP_EXTENSION_API_H */
