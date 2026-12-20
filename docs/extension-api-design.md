# MindMapC.E.V. 扩展功能对外 API 设计（Extension ABI 1.0）

> 面向 v1.1.0 的扩展 API 设计提案（只设计，不实现；最终版本保持 v1.1.0）；2026-12-20；Team task-2。公开契约以**附录 A `src/extension_api.h`** 为准，正文说明语义与落地。

## 0. 结论

**推荐：进程内 x64 原生 DLL + 纯 C ABI。** 宿主从受控目录加载扩展；扩展在 `activate` 注册**命令 / 快捷键 / Hook**，经工具栏「扩展」下拉、节点与画布右键「扩展」子菜单、快捷键进入；用宿主函数表按 `nodeId/linkId` + UTF-8 读写文档，不接触 `Node*`、`App`、STL 或 C++ 对象。

- **其他形态否决**：脚本引擎运行时 ≥100KB～1MB+，威胁 1MB 上限；静态注册每次重编宿主且持续膨胀；C++ 虚接口跨 DLL 的 STL/CRT/异常 ABI 脆弱；COM 部署重；旧 `--api` CLI JSON 只能离线批处理，无命令/菜单/Hook/UI。
- **安全**：无沙箱、无限权，原生 DLL 与编辑器同权限；只防 bug/崩溃（守卫、回滚、隔离），不防恶意；不提供虚假权限声明；只装可信 DLL。
- **旧 `--api`**：降级为「旧版批处理自动化」并冻结，不属扩展 API；`--api` 永不加载扩展；建议 v1.1.0 兼容保留，可随时移除回收约 45.6KB（§8）。
- **体积/改动**：新增 `src/extension_api.h`（公开 ABI）、`src/extension_host.h`（宿主胶水）、`src/extension_api.cpp`（全部实现）；现有 6 文件约 90–110 行接入点。含 `--api` 预计 750～780KB（基线 716,288B），硬门 ≤1,048,576B。

## 1. 现状、约束与体积

现状：`mm.h:317 Cmd`（40 项）→`app.cpp:1411 Command()` switch（工具栏/快捷键/右键汇聚）；`render.cpp:1042 ComputeChrome` 的 `add(...)` 支持 `Button.label` 文字按钮；`ShowCanvasMenu :1638`/`ShowContextMenu :1660`（ID 3001–4106）；`WM_KEYDOWN`（`:2671`）硬编码；`model.cpp` 的 `AddChild/AddCenter/AddSibling/Erase/Reparent/AddLink/EraseLink` 保不变式，`UndoStack` 为整文档 JSON 快照、`BeginUndo`（`:768`）先记录再脏标记；`main.cpp:774`→`Initialize`（`app.cpp:1790`）→`Shutdown`（`:1840`）；`build.ps1` 用 `/MT /O2 /EHsc /utf-8` 静态 CRT 单 exe。挂点：`Command` 首尾；工具栏末尾文字按钮；右键「扩展」子菜单（ID `0x7000–0x70FF`）；`WM_KEYDOWN` 首行；`Initialize` 后加载、`Shutdown` 开头卸载；写 API 走模型并复用 `UndoStack`；守卫 TU 单独 `/EHa`。

**体积实测（2026-12-20）**：`build\MindMapC.E.V.exe` 670,720B；含 `external_api` 的 `build\audit-MindMapC.E.V.exe` 716,288B（18:32）→ **+45,568B（+6.8%）**，`external_api.obj` 415,868B。上限 1,048,576B；按含 `--api` 余 332,288B，可容纳 Extension API（预计 +30～55KB）。现有 `external_api` 是批处理，不是扩展接口（§8）。**非目标（v1.0）**：脚本运行时/沙箱；自定义节点绘制、主题、图标包、侧栏、导出格式；主工具栏逐命令按钮；快捷键重绑定；热重载/在线安装/签名/依赖解析；扩展间共享对象。

## 2. 形态、加载与隔离

