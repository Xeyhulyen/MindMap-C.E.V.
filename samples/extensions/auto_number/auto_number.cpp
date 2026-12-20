// ============================================================================
//  MindMapC.E.V. 示例扩展：自动编号（Auto Number）
//  独立 DLL，仅依赖公开 C ABI（src/extension_api.h），不包含宿主内部头文件。
//
//  可见命令：number-children「给选中节点的子节点编号」 Ctrl+Shift+U
//            把选中节点（未选中则第一个中心主题）的直接子节点改名为 "1. 原文"、"2. 原文"…
//            整体一条撤销记录（隐式事务由宿主管理）。
//  隐藏命令（不进菜单，仅用于 --run-ext-command 自动化验证）：
//    number-children-fail  写入后返回失败 → 宿主应回滚文档/选择/撤销，退出码非 0
//    abort-after-write     写入后调用 doc_abort_edit → 宿主应回滚并返回 VETOED
//    post-number           通过 post_to_ui 在 UI 队列轮次里编号（测试投递队列）
//    undo-via-execute      通过 execute_command("mm:edit.undo") 撤销上一条命令
//    save-now              调用 doc_save(NULL) 保存到当前文档路径（触发保存 Hook）
//    arm-veto-save         让下一次 DOCUMENT_BEFORE_SAVE 返回 1（测试保存否决）
//  Hook：全部 9 个核心 Hook 都写日志（host->log → extensions.log），便于验证生命周期。
//
//  构建：powershell -File tools\build-extensions.ps1
//        或 cl /nologo /std:c++20 /EHsc /MT /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /LD /I src ^
//             samples\extensions\auto_number\auto_number.cpp /Fe:build\ext-demo\auto_number.dll
// ============================================================================
#define MM_EXTENSION_BUILD
#include "extension_api.h"

#include <cstdarg>
#include <cstdio>
#include <string>

namespace {

const MmExtHost* g_host = nullptr;
void* g_ctx = nullptr;
bool g_vetoNextSave = false;

void LogFmt(const char* fmt, ...) {
    if (!g_host || !g_ctx) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    g_host->log(g_ctx, MM_EXT_LOG_INFO, buf);
}

const char* Safe(const char* s) { return s ? s : "(null)"; }

// 给选中节点的直接子节点编号。失败时由宿主回滚（本扩展不自行改回）。
MmExtStatus NumberChildren(bool failAfterFirst, bool abortAfterFirst) {
    if (!g_host) return MM_EXT_ERR_INTERNAL;
    MmExtDocInfo info{};
    info.structSize = sizeof(info);
    MmExtStatus st = g_host->doc_get_info(g_ctx, &info);
    if (st != MM_EXT_OK) return st;
    int parentId = info.selectedNodeId ? info.selectedNodeId : info.firstCenterId;
    MmExtNode parent{};
    parent.structSize = sizeof(parent);
    st = g_host->doc_get_node(g_ctx, parentId, &parent);
    if (st != MM_EXT_OK) return MM_EXT_ERR_NOT_FOUND;
    if (parent.childCount == 0) {
        g_host->toast(g_ctx, "选中的节点没有子节点", 1800);
        return MM_EXT_OK;
    }
    // 首次写前命名本次隐式撤销事务（成功提交后 Ctrl+Z 显示该标签）
    g_host->doc_set_undo_label(g_ctx, "给子节点编号");
    int index = 1;
    int id = parent.firstChildId;
    int changed = 0;
    while (id != 0) {
        MmExtNode child{};
        child.structSize = sizeof(child);
        if (g_host->doc_get_node(g_ctx, id, &child) != MM_EXT_OK) break;
        char* oldText = g_host->doc_node_text(g_ctx, id);   // 宿主分配 → 必须 free_mem
        std::string text = std::to_string(index) + ". " + (oldText ? oldText : "");
        if (oldText) g_host->free_mem(g_ctx, oldText);
        st = g_host->doc_set_text(g_ctx, id, text.c_str());
        if (st != MM_EXT_OK) return st;
        ++changed;
        if (failAfterFirst) return MM_EXT_ERR_INTERNAL;   // 宿主应回滚已写入的编号
        if (abortAfterFirst) {
            g_host->doc_abort_edit(g_ctx);                 // 请求回滚；宿主返回 VETOED
            return MM_EXT_OK;
        }
        id = child.nextSiblingId;                          // 用旧快照的 sibling 链推进
        ++index;
    }
    char msg[128];
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "已为 %d 个子节点编号（Ctrl+Z 可整体撤销）", changed);
    g_host->toast(g_ctx, msg, 2200);
    return MM_EXT_OK;   // 宿主提交事务：Relayout + 刷新 + 一条撤销记录
}

MmExtStatus MM_EXT_CALL Cmd_NumberChildren(void*, const char*) {
    try {
        return NumberChildren(false, false);
    } catch (...) {
        return MM_EXT_ERR_INTERNAL;
    }
}

