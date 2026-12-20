# MindMapC.E.V. 扩展 API 作者指南（Extension ABI 1.0，应用 v1.1.0）

> 这是**给编辑器增加功能**的对外接口：扩展是一个独立的原生 x64 DLL，可在运行时注册命令、快捷键和 Hook，并通过宿主函数表按节点/连线 id 读写文档。它**不是**外部脚本的 JSON 自动化接口。
>
> 唯一契约真源：`src/extension_api.h`（纯 C，仅 `<stdint.h>` / `<stddef.h>`）。设计说明见 [extension-api-design.md](extension-api-design.md)，审计与风险见 [extension-api-audit.md](extension-api-audit.md)。

## 1. 快速开始

示例扩展：[`samples/extensions/auto_number/auto_number.cpp`](../samples/extensions/auto_number/auto_number.cpp)（给选中节点的直接子节点编号；`Ctrl+Shift+U`）。

```bat
:: 构建示例 DLL（输出 build\ext-demo\auto_number.dll）
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-extensions.ps1

:: 仅加载此目录启动
build\MindMapC.E.V.exe --demo --extensions-dir build\ext-demo

:: 自动验证：命令生效、整体撤销、失败回滚、保存前否决
powershell -NoProfile -ExecutionPolicy Bypass -File tools\test-extensions.ps1
```

手工命令行验证：

```bat
build\MindMapC.E.V.exe --demo --extensions-dir build\ext-demo ^
  --select-node 产品发布计划 ^
  --run-ext-command com.mindmapcev.example.autonumber:number-children ^
  --save-json build\ext-run.json

:: 编号后整体撤销（恢复原文档）
build\MindMapC.E.V.exe --demo --extensions-dir build\ext-demo ^
  --select-node 产品发布计划 ^
  --run-ext-command com.mindmapcev.example.autonumber:number-children ^
  --run-ext-command mm:edit.undo ^
  --save-json build\ext-undo.json
```

- `--run-ext-command` 可重复，接受扩展规范 ID（`<module.id>:<local.id>`）或内置 `mm:` 子集（如 `mm:edit.undo`）。这是测试/开发入口；正常用户从工具栏「扩展」下拉、节点/画布右键「扩展」子菜单或扩展注册的快捷键触发。
- 示例的隐藏测试命令（不在菜单显示）：`number-children-fail`（写后返回失败，用于验证回滚）、`abort-after-write`、`post-number`、`undo-via-execute`、`save-now`、`arm-veto-save`。

## 2. 加载与生命周期

- **自动发现目录**（正常交互启动）：`%LOCALAPPDATA%\MindMapBuilder\extensions\*.dll`，以及可选的 `<exe 所在目录>\extensions\*.dll`；不扫描当前目录、`PATH` 或文档目录。
- **选项**：`--extensions-dir <目录>` 只加载该目录；`--no-extensions` 完全不加载（不写扩展日志）。`--smoke / --shot / --save-json / --export-png / --run-ext-command` 等无界面模式**默认不自动发现**，只有显式 `--extensions-dir` 才加载，保证测试可重复。
- **加载流程**：`LoadLibraryExW(abs, ..., LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)` → `GetProcAddress("MindMapExt_GetModule")` → ABI/`structSize`/id/名称/版本/限额校验 → `activate(userData, host)` 中注册命令与 Hook。单个 DLL 失败会记录日志并跳过，不影响其它扩展或主程序；`activate` 失败会回滚该模块已注册项。
- **退出**：正常退出时派发 `APP_SHUTDOWN` → 按加载逆序调用 `deactivate` → 移除注册 → `FreeLibrary`（未正常激活/已故障的模块不调用 `deactivate`、不卸载，映射保留到进程结束）。**不做运行期热卸载/热重载**；替换或删除 DLL 后重启生效。
- **单 exe / 体积**：主程序仍是单个 `MindMapC.E.V.exe`（构建门禁 ≤ 1,000,000 字节）；扩展 DLL 是可选组件，不计入主 exe。示例 DLL 约 156 KB。

## 3. ABI 1.0 概览

- 平台/调用约定：Windows x64、`__cdecl`、UTF-8 + NUL 的 C 字符串、`int32_t nodeId/linkId`（0 无效）；不暴露 `App*`、`Node*`、`Link*`、`std::wstring`、GDI+ 或 HWND 所有权。
- 版本：宿主 `MM_EXT_ABI_MAJOR=1`、`MM_EXT_ABI_MINOR=0`。入口必须校验 `abiMajor==1`、`abiMinor<=宿主 minor`、`minHostMinor<=宿主 minor`；头文件字段/函数**只在末尾追加**，破坏性改动升 major。
- 入口导出（固定名，不修饰）：