**目录/发现**：用户目录 `%LOCALAPPDATA%\MindMapBuilder\extensions\*.dll`（优先）+ 可选 `<exe>\extensions\*.dll`；模块数据 `...\extdata\<id>\`（`MM_EXT_PATH_DATA`）；日志 `...\extensions.log`。不递归、仅 `.dll`，按文件名排序；重复 `id` 先到生效；单 DLL 失败不影响其他模块/宿主；`--no-extensions` 跳过；`--extensions-dir <dir>` 仅该目录（并允许无界面模式显式启用）；正常交互才自动加载，`--api` 永不加载（§4）。不扫 CWD/PATH/文档目录、不自动下载；v1 无管理 UI（删/移 DLL 重启）。

**单 DLL 流程**：`LoadLibraryExW(绝对路径, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32)` → `GetProcAddress(h,"MindMapExt_GetModule")`（精确名）→ 守卫调用 entry → 校验 `structSize≥V1 / abiMajor==1 / abiMinor≤hostMinor / minHostMinor≤hostMinor / id 合法唯一 / 必填字段 / 限额` → 守卫调用 `activate`（**仅此期间**可注册、不可写）→ 非 OK 回滚注册并 `FreeLibrary`（不调 `deactivate`），故障隔离保留映射 → 全部完成后 `Ready`→`app.ready`。

**ABI**：major 改动（删/重排/改字段或语义）只认同 major；minor 仅末尾追加字段、`MmExtHost` 末尾追加函数；用新能力须检查 `abiMinor/structSize` 并设 `minHostMinor`；`structSize` 由填充方设 `sizeof`，接收方先验后用。禁止 `#pragma pack`、位域、`long/wchar_t/bool`、跨边界 C++ 类型/异常/RTTI/STL。仅 x64（非 x64 报错；32 位 DLL 加载失败跳过）。

**隔离/卸载/安全**：回调须 `extern "C" MM_EXT_CALL` 且 C++ 异常不越界；入口由无析构对象的瘦守卫 `__try/__except` 包裹，`extension_api.cpp` 单独 `/EHa` 可接住 MSVC 抛出的 C++ 异常（跨 CRT 不保证，不夸大）；栈溢出/宿主内存破坏不可恢复。**故障=Faulted**：回滚该回调未提交写入；停用其命令/快捷键/Hook、丢弃 posted 任务；不再调用（跳过 `deactivate/FreeLibrary`，映射至进程结束）；日志+Toast 一次；他者继续。**卸载**：关闸→`app.shutdown`（只读）→撤注册→加载**逆序** `deactivate`→逆序 `FreeLibrary`；不在回调中/线程未清时卸载；不热重载；异常退出不走此路径。`DllMain` 只做最小初始化，禁止 loader lock 下调宿主/建线程/窗口。**安全**：无沙箱、无权限清单/签名；扩展可读写任意文件/网络/进程/宿主内存；ABI 与故障隔离只保稳定性；缓解=受控目录、不自动下载、`--no-extensions`、日志、README 明示仅装可信 DLL。
## 3. C ABI 契约（Extension ABI 1.0）

> 完整声明见**附录 A**（纯 C，仅 `<stddef.h>/<stdint.h>`；扩展不得包含 `mm.h/windows.h`）。宿主内部另有 `src/extension_host.h`。

**约定/所有权/线程**：字符串 UTF-8+NUL（限额不含 NUL，边界校验）；句柄 `int32_t nodeId/linkId`（0 无效），不暴露宿主指针，每次按文档解析，失效 `NOT_FOUND`；撤销/重做/新建/打开/导入后 ID 可能改变。宿主返回的 `char*` 必须 `free_mem`；事件 `const char*`、`last_error()`、入参为借用；描述符调用返回前被宿主复制；扩展自管 `userData`/内存。结构首字段 `structSize`，未用字段置 0，仅末尾追加。状态 0 `OK`/1 `VETO`/负值错误（头文件）；`last_error()` 线程局部。UI API 在 UI 线程；仅 `post_to_ui/log/alloc/free_mem/last_error` 任意线程；其余 `WRONG_THREAD`；`enabled`/只读 Hook 快且无副作用；长任务放工作线程+`post_to_ui`；禁止回调中 `Sleep` 等 UI 任务；`post_to_ui` 上限 4096，关闸/隔离后 `BUSY`、未执行丢弃。

**命令/快捷键/菜单**：`MmExtCommand{structSize,flags,id,title,shortcut,enabled,invoke,userData}`；模块 id `[a-z0-9][a-z0-9.-]{2,63}`（不得 `mm`/`mm.*`），本地 id `[a-z0-9][a-z0-9._-]{0,47}`；规范 ID=`<module.id>:<local.id>`，内置 `mm:<name>`；`register_command` 仅 `activate`、宿主复制；重复/非法快捷键拒绝该命令，超限 `LIMIT`；`HIDDEN` 不进菜单仍可快捷键/`execute`。`enabled` 0 禁/非 0 启（NULL 恒启），菜单/快捷键/`execute` 前调用、只读；故障→禁用并隔离。`invoke`：`CommitEdit`→`COMMAND_BEFORE`（可否决）→回调；非 OK 回滚未提交写入（不隔离），成功提交后 `COMMAND_AFTER`。**快捷键**仅 `Ctrl/Shift`（各最多一次）；主键 `A–Z,0–9,F1–F24,方向键,Home,End,PgUp,PgDn,Tab,Enter,Esc,Space,Delete,Backspace`；须含 Ctrl/Shift 或裸 `F4–F12`；不支持 Alt/Win/OEM；按虚拟键匹配、忽略自动重复；主窗有焦点且无 overlay/编辑时触发。**保留表**：任意修饰的 `F1–F3,Tab,Enter,Esc,Space,Delete,Backspace,方向键,Home`；`Ctrl`/`Ctrl+Shift`+`N,O,S,E,I,Z,Y,C,V,D,F,H,M,L,0,1,+,-`；裸 `L`；冲突→`SHORTCUT_CONFLICT`；不抢内置、不覆盖先到者。F1 总览不改，扩展键在菜单显示。**菜单**：每模块子菜单（`name`）按注册序；`HIDDEN`/无可见不列，禁用灰显；全局索引 `i`→ID `0x7000+i`（`0x7000–0x70FF`）。

