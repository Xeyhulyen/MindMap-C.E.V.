# MindMapC.E.V. 对外功能性接口审计报告

只读审计 `D:\mindmapbuilder` v1.1.0，快照 2026-12-20 18:30–18:52。基线：`build.ps1` 18:28:08、`main.cpp` 18:28:01、`external_api.*` 18:26、`app.cpp`/`render.cpp` 18:15、`README.md` 18:00。写入仅本文件；构建/诊断产物仅在 `build\audit-*`。designer 的 `docs/extension-api-design.md` 并行独立产出：契约细节以其为准，本报告是问题清单、风险与门禁；差异见 §7。

## 0. 关键结论

1. **方向错位（P0）**：`external_api.*` 是“无界面 JSON 批处理自动化”，不是“给编辑器加功能的对外接口”：无命令/菜单/快捷键/Hook/生命周期，调用方另起进程、跑完即退。
2. **双写核心（P0）**：`RunOp` 重写 open/new/addNode/save/exportPng/importImage，绕过 `Command()`、`BeginUndo`/撤销、历史版本、`ConfirmDiscard`、标题/脏标记、编辑提交、视图同步、重绘，是第二套核心写路径。
3. **门禁是红的（P0）**：快照下 `build.bat` 在 PowerShell 5.1 解析失败（`build.ps1` 无 BOM UTF-8，中文引号乱码）；手工 `vcvars64+cl` 可编出 **716,288 B** exe。`selftest` 100/100；`--smoke` **96/97**：新增“外部 API 导入图片”断言查了父节点，图片实际已挂在子节点 `import-sample.svg`。README 仍写 89/89，且无 `--api` 文档。
4. **`--api` 退出码不可靠（P1）**：`badop`、`badopen` 响应 `ok:false` 却退出 **0**；响应写失败被忽略；默认响应写 `<request>.response.json`；`stopOnError` 后 `results` 少于 `ops` 且无 skipped 说明。
5. **扩展入口全闭合**：`Cmd` 枚举 + `Command()` 大 `switch`；键位在 `WndProc` 硬编码；21 个工具按钮写死在 `ComputeChrome`；右键菜单内联建；快捷键面板静态；绘制/布局在匿名 namespace；无 Hook/插件加载/事件/动态命令表。
6. **模型对扩展不友好（P0 设计风险）**：整份 `Document` 替换使 `Node*/Link*` 失效、ID 可复用；撤销是 JSON 快照，`FromJson` 丢未知字段；`CloneTree` 逐字段手抄且**漏拷图片字段**。扩展要挂文档数据，必须有命名空间化持久元数据；`extdata` 旁路或未知字段会在撤销/复制/保存往返时丢数据或挂错节点。
7. **推荐**：**进程内原生 DLL 扩展 + 纯 C ABI 1.0（x64、`__cdecl`、UTF-8、UI 线程）**。命令/快捷键/Hook 进统一分发；文档用 `int32 id` + 宿主函数表，不暴露 `App*/Node*/Link*/std::wstring/GDI+`。能真正加功能、扩展独立发布、不占主 exe 体积、无脚本引擎/第三方依赖。**进程内无沙箱、崩溃可杀宿主，仅适合可信本地扩展**；`--api` 自动化另列（冻结或移除）。
8. **体积与相邻 bug**：现 716,288 B（旧 670,720 B；external_api 及冒烟约 +45,568 B）；上限 1,048,576 B，余 332,288 B（按 1,000,000 B 则余 283,712 B）。宿主估 +18–35 KB；删 external_api 约 689–706 KB、保留约 735–765 KB。PNG 导出箭头只修一半：箭头会画了，但自由连线（曲线/箭头/备注）仍用交互窗口坐标，实测绿色箭头在 `(883,537)`，目标“测试与灰度”在 `[1844,813,230,90]`；25% 备注漂移已修。`CloneTree` 丢图片。**先修红项再合扩展宿主**。

## 1. 现状与问题

### 1.1 实测

| 项 | 结果 | 说明 |
| --- | --- | --- |
| `build.bat`（`powershell -File build.ps1`） | **失败，退出码 1** | 本机仅 PS 5.1.26100.9818；`build.ps1` 无 BOM；报 `:37` 字符串未终止/函数块未闭合。上次成功产物为 18:22:47 的 670,720 B（早于 external_api 加入） |
| 手工编译当前源码 | **成功，0 error** | 原清单加 `external_api.cpp`；`build\audit-MindMapC.E.V.exe` **716,288 B**（`build\audit-build.log`）；问题在脚本，不在 C++ |
| `selftest` | **100/100** | 只链接 `json/model/selftest/image_api`；不含 app/render/external_api；不覆盖 `--api`/Hook/PNG/复制粘贴 |
| `--smoke` | **96 PASS / 1 FAIL，退出码 1** | 唯一失败“外部 API 导入图片”：`main.cpp:741–744` 在父节点 `API节点A` 查 `HasImage()`；`api-out.json`（41,941 B）显示图片子是 `import-sample.svg`（svg，1024×626） |
| 体积 | **716,288 / 1,048,576 B** | 余 332,288 B；1 MB 口径待确认 |
| `--api` | 成功 0/`ok:true`；`badop`、`badopen` **0/`ok:false`**；非法 JSON 退出 1 | `build\audit-api\*`；`badop` results=1（请求 2 ops）；`main.cpp:850` 以 `ran` 定退出码 |
| README | **过时** | `README.md:364` 写 89/89；285–306 行结构无 external_api；347–363 行 CLI 表无 `--api` |

> 初次 smoke 因 `Start-Process` 未指定工作目录弹出“导入图片失败”；加 `-WorkingDirectory D:\mindmapbuilder` 后正常，属测试启动方式问题，不记产品缺陷。

### 1.2 external_api 现状与偏差

`ExternalApi_Run(App&,…)`（`external_api.h:15–16`）；`ExternalApi_Version()` 硬编码 `"1.1.0"`（`external_api.cpp:461–463`）；约 545 行/20.8 KB。CLI `--api`/`--api-out`（`main.cpp:142–145`），`:831–851` 在 `Initialize()` 后、显示前执行，`:844` 默认响应 `<request>.response.json`；仍走完整 Initialize（隐藏窗口、定时器、`VersionStore::Bind` 写探针/读历史、全部 UI 状态）。ops：`open/new/addNode|addChild/setText/deleteNode/addLink/deleteLink/importImage/save/exportPng/getTree|dump/find/setLinkCurve|setCurve/setEdgeCurve/fitView/setZoom/select/info`；支持数组、单 op、`open` 预置、`ops`、`includeDocument`、`stopOnError`。仅 `main.cpp:708–746` 冒烟和 `build.ps1:46` 引用；README 无记录，selftest 不链接；无发现/加载/生命周期/UI 注册。