```c
MM_EXT_EXPORT MmExtStatus MM_EXT_CALL MindMapExt_GetModule(
    uint32_t hostAbiMajor, uint32_t hostAbiMinor,
    const MmExtHost* host, const MmExtModule** outModule);
```

- `MmExtModule`：`structSize`、`abiMajor/abiMinor/minHostMinor`、`id`（全局唯一，`[a-z0-9][a-z0-9.-]{2,63}`，不得为 `mm`/`mm.*`）、`name`、`version`、`description`、`userData`、`activate`（必填）、`deactivate`（可选）。
- `MmExtCommand`：`structSize`、`flags`（`MM_EXT_CMD_FLAG_HIDDEN`）、`id`（本地 id）、`title`、`shortcut`（可空，如 `"Ctrl+Shift+U"`）、`enabled`（可空；0 禁用）、`invoke`、`userData`。规范 ID = `<module.id>:<local.id>`。
- **状态码**（`MmExtStatus`）：`MM_EXT_OK=0`、`MM_EXT_VETO=1`；负数错误包括 `INVALID_ARG`、`ABI`、`NOT_FOUND`、`DUPLICATE`、`SHORTCUT_CONFLICT`、`READ_ONLY`、`BUSY`、`WRONG_THREAD`、`LIMIT`、`IO`、`PARSE`、`NO_PATH`、`VETOED`、`DISABLED`、`UNAVAILABLE`、`INTERNAL`、`BUFFER_TOO_SMALL`（完整枚举见头文件）。
- `MmExtHost` 函数表（第一个参数恒为 `host->hostCtx`；除 `alloc/free_mem/last_error/log/post_to_ui` 外均只允许在 UI 线程调用）：
  - 基础：`alloc`、`free_mem`、`last_error`、`log`、`get_path`（`MM_EXT_PATH_DATA/EXTENSION/USER/APP`）、`post_to_ui`、`toast`、`execute_command`。
  - 注册：`register_command`、`subscribe_hook`（**仅 `activate` 期间**可注册）。
  - 读文档：`doc_get_info`、`doc_list_nodes`、`doc_get_node`、`doc_node_text`、`doc_list_links`、`doc_get_link`、`doc_link_label`、`doc_get_title`、`doc_get_path`、`doc_to_json`。
  - 写文档：`doc_add_child`、`doc_add_center`、`doc_add_sibling`、`doc_set_text`、`doc_delete_node`、`doc_reparent`、`doc_set_collapsed`、`doc_add_link`、`doc_set_link_label`、`doc_delete_link`、`doc_set_undo_label`、`doc_abort_edit`、`doc_import_json`、`doc_save`、`doc_export_png`。
  - 视图：`view_select_node`、`view_select_link`、`view_refresh`。
- **字符串所有权**：扩展传给宿主的字符串在调用返回前由宿主复制；宿主返回的 `char*` 必须由扩展用 `host->free_mem` 释放；Hook 事件里的 `const char*` 仅在本次回调内借用。不得跨 DLL `free`/`delete`（各模块各自静态 CRT 堆）。

### 3.1 键盘快捷键规则

- 主键支持 `A–Z`、`0–9`、`F1–F24`、方向键、`Home/End/PgUp/PgDn/Tab/Enter/Esc/Space/Delete/Backspace`；修饰键仅 `Ctrl` / `Shift`。
- 必须至少带 `Ctrl` 或 `Shift`，或为裸 `F4–F12`；不支持 `Alt`/`Win`/OEM 键；忽略按住自动重复。
- 与内置保留键冲突（如 `Ctrl+S`、`Ctrl+E`、`Tab`、`Delete`、方向键、`Ctrl+Z/Y/C/V/F/H/M/L` 等）或与先注册扩展冲突时，该命令注册失败并记日志，**不抢占内置键**。主窗口有焦点且无面板/内联编辑时生效。

## 4. Hook 与事务

v1 实现 9 个 Hook（`subscribe_hook(ctx, hookId, priority(0..1000，越小越先), fn, userData)`）：

| Hook | 触发 | 可否决 | 可写 |
| --- | --- | --- | --- |
| `APP_READY` | 扩展加载与启动参数处理完、显示前（无界面测试在自测/导出前） | 否 | 否 |
| `APP_SHUTDOWN` | 正常退出、卸载开始前 | 否 | 否 |
| `COMMAND_BEFORE` | 命令/扩展命令执行前 | **是**（非 0 短路） | 否 |
| `COMMAND_AFTER` | 命令成功完成且事务结算后 | 否 | 是 |
| `EDIT_COMMITTED` | 节点文字/连线备注实际变化后 | 否 | 是 |
| `DOCUMENT_CHANGED` | 文档可能已变（合并派发） | 否 | 否 |
| `DOCUMENT_BEFORE_SAVE` | 保存路径确定后、写文件前 | **是** | 否 |
| `DOCUMENT_AFTER_SAVE` | 写成功或失败后 | 否 | 是 |
| `DOCUMENT_AFTER_OPEN` | 打开/新建/导入 JSON 成功后 | 否 | 是 |