**Hook**：`subscribe_hook(ctx,hookId,priority 0..1000,fn,userData)` 仅 `activate`；默认 100，越小越先；每模块 ≤32、全局 ≤256；随模块生命周期，无取消 API。`MmExtEvent{structSize,hookId,docRevision,host,u.{command,edit,save,open,document}}`；`commandId` 规范 ID、`isExtension`；`edit` 节点事件 `linkId=0`，备注事件 `nodeId=0,isNew=0`；`open.path` 对 NEW/IMPORT 为空；`reasons` 为 `MM_EXT_CHANGE_*` 位掩码；字符串借用。

| Hook | 触发 | 否决 | 作用域 |
| --- | --- | --- | --- |
| `APP_READY` | 全部激活、启动参数处理完、显示前（测试在自测前） | 否 | 只读 |
| `APP_SHUTDOWN` | `UnloadAll` 开始、撤销注册前；正常退出 | 否 | 只读 |
| `COMMAND_BEFORE` | `Command()` 在 `CommitEdit` 后、switch 前；扩展命令 `invoke` 前 | **是** | 只读 |
| `COMMAND_AFTER` | 命令/扩展命令完成且事务结算后；被否决不触发 | 否 | **可写** |
| `EDIT_COMMITTED` | 节点文字/连线备注提交且确有变化（含新建首次）；取消/无变化不触发 | 否 | **可写** |
| `DOCUMENT_CHANGED` | 合并的「文档可能已变」通知 | 否 | 只读 |
| `DOCUMENT_BEFORE_SAVE` | `SaveDocument` 路径确定后、写出前；`doc_save` 写出前 | **是** | 只读 |
| `DOCUMENT_AFTER_SAVE` | 写成功/失败后（`u.save.ok`）；对话框取消不触发 | 否 | **可写** |
| `DOCUMENT_AFTER_OPEN` | `LoadFile`/`NewDocument`/`doc_import_json` 成功后；`kind=FILE/NEW/IMPORT` | 否 | **可写** |

- **覆盖边界**：`COMMAND_*` 仅覆盖 `Command()` 与扩展命令，**不覆盖**拖动/连线点击/手柄/双击空白/内联提交/添加任意层级菜单/搜索导航（用 `EDIT_COMMITTED`/`DOCUMENT_CHANGED`）。`DOCUMENT_CHANGED` 入队点：`BeginUndo→MarkDirty`（全部内置可撤销编辑）、扩展写事务、打开/新建/导入；下一 UI 队列轮次合并派发；可能含最终回滚的编辑（「可能已变」）；不含纯选择/视图。`EDIT_COMMITTED` 不因 `doc_set_text` 触发；`AFTER_OPEN` 不含 `RestoreVersion/RestoreRecovery/--demo/--api`；保存 Hook 不含 `--api save`/后台恢复/扩展自写；`APP_SHUTDOWN` 不含强杀/崩溃。
- **顺序/失败**：按 `(priority 升序, 模块加载序, 订阅序)`；`deactivate/FreeLibrary` 按模块逆序。**否决**：首个非 0 短路；操作取消、无 after；`execute`→`VETOED`；交互保存失败并 Toast。**故障**：回滚该回调未提交写入并隔离模块；否决型 Hook 故障=弃权继续；通知型继续后续；after 类写入为独立隐式事务（自动刷新/入队 changed），不递归触发 `COMMAND_AFTER/EDIT_COMMITTED`；`DOCUMENT_CHANGED` 只读无循环。典型：`Tab`→before→处理器→after；`Enter` 提交→`EDIT_COMMITTED`→稍后 `DOCUMENT_CHANGED`。

