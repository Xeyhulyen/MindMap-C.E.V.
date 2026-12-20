// ============================================================================
//  程序入口：DPI、GDI+ 初始化、窗口创建、命令行截图模式
// ============================================================================
#include "mm.h"
#include "image_api.h"
#include "extension_host.h"

#include <shellapi.h>
#include <cstdio>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "comctl32.lib")

using namespace mm;

namespace {

// 冒烟测试用的最小图片（64×48 PNG/JPEG）与 SVG
const wchar_t kTestPngB64[] =
    L"iVBORw0KGgoAAAANSUhEUgAAAEAAAAAwCAIAAAAuKetIAAAA6ElEQVR42mP8+uM/w1AGTAxDHIx6YKABCzInfcqQcffMnGEZA2ieG5wALZmMZuJRD4x6YPiVQlQBrSlYBKvnDHoPYHU3piwVfcJEN9eTp5JOMUCGgyBaKI8KpgFxPRWjgmkAXU8VE0Z2PUCtvEiJOUwD7noKTRttSgxRD1A3/VBi5mgSGvXAqAdGPTAkPUCLvhV5Zo4moaHrAeqmIrJNYxoQW6lozojPA5RHAoUmMA1sAqDc/ziHVbj2BJLQEo4g1/49JKj95rJ+NA+MemDUA0RkYsgs2mINhkE+vTdMYoBxdLHHqAcoAwCfSS9D2pXgzgAAAABJRU5ErkJggg==";
const wchar_t kTestJpgB64[] =
    L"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";
const wchar_t kTestSvg[] =
    L"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"120\" viewBox=\"0 0 200 120\">"
    L"<rect width=\"200\" height=\"120\" rx=\"10\" fill=\"#7a9cff\"/>"
    L"<circle cx=\"150\" cy=\"35\" r=\"18\" fill=\"#ffd166\"/>"
    L"<path d=\"M10 100 L70 55 L110 85 L160 45 L195 100 Z\" fill=\"#ffffff\"/>"
    L"</svg>";

void EnableDpiAwareness() {
    using SetCtxFn = BOOL(WINAPI*)(HANDLE);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        auto setCtx = reinterpret_cast<SetCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (setCtx) {
            // -4 = PER_MONITOR_AWARE_V2
            if (setCtx(reinterpret_cast<HANDLE>(-4))) return;
        }
    }
    SetProcessDPIAware();
}

void BuildDemo(Document& doc) {
    Node* center = doc.Root();
    center->text = L"产品发布计划";
    Node* market = doc.AddChild(center, L"市场调研");
    doc.AddChild(market, L"用户访谈 · 12 位目标用户");
    doc.AddChild(market, L"竞品分析：三款同类产品");
    doc.AddChild(market, L"需求优先级：KANO 模型");

    Node* design = doc.AddChild(center, L"产品设计");
    doc.AddChild(design, L"信息架构与流程图");
    doc.AddChild(design, L"交互原型：3 条核心路径");
    doc.AddChild(design, L"视觉规范：色彩与组件库");

    Node* dev = doc.AddChild(center, L"研发排期");
    doc.AddChild(dev, L"技术方案评审");
    doc.AddChild(dev, L"里程碑：M1 / M2 / M3");
    Node* test = doc.AddChild(dev, L"测试与灰度");
    Node* beta = doc.AddChild(test, L"自动化用例覆盖 80%");
    doc.AddChild(test, L"内测 200 人");

    Node* launch = doc.AddChild(center, L"上线推广");
    Node* content = doc.AddChild(launch, L"内容运营：周更 3 篇");
    Node* channel = doc.AddChild(launch, L"渠道投放：预算与 ROI");
    doc.AddChild(launch, L"数据看板：留存与转化");

    Node* risk = doc.AddChild(center, L"风险与预案");
    doc.AddChild(risk, L"排期延期 → 拆分灰度批次");
    doc.AddChild(risk, L"线上故障 → 回滚预案");
    risk->collapsed = true;
    risk->color = 4;

    center->children[0]->color = 0;
    center->children[1]->color = 1;
    center->children[2]->color = 2;
    center->children[3]->color = 3;
    center->children[4]->color = 4;

    // 第二个中心主题 + 跨中心连线（带备注）
    Node* ops = doc.AddCenter(L"运营节奏");
    Node* seed = doc.AddChild(ops, L"种子用户内测");
    doc.AddChild(ops, L"内容日历：每周三发布");
    doc.AddChild(ops, L"数据复盘：留存曲线");

    doc.AddLink(test->id, content->id, L"依赖发布窗口");
    doc.AddLink(beta->id, seed->id, L"同一批内测用户");
    doc.AddLink(channel->id, test->id, L"灰度通过后开闸");

    doc.title = L"产品发布计划";
    doc.createdAt = FormatStamp(NowMs());
    doc.updatedAt = doc.createdAt;
    doc.dirty = false;
}

struct Options {
    std::wstring shot;
    std::wstring panel;
    std::wstring openFile;
    std::wstring smoke;
    std::wstring find;
    std::wstring saveJson;
    std::wstring exportPng;
    std::wstring importImage;
    std::wstring extensionsDir;
    std::vector<std::wstring> runExtCommands;
    bool noExtensions = false;
    bool selectLink = false;
    std::wstring selectNode;
    float zoom = 0.0f;
    int width = 1360;
    int height = 860;
    bool demo = false;
    bool hasSize = false;
};