- 事件结构 `MmExtEvent` 的 `u` 联合体按 hook 提供 `command/edit/save/open/document` 载荷；`docRevision` 仅作失效判断。`COMMAND_BEFORE` 只覆盖 `Command()` 与扩展命令，不覆盖拖动/连线点击/内联提交等（用 `EDIT_COMMITTED` / `DOCUMENT_CHANGED` 观察）。
- **隐式撤销事务**：可写作用域（命令 `invoke`、`post_to_ui`、after 类 Hook 等）的第一次写操作前自动记录文档快照（label 可用 `doc_set_undo_label`；默认使用命令标题/扩展名）；作用域结束后统一 `Relayout`、刷新、更新标题并派发 `DOCUMENT_CHANGED`。`invoke` 返回非 `OK`、抛异常、或调用 `doc_abort_edit` 时回滚文档/路径/选择/撤销栈并弹出本次 undo；被 `DOCUMENT_BEFORE_SAVE` 否决则保存不写文件且不产生 `DOCUMENT_AFTER_SAVE`。
- **只读/重入**：`APP_READY`、`APP_SHUTDOWN`、`COMMAND_BEFORE`、`DOCUMENT_CHANGED`、`DOCUMENT_BEFORE_SAVE` 等只读作用域写文档返回 `READ_ONLY`；Hook 中调用保存/打开/执行命令返回 `BUSY`（`post_to_ui` 回到 UI 队列后再执行）。`post_to_ui` 队列有上限（约 4096），关闭时丢弃。
- 回调**不得**让 C++ 异常越过 ABI（`extern "C"` + 自行 `try/catch`）。宿主在边界捕获异常并把该模块标记为故障（停用其命令/快捷键/Hook，保留映射不再卸载）；访问冲突等硬崩溃仍可能终止宿主进程。

## 5. v1 已实现范围与未实现项

**已实现**：DLL 加载/校验/失败跳过、`activate`/`deactivate`、命令 + 快捷键 + 工具栏「扩展」下拉 + 节点/画布右键「扩展」子菜单、9 个 Hook、文档只读/写桥、隐式撤销/回滚、`post_to_ui`、`execute_command`（扩展命令 + 部分 `mm:` 内置如 `mm:edit.undo`）、保存/导出桥、`get_path`、日志、C++ 异常边界与故障隔离、`--extensions-dir` / `--no-extensions` / `--run-ext-command`、示例 `auto_number` 与自动验证脚本。

**未实现/边界（v1）**：文档绑定的扩展元数据（节点/连线 `ext` 随导图保存/撤销/复制）——`extdata` 只适合私有设置；扩展间直接调用；自定义节点绘制/主题/布局/图标包/侧栏/导出格式注册；热加载/热卸载/在线安装/签名/权限清单；沙箱；逐命令主工具栏按钮；扩展快捷键在 F1 静态总览里动态列出；`execute_command` 仅映射部分内置命令（`node.add-level-menu` 返回 `UNAVAILABLE`）。

**安全声明**：原生 DLL 与编辑器同权限，可读写当前用户可访问的文件、注册表、网络和进程内存；ABI 校验与失败隔离只保证稳定性，**不是安全沙箱**。只安装可信来源的 DLL；不自动下载或安装扩展；`--no-extensions` 可安全启动。日志位于 `%LOCALAPPDATA%\MindMapBuilder\extensions.log`（不写文档内容）。

## 6. 排查与测试

- 无扩展基线：`--no-extensions` 或 `--demo --save-json out.json` 不应创建扩展日志；`--smoke` / `test.bat` 不依赖扩展目录。
- 加载失败：查看 `extensions.log` 的 `LoadLibrary`/入口/ABI/`activate` 记录；确认 DLL 为 x64、导出名为 `MindMapExt_GetModule`、模块 id 未重复、快捷键未与内置/先注册者冲突。
- 示例验证脚本 `tools/test-extensions.ps1` 覆盖：编号命令生效、整体撤销恢复、失败命令回滚且退出码非 0、保存否决不改文件；输出 `[PASS]/[FAIL]` 与最终退出码。
- 改扩展后重新运行 `tools\build-extensions.ps1`；主程序构建使用 `build.bat`，体积门禁在 `build.ps1` 末尾（> 1,000,000 字节失败）。

## 7. 版本记录

- **ABI 1.0 / 应用 v1.1.0**：首个扩展 API；命令/快捷键/9 Hook/文档桥/事务/失败隔离/示例与测试脚本。设计稿最初按后续版本提议，最终版本号保持 v1.1.0；落地差异以 `src/extension_api.h` 与本文为准。