**文档/视图/保存**：读（任意作用域）：`doc_get_info`、`doc_list_nodes`（文档序前序；`ids==NULL&&cap==0` 取数量；不足填前 cap 项并写总数，`BUFFER_TOO_SMALL`）、`doc_list_links`、`doc_get_node`、`doc_get_link`、`doc_node_text`、`doc_link_label`、`doc_get_title`、`doc_get_path`、`doc_to_json`（含图片 Base64）；`char*` 须 `free_mem`；布局/`depth` 事务结束才更新，需最新用 `post_to_ui`。写（仅可写作用域）：`doc_add_child`（折叠父自动展开）、`doc_add_center`、`doc_add_sibling`、`doc_set_text`、`doc_delete_node`（级联删连线；唯一中心 `INVALID_ARG`；选中回退）、`doc_reparent`（同 `Document::Reparent`）、`doc_set_collapsed`、`doc_add_link`、`doc_set_link_label`、`doc_delete_link`；`*outId` 可 NULL；失败不改结构；无图片/坐标/曲度写（用 `doc_to_json`+`doc_import_json`）。**隐式事务**：可写作用域首次写时记 undo（label=`doc_set_undo_label` 或默认命令 `title`/Hook「扩展：<模块 name>」；快照=JSON）并置 dirty；成功结束→`Relayout` 一次+`UpdateTitle`+`Invalidate`+入队 `CHANGED(EXTENSION)`；invoke 非 OK/`doc_abort_edit`/故障→恢复进入前文档、path/dirty/title、选中项，弹出 undo，不派发 changed；之后可再写=新事务。`doc_set_undo_label` 仅首次写前；`doc_revision` 仅作失效判断。
- `doc_import_json(jsonUtf8)`：整体替换；先经临时 `Document::FromJson` 校验（支持 `format:2`、旧 `root`），失败 `PARSE` 不改状态；成功清撤销/选首中心/清搜索/`versions.Bind`/`Relayout`/`FitView`、`path=""`、`title` 取 JSON、`dirty=1`，派发 `AFTER_OPEN(IMPORT)`、入队 `CHANGED(OPEN)`。**仅命令/posted 回调且本作用域未写入**；Hook 中不可调；不进撤销栈。
- `doc_save(pathUtf8)`：空→当前 `doc.path`（无则 `NO_PATH`）；非空→另存为。先 `BEFORE_SAVE`（否决→`VETOED`、不写、无 after）；写 UTF-8 JSON；写成功后更新 `path/title`、`dirty=0`、历史版本（dirty 时写「保存」版本、清恢复）；`AFTER_SAVE(ok=1/0)` 均派发；失败 `IO` 不改元数据。**仅命令/posted 回调、本作用域未写入**；Hook 中 `BUSY`；先改后存用 `post_to_ui`。
- `doc_export_png(pathUtf8)`：复用 `WritePngFile`（2×、白底、限宽）；空路径 `INVALID_ARG`；先 `Relayout`；不改文档、不触发保存 Hook；可在写入后调用；失败 `IO`。**视图**（仅可写作用域）：`view_select_node/link`（`MM_EXT_SELECT_REVEAL` 立即确保可见）、`view_refresh`（`REFRESH_FIT`、`REFRESH_REVEAL_SELECTION`）；不写文档、不产生撤销。

**作用域/重入/限额/内置 ID**：**可写**=命令 invoke、posted、`COMMAND_AFTER`、`EDIT_COMMITTED`、`AFTER_SAVE`、`AFTER_OPEN`；**只读**=`activate`（仅注册）、`enabled`、`COMMAND_BEFORE`、`DOCUMENT_CHANGED`、`BEFORE_SAVE`、`APP_READY`、`APP_SHUTDOWN`（可读、`toast/log/post_to_ui/get_path`/内存；写、`view_*`、注册、`execute`→`READ_ONLY`）；`deactivate` 仅内存/日志；自 `APP_SHUTDOWN` 起 `post_to_ui`→`BUSY`。`execute_command` 仅命令/posted 中、本作用域未写、未调用且无打开事务→一次；目标禁用 `DISABLED`、before 否决 `VETOED`、不存在 `NOT_FOUND`、`add-level-menu` `UNAVAILABLE`；只表示已派发。`doc_save/doc_import_json` 同门槛；`doc_export_png` 任意可写时点；Hook 中 save/import/execute 一律 `BUSY`；import 派发的 `AFTER_OPEN` 为独立嵌套可写作用域（最多一层）。写入不触发 Hook；posted 再 post 排队尾。限额：模块 32、命令/Hook 每模块 64/32 与全局 256、post 4096、文字 64KiB、路径 32KiB、JSON 64MiB 等；超限 `LIMIT/INVALID_ARG`。**内置 ID**=`mm:<Cmd 名 kebab-case>`（如 `file.new`、`edit.undo`、`node.add-child`、`node.add-level-menu`[仅钩子；execute→`UNAVAILABLE`]、`view.zoom-fit`；`Cmd::Extensions` 不映射；映射与全部 `Cmd` 单测对齐）。

## 4. 生命周期与 UI 集成