Options ParseOptions() {
    Options o;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return o;
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--shot" && i + 1 < argc) {
            o.shot = argv[++i];
        } else if (arg == L"--panel" && i + 1 < argc) {
            o.panel = argv[++i];
        } else if (arg == L"--smoke" && i + 1 < argc) {
            o.smoke = argv[++i];
        } else if (arg == L"--find" && i + 1 < argc) {
            o.find = argv[++i];
        } else if (arg == L"--save-json" && i + 1 < argc) {
            o.saveJson = argv[++i];
        } else if (arg == L"--export-png" && i + 1 < argc) {
            o.exportPng = argv[++i];
        } else if (arg == L"--import-image" && i + 1 < argc) {
            o.importImage = argv[++i];
        } else if (arg == L"--extensions-dir" && i + 1 < argc) {
            o.extensionsDir = argv[++i];
        } else if (arg == L"--no-extensions") {
            o.noExtensions = true;
        } else if (arg == L"--run-ext-command" && i + 1 < argc) {
            o.runExtCommands.push_back(argv[++i]);
        } else if (arg == L"--select-link") {
            o.selectLink = true;
        } else if (arg == L"--select-node" && i + 1 < argc) {
            o.selectNode = argv[++i];
        } else if (arg == L"--zoom" && i + 1 < argc) {
            o.zoom = (float)_wtof(argv[++i]);
            if (o.zoom > 4.0f) o.zoom /= 100.0f;  // 支持 "25" 或 "0.25"
        } else if (arg == L"--demo") {
            o.demo = true;
        } else if (arg == L"--size" && i + 1 < argc) {
            std::wstring s = argv[++i];
            size_t x = s.find(L'x');
            if (x != std::wstring::npos) {
                o.width = std::max(800, _wtoi(s.substr(0, x).c_str()));
                o.height = std::max(600, _wtoi(s.substr(x + 1).c_str()));
                o.hasSize = true;
            }
        } else if (!arg.empty() && arg[0] != L'-') {
            o.openFile = arg;
        }
    }
    LocalFree(argv);
    return o;
}

// ---------------------------------------------------------------------------
//  冒烟测试：驱动真实的命令 / 编辑 / 导入导出 / 版本流程
// ---------------------------------------------------------------------------
struct Smoke {
    std::wstring log;
    int pass = 0;
    int fail = 0;

    void Check(bool ok, const std::wstring& name, const std::wstring& detail = L"") {
        if (ok) {
            ++pass;
            log += L"  [PASS] " + name + L"\n";
        } else {
            ++fail;
            log += L"  [FAIL] " + name;
            if (!detail.empty()) log += L"  (" + detail + L")";
            log += L"\n";
        }
    }
};

Node* FindByText(Document& doc, const std::wstring& text) {
    Node* found = nullptr;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (n->text == text) found = n;
        for (auto& c : n->children) walk(c.get());
    };
    for (const auto& c : doc.centers) walk(c.get());
    return found;
}