偏差：它不能在编辑器内**增加功能**（无命令/菜单/快捷键/Hook），无第三方 SDK/ABI，用户界面不可触达；只能作辅助自动化（转换/导出）。必须与扩展 API 分层：不向扩展暴露 `ExternalApi_Run`、扩展 API 不依赖它；`--api` 永不加载扩展/触发 Hook。

### 1.3 编译/测试/行为风险

- **P0 构建脚本**：`build.ps1` 无 BOM UTF-8 + 中文 → PS 5.1 解析失败。修：存为 UTF-8 with BOM（或纯 ASCII 脚本），用 `build.bat` 实测。
- **P0 冒烟断言**：`main.cpp:741–744` 查父节点；应查图片子节点并断言 `HasImage()`/`format=="svg"`；修后应 97/97，README 同步。
- **P1 `--api` 退出码/响应**：业务失败仍 0；保留则返回非 0（如 2）或 `--strict`，文档写清 `results` 与 `ops` 差异。`main.cpp:845–846` 忽略 `WriteTextFile` 返回值，失败仍按 `ran` 退出；默认写请求旁可能覆盖/污染——检查返回值，改 stdout 或强制 `--api-out`。
- **P1 版本/副作用**：`ExternalApi_Version`、`app.rc`、未来 ABI 三套版本互不关联；`--api` 仍走完整初始化（探针/历史/窗口/定时器），加载策略须排除 `--api`/无界面模式。
- **P1 文本定位不稳**：`FindNodeByText` 跳过折叠子树、重名取首个、大小写不敏感；各 op 的 id/text 规则不一；`select` 对 link 字符串依赖 `ResolveLink` 隐式键。扩展 API 只用 `int32 id`，不带入该语义。
- **P2 覆盖薄**：仅 9-op happy path；无非法/部分失败/退出码/写失败/大文件测试；`--api` 任意路径读写/导入导出无沙箱（本地自动化可接受，不宣传为安全接口）。README/结构/CLI 表未同步。

### 1.4 对架构的侵入与可扩展性不足

**双写对照**：`open`（`external_api.cpp:165–188`）不 `ConfirmDiscard`、不 `versions.Bind/UpdateVersionList`、不更新标题/历史；`new`（`:189–202`）不绑定版本/标题；`addNode/setText/deleteNode/addLink/…`（`:203–288`）无 `BeginUndo`/撤销；`importImage`（`:289–305`、`ReadSvgOrImage :131–155`）重复 `ImportImageFromPath`（`app.cpp:1029–1069`）而少 `BeginUndo/EnsureVisible/UpdateTitle/SetToast`；`save`（`:306–321`）不 `SyncViewToDoc`、不写历史/清恢复、不更新标题；`setLinkCurve/setEdgeCurve`（`:366–406`）无撤销/不重绘。结论：**维护双份核心语义**。

1. **命令不是唯一漏斗**：`Command()`（`app.cpp:1411–1536`）之外，`AddNodeAtLevel`（`:1609/1758/2717`）、`ResetLinkCurve/EdgeCurve`（`:1631/1755/2472/2477`）、`MStartLink` 直接改 `linkMode`（`:1731–1739`）、历史面板（`:2256–2277`）、拖放（`:2841–2857`）、拖拽改父级（`:2544–2578`）都绕过。Hook 不能只挂 Command；保存/打开/变更放靠近文件函数/`Relayout`，语义事件在事务出口统一生成。
2. **UI 全硬编码**：`Cmd`（`mm.h:317–328`）无字符串 ID/错误返回；工具栏 21 个 `add(...)`（`render.cpp:1116–1152`），`Icon`/`DrawIcon` 固定，`Button` 只支持图标/短标签；菜单在 `app.cpp:1596–1763` 内联（局部 ID 3001+/4101+）；键位在 `WndProc:2671–2780`；快捷键面板静态表（`render.cpp:1518–1560`）。
3. **渲染/布局/主题封闭**：`DrawEdge/DrawNode/DrawLink*/ComputeLinkGeom` 等在 `render.cpp` 匿名 namespace；`LayoutSingleCenter/Layout::Run`（`model.cpp:561–738`）固定；`NodeFontSize/NodePadX/…` 是 `mm.h:203–207` inline 常量；`MakeTheme` 固定（`model.cpp:968–1009`）。暴露 `Gdiplus::Graphics`/`App*` 会变成最差稳定性契约。
4. **生命周期无扩展点**：`Initialize`（`app.cpp:1790–1838`）建编辑框/定时器/`VersionStore::Bind`/版本列表/恢复提示；`Shutdown`（`:1840–1861`）停定时器、删资源、`delete a.tm`、清 `g_app`；`wWinMain`（`main.cpp:774–986`）有 `--api/--smoke/--shot/--save-json/--export-png` 多退出路径。插件须在 GDI+ 与 `a.tm` 就绪后、显示前加载；关闭先反初始化插件再删 UI/`tm`。
5. **模型/持久化缺口**：整份 `Document` 快照替换（`model.cpp:753–786`、`app.cpp:893–970`）使裸指针失效、ID 可复用；`NodeFromJson`（`model.cpp:371–413`）忽略未知字段，`links` 只读已知字段；`CloneTree`（`app.cpp:287–301`）只拷 `text/collapsed/color/depth/leftSide`，**漏 `image*/offset*/customEdge`** → 图片节点 `Ctrl+C/V`、`Ctrl+D` 丢图（README:169 却称支持）。未来 `ext` 只加 JSON 不加 `CloneTree`/不处理 Undo，同样会丢。
6. **版本/构建耦合与正面先例**：`app.rc`、`ExternalApi_Version()`、README、未来 `MM_EXT_ABI_*` 各一套；`build.ps1` 管 app+selftest，selftest 不链接 app/external_api → 新逻辑缺单测；脚本编码一错全门禁失灵。`image_api.h/.cpp` 把格式识别、解码、SVG、Base64、缓存、绘制集中独立文件，核心只留薄接入点，扩展应沿用；但图片功能仍改 6 处（`mm.h/model.cpp/render.cpp/app.cpp/main.cpp/build.ps1`），说明新逻辑必须集中在新文件。

### 1.5 相邻发现：PNG 导出自由连线错位（箭头 bug 只修一半）