**时序**：`Initialize` 后，若 `--api` 则运行 `ExternalApi_Run` 后直接退出（**永不加载扩展**）；否则在启动参数（`--demo`、打开文件、`--find` 等）**之前**按 §4 表 `LoadAll` → 处理启动参数（打开文件走 `LoadFile` 触发 `AFTER_OPEN`；`--demo` 直接 `BuildDemo` 不触发，但 `READY` 见演示文档）→ `Ready`→`APP_READY`（交互在 `ShowWindow` 前；无界面在 smoke/shot 前）→ 无界面分支执行后 `Shutdown` 返回，交互进入消息循环（快捷键/菜单/Hook/`WM_EXTENSION_WM_DISPATCH`）→ `WM_QUIT`→`Shutdown`→`UnloadAll`。无扩展/未显式启用时胶水为空操作、输出同无扩展构建。

| 模式 | 自动发现 | `--extensions-dir <dir>` | `--no-extensions` |
| --- | --- | --- | --- |
| 正常交互 | 是（用户目录 + 可选 exe 旁目录） | 只加载该目录 | 不加载 |
| `--api` | 否 | 否（忽略并记日志） | 否 |
| `--smoke/--shot/--save-json/--export-png` | 否 | 是（测试用） | 否 |

**工具栏/菜单**：`ComputeChrome` 在 `add(Cmd::Center,...)` 后：`if (ExtensionHost_HasCommands(a)) { divider(); add(Cmd::Extensions, IcLevels, L"扩展命令（由已安装扩展提供）", true, false, L"扩展"); }`；复用文字按钮/hover/tooltip/HitButton，在 900·dpi 最小窗宽下约 795px 不溢出；无扩展/仅 hidden 不出现。**不**逐命令加主工具栏按钮（现有 21 按钮近满宽，且需图标/溢出/窄窗改造，列为后续 minor）。点击：`WM_LBUTTONDOWN` 命中工具栏时在 `Command` 前特判 `b.cmd==Cmd::Extensions` → 按钮下方屏幕坐标 → `ExtensionHost_ShowMenu`（先 `CommitEdit`；模块子菜单、快捷键右侧、禁用灰显；`TrackPopupMenu` 返回 `0x7000+i` 命中则分发）。右键：`ShowCanvasMenu`/`ShowContextMenu` 在 `TrackPopupMenu` 前 `AppendContextMenu`（有可见命令则分隔线+`MF_POPUP`「扩展」）；返回后、原 switch 前 `if (HandleMenuCommand(*a,cmd)) return;`；`ShowLinkMenu` v1 不追加；`enabled` 按当前选中求值。

**快捷键/反馈**：`WM_KEYDOWN` 首行 `TryShortcut`（无 overlay/内联编辑、Alt/Win 未按、非自动重复）；扩展键与保留表不冲突，故先匹配不改内置；启用则消费并派发，禁用不消费；F1 静态总览不改，扩展键显示在「扩展」菜单。反馈用 `toast`（默认 2000ms、600–10000ms、纯文本）与 `log`；隔离时宿主 Toast 一次。扩展自建窗口以 `host->mainWindow` 为 owner、自建自毁，不改宿主过程。

**接入点**：`Command` 首尾→`OnBefore/AfterCommand`；`CommitEdit`/`CommitLinkEdit` 改文字后→`OnEditCommitted`；`MarkDirty`→`NotifyDocumentChanged`（入队）；`SaveDocument` 写前→`OnBeforeSave`、写后（成/败）→`OnAfterSave`；`LoadFile`/`NewDocument` 末尾→`OnAfterOpen`；`Shutdown` 开头→`UnloadAll`；`WndProc` 增 `MM_EXTENSION_WM_DISPATCH`（`WM_APP+0x4D4D`）→`OnPosted`（FIFO：合并 changed + posted 任务）。`--api` 不调用扩展。
## 5. 示例扩展：Auto Number

`samples/extensions/auto_number/auto_number.cpp`：命令「给选中节点的子节点编号」（`Ctrl+Shift+U`），把直接子节点改名为 `1. 原文`、`2. 原文`…（整体一条撤销）；Hook 注册方式见 `subscribe_hook` 与 §3.3。