MmExtStatus MM_EXT_CALL Cmd_NumberChildrenFail(void*, const char*) {
    try {
        return NumberChildren(true, false);
    } catch (...) {
        return MM_EXT_ERR_INTERNAL;
    }
}

MmExtStatus MM_EXT_CALL Cmd_AbortAfterWrite(void*, const char*) {
    try {
        return NumberChildren(false, true);
    } catch (...) {
        return MM_EXT_ERR_INTERNAL;
    }
}

void MM_EXT_CALL PostedNumber(void*, const MmExtHost* host) {
    if (!host || !g_host || host != g_host) return;
    (void)NumberChildren(false, false);
}

MmExtStatus MM_EXT_CALL Cmd_PostNumber(void*, const char*) {
    if (!g_host) return MM_EXT_ERR_INTERNAL;
    return g_host->post_to_ui(g_ctx, &PostedNumber, nullptr);
}

MmExtStatus MM_EXT_CALL Cmd_UndoViaExecute(void*, const char*) {
    if (!g_host) return MM_EXT_ERR_INTERNAL;
    return g_host->execute_command(g_ctx, "mm:edit.undo");
}

MmExtStatus MM_EXT_CALL Cmd_SaveNow(void*, const char*) {
    if (!g_host) return MM_EXT_ERR_INTERNAL;
    return g_host->doc_save(g_ctx, nullptr);   // 空路径 → 当前文档 path（无则 NO_PATH）
}

MmExtStatus MM_EXT_CALL Cmd_ArmVetoSave(void*, const char*) {
    if (!g_host) return MM_EXT_ERR_INTERNAL;
    g_vetoNextSave = true;
    LogFmt("auto_number: 已武装保存否决（下一次 DOCUMENT_BEFORE_SAVE 返回 1）");
    g_host->toast(g_ctx, "下一次保存将被扩展否决", 1600);
    return MM_EXT_OK;
}

int32_t MM_EXT_CALL OnHook(void*, uint32_t hookId, const MmExtEvent* ev) {
    if (!ev) return 0;
    switch (hookId) {
        case MM_EXT_HOOK_APP_READY:
            LogFmt("auto_number: APP_READY rev=%llu", (unsigned long long)ev->docRevision);
            break;
        case MM_EXT_HOOK_APP_SHUTDOWN:
            LogFmt("auto_number: APP_SHUTDOWN rev=%llu", (unsigned long long)ev->docRevision);
            break;
        case MM_EXT_HOOK_COMMAND_BEFORE:
            LogFmt("auto_number: COMMAND_BEFORE %s ext=%u", Safe(ev->u.command.commandId),
                   (unsigned)ev->u.command.isExtension);
            break;
        case MM_EXT_HOOK_COMMAND_AFTER:
            LogFmt("auto_number: COMMAND_AFTER %s ext=%u", Safe(ev->u.command.commandId),
                   (unsigned)ev->u.command.isExtension);
            break;
        case MM_EXT_HOOK_EDIT_COMMITTED:
            LogFmt("auto_number: EDIT_COMMITTED node=%d link=%d isNew=%u oldLen=%u newLen=%u", (int)ev->u.edit.nodeId,
                   (int)ev->u.edit.linkId, (unsigned)ev->u.edit.isNew,
                   (unsigned)(ev->u.edit.oldText ? std::string(ev->u.edit.oldText).size() : 0),
                   (unsigned)(ev->u.edit.newText ? std::string(ev->u.edit.newText).size() : 0));
            break;
        case MM_EXT_HOOK_DOCUMENT_CHANGED:
            LogFmt("auto_number: DOCUMENT_CHANGED reasons=%u rev=%llu", (unsigned)ev->u.document.reasons,
                   (unsigned long long)ev->docRevision);
            break;
        case MM_EXT_HOOK_DOCUMENT_BEFORE_SAVE:
            LogFmt("auto_number: DOCUMENT_BEFORE_SAVE %s", Safe(ev->u.save.path));
            if (g_vetoNextSave) {
                g_vetoNextSave = false;
                LogFmt("auto_number: DOCUMENT_BEFORE_SAVE veto");
                return 1;   // 否决保存：不写文件、不触发 AFTER_SAVE
            }
            break;
        case MM_EXT_HOOK_DOCUMENT_AFTER_SAVE:
            LogFmt("auto_number: DOCUMENT_AFTER_SAVE ok=%d %s", (int)ev->u.save.ok, Safe(ev->u.save.path));
            break;
        case MM_EXT_HOOK_DOCUMENT_AFTER_OPEN:
            LogFmt("auto_number: DOCUMENT_AFTER_OPEN kind=%u %s", (unsigned)ev->u.open.kind, Safe(ev->u.open.path));
            break;
        default:
            break;
    }
    return 0;
}