- `DrawLinkCurves` 已画箭头（`render.cpp:757–773`），`gm.arrow` 定在目标边框（`:910–912`）；但 `ComputeLinkGeom` 内 `View v = MakeView(a)`（`:905`）是交互窗口的 `scale/offX/offY`。`WritePngFile` 为导出新建 `View`（`s=2.0`、按 `layout.bounds` 平移+60 内边距，`:1750–1756`）；`DrawMap` 只把 `view` 给节点/树边，自由连线经 `DrawLinkCurves/DrawLinkLabels → ComputeLinkGeom` 仍用交互坐标（`:1007、:1021、:784`）。结果：导出图**自由连线的曲线、箭头、备注整体错位**，树边正常。
- 证据：`build\export-after.png`（242,981 B，2692×1470）与本快照 `--demo --export-png` 重生成文件字节数相同。导出坐标 `screen=world*2+(1190,543)`；第三根自由连线（绿，`channel→test`）目标“测试与灰度”为 `[1844,813,230,90]`，箭头应约 `(1844,845)`；像素扫描绿色箭头簇在 `x=856..883,y=531..555`，尖端约 `(883,537)`，在中心节点左侧半空。`build\audit-diag\diag-out.txt`（只读诊断链接当前 json/model/render/image_api）：交互视图 link3 `arrow=[929,526]`，导出应约 `(1844,845)`；真实 DPI≈1.5 使交互箭头落在 883,537。三根自由连线同类错位。修法方向：给 `ComputeLinkGeom/DrawLinkCurves/DrawLinkLabels` 显式传 `View`（交互默认 `MakeView(a)`，导出传 `view`），加像素/视觉回归；另 `HitTestLinkHandle/EdgeHandle` 用 `a.dpi` 而非 `view.s`，缩放下显示/命中可能不一致，扩展几何 API 别暴露这套内部坐标。
- **缩放备注**：`DrawLinkLabels` 已按 `view.s` 缩放并在 `11.5*ui<7.0` 隐藏（`render.cpp:781–784、1021`）；`zoom25-after.png` 无乱飘标签——看起来已修。**CloneTree 图片丢失**：见 1.4-5，现成 bug，修扩展字段时一并修或单列。

## 2. 扩展点清单

**稳定 API**=可写进 C ABI 承诺兼容；**Hook**=事件/否决；**不暴露**=核心内部；**需改造**=现状无入口。

| 扩展点 | 现状（位置） | 稳定性/问题 | 建议 |
| --- | --- | --- | --- |
| **命令** | `Cmd`（`mm.h:317–328`）+ `Command()`（`app.cpp:1411–1536`）；多处绕过 | 内部枚举、无返回值；需改造 | **稳定 API**：命名空间命令（canonical id、标题、说明、`enabled`/`invoke`、可选快捷键）+ 动态表；Command 前后 Hook。不暴露 `Cmd` 顺序；内置仅白名单 `execute_command("new"/"save"…)` |
| **工具栏/菜单/右键** | `ComputeChrome` 写死 21 按钮（`render.cpp:1116–1152`）；4 个内联菜单（`app.cpp:1596–1763`） | 无插入点；主工具栏近满；需改造 | **稳定 API（受限）**：工具栏「扩展」下拉 + 节点/画布右键「扩展」子菜单，按模块列命令；复用文字按钮。不逐命令塞主工具栏、不开放任意菜单/自绘图标（v1） |
| **快捷键** | `WndProc` 硬编码（`app.cpp:2671–2780`）；无键表/冲突检测 | 无入口、可能抢键；需改造 | **稳定 API**：命令可选一个规范化快捷键（Ctrl/Shift/Alt+主键）；内置优先；启动检查保留键/重复键，冲突拒绝并记日志；不暴露原始键盘钩子/全局热键；`--no-extensions` 不注册；键面板 v1 不必动态列 |
| **Hook：生命周期** | `Initialize/Shutdown`（`app.cpp:1790–1861`）、`wWinMain` | 无事件；需改造 | **Hook**：`app.ready`（全部加载后、显示前，只读）、`app.shutdown`；`activate/deactivate` 为主；禁止 `DllMain` 调宿主 |
| **Hook：命令** | 无 | 需改造 | `command.before`（可否决，只读）、`command.after`（含成功/失败）；内置与扩展、菜单/快捷键同一分发；防重入 |
| **Hook：打开/新建/保存/导出** | `LoadFile`（`:893–928`）、`NewDocument`（`:946–970`）、`SaveDocument`（`:849–891`）、`ExportPng`（`:972–1004`）→`WritePngFile`（`render.cpp:1726–1759`）；`--api` 绕过 | 无事件/不可否决；需改造 | `document.beforeSave`（可否决，path 只读）、`afterSave`（成功/失败）、`afterOpen`（文件/新建/导入）、`document.changed`（事务出口合并/节流）；`export.beforePng/afterPng`。Hook 内保存/打开/命令返回 `BUSY`；`--api` 永不触发 |
| **Hook：节点/连线操作** | 各 Command 内 `BeginUndo→Document::*→Relayout`；无事件、散点 | 需改造 | **语义事件**：`node.added/removed/textChanged`、`link.added/removed/labelChanged`、`selection.changed` + `document.changed`；在统一事务/命令出口生成；细粒度前后钩子按真实用例再加 |
| **文档读写/选择** | `Document/Node/Link`（`mm.h:100–189`）、`selectedId/selectedLinkId` | 内部 C++、裸指针失效；需改造 | **稳定 API**：`int32 id`；只读遍历/字段（文本、父子、颜色、折叠、深度、是否图片、选中、只读布局矩形）；受控写（`add_child/center/sibling`、`set_text`、`set_collapsed`、`delete_node`、`reparent`、`add_link`、`set_link_label`、`delete_link`）；隐式事务统一 `BeginUndo/Relayout/UpdateTitle/Invalidate`，失败回滚；撤销/重做后旧 id 失效需重查 |
| **JSON/文件/版本** | `ToJson/FromJson`、`VersionStore`、`SaveDocument/LoadFile` | JSON 是开放格式；版本库内部 | **只读稳定**：`doc_to_json(pretty)`、`doc_save(path)`（复用 SaveDocument 语义）、`doc_export_png(path)`；`doc_import_json` 仅逃生门（整文档替换、清撤销、不入撤销栈、仅命令/post 回调，明确不可撤销）。不暴露版本库/历史格式；私有数据仅 `extdata/<id>/`（非文档绑定） |
| **渲染/绘制/布局/主题** | `Paint/DrawMap/DrawNode/DrawLink*`、`Layout::Run`、inline 视觉常量、`MakeTheme` | 最不稳，GDI+/`App*` 耦合；不暴露 | v1 不自绘、不传 GDI+；只给 `request_redraw`、只读节点/屏幕几何、主题基础色、选择、Toast。v1.1 可选纯数据 overlay（线/矩形/文字/图片引用，世界坐标，宿主画）；绘制中禁改文档；不开放布局算法/主题替换；自定义渲染/布局延后 |
| **生命周期/加载/卸载** | 无扩展模块概念；`Initialize/Shutdown` 固定 | 需改造 | 启动加载、冲突检测、失败跳过、`deactivate`、无热卸载；状态切换不重载插件；`--no-extensions`/`--extensions-dir` |
| **对话框/图片导入/PNG 导出** | `app.cpp` 文件对话框、`ImportImageFromPath`、`WritePngFile`、`ImageApi_*` | 内部交互；不暴露 | 不让插件开宿主对话框；`doc_save/doc_export_png/doc_import_image(path)` 显式路径由宿主执行；`ImageApi` 不进 ABI |
| **历史/恢复/搜索/剪贴板** | `VersionStore`、`UndoStack`、`SearchMatches`、`clipboardJson` | 内部；不暴露 | 不开放版本库/搜索/剪贴板对象；Undo/Redo 可按白名单命令；历史/恢复/搜索由宿主管理 |
| **插件管理/设置 UI** | 无 | v1 无 | 不做管理面板/在线安装/设置页；卸载=移走 DLL+重启；`--no-extensions` 安全模式 |