```cpp
// 构建：cl /nologo /std:c++20 /EHsc /MT /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /LD /I src ^
//          samples\extensions\auto_number\auto_number.cpp /Fe:build\ext-demo\auto_number.dll
#define MM_EXTENSION_BUILD
#include "extension_api.h"
#include <string>

namespace {
const MmExtHost* g_host = nullptr;
void* g_ctx = nullptr;

MmExtStatus MM_EXT_CALL NumberChildren(void*, const char*) {
    try {
        MmExtDocInfo info{}; info.structSize = sizeof(info);
        if (g_host->doc_get_info(g_ctx, &info) != MM_EXT_OK) return MM_EXT_ERR_INTERNAL;
        int parentId = info.selectedNodeId ? info.selectedNodeId : info.firstCenterId;
        MmExtNode parent{}; parent.structSize = sizeof(parent);
        if (g_host->doc_get_node(g_ctx, parentId, &parent) != MM_EXT_OK) return MM_EXT_ERR_NOT_FOUND;
        if (parent.childCount == 0) { g_host->toast(g_ctx, "选中的节点没有子节点", 1800); return MM_EXT_OK; }
        g_host->doc_set_undo_label(g_ctx, "给子节点编号");      // 首次写前命名本次事务
        int index = 1;
        for (int id = parent.firstChildId; id != 0; ) {
            MmExtNode child{}; child.structSize = sizeof(child);
            if (g_host->doc_get_node(g_ctx, id, &child) != MM_EXT_OK) break;
            char* oldText = g_host->doc_node_text(g_ctx, id);   // 宿主分配 → 必须 free_mem
            std::string text = std::to_string(index) + ". " + (oldText ? oldText : "");
            if (oldText) g_host->free_mem(g_ctx, oldText);
            if (g_host->doc_set_text(g_ctx, id, text.c_str()) != MM_EXT_OK) return MM_EXT_ERR_INTERNAL;
            id = child.nextSiblingId;                          // 用旧快照 sibling 链推进
            ++index;
        }
        g_host->toast(g_ctx, "已为子节点编号（Ctrl+Z 可整体撤销）", 2000);
        return MM_EXT_OK;                                      // 宿主自动 Relayout + 刷新 + 提交一条撤销记录
    } catch (...) { return MM_EXT_ERR_INTERNAL; }              // 不让 C++ 异常越过 ABI
}

MmExtStatus MM_EXT_CALL Activate(void*, const MmExtHost* host) {
    if (!host || host->abiMajor != MM_EXT_ABI_MAJOR) return MM_EXT_ERR_ABI;
    g_host = host; g_ctx = host->hostCtx;
    MmExtCommand cmd{};
    cmd.structSize = sizeof(cmd);
    cmd.id = "number-children";
    cmd.title = "给选中节点的子节点编号";
    cmd.shortcut = "Ctrl+Shift+U";
    cmd.invoke = &NumberChildren;
    if (host->register_command(g_ctx, &cmd) != MM_EXT_OK) return MM_EXT_ERR_INTERNAL;
    return MM_EXT_OK;
}
void MM_EXT_CALL Deactivate(void*) { g_host = nullptr; g_ctx = nullptr; }

const MmExtModule g_module = {
    sizeof(MmExtModule), MM_EXT_ABI_MAJOR, MM_EXT_ABI_MINOR, 0,
    "com.mindmapcev.example.autonumber", "自动编号", "1.0.0",
    "为选中节点的子节点添加序号。", nullptr, &Activate, &Deactivate};
}  // namespace

extern "C" MmExtStatus MM_EXT_CALL MindMapExt_GetModule(uint32_t major, uint32_t minor,
                                                        const MmExtHost* host, const MmExtModule** out) {
    if (!out || !host) return MM_EXT_ERR_INVALID_ARG;
    if (major != MM_EXT_ABI_MAJOR || minor < MM_EXT_ABI_MINOR) return MM_EXT_ERR_ABI;
    *out = &g_module;
    return MM_EXT_OK;
}
```

- **放置**：`Copy-Item build\ext-demo\auto_number.dll (Join-Path $env:LOCALAPPDATA 'MindMapBuilder\extensions')` 后启动；或 `build\MindMapC.E.V.exe --extensions-dir build\ext-demo`。
- **流程**：启动→`LoadAll`→`GetModule`→校验→`Activate`（注册命令）→`READY`→工具栏「扩展」→「自动编号」→命令或 `Ctrl+Shift+U`→首写建撤销事务→返回后自动 `Relayout`/刷新/Toast→`Ctrl+Z` 整步撤销→`Ctrl+S` 保存→退出 `app.shutdown`→`Deactivate`→`FreeLibrary`。删除 DLL 重启后按钮消失；`--no-extensions` 不加载。

## 6. 最小核心改动、代码规模与体积

**新文件**：`src/extension_api.h`（公开 C ABI，≈430–480 行，附录 A）；`src/extension_host.h`（≈40 行胶水声明：`LoadAll/Ready/UnloadAll/HasCommands/TryShortcut/ShowMenu/AppendContextMenu/HandleMenuCommand/OnBeforeCommand/OnAfterCommand/OnEditCommitted/OnBeforeSave/OnAfterSave/OnAfterOpen/NotifyDocumentChanged/OnPosted` + `MM_EXTENSION_WM_DISPATCH`）；`src/extension_api.cpp`（全部实现；≈1,300–1,700 行）。示例/夹具/脚本不进 exe。