bool RunSmoke(App& a, const std::wstring& dir, std::wstring* outLog) {
    EnsureDir(dir);
    Smoke s;
    s.log = L"MindMapC.E.V. 冒烟测试（真实交互链路）\n=====================================\n";

    BuildDemo(a.doc);
    a.versions.Bind(a.doc);
    Relayout(a);
    FitView(a, false);
    s.Check(a.doc.Count() > 15, L"构建演示文档");
    s.Check(a.layout.bounds.Width > 200 && a.layout.bounds.Height > 100, L"自动布局");

    // --- 节点编辑 ---
    int before = a.doc.Count();
    a.selectedId = a.doc.Root()->id;
    Command(a, Cmd::AddChild);
    s.Check(a.editingId != 0, L"新建子节点后进入编辑态");
    SetWindowTextW(a.edit, L"冒烟测试节点");
    CommitEdit(a, false);
    s.Check(FindByText(a.doc, L"冒烟测试节点") != nullptr, L"提交编辑文字");
    s.Check(a.doc.Count() == before + 1, L"节点数量 +1");

    // --- 撤销 / 重做 ---
    Command(a, Cmd::Undo);
    s.Check(FindByText(a.doc, L"冒烟测试节点") == nullptr, L"撤销新增节点");
    Command(a, Cmd::Redo);
    s.Check(FindByText(a.doc, L"冒烟测试节点") != nullptr, L"重做恢复节点");

    // --- 搜索定位 ---
    a.search = L"冒烟";
    UpdateSearch(a, false);
    s.Check(a.matches.size() == 1, L"搜索结果数量");
    Node* hit = a.doc.NodeById(a.selectedId);
    s.Check(hit && hit->text == L"冒烟测试节点", L"搜索自动定位到节点");

    a.search = L"计";
    UpdateSearch(a, false);
    int matchCount = (int)a.matches.size();
    s.Check(matchCount >= 2, L"多结果搜索");
    SearchStep(a, 1);
    s.Check(a.matchIndex == 1 % std::max(matchCount, 1), L"F3 前进到下一个匹配");
    SearchStep(a, -1);
    s.Check(a.matchIndex == 0, L"Shift+F3 回到上一个匹配");

    // --- 折叠 / 展开 ---
    Node* market = a.doc.Root()->children.empty() ? nullptr : a.doc.Root()->children[0].get();
    if (market && !market->children.empty()) {
        a.selectedId = market->id;
        Command(a, Cmd::CollapseNode);
        s.Check(market->collapsed, L"折叠分支");
        Command(a, Cmd::CollapseNode);
        s.Check(!market->collapsed, L"展开分支");
    }

    // --- 复制 / 粘贴 / 配色 ---
    int countBeforePaste = a.doc.Count();
    a.selectedId = a.doc.Root()->children[0]->id;
    Command(a, Cmd::Copy);
    a.selectedId = a.doc.Root()->id;
    Command(a, Cmd::Paste);
    s.Check(a.doc.Count() > countBeforePaste, L"复制粘贴分支");

    a.selectedId = a.doc.Root()->children[0]->id;
    int oldColor = a.doc.NodeById(a.selectedId)->color;
    Command(a, Cmd::ColorCycle);
    s.Check(a.doc.NodeById(a.selectedId)->color != oldColor, L"切换分支配色");

    // --- JSON 保存 / 打开 ---
    std::wstring jsonPath = JoinPath(dir, L"smoke-map.json");
    a.doc.path = jsonPath;
    a.doc.title = L"冒烟测试";
    SyncViewToDoc(a);
    std::wstring err;
    s.Check(WriteTextFile(jsonPath, a.doc.ToJson(true), &err), L"保存 JSON 文件", err);
    std::wstring text;
    s.Check(ReadTextFile(jsonPath, text, &err) && text.find(L"\"centers\"") != std::wstring::npos,
            L"JSON 文件包含 centers");
    int savedCount = a.doc.Count();
    s.Check(LoadFile(a, jsonPath), L"重新打开 JSON");
    s.Check(a.doc.Count() == savedCount, L"重新打开后节点数一致");

    // --- PNG 导出 ---
    std::wstring pngPath = JoinPath(dir, L"smoke-map.png");
    s.Check(WritePngFile(a, pngPath, &err), L"导出 PNG", err);
    LARGE_INTEGER size{};
    HANDLE h = CreateFileW(pngPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    bool big = false;
    if (h != INVALID_HANDLE_VALUE) {
        GetFileSizeEx(h, &size);
        CloseHandle(h);
        big = size.QuadPart > 4000;
    }
    s.Check(big, L"PNG 文件大小有效");

    // --- 图片导入（PNG / JPEG / SVG） ---
    {
        auto writeBytes = [](const std::wstring& path, const std::vector<unsigned char>& bytes) {
            HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f == INVALID_HANDLE_VALUE) return false;
            DWORD wrote = 0;
            bool ok = WriteFile(f, bytes.data(), (DWORD)bytes.size(), &wrote, nullptr) != 0 &&
                      wrote == bytes.size();
            CloseHandle(f);
            return ok;
        };
        std::wstring imgPng = JoinPath(dir, L"import-test.png");
        std::wstring imgJpg = JoinPath(dir, L"import-test.jpg");
        std::wstring imgSvg = JoinPath(dir, L"import-test.svg");
        std::vector<unsigned char> bytes;
        s.Check(ImageApi_Base64Decode(kTestPngB64, &bytes) && writeBytes(imgPng, bytes), L"准备 PNG 测试图");
        s.Check(ImageApi_Base64Decode(kTestJpgB64, &bytes) && writeBytes(imgJpg, bytes), L"准备 JPEG 测试图");
        s.Check(WriteTextFile(imgSvg, kTestSvg, nullptr), L"准备 SVG 测试图");
        s.Check(ImageApi_IsSupportedFile(imgPng) && ImageApi_IsSupportedFile(imgJpg) &&
                    ImageApi_IsSupportedFile(imgSvg) && !ImageApi_IsSupportedFile(L"a.txt"),
                L"识别图片扩展名");
        int beforeImg = a.doc.Count();
        s.Check(ImportImageFromPath(a, imgPng), L"导入 PNG 图片");
        Node* pngNode = a.doc.NodeById(a.selectedId);
        s.Check(pngNode && pngNode->imageFormat == L"png" && pngNode->imageW == 64 &&
                    pngNode->imageH == 48 && pngNode->w > 100 && pngNode->h > 60,
                L"PNG 图片节点与尺寸");
        s.Check(ImportImageFromPath(a, imgJpg), L"导入 JPEG 图片");
        Node* jpgNode = a.doc.NodeById(a.selectedId);
        s.Check(jpgNode && jpgNode->imageFormat == L"jpeg" && jpgNode->imageW == 64 &&
                    jpgNode->imageH == 48,
                L"JPEG 图片节点");
        s.Check(ImportImageFromPath(a, imgSvg), L"导入 SVG 图片");
        Node* svgNode = a.doc.NodeById(a.selectedId);
        s.Check(svgNode && svgNode->imageFormat == L"svg" && svgNode->imageW > 200 &&
                    svgNode->imageH > 100 && svgNode->imageBase64.size() > 1000,
                L"SVG 光栅化为图片节点");
        s.Check(a.doc.Count() == beforeImg + 3, L"图片节点加入文档");
        s.Check(FindByText(a.doc, L"import-test.png") && FindByText(a.doc, L"import-test.svg"),
                L"图片节点保留文件名");
        Document imgDoc;
        std::wstring imgErr;
        s.Check(imgDoc.FromJson(a.doc.ToJson(true), &imgErr) && imgDoc.Count() == a.doc.Count() &&
                    FindByText(imgDoc, L"import-test.svg") &&
                    FindByText(imgDoc, L"import-test.svg")->HasImage(),
                L"图片节点 JSON 往返");
        std::wstring imgExport = JoinPath(dir, L"import-export.png");
        s.Check(WritePngFile(a, imgExport, &err), L"含图片导出 PNG", err);
        Command(a, Cmd::Undo);
        s.Check(a.doc.Count() == beforeImg + 2 && !FindByText(a.doc, L"import-test.svg"),
                L"撤销图片导入");
        Command(a, Cmd::Redo);
        s.Check(a.doc.Count() == beforeImg + 3, L"重做图片导入");
    }

    // --- 复制/粘贴/复制分支保留图片、布局偏移与分支曲度（CloneTree 完整字段） ---
    {
        Node* src = FindByText(a.doc, L"import-test.svg");
        if (src) {
            src->offsetX = 12.5f;
            src->offsetY = -6.25f;
            src->customEdge = true;
            src->e1x = 4.5f;
            src->e1y = -3.5f;
            src->e2x = -8.5f;
            src->e2y = 2.5f;
            const std::wstring srcImage = src->imageBase64;
            a.selectedId = src->id;
            Command(a, Cmd::Copy);
            a.selectedId = a.doc.Root()->id;
            Command(a, Cmd::Paste);
            Node* pasted = a.doc.NodeById(a.selectedId);
            s.Check(pasted && pasted != src && pasted->HasImage() && pasted->imageBase64 == srcImage &&
                        pasted->imageFormat == L"svg" && pasted->imageW == src->imageW,
                    L"复制粘贴保留图片节点数据");
            s.Check(pasted && std::fabs(pasted->offsetX - 12.5f) < 0.01f &&
                        std::fabs(pasted->offsetY + 6.25f) < 0.01f && pasted->customEdge &&
                        std::fabs(pasted->e1x - 4.5f) < 0.01f && std::fabs(pasted->e2y - 2.5f) < 0.01f,
                    L"复制粘贴保留偏移与分支曲度",
                    pasted ? (L"ox=" + std::to_wstring(pasted->offsetX) + L" oy=" + std::to_wstring(pasted->offsetY) +
                              L" edge=" + std::to_wstring(pasted->customEdge ? 1 : 0) + L" e1x=" +
                              std::to_wstring(pasted->e1x) + L" e2y=" + std::to_wstring(pasted->e2y) +
                              L" clip=" + (a.clipboardJson.find(L"\"edge\"") != std::wstring::npos ? L"has-edge" : L"no-edge"))
                           : L"no-pasted");
            int pastedId = pasted ? pasted->id : 0;
            int withPasted = a.doc.Count();
            a.selectedId = pastedId;
            Command(a, Cmd::Duplicate);
            Node* duplicated = a.doc.NodeById(a.selectedId);
            s.Check(duplicated && duplicated->id != pastedId && duplicated->HasImage() &&
                        duplicated->imageBase64 == srcImage && duplicated->customEdge &&
                        std::fabs(duplicated->offsetX - 12.5f) < 0.01f,
                    L"复制整个分支保留图片/偏移/曲度");
            Command(a, Cmd::Undo);
            s.Check(a.doc.Count() == withPasted && a.doc.NodeById(pastedId) != nullptr, L"撤销复制分支");
            Command(a, Cmd::Undo);
            Node* src2 = FindByText(a.doc, L"import-test.svg");
            int svgCount = 0;
            std::function<void(Node*)> countSvg = [&](Node* n) {
                if (n->text == L"import-test.svg") ++svgCount;
                for (auto& c : n->children) countSvg(c.get());
            };
            for (auto& c : a.doc.centers) countSvg(c.get());
            s.Check(a.doc.Count() == withPasted - 1 && svgCount == 1 && src2 && src2->HasImage(),
                    L"撤销粘贴后仅保留原图片节点");
            if (src2) {   // 复原为自动布局，避免影响后续断言
                src2->offsetX = 0;
                src2->offsetY = 0;
                src2->customEdge = false;
            }
        } else {
            s.Check(false, L"复制粘贴保留图片节点数据");
        }
    }

    // --- 历史版本 ---
    a.versions.Bind(a.doc);
    VersionInfo vi;
    s.Check(a.versions.Save(a.doc, L"冒烟快照", &vi), L"保存历史版本");
    auto list = a.versions.List();
    s.Check(!list.empty(), L"历史版本列表非空");
    if (!list.empty()) {
        Document restored;
        s.Check(a.versions.Load(list[0], restored) && restored.Count() == a.doc.Count(), L"读取历史版本");
    }

    // --- 编辑后撤销仍有效 ---
    a.selectedId = a.doc.Root()->id;
    Command(a, Cmd::AddChild);
    CommitEdit(a, false);
    int afterAdd = a.doc.Count();
    Command(a, Cmd::Undo);
    s.Check(a.doc.Count() == afterAdd - 1, L"编辑后撤销");

    // --- 任意层级添加 ---
    int beforeLevel = a.doc.Count();
    a.selectedId = a.doc.Root()->id;
    AddNodeAtLevel(a, 3);
    Node* lvl3 = a.doc.NodeById(a.selectedId);
    bool depthOk = lvl3 && lvl3->parent && lvl3->parent->parent &&
                   lvl3->parent->parent->parent == a.doc.Root();
    s.Check(depthOk, L"添加第 3 级节点");
    s.Check(a.doc.Count() == beforeLevel + 3, L"自动补齐中间层级");
    CommitEdit(a, false);

    a.selectedId = a.doc.Root()->id;
    AddNodeAtLevel(a, 3);
    int chainCount = a.doc.Count();
    CommitEdit(a, true);
    s.Check(a.doc.Count() == chainCount - 3, L"Esc 取消整条层级链");

    // --- 升级 / 降级 ---
    Node* up1 = a.doc.AddChild(a.doc.Root(), L"层级测试 A");
    Node* up2 = a.doc.AddChild(a.doc.Root(), L"层级测试 B");
    int up1Id = up1->id;
    int up2Id = up2->id;
    Relayout(a);
    a.selectedId = up2Id;
    Command(a, Cmd::Demote);
    s.Check(a.doc.NodeById(up2Id) && a.doc.NodeById(up2Id)->parent == a.doc.NodeById(up1Id),
            L"降级到上一个同级节点下");
    Command(a, Cmd::Promote);
    s.Check(a.doc.NodeById(up2Id) && a.doc.NodeById(up2Id)->parent == a.doc.Root(), L"升级回到上一级");

    // --- Delete / Backspace 快捷删除（走真实键盘消息） ---
    a.selectedId = up2Id;
    int beforeDelete = a.doc.Count();
    SendMessageW(a.hwnd, WM_KEYDOWN, VK_DELETE, 0);
    s.Check(a.doc.Count() == beforeDelete - 1, L"Delete 键删除节点");
    Command(a, Cmd::Undo);
    s.Check(a.doc.Count() == beforeDelete, L"撤销删除节点");

    a.selectedId = up1Id;
    int beforeBack = a.doc.Count();
    SendMessageW(a.hwnd, WM_KEYDOWN, VK_BACK, 0);
    s.Check(a.doc.Count() == beforeBack - 1, L"Backspace 键删除节点");
    Command(a, Cmd::Undo);
    s.Check(a.doc.Count() == beforeBack, L"撤销 Backspace 删除");

    // --- 多中心主题 ---
    a.search.clear();
    a.matches.clear();
    int centersBefore = a.doc.CenterCount();
    a.selectedId = a.doc.Root()->id;
    Command(a, Cmd::AddCenter);
    s.Check(a.doc.CenterCount() == centersBefore + 1, L"新建中心主题");
    s.Check(a.editingId != 0, L"新中心进入编辑态");
    SetWindowTextW(a.edit, L"第三中心");
    CommitEdit(a, false);
    s.Check(!a.doc.centers.empty() && a.doc.centers.back()->text == L"第三中心", L"中心主题文字提交");

    Node* branch = a.doc.Root()->children.empty() ? nullptr : a.doc.Root()->children[0].get();
    if (branch) {
        int branchId = branch->id;
        a.selectedId = branchId;
        Command(a, Cmd::MakeCenter);
        s.Check(a.doc.CenterCount() == centersBefore + 2, L"分支升级为中心主题");
        s.Check(a.doc.NodeById(branchId) && !a.doc.NodeById(branchId)->parent, L"中心主题没有父节点");
    }

    Relayout(a);
    FitView(a, false);
    {
        bool separated = true;
        std::vector<std::pair<float, float>> spans;
        for (const auto& center : a.doc.centers) {
            float top = 1e9f, bottom = -1e9f;
            std::function<void(Node*)> walk = [&](Node* n) {
                top = std::min(top, n->y);
                bottom = std::max(bottom, n->y + n->h);
                for (auto& c : n->children) walk(c.get());
            };
            walk(center.get());
            spans.emplace_back(top, bottom);
        }
        for (size_t i = 1; i < spans.size(); ++i) {
            if (spans[i].first < spans[i - 1].second - 1.0f) separated = false;
        }
        s.Check(separated, L"多个中心纵向不重叠");
    }

    // --- 任意节点连线 + 备注 ---
    size_t linksBefore = a.doc.links.size();
    Node* from = (a.doc.centers.size() > 1 && !a.doc.centers[1]->children.empty())
                     ? a.doc.centers[1]->children[0].get()
                     : nullptr;
    Node* to = (a.doc.Root() && !a.doc.Root()->children.empty()) ? a.doc.Root()->children[0].get() : nullptr;
    if (from && to) {
        int fromId = from->id;
        int toId = to->id;
        FitView(a, false);
        auto clickNode = [&](Node* n) {
            View v = MakeView(a);
            PointF p = v.Pt(n->Center());
            LPARAM lp = MAKELPARAM((LONG)p.X, (LONG)p.Y);
            SendMessageW(a.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
            SendMessageW(a.hwnd, WM_LBUTTONUP, 0, lp);
        };
        SendMessageW(a.hwnd, WM_KEYDOWN, 'L', 0);
        s.Check(a.linkMode, L"L 键进入连线模式");
        clickNode(from);
        s.Check(a.linkSourceId == fromId, L"连线起点已选择");
        clickNode(to);
        s.Check(a.doc.links.size() == linksBefore + 1, L"点击两个节点创建连线");
        s.Check(!a.linkMode, L"连线完成后退出连线模式");
        s.Check(a.editingLinkId != 0, L"自动进入备注编辑");

        Link* link = a.doc.links.empty() ? nullptr : &a.doc.links.back();
        s.Check(link && link->from == fromId && link->to == toId, L"连线端点正确");
        if (link) {
            int linkId = link->id;
            SetWindowTextW(a.edit, L"依赖：灰度通过");
            CommitEdit(a, false);
            s.Check(a.doc.LinkById(linkId) && a.doc.LinkById(linkId)->label == L"依赖：灰度通过",
                    L"连线备注保存");

            float linkUi = MakeView(a).s;
            LinkGeom gm = ComputeLinkGeom(a, *a.doc.LinkById(linkId), linkUi);
            PointF hitPt = gm.mid;
            if (11.5f * linkUi < 7.0f) {
                // 低缩放下备注按设计隐藏，改点曲线本身（同样是合法的选中方式）
                float t = 0.5f, u = 0.5f;
                float b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
                hitPt = PointF(b0 * gm.p0.X + b1 * gm.c1.X + b2 * gm.c2.X + b3 * gm.p1.X,
                               b0 * gm.p0.Y + b1 * gm.c1.Y + b2 * gm.c2.Y + b3 * gm.p1.Y);
            }
            LPARAM lp = MAKELPARAM((LONG)hitPt.X, (LONG)hitPt.Y);
            SendMessageW(a.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
            SendMessageW(a.hwnd, WM_LBUTTONUP, 0, lp);
            s.Check(a.selectedLinkId == linkId, L"点击曲线选中连线");

            SendMessageW(a.hwnd, WM_KEYDOWN, VK_DELETE, 0);
            s.Check(a.doc.LinkById(linkId) == nullptr, L"Delete 删除连线");
            Command(a, Cmd::Undo);
            s.Check(a.doc.LinkById(linkId) != nullptr, L"撤销恢复连线");

            Node* endpoint = a.doc.NodeById(toId);
            if (endpoint) {
                a.selectedId = toId;
                Command(a, Cmd::DeleteNode);
                s.Check(a.doc.LinkById(linkId) == nullptr, L"删除节点同时清理连线");
                Command(a, Cmd::Undo);
                s.Check(a.doc.LinkById(linkId) != nullptr, L"撤销后连线恢复");
            }
        }
    }

    // --- 连线曲度手柄 ---
    if (!a.doc.links.empty()) {
        int linkId = a.doc.links.front().id;
        a.selectedLinkId = linkId;
        a.selectedId = 0;
        FitView(a, false);
        Link* link = a.doc.LinkById(linkId);
        LinkGeom gm = ComputeLinkGeom(a, *link, a.dpi);
        PointF h1 = gm.c1;
        PointF dest(h1.X - 70, h1.Y - 50);
        SendMessageW(a.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((LONG)h1.X, (LONG)h1.Y));
        SendMessageW(a.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((LONG)dest.X, (LONG)dest.Y));
        SendMessageW(a.hwnd, WM_LBUTTONUP, 0, MAKELPARAM((LONG)dest.X, (LONG)dest.Y));
        Link* after = a.doc.LinkById(linkId);
        s.Check(after && after->customCurve &&
                    (std::fabs(after->t1x) > 1.0f || std::fabs(after->t1y) > 1.0f),
                L"拖动切线手柄调整曲度");

        LinkGeom gm2 = ComputeLinkGeom(a, *a.doc.LinkById(linkId), a.dpi);
        SendMessageW(a.hwnd, WM_LBUTTONDBLCLK, 0,
                     MAKELPARAM((LONG)gm2.c1.X, (LONG)gm2.c1.Y));
        Link* reset = a.doc.LinkById(linkId);
        s.Check(reset && !reset->customCurve, L"双击手柄重置曲度");

        Command(a, Cmd::Undo);
        Link* undone = a.doc.LinkById(linkId);
        s.Check(undone && undone->customCurve, L"撤销恢复手动曲度");
    }

    // --- 上下级分支连线曲度 ---
    if (a.doc.Root() && !a.doc.Root()->children.empty()) {
        Node* child = a.doc.Root()->children.front().get();
        int childId = child->id;
        a.selectedId = childId;
        a.selectedLinkId = 0;
        FitView(a, false);
        EdgeGeom eg = ComputeEdgeGeom(a, child, a.dpi);
        PointF h = eg.c1;
        PointF dest(h.X - 60, h.Y - 50);
        SendMessageW(a.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((LONG)h.X, (LONG)h.Y));
        SendMessageW(a.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((LONG)dest.X, (LONG)dest.Y));
        SendMessageW(a.hwnd, WM_LBUTTONUP, 0, MAKELPARAM((LONG)dest.X, (LONG)dest.Y));
        Node* moved = a.doc.NodeById(childId);
        s.Check(moved && moved->customEdge &&
                    (std::fabs(moved->e1x) > 1.0f || std::fabs(moved->e1y) > 1.0f),
                L"拖动分支连线手柄");

        Command(a, Cmd::Undo);
        Node* back = a.doc.NodeById(childId);
        s.Check(back && !back->customEdge, L"撤销分支连线曲度");

        a.selectedId = childId;
        a.selectedLinkId = 0;
        FitView(a, false);
        EdgeGeom eg2 = ComputeEdgeGeom(a, a.doc.NodeById(childId), a.dpi);
        auto bez = [](PointF p0, PointF c1, PointF c2, PointF p1, float t) {
            float u = 1.0f - t;
            float b0 = u * u * u;
            float b1 = 3 * u * u * t;
            float b2 = 3 * u * t * t;
            float b3 = t * t * t;
            return PointF(b0 * p0.X + b1 * c1.X + b2 * c2.X + b3 * p1.X,
                          b0 * p0.Y + b1 * c1.Y + b2 * c2.Y + b3 * p1.Y);
        };
        PointF mid = bez(eg2.p0, eg2.c1, eg2.c2, eg2.p1, 0.5f);
        PointF dest2(mid.X - 40, mid.Y - 30);
        SendMessageW(a.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((LONG)mid.X, (LONG)mid.Y));
        SendMessageW(a.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((LONG)dest2.X, (LONG)dest2.Y));
        SendMessageW(a.hwnd, WM_LBUTTONUP, 0, MAKELPARAM((LONG)dest2.X, (LONG)dest2.Y));
        Node* curveMoved = a.doc.NodeById(childId);
        s.Check(curveMoved && curveMoved->customEdge, L"直接拖动分支连线调整");

        EdgeGeom eg3 = ComputeEdgeGeom(a, a.doc.NodeById(childId), a.dpi);
        SendMessageW(a.hwnd, WM_LBUTTONDBLCLK, 0,
                     MAKELPARAM((LONG)eg3.c1.X, (LONG)eg3.c1.Y));
        Node* resetEdge = a.doc.NodeById(childId);
        s.Check(resetEdge && !resetEdge->customEdge, L"双击分支手柄重置曲度");
    }

    // --- 拖动中心主题 ---
    if (!a.doc.centers.empty()) {
        Node* center = a.doc.centers.back().get();
        int centerId = center->id;
        center->offsetX = 0;
        center->offsetY = 0;
        Relayout(a);
        FitView(a, false);
        View v = MakeView(a);
        PointF p = v.Pt(center->Center());
        LPARAM down = MAKELPARAM((LONG)p.X, (LONG)p.Y);
        SendMessageW(a.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, down);
        SendMessageW(a.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((LONG)p.X + 90, (LONG)p.Y + 40));
        SendMessageW(a.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((LONG)p.X + 120, (LONG)p.Y + 50));
        SendMessageW(a.hwnd, WM_LBUTTONUP, 0, MAKELPARAM((LONG)p.X + 120, (LONG)p.Y + 50));
        Node* moved = a.doc.NodeById(centerId);
        s.Check(moved && std::fabs(moved->offsetX) > 20.0f, L"拖动中心主题产生偏移");
        Command(a, Cmd::Undo);
        Node* restored = a.doc.NodeById(centerId);
        s.Check(restored && std::fabs(restored->offsetX) < 0.5f, L"撤销恢复中心位置");
    }

    // --- 双击空白：添加到最近节点 ---
    if (a.doc.Root() && !a.doc.Root()->children.empty()) {
        Node* target = a.doc.Root()->children[0].get();
        int targetId = target->id;
        a.selectedId = a.doc.Root()->id;   // 故意选中心，验证按“最近”而非选中
        a.selectedLinkId = 0;
        Relayout(a);
        FitView(a, false);
        View v = MakeView(a);
        RectF sr = ScreenRectOf(v, target->Rect());
        float px = target->leftSide ? (sr.X - 4) : (sr.X + sr.Width + 4);
        float py = sr.Y + sr.Height / 2;
        Node* nearest = HitTestNearestNode(a, PointF(px, py));
        s.Check(nearest && nearest->id == targetId, L"最近节点识别", nearest ? nearest->text : L"none");
        int beforeCount = a.doc.Count();
        SendMessageW(a.hwnd, WM_LBUTTONDBLCLK, 0, MAKELPARAM((LONG)px, (LONG)py));
        s.Check(a.doc.Count() == beforeCount + 1, L"双击空白新增节点");
        Node* created = a.doc.NodeById(a.selectedId);
        std::wstring parentInfo = L"none";
        if (created && created->parent) parentInfo = created->parent->text + L" / want " + target->text;
        s.Check(created && created->parent && created->parent->id == targetId, L"新节点挂在最近节点下",
                parentInfo);
        if (created) {
            int createdId = created->id;
            SetWindowTextW(a.edit, L"最近节点测试");
            CommitEdit(a, false);
            Node* committed = a.doc.NodeById(createdId);
            s.Check(committed && committed->text == L"最近节点测试", L"最近节点新节点可编辑");
        }
    }

    // --- 普通节点拖动：空白处自由摆放 ---
    if (a.doc.Root() && !a.doc.Root()->children.empty()) {
        Node* leaf = a.doc.Root()->children.back().get();
        int leafId = leaf->id;
        FitView(a, false);
        View v = MakeView(a);
        PointF dest = v.Pt(PointF(a.layout.bounds.X + a.layout.bounds.Width + 30, leaf->Center().Y));
        Chrome ch = ComputeChrome(a);
        dest.X = std::min(dest.X, ch.canvas.X + ch.canvas.Width - 10);
        dest.Y = std::min(dest.Y, ch.canvas.Y + ch.canvas.Height - 10);
        PointF start = v.Pt(leaf->Center());
        SendMessageW(a.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((LONG)start.X, (LONG)start.Y));
        SendMessageW(a.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((LONG)dest.X, (LONG)dest.Y));
        SendMessageW(a.hwnd, WM_LBUTTONUP, 0, MAKELPARAM((LONG)dest.X, (LONG)dest.Y));
        Node* movedLeaf = a.doc.NodeById(leafId);
        s.Check(movedLeaf &&
                    (std::fabs(movedLeaf->offsetX) > 1.0f || std::fabs(movedLeaf->offsetY) > 1.0f),
                L"拖动普通节点到空白处");
        Command(a, Cmd::Undo);
        Node* restoredLeaf = a.doc.NodeById(leafId);
        s.Check(restoredLeaf && std::fabs(restoredLeaf->offsetX) < 0.5f &&
                    std::fabs(restoredLeaf->offsetY) < 0.5f,
                L"撤销普通节点拖动");
    }

    // --- 普通节点拖动：落到另一个节点上改父级 ---
    if (a.doc.Root() && a.doc.Root()->children.size() >= 2) {
        Node* source = a.doc.Root()->children[0].get();
        Node* target = a.doc.Root()->children[1].get();
        int sourceId = source->id;
        int targetId = target->id;
        FitView(a, false);
        View v = MakeView(a);
        PointF from = v.Pt(source->Center());
        PointF to = v.Pt(target->Center());
        SendMessageW(a.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((LONG)from.X, (LONG)from.Y));
        SendMessageW(a.hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((LONG)to.X, (LONG)to.Y));
        SendMessageW(a.hwnd, WM_LBUTTONUP, 0, MAKELPARAM((LONG)to.X, (LONG)to.Y));
        Node* moved = a.doc.NodeById(sourceId);
        s.Check(moved && moved->parent && moved->parent->id == targetId, L"拖到节点上改父级");
        Command(a, Cmd::Undo);
        Node* back = a.doc.NodeById(sourceId);
        s.Check(back && back->parent == a.doc.Root(), L"撤销改父级");
    }

    // --- 多中心 + 连线 JSON 往返 ---
    Document multi;
    std::wstring multiErr;
    s.Check(multi.FromJson(a.doc.ToJson(true), &multiErr), L"多中心 JSON 解析");
    s.Check(multi.CenterCount() == a.doc.CenterCount(), L"多中心数量一致");
    s.Check(multi.links.size() == a.doc.links.size(), L"连线数量一致");

    s.log += L"\n通过 " + std::to_wstring(s.pass) + L" 项，失败 " + std::to_wstring(s.fail) + L" 项\n";
    *outLog = s.log;
    return s.fail == 0;
}

bool CaptureToPng(App& app, const std::wstring& path, std::wstring* err) {
    HDC screen = GetDC(app.hwnd);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, app.cw, app.ch);
    HBITMAP old = (HBITMAP)SelectObject(mem, bmp);
    Paint(app, mem);
    SelectObject(mem, old);

    bool ok = false;
    {
        Gdiplus::Bitmap gb(bmp, nullptr);
        ok = SaveBitmapAsPng(gb, path, err);
    }
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(app.hwnd, screen);
    return ok;
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int nCmdShow) {
    EnableDpiAwareness();

    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &gsi, nullptr) != Gdiplus::Ok) {
        MessageBoxW(nullptr, L"GDI+ 初始化失败，无法启动。", L"MindMapC.E.V.", MB_OK | MB_ICONERROR);
        return 1;
    }

    Options opt = ParseOptions();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageW(inst, L"APPICON", IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                 GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    wc.hIconSm = (HICON)LoadImageW(inst, L"APPICON", IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"MindMapBuilderWindow";
    if (!RegisterClassExW(&wc)) {
        ImageApi_ClearCache();
        Gdiplus::GdiplusShutdown(token);
        return 1;
    }

    App app;
    int winW = opt.width, winH = opt.height;
    {
        RECT rc{0, 0, winW, winH};
        AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);
        winW = rc.right - rc.left;
        winH = rc.bottom - rc.top;
    }
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int posX = std::max(0, (screenW - winW) / 2);
    int posY = std::max(0, (screenH - winH) / 2);

    HWND hwnd = CreateWindowExW(0, L"MindMapBuilderWindow", L"MindMapC.E.V.", WS_OVERLAPPEDWINDOW,
                                posX, posY, winW, winH, nullptr, nullptr, inst, nullptr);
    if (!hwnd) {
        ImageApi_ClearCache();
        Gdiplus::GdiplusShutdown(token);
        return 1;
    }

    Initialize(app, inst, hwnd);
    app.cw = opt.width;
    app.ch = opt.height;

    // 扩展加载策略：正常交互自动发现（用户目录 + <exe>\extensions）；无界面/测试模式默认不加载，
    // 仅显式 --extensions-dir 时加载；--no-extensions 完全跳过（不加载、不写扩展日志）。
    const bool headless = !opt.smoke.empty() || !opt.shot.empty() || !opt.saveJson.empty() ||
                          !opt.exportPng.empty() || !opt.runExtCommands.empty();
    ExtensionHost_LoadAll(app, opt.extensionsDir, opt.noExtensions, !headless);

    if (opt.demo) {
        BuildDemo(app.doc);
        app.versions.Bind(app.doc);
        app.selectedId = app.doc.Root()->children.size() > 1 ? app.doc.Root()->children[1]->id
                                                           : app.doc.Root()->id;
        Relayout(app);
        FitView(app, false);
        UpdateTitle(app);
    }
    if (!opt.openFile.empty()) {
        LoadFile(app, opt.openFile);
    }
    if (!opt.find.empty()) {
        app.search = opt.find;
        app.suppressSearch = true;
        if (app.searchEdit) SetWindowTextW(app.searchEdit, opt.find.c_str());
        app.suppressSearch = false;
        UpdateSearch(app, false);
    }
    if (opt.selectLink && !app.doc.links.empty()) {
        app.selectedLinkId = app.doc.links.front().id;
        app.selectedId = 0;
    }
    if (!opt.selectNode.empty()) {
        std::function<Node*(Node*)> find = [&](Node* n) -> Node* {
            if (n->text == opt.selectNode) return n;
            if (n->collapsed) return nullptr;
            for (auto& c : n->children) {
                if (Node* hit = find(c.get())) return hit;
            }
            return nullptr;
        };
        for (auto& c : app.doc.centers) {
            if (Node* hit = find(c.get())) {
                app.selectedId = hit->id;
                app.selectedLinkId = 0;
                break;
            }
        }
    }
    if (!opt.importImage.empty()) {
        ImportImageFromPath(app, opt.importImage);
    }
    if (opt.zoom > 0.0f) {
        ZoomAt(app, PointF(app.cw / 2.0f, app.ch / 2.0f), opt.zoom, false);
    }

    // 启动参数处理完 → APP_READY → 可选的 --run-ext-command（测试/开发用，同步泵队列）。
    ExtensionHost_Ready(app);
    ExtensionHost_Pump(app);
    bool extRunFailed = false;
    for (const auto& extCmd : opt.runExtCommands) {
        int st = ExtensionHost_RunCommandById(app, Narrow(extCmd));
        ExtensionHost_Pump(app);
        if (st != MM_EXT_OK) extRunFailed = true;
    }

    if (!opt.saveJson.empty()) {
        SyncViewToDoc(app);
        std::wstring err;
        WriteTextFile(opt.saveJson, app.doc.ToJson(true), &err);
    }
    if (!opt.exportPng.empty()) {
        std::wstring err;
        WritePngFile(app, opt.exportPng, &err);
    }
    if (!opt.saveJson.empty() || !opt.exportPng.empty()) {
        if (opt.shot.empty() && opt.smoke.empty()) {
            Shutdown(app);
            ImageApi_ClearCache();
        Gdiplus::GdiplusShutdown(token);
            return extRunFailed ? 1 : 0;
        }
    }
    // 仅 --run-ext-command（无其他无界面输出参数）：执行完即退出，不进入交互消息循环。
    if (!opt.runExtCommands.empty() && opt.saveJson.empty() && opt.exportPng.empty() && opt.smoke.empty() &&
        opt.shot.empty()) {
        Shutdown(app);
        ImageApi_ClearCache();
        Gdiplus::GdiplusShutdown(token);
        return extRunFailed ? 1 : 0;
    }

    if (!opt.smoke.empty()) {
        std::wstring log;
        bool ok = RunSmoke(app, opt.smoke, &log);
        WriteTextFile(JoinPath(opt.smoke, L"smoke-result.txt"), log, nullptr);
        Shutdown(app);
        ImageApi_ClearCache();
        Gdiplus::GdiplusShutdown(token);
        return (ok && !extRunFailed) ? 0 : 1;
    }

    if (!opt.shot.empty()) {
        app.toast.clear();
        if (opt.panel == L"history") {
            app.showHistory = true;
            app.versionList.clear();
            long long now = NowMs();
            const wchar_t* labels[] = {L"手动快照 · 21:12", L"保存", L"保存", L"手动快照 · 20:40", L"保存"};
            int nodes[] = {18, 17, 16, 15, 15};
            for (int i = 0; i < 5; ++i) {
                VersionInfo vi;
                vi.ms = now - (long long)i * 7 * 60 * 1000;
                vi.stamp = FormatStamp(vi.ms);
                vi.label = labels[i];
                vi.nodes = nodes[i];
                app.versionList.push_back(vi);
            }
            app.hasRecovery = true;
        } else if (opt.panel == L"shortcuts") {
            app.showShortcuts = true;
        }
        std::wstring err;
        bool ok = CaptureToPng(app, opt.shot, &err);
        if (!ok) {
            std::wstring msg = L"截图失败：" + err;
            std::wstring logPath = opt.shot + L".error.txt";
            HANDLE h = CreateFileW(logPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                std::string s = Narrow(msg);
                DWORD w = 0;
                WriteFile(h, s.data(), (DWORD)s.size(), &w, nullptr);
                CloseHandle(h);
            }
            Shutdown(app);
            ImageApi_ClearCache();
        Gdiplus::GdiplusShutdown(token);
            return 1;
        }
        Shutdown(app);
        ImageApi_ClearCache();
        Gdiplus::GdiplusShutdown(token);
        return extRunFailed ? 1 : 0;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    SetFocus(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Shutdown(app);
    ImageApi_ClearCache();
    Gdiplus::GdiplusShutdown(token);
    return extRunFailed ? 1 : 0;
}