**稳定暴露**：命令/快捷键/受限菜单、Hook、基于 id 的文档读写与事务、选择/重绘/Toast/日志、私有数据目录。**不适合**：`Node*/Link*/App*/Document*`、STL/`std::wstring`、`Cmd`/`Icon` 枚举、`HWND`、GDI+ `Graphics`、`Layout`/`Theme` 内部、`VersionStore`/`ImageApi` 结构、`ExternalApi_Run`。

## 3. 面向“扩展功能”的 API 形态建议

### 3.1 三方案对比

| 维度 | A. 动态 DLL + 纯 C ABI（推荐） | B. 静态注册/编译期扩展 | C. 脚本/CLI 自动化（现 `--api`） |
| --- | --- | --- | --- |
| 加命令/菜单/快捷键/Hook | **能**，与内置同一分发/UI | 能，但每次改 `src` 重编整个 exe | **不能**；只离线改文档/导出，无 UI/Hook |
| 第三方独立开发/发布 | 独立 DLL，可单独替换，不改宿主 | 不行；强耦合源码、重编全量 | 写 JSON 即可，能力仅限 op 列表 |
| 对 1 MB 主 exe | 宿主 +18–35 KB；插件独立不计入 | 每个扩展进 exe，持续膨胀 | 现有 +45.5 KB；加 op 继续涨 |
| 隔离/安全 | 进程内原生、无沙箱、可崩宿主；加载/ABI/激活失败可隔离；仅可信插件 | 同进程同受信；无加载失败，缺陷直进主程序 | 独立进程隔离最好；只能文档/文件层；可读写任意路径 |
| 开发/维护成本 | C ABI 版本/所有权/异常/重入纪律；一次性成本可控；示例 DLL 可测 | 初始最低；每次全量回归；不能“对外” | 初始最低；双写漂移、维护差（已发生） |
| 适用 | **用户诉求的“对外功能性接口”**；v1 首选 | 仅第一方内建/实验，不作对外接口 | 辅助自动化可保留，另命名/另定位 |

不推荐：只做 B（“对外”不成立、吃体积）；把 C 包装成扩展（方向错位、无用户可见功能、破坏一致性）；v1 引入脚本引擎/进程外 RPC（体积/依赖/攻击面或复杂度不划算）。

### 3.2 推荐方案与关键契约（DLL + C ABI）

**推荐**：进程内原生 DLL + 纯 C ABI 1.0（x64、`__cdecl`、UTF-8、UI 线程）+ 宿主加载/注册/分发/文档桥。真正给编辑器加命令/菜单/快捷键/Hook；主 exe 只加薄宿主；C ABI 不跨 CRT/STL/异常；无脚本引擎/第三方依赖；示例与夹具可自动化；`--api` 保持独立 legacy。