| 现有文件 | 改动（当前行号，以函数名为准） | 行数 |
| --- | --- | --- |
| `src/mm.h` | `Cmd` 末尾加 `Extensions`（UI-only 工具栏入口） | +1 |
| `src/app.cpp` | include；`CommitLinkEdit(:166)`/`CommitEdit(:665)`→`OnEditCommitted`；`MarkDirty(:762)`→`NotifyDocumentChanged`；`SaveDocument(:849)`→`OnBeforeSave`+`OnAfterSave`；`LoadFile(:927)`/`NewDocument(:969)`→`OnAfterOpen`；`Command(:1411)` 首尾→`OnBefore/AfterCommand`；`ShowCanvasMenu/ShowContextMenu`→`AppendContextMenu`+`HandleMenuCommand`；`Shutdown(:1840)`→`UnloadAll`；`WM_LBUTTONDOWN(:2283)` 加 `Extensions` 分支；`WM_KEYDOWN(:2671)` 首行 `TryShortcut`；`WndProc` 加 `MM_EXTENSION_WM_DISPATCH` | +35–45 |
| `src/render.cpp` | include；`ComputeChrome(:1152)` 后按 §4 条件加「扩展」文字按钮 | +5 |
| `src/main.cpp` | include；`Options/ParseOptions` 加 `--no-extensions`、`--extensions-dir`；按 §4 调 `LoadAll`/`Ready`；测试构建 `--ext-selftest`（`#ifdef MM_EXT_TESTING`） | +25 |
| `build.ps1` | 单独编译 `extension_api.cpp`（`/EHa`，`/Fo:build\app-obj\extension_api.obj`）；链接加该 obj；断言 exe ≤1,048,576B 并打印 | +15 |

`Command` 在 `CommitEdit`、`ComputeChrome` 后加 `if(!ExtensionHost_OnBeforeCommand(a,cmd))return;`，switch 后加 `OnAfterCommand(a,cmd)`；工具栏点击在 `AddLevelMenu` 旁加 `else if(b.cmd==Cmd::Extensions){…ShowMenu(*a,sp);}`；`ComputeChrome` 加 §4 按钮代码。`model.cpp/json.cpp/image_api.*/selftest.cpp` 不改；`--api` 按 §8。

**体积**：预计 **+30～55KB**（保守 +60KB）：复用现有 `Json/Document/UndoStack/Layout/WritePngFile/WriteTextFile/SetToast/UpdateTitle` 等，不引库、不用 `std::regex/iostream/format/filesystem`；仅 `extension_api.cpp` `/EHa`。含 `--api` 预计 **750～780KB**（余量 270～300KB）；移除 `--api` 后 **约 705～735KB**。超限先移除 `--api`（约 -45.6KB），不牺牲校验/隔离、不用 UPX 壳；900KB 预警、每次记录字节。

## 7. 测试计划

**驱动/夹具**：生产不含测试代码；测试构建 `#ifdef MM_EXT_TESTING` 加 `--ext-selftest <dir>` + `tests/ext_selftest.cpp`（断言状态/顺序/回滚；以 WM_KEYDOWN/HitButton/菜单 ID/Command 驱动 UI）；`tools/test-extensions.ps1` 构建夹具、逐场景运行查日志/文件。夹具：`a_good`（命令、全 Hook trace、可配 veto/crash/throw）、`b_second`（排序/冲突/跨扩展）、`c_bad_abi`、`d_bad_minor`、`e_bad_export`、`f_shortcut_conflict`、`g_noop_slow`、`h_crash_activate`、`i_dup`、`j_worker`。

- **加载/ABI**：good 生效+按钮+`ready`；空/无目录/无界面默认不加载；坏入口/坏 major/minor/`structSize`/非法或重复 id 被拒且不影响他者；超限 `LIMIT`；activate 失败回滚+卸载、崩溃隔离；用户目录优先。
- **命令/事务**：菜单/右键/快捷键触发、灰显、hidden；内置/重复键冲突；多次写一条撤销（`Ctrl+Z/Y`）；label/abort/返回错回滚；只读写 `READ_ONLY`；写完 save/import `BUSY`、post 后再存成功；execute 各状态；模型边界（折叠父、自环、唯一中心、防环、级联连线、中心 add_sibling）。
- **保存/导入/导出**：合法/损坏/旧 `root`；beforeSave 否决不写、afterSave 0/1、NO_PATH、IO；PNG 2×/空路径/不改 dirty；afterSave 写文档后 dirty=1 可撤销。
- **Hook/隔离**：排序；before 否决短路、无 after、崩溃弃权+隔离；afterSave 崩溃仅回滚该 Hook、文件已存；CHANGED 合并/纯选择不触发；EDIT_COMMITTED 覆盖/排除；AFTER_OPEN 各 kind；退出 shutdown→逆序 deactivate→无回调；enabled/ready/deactivate 崩溃隔离；throw-cxx 由 `/EHa` 捕获（跨 CRT 不可靠则只验证契约禁止，不宣称保证）；隔离后仅该模块不可用。
- **线程/边界**：非 UI 线程 `WRONG_THREAD`；`post_to_ui` 回 UI；`free_mem` 跨线程；队列满 `LIMIT`；旧 ID `NOT_FOUND`；超长/非法 UTF-8/非法快捷键；`last_error` 线程隔离。
- **体积/回归**：两配置 exe ≤1,048,576B；无扩展时 `test.bat` 100/100、smoke、shot 同基线；`--api` 不变；`dumpbin` 无新依赖；手工自动发现/安全模式/DPI/900·dpi/灰显/Toast/日志/删 DLL 无残留；加载耗时。