MmExtStatus MM_EXT_CALL Activate(void*, const MmExtHost* host) {
    if (!host || host->abiMajor != MM_EXT_ABI_MAJOR || host->abiMinor < MM_EXT_ABI_MINOR ||
        host->structSize < 80 || !host->hostCtx) {
        return MM_EXT_ERR_ABI;
    }
    if (!host->register_command || !host->subscribe_hook || !host->doc_get_info || !host->doc_set_text ||
        !host->doc_abort_edit || !host->doc_save || !host->post_to_ui || !host->execute_command ||
        !host->toast || !host->log || !host->free_mem || !host->doc_set_undo_label) {
        return MM_EXT_ERR_ABI;
    }
    g_host = host;
    g_ctx = host->hostCtx;

    struct CmdDef {
        const char* id;
        const char* title;
        const char* shortcut;
        MmExtCommandInvokeFn invoke;
        uint32_t flags;
    };
    const CmdDef defs[] = {
        {"number-children", "给选中节点的子节点编号", "Ctrl+Shift+U", &Cmd_NumberChildren, 0},
        {"number-children-fail", "测试：写入后返回失败（应回滚）", nullptr, &Cmd_NumberChildrenFail,
         MM_EXT_CMD_FLAG_HIDDEN},
        {"abort-after-write", "测试：写入后 doc_abort_edit（应回滚）", nullptr, &Cmd_AbortAfterWrite,
         MM_EXT_CMD_FLAG_HIDDEN},
        {"post-number", "测试：经 post_to_ui 编号", nullptr, &Cmd_PostNumber, MM_EXT_CMD_FLAG_HIDDEN},
        {"undo-via-execute", "测试：execute_command 撤销", nullptr, &Cmd_UndoViaExecute, MM_EXT_CMD_FLAG_HIDDEN},
        {"save-now", "测试：doc_save 保存当前路径", nullptr, &Cmd_SaveNow, MM_EXT_CMD_FLAG_HIDDEN},
        {"arm-veto-save", "测试：让下一次保存被否决", nullptr, &Cmd_ArmVetoSave, MM_EXT_CMD_FLAG_HIDDEN},
    };
    for (const auto& d : defs) {
        MmExtCommand cmd{};
        cmd.structSize = sizeof(cmd);
        cmd.flags = d.flags;
        cmd.id = d.id;
        cmd.title = d.title;
        cmd.shortcut = d.shortcut;
        cmd.invoke = d.invoke;
        MmExtStatus st = host->register_command(g_ctx, &cmd);
        if (st != MM_EXT_OK) {
            g_host = nullptr;
            g_ctx = nullptr;
            return st;
        }
    }
    const uint32_t hooks[] = {MM_EXT_HOOK_APP_READY,        MM_EXT_HOOK_APP_SHUTDOWN,
                              MM_EXT_HOOK_COMMAND_BEFORE,   MM_EXT_HOOK_COMMAND_AFTER,
                              MM_EXT_HOOK_EDIT_COMMITTED,   MM_EXT_HOOK_DOCUMENT_CHANGED,
                              MM_EXT_HOOK_DOCUMENT_BEFORE_SAVE, MM_EXT_HOOK_DOCUMENT_AFTER_SAVE,
                              MM_EXT_HOOK_DOCUMENT_AFTER_OPEN};
    for (uint32_t h : hooks) {
        MmExtStatus st = host->subscribe_hook(g_ctx, h, MM_EXT_PRIORITY_DEFAULT, &OnHook, nullptr);
        if (st != MM_EXT_OK) {
            g_host = nullptr;
            g_ctx = nullptr;
            return st;
        }
    }
    return MM_EXT_OK;
}

void MM_EXT_CALL Deactivate(void*) {
    if (g_host && g_ctx) g_host->log(g_ctx, MM_EXT_LOG_INFO, "auto_number: deactivate");
    g_host = nullptr;
    g_ctx = nullptr;
}

const MmExtModule g_module = {
    sizeof(MmExtModule),
    MM_EXT_ABI_MAJOR,
    MM_EXT_ABI_MINOR,
    0,
    "com.mindmapcev.example.autonumber",
    "自动编号",
    "1.0.0",
    "为选中节点的直接子节点添加序号（示例扩展，含隐藏测试命令）。",
    nullptr,
    &Activate,
    &Deactivate,
};

}  // namespace

extern "C" MM_EXT_EXPORT MmExtStatus MM_EXT_CALL MindMapExt_GetModule(uint32_t hostAbiMajor, uint32_t hostAbiMinor,
                                                                      const MmExtHost* host,
                                                                      const MmExtModule** outModule) {
    if (!outModule || !host) return MM_EXT_ERR_INVALID_ARG;
    if (hostAbiMajor != MM_EXT_ABI_MAJOR || hostAbiMinor < MM_EXT_ABI_MINOR) return MM_EXT_ERR_ABI;
    *outModule = &g_module;
    return MM_EXT_OK;
}
