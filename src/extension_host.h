// ============================================================================
//  MindMapC.E.V. 扩展宿主胶水（内部头；公开契约是 extension_api.h）
//  全部扩展逻辑在 extension_api.cpp；其它源文件只保留少量薄调用点。
// ============================================================================
#pragma once

#include "mm.h"
#include "extension_api.h"

#include <string>

namespace mm {

// 宿主 → UI 线程的投递消息（CHANGED 合并派发 + post_to_ui 队列）
inline constexpr UINT MM_EXTENSION_WM_DISPATCH = WM_APP + 0x4D4D;

// 加载扩展。explicitDir 非空时只加载该目录（--extensions-dir）；noExtensions 时完全跳过；
// autoLoad=true 才自动发现用户目录与 <exe>\extensions（正常交互模式）。
void ExtensionHost_LoadAll(App& app, const std::wstring& explicitDir, bool noExtensions, bool autoLoad);
// 启动参数处理完后派发 APP_READY（无界面测试在自测/导出前调用）。
void ExtensionHost_Ready(App& app);
// 关闸、派发 APP_SHUTDOWN、逆序 deactivate / FreeLibrary。可重复调用。
void ExtensionHost_UnloadAll(App& app);
// 无界面模式下同步处理已排队的 DOCUMENT_CHANGED 与 post_to_ui 任务（交互模式由 WndProc 调用）。
void ExtensionHost_Pump(App& app);

// ---- 薄调用点 ----
bool ExtensionHost_HasCommands(const App& app);
bool ExtensionHost_TryShortcut(App& app, int vk, bool ctrl, bool shift);
bool ExtensionHost_OnBeforeCommand(App& app, Cmd cmd);   // false = 被扩展否决
void ExtensionHost_OnAfterCommand(App& app, Cmd cmd);
void ExtensionHost_OnEditCommitted(App& app, int nodeId, int linkId, bool isNew,
                                   const std::wstring& oldText, const std::wstring& newText);
bool ExtensionHost_OnBeforeSave(App& app, const std::wstring& path);  // false = 被否决
void ExtensionHost_OnAfterSave(App& app, const std::wstring& path, bool ok);
void ExtensionHost_OnAfterOpen(App& app, const std::wstring& path, int kind);  // kind: MM_EXT_OPEN_*
void ExtensionHost_NotifyDocumentChanged(App& app, uint32_t reasons = 0);
void ExtensionHost_ShowMenu(App& app, POINT screen);
void ExtensionHost_AppendContextMenu(App& app, HMENU menu);
bool ExtensionHost_HandleMenuCommand(App& app, int cmd);  // true = 扩展菜单项已消费

// 测试/开发：按规范 ID 执行命令（"<module.id>:<local.id>" 或内置 "mm:<name>"）。
// 返回 MmExtStatus；内置命令成功返回 MM_EXT_OK，被否决返回 MM_EXT_ERR_VETOED。
int ExtensionHost_RunCommandById(App& app, const std::string& canonicalId);
// 当前已注册（含隐藏）命令数；测试/文档用。
int ExtensionHost_CommandCount();

}  // namespace mm