**目录与发现**
- 自动发现：① `%LOCALAPPDATA%\MindMapBuilder\extensions\*.dll`（主）；② `<exe>\extensions\*.dll`（仅目录存在；便携/开发，可选）。不递归、只认 `.dll`（大小写不敏感）；按根优先级+文件名确定性排序。
- **禁止**扫 cwd/`PATH`/文档目录/`%TEMP%`；不按 `.json` 加载；不联网下载/安装。
- `--extensions-dir <dir>` 只从该目录加载；`--no-extensions` 完全不 `LoadLibrary`。`--api` 永不加载；`--smoke/--shot/--save-json/--export-png` 默认不加载，仅显式 `--extensions-dir` 才加载（回归可重复）。
- 日志 `%LOCALAPPDATA%\MindMapBuilder\extensions.log`（加载/跳过/回调错误/节流；不写文档内容）；私有数据 `%LOCALAPPDATA%\MindMapBuilder\extdata\<module-id>\`（仅扩展私有，非文档绑定）。

**入口与加载**
- 唯一导出：`extern "C" __declspec(dllexport) MmExtStatus __cdecl MindMapExt_GetModule(uint32_t hostAbiMajor, uint32_t hostAbiMinor, const MmExtHost* host, const MmExtModule** outModule);` 固定名、非序号、x64。
- 流程：绝对路径 `LoadLibraryExW(abs, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)` → `GetProcAddress(h,"MindMapExt_GetModule")` → 版本握手 → 校验模块 → `activate(userData, host)` 注册命令/Hook → active。依赖只从插件目录/System32；不改全局搜索路径。`Initialize` 基础 UI/`tm` 就绪后、首帧前加载；`DllMain` 只最小初始化，禁调宿主/建窗/建线程。
- 单 DLL 失败（损坏、缺依赖、无入口、ABI 不符、描述符非法、activate 失败、重复 id/命令/快捷键）：记录、回滚已注册项、跳过；其他扩展与主程序继续；不半注册。

**ABI 结构（设计草图，非实现；纯 C 头 `src/extension_api.h`，不含 `mm.h`/`windows.h`/STL）**

```c
#define MM_EXT_ABI_MAJOR 1u
#define MM_EXT_ABI_MINOR 0u
typedef int32_t MmExtStatus;                 /* 0=OK；错误码见设计文档 */
typedef struct MmExtHost {
    uint32_t structSize, abiMajor, abiMinor;
    void*    hostCtx;
    /* 之后只追加：内存/字符串、命令/Hook 注册、文档读写、查询、重绘、Toast/日志… */
} MmExtHost;
typedef struct MmExtModule {
    uint32_t structSize;                     /* 插件编译时头文件大小 */
    uint32_t abiMajor, abiMinor, minHostMinor;
    const char* id;                          /* 命名空间/唯一，UTF-8 */
    const char* name;
    const char* version;
    MmExtStatus (__cdecl* activate)(void* userData, const MmExtHost* host);
    void        (__cdecl* deactivate)(void* userData);
} MmExtModule;
```

- **版本协商**：宿主 `major=1, minor=0`；插件 `abiMajor==宿主 major`，`abiMinor<=宿主 minor` 且 `minHostMinor<=宿主 minor`；`structSize` 不小于 v1 已知前缀（未来插件可更大）；字段/函数**只追加，不重排/不复用**；破坏性改动升 major。应用 1.1.0、ABI 1.0、`ExternalApi_Version` 三套分开。
- **数据/内存**：字符串 UTF-8 NUL（宿主校验）；id 为 `int32`；不传 `Node*/Link*/App*/Document*/std::wstring/HWND`；宿主返回的字符串由宿主分配、插件 `host->free_mem` 释放；回调入参/事件载荷只借用本次调用、不得保存/释放；插件→宿主字符串由宿主复制；**任何内存不跨模块 free/delete**（`/MT` 各 DLL 各有 CRT 堆）。
- **异常/线程/重入**：回调全 `extern "C" __cdecl`；插件自捕 C++ 异常，不跨 ABI/长跳转/`ExitProcess`；宿主对插件入口做守卫（designer 建议 `/EHa` 瘦守卫捕获 SEH；否则文档明写“访问冲突会崩宿主”）；所有注册/命令/Hook/文档 API 在 UI 线程、默认不可重入（重入 `BUSY`）；后台线程一律 `post_to_ui`；关闭时丢弃未处理 post。
- **Hook 语义**：`command.before`/`document.beforeSave` 非 0 可否决（停止后续 before、不执行、不派发 after）；通知型按模块加载序+注册序；单个失败记日志、不影响其他；只读 Hook 写文档返回 `READ_ONLY`，Hook 中保存/打开/命令返回 `BUSY`；顺序写入文档。
- **文档事务**：每个命令/`post_to_ui` 回调为隐式事务：首次写前记 `UndoEntry`（label 可设，默认“扩展：<name>”）；作用域结束统一 `Relayout/UpdateTitle/Invalidate` + `document.changed`；invoke 失败/异常/`doc_abort_edit` 回滚到进入前（doc/path/title/selection）并弹出 undo。`doc_import_json` 仅逃生门（整体替换、清撤销、不入撤销栈；仅命令/post 且本作用域未写；明确不可撤销）。
- **限额**：模块 32、命令 256、Hook 256、post 队列、字符串/JSON 上限（设计文档有具体值）；超限明确错误，不部分生效；`doc_to_json` 对大文档/含图片注意体积与频率。

**失败隔离 / 卸载重启 / 权限安全**

| 主题 | 建议 |
| --- | --- |
| 加载失败隔离 | 逐 DLL 跳过+日志；activate 失败回滚；插件异常由宿主捕获、该次调用失败并回滚。**访问冲突等硬崩溃**：无 SEH 守卫直接终止宿主；有守卫也不保证安全继续。必须声明“进程内扩展不是崩溃隔离，不是沙箱” |
| 卸载/重启 | **不做运行期热卸载/重载**；启动加载一次；启用/禁用/升级/卸载=移走/替换 DLL 后重启（`--no-extensions` 可安全启动）。关闭：停新回调 → 已激活模块 `deactivate`（各一次，守卫）→ 移除注册 → 成功加载且未处于崩溃状态的模块 `FreeLibrary` → 宿主停定时器/删资源/删 `tm`/`GdiplusShutdown`。崩溃/守卫失败后不 `FreeLibrary`，留给进程退出。重启是用户恢复手段，v1 不做自动看门狗 |
| 权限/安全 | 原生代码、当前用户权限，可调任意 Win32/文件/网络；**无沙箱、无降权、不请求 UAC**；仅可信本地扩展。加载源仅 `%LOCALAPPDATA%` + 可选 `<exe>\extensions`；不扫 cwd/PATH/文档目录；安全模式；`--api`/无界面默认不加载；不自动下载/安装；`extdata` 只是约定目录，宿主不强制阻止访问其他位置；日志不写文档内容。v2 再评估签名/白名单/进程外隔离 |

### 3.3 v1 范围

- **Must**：发现/加载/失败跳过/`activate`/`deactivate`；命令注册 + 工具栏「扩展」下拉 + 节点/画布右键「扩展」子菜单 + 快捷键；`command.before/after`、`document.beforeSave/afterSave/afterOpen/changed`、`selection.changed`；文档只读遍历 + `add_child/add_center/add_sibling/set_text/delete_node/reparent/add_link/set_link_label/delete_link`；隐式事务/撤销/回滚；`doc_save`、`doc_export_png`、`doc_to_json`；Toast/日志/重绘/选择；限额；`--no-extensions`/`--extensions-dir`；示例扩展 + 夹具 DLL + 测试；README 安全声明；体积门禁。
- **Should**：样式写（`set_collapsed/set_color/set_link_color`）；`doc_import_json`；`post_to_ui`；纯数据 overlay；`doc_import_image`；enabled 实时刷新。
- **Later/不做**：自定义布局/节点渲染/主题引擎；任意主工具栏插槽/自绘图标；热加载/卸载/自动重启；脚本引擎；在线商店/下载；进程外沙箱；`--api` 扩展化；版本库/历史/搜索/剪贴板/文件对话框内部；全局钩子；插件互调。

### 3.4 与 `--api` 的关系

- 不改造为扩展 API，不让扩展调用 `ExternalApi_Run`；版本/文档/测试/加载策略完全分开；`--api` 永不加载扩展/触发 Hook。
- **A 冻结保留（短期推荐）**：标 legacy/deprecated、不加 op，修退出码/响应写失败/默认响应路径/README/冒烟断言；约 +45.5 KB，总 exe 约 735–765 KB 仍达标。**B 立即移除**：删 `external_api.h/.cpp`、`main.cpp` include/Options/`--api` 分支/冒烟块、`build.ps1` 条目；回收约 45.5 KB，保留 `--save-json/--export-png/--smoke/--shot`；需确认无外部消费者（README 无文档，风险低）。**C 拆 `mmcli.exe`**：破坏单 exe 卖点，不推荐。
- 若长期保留：把 open/new/save/import 抽到与 `app.cpp` 共用的 service 层消除双写（另立项，不挤占扩展 v1）。

## 4. 最小侵入核心改动文件清单与风险

原则：扩展逻辑全在新文件；现有文件只留调用点；公开 C 头不含 `mm.h`/`windows.h`/STL；不把 `App&`/`Node*` 交插件。行数为代码+注释估算。

### 4.1 新增文件

| 文件 | 内容 | 预估 | 风险 |
| --- | --- | --- | --- |
| `src/extension_api.h` | 纯 C 公开 ABI（版本、状态码、`MmExtHost` 函数表、`MmExtModule`、命令/Hook/文档结构）；扩展作者唯一 include；与 designer 附录一致 | 400–480 行 | 高：发布后只能追加；先评审冻结、命名统一 |
| `src/extension_host.h` | 内部胶水声明：`LoadAll/Ready/UnloadAll/TryShortcut/ShowMenu/AppendContextMenu/HandleMenuCommand/OnBeforeCommand/OnAfterCommand/OnBeforeSave/OnAfterSave/OnAfterOpen/NotifyDocumentChanged/OnPosted/HasCommands`；只给宿主用 | 40–70 行 | 低 |
| `src/extension_api.cpp` | 全部实现：发现/加载/校验/回滚、模块/命令/快捷键/Hook 注册表、Hook 顺序/重入/SEH 守卫（可拆 `/EHa` 独立 TU）、UTF-8/内存/限额、文档桥+隐式事务、视图/选择/重绘、菜单/快捷键数据、Toast/日志、路径/安全模式 | 1,200–1,700 行，估 +18–35 KB | 高：新代码+ABI；分阶段（加载/命令→文档/事务→Hook）；配夹具/冒烟 |
| `samples/extensions/<name>/*.cpp` | 可编译示例（如自动编号+保存后备份；命令+Hook） | 120–200 行 | 中：事实 ABI 文档，每版编译 |
| `tests/ext/*.cpp` + `tools/test-extensions.ps1` | 夹具：正常/错 ABI/缺入口/激活失败/重复 id/抛异常；驱动与断言 | 250–450 行 | 中：独立测试构建，勿拖慢日常构建 |
| `README` 扩展章节（+可选 `docs/extension-api.md`） | 目录、安全声明、示例、ABI 版本、卸载/重启、`--api` 定位 | 150–250 行 | 低：必须写“无沙箱/需重启/信任边界” |

**必须独立成新文件**：ABI 头（独立于 `mm.h`）、全部加载/注册/分发/桥接、SEH 守卫 TU、示例/夹具扩展、测试脚本。**不要**塞进 `app.cpp/render.cpp/model.cpp` 现有函数体；核心只出现 `ExtensionHost_*` 调用。

### 4.2 现有文件接入点

| 文件 | 最小改动 | 预估 | 风险/说明 |
| --- | --- | --- | --- |
| `src/mm.h` | `Cmd` 尾部追加 `Extensions`（不改现有顺序/数值；不持久化）。若做文档 `ext`：`Node`/`Link` 加命名空间元数据字段 | +2–5 行（+8–15 若有 ext） | 低–中；ext 影响序列化/布局需测 |
| `src/app.cpp` | include；`Initialize` 末尾 `LoadAll/Ready`；`Shutdown` 开头 `UnloadAll`；`Command` 前后 Hook + `Extensions` case；`WndProc` 的 `TryShortcut`；`ShowContextMenu/ShowCanvasMenu` 追加「扩展」并处理；`SaveDocument` before/after；`LoadFile/NewDocument` afterOpen；`CommitEdit/CommitLinkEdit` 通知；选中变化通知；导出 Hook（可选） | +50–110 行 | 中–高：触碰主交互/关闭路径；每处 1–3 行；`--smoke`/`--no-extensions` 必须与内建一致 |
| `src/render.cpp` | `ComputeChrome` 仅在有扩展命令时追加「扩展」按钮（`Cmd::Extensions`）；`DrawToolbar` 复用文字按钮；可选 overlay；不放加载/注册/文档逻辑；顺手修自由连线 `View` | +10–30 行 | 低–中：按钮/紧凑布局/截图回归 |
| `src/model.cpp` | 默认不改。若加 ext：`NodeToJson/NodeFromJson`、`Link` 序列化/解析、必要 `Document` 级 ext（限额、非法类型忽略、不参与布局）；撤销经 JSON 自动往返 | 0 或 +25–45 行 | 中：撤销/打开/保存/复制全依赖，必须往返测试 |
| `src/main.cpp` | 解析 `--no-extensions`、`--extensions-dir <dir>`；决定各启动模式加载策略；传 `Initialize/LoadAll`；若选 B 删 `--api` 分支/冒烟块；若保留修失败退出码 | +10–20 行（+删除量） | 低–中：与现有模式互斥，需启动路径测试 |
| `build.ps1` | app 加 `src\extension_api.cpp`；selftest/测试目标；夹具扩展 `/LD` 到 `build\ext-test`；修 BOM；加体积门禁；`build.bat` 实测 | +20–40 行 | 中：当前已因编码坏；测试扩展不进主 exe |
| `src/selftest.cpp` | ABI 判定表、UTF-8/限额纯函数、注册表/快捷键冲突、Hook 顺序/重入、事务回滚、ext 往返/撤销/复制、`CloneTree` 字段完整性 | +60–150 行 | 低–中：selftest 不链接 app/render，纯逻辑需可独立测；否则放扩展测试 exe |
| `README.md` | 测试计数、扩展章节、安全声明、`--api` 决策、工程结构、体积基线；修正图片可复制的不实描述 | +50–100 行 | 低：发布前核对 |
| `src/external_api.*` | 冻结（修退出码/响应/文档/断言，约 +10–30 行）或删除（约 -545 行、-45.5 KB） | 视决策 | 中：保留必须修红门禁；不与扩展混线 |

### 4.3 模型缺口：文档绑定的扩展数据（需决策）

- 现状无通用持久化字段：`FromJson` 丢未知字段，`CloneTree` 漏字段（图片 bug 为证）。扩展若需给节点/连线加属性（优先级、标签、截止日期、图标键等）：
  1. **推荐**：模型加**命名空间化 `ext` 元数据**（节点/连线/文档可选），如 `"ext": { "vendor.plugin": { "key": "value" } }`；`NodeToJson/FromJson`、`Link` 解析、`CloneTree` 同步复制；值限字符串/小整数，限额键数与大小，不参与布局；撤销/重做自动随 JSON 保留。估 `mm.h` +8–15、`model.cpp` +25–45、`CloneTree` +4–8、测试 +40–80 行；风险是 JSON 污染/超大 ext（须限额/忽略非法，不能影响核心字段）。
  2. `extdata/<module-id>` 旁路：仅适合非文档绑定设置/缓存；节点 id 在撤销/打开后可复用，**不能**存节点属性。
  3. `doc_import_json`：能力最强但不可撤销、破坏选择/撤销/版本语义，仅逃生门，不应作常规数据模型。
- 建议：v1 时间紧可暂不开放 `ext` 写 API，但必须列为非目标，避免作者误以为 `extdata` 能随导图保存；若接受，最好 v1 就纳入（designer 当前未覆盖，见 §7）。

### 4.4 实施顺序（降险）

1. **先修红门禁与相邻 bug**：`build.ps1` BOM、smoke 断言、`--api` 退出码/文档；自由连线导出 `View`；`CloneTree` 图片字段（或单列）。否则扩展叠加在不稳基线上难定位回归。
2. 冻结 ABI 头 + 加载器 + 命令/菜单/快捷键（只读命令验证加载/失败/入口，风险小）。
3. 文档桥 + 隐式事务 + 保存/打开/变更 Hook（先测作用域/回滚/撤销/标题/选择再开放写）。
4. ext 元数据/`CloneTree`/JSON 往返（与 3 同步或紧随）。
5. overlay/更多 Hook（v1.0 稳定后按真实用例加）。

## 5. 测试与验证计划

### 5.1 先把当前基线转绿

`build.bat`（PS 5.1）退出 0；`selftest` 100/100；`--smoke` 修断言后 97/97；`--no-extensions` 下与旧行为一致。`--api` 决策落地：业务失败退出非 0、响应写失败检查、图片断言、README 同步。导出修自由连线 `View` 后用视觉/像素断言锁住。

### 5.2 测试矩阵

| 类别 | 用例 | 通过标准 |
| --- | --- | --- |
| 单元 | ABI 判定（major 相等、minor<=、minHostMinor、structSize 小/大）；UTF-8 非法/截断/超长；注册表限额/重复 id/命令/快捷键/保留键；Hook 顺序/否决/异常/重入 `BUSY`；事务成功/失败回滚（doc/path/title/selection）；撤销/重做；`doc_to_json`；ext 往返/复制/撤销；`CloneTree` 完整字段（image/edge/offset） | 全 PASS；测试数写 README；不依赖 GUI 或可用隐藏夹具 |
| 构建/ABI | 示例/夹具扩展 `/LD`+同一头编译；`dumpbin /exports` 仅有预期入口；x64；`/MT` 各 CRT 不跨 free；错 ABI 可编译/构造描述符 | 导出符号正确；ABI 不符被拒；无跨模块释放崩溃 |
| 加载/命令冒烟 | 显式 `--extensions-dir build\ext-test` 加载夹具；命令从菜单/快捷键/invoke 触发；写后 `doc` 变、可 Undo；afterSave/afterOpen/changed 观测；保存 JSON（含 ext） | 命令生效；撤销恢复；Hook 次数/顺序符合断言；不崩 |
| 失败隔离 | 依次：损坏 DLL、无入口、错 major、structSize 0/过小、缺回调、activate 返回错、重复 id、快捷键冲突、命令/Hook 抛 C++ 异常、坏+好混装 | 坏插件跳过并写日志；好插件仍生效；无半注册；异常用例不崩；AV 按实现边界记录（有 `/EHa` 守卫则测恢复） |
| 生命周期 | 加载顺序确定；`--no-extensions` 零 `LoadLibrary`；`--api` 不加载；`--smoke/--shot` 默认不加载；退出 `deactivate` 各一次；无残留 timer/资源；替换 DLL 仅重启生效 | 日志/断言/退出码 0/无崩溃 |
| 体积 | 每次构建查 `build\MindMapC.E.V.exe`；预警 900,000 B，硬线 1,048,576 B；插件/夹具不计入；`/MT /O2`、无脚本引擎/第三方 | 主 exe ≤1 MiB；记录移除/保留 `--api` 后实测（预计 689–706 或 735–765 KB） |
| 渲染回归 | 三根自由连线箭头各落在目标边框；备注不压节点；25%/45%/100% 交互标签不漂；树边不回归；导出无选中框/手柄/搜索高亮 | 视觉 + 自动像素断言（绿色箭头簇须在目标矩形附近；不能只查 PNG>4000 B）；`--demo --export-png` 无插件时可重复 |
| 限额/性能/手工 | 模块/命令/Hook/字符串/JSON 上限；数千节点遍历/保存时延；超长 UTF-8；post 上限；保存被否决不写文件；新装/有扩展/禁用/损坏/安全模式；三入口一致；禁用态灰显；不抢内置键；DPI 125%/150% 不溢出 | 明确错误码、不崩不卡；清单逐项通过并存截图 |

### 5.3 体积门禁

- 上限：主 exe ≤ **1,048,576 B**（1 MiB）；同时记录 1,000,000 B 口径（当前余 283,712 B）。**不包含**示例/夹具 DLL、selftest、extdata。README 写清“单 exe”指主程序本身单文件，扩展为可选 DLL。
- 实现：`build.ps1` 末尾或 `tools/check-size.ps1`：>1,048,576 退出 1，>900,000 警告；基线与当前值写进构建摘要/发布说明。不为省体积加壳/UPX 或删安全守卫/测试；优先删 `external_api`（约 -45.5 KB）、避免 STL 重模板/脚本引擎。
- 预算：现 716,288 B（含 external_api）；删后约 670,700 B；宿主约 +18–35 KB → **689–706 KB**；保留 `--api` → **735–765 KB**；均 <1 MiB。实测为准，超 900 KB 预警先裁可选（overlay/`doc_import_json`）。

## 6. 需要用户确认的设计取舍

1. **单 exe 与 DLL**：是否接受“主程序仍是单 exe ≤1 MB；扩展是可选独立 DLL，不计入主 exe”？若坚持整个产品只能有一个 exe、不能有 DLL，则动态 DLL 不成立，只能退回静态注册（独立性与体积都差）或放弃扩展机制。
2. **`--api` 去留**：立即删除（-45.5 KB、去双写/攻击面）还是冻结为 Legacy Automation（兼容、+45.5 KB）？推荐先冻结并修红门禁，确认无外部脚本后再删。
3. **自动加载策略**：正常交互启动是否默认加载 `%LOCALAPPDATA%\MindMapBuilder\extensions` 与可选 `<exe>\extensions`？需白名单/首次运行确认吗？`--no-extensions` 是否足够？`<exe>\extensions` 是否保留（便携/开发）？
4. **文档绑定扩展数据**：v1 是否加入命名空间 `ext` 元数据（节点/连线/文档随导图保存、撤销、复制）？否则只能 `extdata` 旁路（不适合）或不可撤销的 `doc_import_json`。建议 v1 纳入或至少列非目标并写清；需与 designer 对齐。
5. **安全/崩溃模型**：接受“进程内 DLL、无沙箱、可信本地扩展、崩溃可杀宿主、安全模式+日志”吗？还是要求 v1 就做进程外隔离/签名/白名单（成本/体积显著上升）？推荐接受前者并在 README/首次加载提示明示。
6. **v1 功能边界**：接受只做“命令+快捷键+扩展下拉/右键子菜单+限额 Hook+基于 ID 的文档读写/事务+只读几何/Toast”，不做逐命令主工具栏图标、自定义节点绘制、布局/主题、设置页、热加载/卸载吗？Overlay 自绘推迟到 v1.1？
7. **UI/快捷键规则**：扩展命令统一只在「扩展」下拉/右键子菜单/快捷键出现（主工具栏 21 按钮已近满）？快捷键与内置冲突一律保留内置、拒绝扩展并记日志？快捷键面板 v1 不动态列扩展键可接受吗？
8. **命名与版本**：采用 `MindMapExt_GetModule`、`extension_api.h`、`extensions` 目录、`MM_EXT_ABI_MAJOR/MINOR=1.0`（与 designer 一致）？`ExternalApi_Version` 保持 legacy 语义？公开头放 `src/`（发布时复制 SDK）还是 `sdk/`？建议 `src/extension_api.h` 单一真源。
9. **隐私/日志**：`extdata/<id>` 可接受吗？是否要“首次运行启用确认”而非静默加载？日志是否滚动/脱敏（建议不写文档内容、限大小）？
10. **交付节奏**：同意先修现有红项（`build.ps1`、smoke 断言、PNG 自由连线错位、`CloneTree` 图片丢失）再合扩展宿主，还是同版一起？建议分两步验收以降回归定位成本。

## 7. 与 `docs/extension-api-design.md` 的差异提示（给 lead）

designer 文档已给出完整 ABI/实施细节；本审计独立得到相同主方向（原生 DLL + C ABI、`MindMapExt_GetModule`、扩展目录/安全模式、无热卸载、文档桥+隐式事务、体积预算）。以 designer 文档为契约细节真源，本报告补充：

1. **文档内扩展数据缺口**：designer 用 `extdata` + `doc_import_json`，未定义节点/连线的命名空间 `ext`；本报告 §4.3 认为无法可靠支持“给节点加属性并随导图保存/撤销/复制”。请确认补 `ext` 或列非目标。
2. **`CloneTree` 现成 bug**：`app.cpp:287–301` 漏 `image*/offset*/customEdge`；修扩展字段时一并修，补“图片节点复制粘贴”测试。
3. **PNG 自由连线错位**：designer 把当前 render 当正常基线；实测 `export-after.png` 自由连线整层错位，需先修 `ComputeLinkGeom` 的 `View`，否则导出验证误判；加入前置项/回归。
4. **`--api` 门禁**：designer 建议冻结只修崩溃/安全；本报告实测业务失败退出 0、响应写失败被忽略、冒烟断言错、构建 BOM 失效；无论 A/B 方案都要先处理并在 README 说明。
5. **构建脚本编码**：实施步骤须含“`build.ps1` 存为 UTF-8 with BOM 并以 `build.bat` 实测”，否则所有门禁不可用。
6. **命名**：按 designer 的 `src/extension_api.h`（公开 C）、`src/extension_host.h`、`src/extension_api.cpp`、`extensions`/`--no-extensions`/`--extensions-dir` 执行；本报告 §3.2 草图与之一致，字段命名以 designer 附录为准并同步 README。

## 附录 A：证据索引与局限

- 构建：`build.ps1` 无 BOM；`build.bat` 用 `powershell.exe`；本机 PS 5.1.26100.9818；报错 `build.ps1:37`。手工日志 `build\audit-build.log`；`build\audit-MindMapC.E.V.exe` 716,288 B；旧 `build\MindMapC.E.V.exe` 670,720 B（18:22:47）。
- 测试：`build\audit-selftest.exe` 100/100；`build\audit-smoke\smoke-result.txt` 96 PASS/1 FAIL；`api-out.json` 41,941 B（`API节点A → import-sample.svg` 带 image）；`api-out.png` 71,260 B。
- CLI：`build\audit-api\{ok,badop,badopen,malformed}-resp.json`（退出码 0、0、0、1；`ok` 分别 true/false/false/false）。
- 渲染：`build\export-after.png` 与 `build\audit-assets\demo-audit.png` 均 242,981 B / 2692×1470；`build\audit-assets\export-arrow-zoom.png`（箭头在中心节点左侧半空）；`build\audit-diag\diag-out.txt`；像素扫描绿色箭头 `x=856..883,y=531..555`（尖端约 883,537）。`build\zoom25-after.png` 为 25% 备注隐藏对照。
- 关键定位：`external_api.cpp:131–155/157–457/461–543`；`main.cpp:142–145/708–746/831–851`；`app.cpp:287–301/849–1004/1411–1536/1596–1763/1790–1861/2671–2780`；`render.cpp:738–799/835–985/990–1037/1042–1164/1726–1759`；`model.cpp:295–556/695–786/968–1009`；`mm.h:100–189/317–328/382–474`；`build.ps1:44–56`；`README.md:169/285–306/347–364`。
- **局限**：未做完整人工 UI 走查/全部 DPI 组合；未写实现代码（只读审计）；`--api` 缺文件与响应写失败未逐一执行（按代码判断）；宿主 +18–35 KB 为行数估算；designer 的 ABI 字段未逐项复核，仅就命名/范围提示；源码改动后须重跑 §5。