## 8. 与现有 `--api` CLI JSON 的关系

现状：`main.cpp:142–145` 解析 `--api/--api-out`、`:831–851` 调 `ExternalApi_Run` 后退出；`external_api.cpp` 545 行、20,816B（op 列表见源码 `external_api.cpp` 头注释）；README v1.1.0 **未记录**，仅 `main.cpp:708–746` 冒烟与 `build.ps1:46` 引用；实测约 **+45.6KB**。无窗口、每文档独立进程、不走 `Command`/撤销/Hook、无 UI——是批处理自动化，不是扩展接口。

**建议：降级保留并冻结（推荐）**。README 标「旧版批处理自动化（deprecated）」；不再加 op、不加载扩展、不接 Hook；`--api` 与扩展 ABI 无关；保留含新 API 仍约 750–780KB。若确认无外部依赖或需减重可立即移除，回收约 45.6KB：删 `external_api.*`；`main.cpp` 去 include/`apiFile/apiOut`/解析/`:831–851`/smoke `:708–746`；`build.ps1` 去源文件；README 标 breaking；回归并记体积。拆 `mmcli.exe` 暂不采用（破坏单 exe）；替代：JSON 可直接读写，PNG 用 `--export-png`。`--shot/--smoke/--save-json/--export-png` 不得移除。

## 9. 风险、路线与验收

- **风险/缓解**：无沙箱→明示信任模型+受控目录+安全模式；回调阻塞→约束+工作线程+`post_to_ui`；崩溃→守卫+回滚+隔离；`/EHa` 跨 CRT→契约禁止异常越界；覆盖缺口/旧 ID→§3；`enabled` 慢→限额+观察；卸载线程未清→`deactivate` 责任；快捷键/命令映射→保留表+单测。
- **路线（append-only，新 minor+`minHostMinor`）**：固定工具栏按钮/图标、勾选/动态菜单、`selection.changed`、设置存储、颜色/曲率/图片写、自定义导出；扩展管理 UI、权限/签名、熔断持久化、受限热重载、可选脚本宿主（独立 DLL）、headless 批处理。
- **验收（DoD）**：附录 A 头文件 C/C++ 可编译且与实现一致；三个新文件+§6 接入点，其他核心文件零改动；`/EHa` 与体积门禁生效、实测 ≤1,048,576B；示例可独立编译/放置/使用/卸载；§7 全过；无扩展/安全模式同 v1.1；`--api` 按 §8 落地并记录；README 写明安装/无沙箱/线程/Hook 边界；ABI 规则写入头文件与发版清单。
## 附录 A：`src/extension_api.h` 完整草案（Extension ABI 1.0）

> 可直接落盘；扩展在源码首行 `#define MM_EXTENSION_BUILD` 后 `#include "extension_api.h"`；宿主包含时不定义该宏。此头文件为公开契约权威定义。

```c
/* MindMapC.E.V. Extension ABI 1.0 — public, pure C.  File: src/extension_api.h
 * 扩展定义 MM_EXTENSION_BUILD 后包含；不要包含 mm.h / windows.h / STL。
 * x64 Windows；字符串 UTF-8 + NUL；跨边界均为 C POD；语义见 docs/extension-api-design.md。 */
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

/* 限额（宿主常量，字节数不含 NUL）：模块 32；命令 64/模块、256 总；Hook 32/模块、256 总；post 4096；文字 64KiB；路径 32KiB；JSON 64MiB；超限返回 LIMIT/INVALID_ARG。 */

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

/* 只读数据视图：调用方先设 structSize = sizeof(...) */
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
    const char* shortcut;               /* 可选，如 "Ctrl+Shift+U" */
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

/* 宿主函数表：前 4 字段跨 major 稳定；第一个参数恒为 host->hostCtx。
 * 除 post_to_ui/log/alloc/free_mem/last_error 外均仅 UI 线程；所有权/作用域见文档。 */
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
```

*（完）*