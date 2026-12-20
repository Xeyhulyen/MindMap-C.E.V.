// ============================================================================
//  自测：JSON / 模型 / 布局 / 撤销 / 搜索 / 版本库 / 文件
// ============================================================================
#include "mm.h"
#include "image_api.h"

#include <cstdio>
#include <string>

using namespace mm;

namespace {

int g_pass = 0;
int g_fail = 0;

void Check(bool ok, const char* name, const std::wstring& detail = L"") {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s\n", name);
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s", name);
        if (!detail.empty()) std::printf("  (%s)", Narrow(detail).c_str());
        std::printf("\n");
    }
}

struct SimpleMetrics : TextMetrics {
    Gdiplus::SizeF Measure(const std::wstring& text, float fontSize, float maxWidth) override {
        if (text.empty()) return Gdiplus::SizeF(0, fontSize * 1.4f);
        float lineW = 0, maxW = 0;
        int lines = 1;
        for (wchar_t c : text) {
            if (c == L'\n') {
                maxW = std::max(maxW, lineW);
                lineW = 0;
                ++lines;
                continue;
            }
            float w = (c < 128) ? fontSize * 0.56f : fontSize;
            if (lineW + w > maxWidth) {
                maxW = std::max(maxW, lineW);
                lineW = w;
                ++lines;
            } else {
                lineW += w;
            }
        }
        maxW = std::max(maxW, lineW);
        return Gdiplus::SizeF(std::min(maxW, maxWidth), (float)lines * fontSize * 1.35f);
    }
};

void TestJson() {
    std::printf("\n[1] JSON\n");
    Json j = Json::Object();
    j.Put(L"name", Json::String(L"思维\"导图\n\\ 测试"));
    j.Put(L"n", Json::Number(42));
    j.Put(L"pi", Json::Number(3.5));
    Json arr = Json::Array();
    arr.arr.push_back(Json::Number(1));
    arr.arr.push_back(Json::Boolean(true));
    Json nullValue;
    arr.arr.push_back(nullValue);
    j.Put(L"arr", arr);

    std::wstring text = JsonDump(j, true);
    Json back;
    std::wstring err;
    bool ok = JsonRead(text, back, &err);
    Check(ok, "JSON 解析往返", err);
    Check(back.StrOr(L"name") == L"思维\"导图\n\\ 测试", "JSON 字符串转义");
    Check(back.NumOr(L"n") == 42, "JSON 整数");
    Check(back.NumOr(L"pi") == 3.5, "JSON 小数");
    const Json* a = back.Get(L"arr");
    Check(a && a->IsArr() && a->arr.size() == 3 && a->arr[1].b, "JSON 数组");

    Json bad;
    Check(!JsonRead(L"{ \"a\": }", bad, &err), "JSON 拒绝非法输入");
    Check(!JsonRead(L"[1,2", bad, &err), "JSON 拒绝截断输入");
    Check(JsonRead(L"{\"a\":\"\\u4e2d\\u6587\"}", bad, &err) && bad.StrOr(L"a") == L"中文", "JSON \\u 转义");
}

void TestModel() {
    std::printf("\n[2] 文档模型\n");
    Document d;
    Check(d.Count() == 1, "初始只有根节点");
    Node* a = d.AddChild(d.Root(), L"分支 A");
    Node* b = d.AddChild(d.Root(), L"分支 B");
    Node* a1 = d.AddChild(a, L"子节点 A1");
    Check(d.Count() == 4, "新增节点计数");
    Check(a->color == 0 && b->color == 1, "分支自动配色");
    Check(a1->color == a->color, "子节点继承分支配色");

    Check(!d.Reparent(d.Root(), a), "中心主题不可改父级");
    Check(!d.Reparent(a, a1), "不能移动到自己的子孙下");
    Check(!d.Reparent(a, a), "不能移动到自己下");
    Check(d.Reparent(a1, b), "改父级成功");
    Check(b->children.size() == 1 && a->children.empty(), "改父级后的结构");
    Check(!d.Erase(d.Root()), "至少保留一个中心主题");
    Check(d.Erase(a), "删除节点");
    Check(d.Count() == 3, "删除后计数");

    Node* c1 = d.AddChild(d.Root(), L"C1");
    d.AddChild(d.Root(), L"C2");
    bool moved = d.MoveAmongSiblings(c1, 1);
    Check(moved && d.Root()->children[2].get() == c1, "同级节点下移");

    std::wstring json = d.ToJson(true);
    Document d2;
    std::wstring err;
    Check(d2.FromJson(json, &err), "导图 JSON 解析", err);
    Check(d2.Count() == d.Count(), "导图 JSON 节点数一致");
    Check(d2.Root()->text == d.Root()->text, "导图 JSON 根文本一致");
}

void TestLayout() {
    std::printf("\n[3] 自动布局\n");
    Document d;
    SimpleMetrics m;
    Layout lay;
    d.Root()->text = L"中心主题";
    Node* left = d.AddChild(d.Root(), L"左甲");
    Node* right = d.AddChild(d.Root(), L"右乙");
    for (int i = 0; i < 4; ++i) d.AddChild(left, L"子节点 " + std::to_wstring(i));
    for (int i = 0; i < 2; ++i) d.AddChild(right, L"子节点 " + std::to_wstring(i));

    lay.Run(d, m);
    Check(lay.bounds.Width > 100 && lay.bounds.Height > 100, "布局包围盒非空");
    Check(!left->leftSide && left->x >= d.Root()->x + d.Root()->w - 1.0f && right->leftSide &&
              right->x + right->w <= d.Root()->x + 1.0f,
          "根节点左右双侧分布");
    Check(left->leftSide != right->leftSide, "左右侧标记不同");
    Check(std::fabs(d.Root()->Center().Y) < 1.0f, "根节点位于原点中心");

    bool boundsOk = true;
    std::function<void(Node*)> visit = [&](Node* n) {
        if (n->x < lay.bounds.X - 0.5f || n->y < lay.bounds.Y - 0.5f ||
            n->x + n->w > lay.bounds.X + lay.bounds.Width + 0.5f ||
            n->y + n->h > lay.bounds.Y + lay.bounds.Height + 0.5f) {
            boundsOk = false;
        }
        for (auto& c : n->children) visit(c.get());
    };
    visit(d.Root());
    Check(boundsOk, "所有节点在包围盒内");

    // 同一侧的兄弟节点纵向不重叠
    for (Node* parent : {left, right}) {
        for (size_t i = 1; i < parent->children.size(); ++i) {
            Node* p0 = parent->children[i - 1].get();
            Node* p1 = parent->children[i].get();
            if (p0->y + p0->h > p1->y + 0.5f) Check(false, "兄弟节点纵向重叠", p0->text + L" / " + p1->text);
        }
    }
    Check(true, "兄弟节点纵向不重叠");

    // 父节点垂直居中于子节点区间
    Node* first = left->children.front().get();
    Node* last = left->children.back().get();
    float mid = (first->Center().Y + last->Center().Y) / 2;
    Check(std::fabs(left->Center().Y - mid) < 2.0f, "父节点居中对齐子节点");

    float heightBefore = lay.bounds.Height;
    left->collapsed = true;
    lay.Run(d, m);
    Check(lay.bounds.Height < heightBefore, "折叠分支后包围盒缩小");
    Check(left->contentH > 0, "折叠节点仍保留尺寸");
}

void TestUndo() {
    std::printf("\n[4] 撤销 / 重做\n");
    Document d;
    UndoStack u;
    int sel = d.Root()->id;
    u.Record(d, L"新建子节点", sel);
    Node* n = d.AddChild(d.Root(), L"节点 1");
    Check(u.CanUndo(), "存在可撤销记录");
    std::wstring label;
    Check(u.Undo(d, sel, &label) && d.Count() == 1, "撤销恢复到之前状态");
    Check(label == L"新建子节点", "撤销标签");
    Check(u.CanRedo(), "存在可重做记录");
    Check(u.Redo(d, sel, &label) && d.Count() == 2, "重做恢复节点");

    u.Record(d, L"删除节点", sel);
    d.Erase(d.Root()->children.front().get());
    Check(u.Undo(d, sel, &label) && d.Count() == 2, "撤销删除");
    Check(u.Redo(d, sel, &label) && d.Count() == 1, "重做删除");
    Check(!u.Redo(d, sel, &label), "重做栈耗尽返回 false");
}

void TestSearch() {
    std::printf("\n[5] 搜索\n");
    Document d;
    d.AddChild(d.Root(), L"Design System 设计系统");
    d.AddChild(d.Root(), L"研发排期");
    d.AddChild(d.Root(), L"design review");
    auto r1 = SearchMatches(d, L"design");
    Check(r1.size() == 2, "英文大小写不敏感");
    auto r2 = SearchMatches(d, L"设计");
    Check(r2.size() == 1, "中文匹配");
    auto r3 = SearchMatches(d, L"  ");
    Check(r3.empty(), "空关键字无结果");
    auto r4 = SearchMatches(d, L"不存在");
    Check(r4.empty(), "无匹配");
}

void TestVersions() {
    std::printf("\n[6] 历史版本\n");
    EnsureDir(L"build");
    EnsureDir(L"build\\test-data");
    VersionStore vs;
    vs.SetBaseDir(L"build\\test-data");

    Document d;
    d.path = L"build\\test-data\\sample.mindmap.json";
    d.AddChild(d.Root(), L"版本 1 节点");
    vs.Bind(d);

    VersionInfo v1, v2;
    Check(vs.Save(d, L"手动快照", &v1), "保存历史版本 1");
    d.AddChild(d.Root(), L"版本 2 节点");
    Check(vs.Save(d, L"保存", &v2), "保存历史版本 2");

    auto list = vs.List();
    Check(list.size() >= 2, "历史版本列表数量");
    if (!list.empty()) {
        Document loaded;
        Check(vs.Load(list[0], loaded), "读取最新历史版本");
        Check(loaded.Count() == d.Count(), "历史版本节点数一致");
    }

    size_t before = list.size();
    if (!list.empty()) {
        Check(vs.Erase(list[0]), "删除历史版本");
        Check(vs.List().size() == before - 1, "删除后列表减少");
    }

    Check(vs.WriteRecovery(d), "写入自动恢复文件");
    Check(vs.HasRecovery(), "检测自动恢复文件");
    Document rec;
    Check(vs.ReadRecovery(rec) && rec.Count() == d.Count(), "读取自动恢复文件");
    vs.ClearRecovery();
    Check(!vs.HasRecovery(), "清除自动恢复文件");
}

void TestFiles() {
    std::printf("\n[7] 文件读写\n");
    EnsureDir(L"build");
    EnsureDir(L"build\\test-data");
    std::wstring path = L"build\\test-data\\io.json";
    std::wstring content = L"{\n  \"中文\": \"值 ✓\",\n  \"n\": 1\n}\n";
    std::wstring err;
    Check(WriteTextFile(path, content, &err), "写入 UTF-8 JSON 文件", err);
    std::wstring read;
    Check(ReadTextFile(path, read, &err), "读取 UTF-8 JSON 文件", err);
    Check(read == content, "文件内容往返一致");

    Document d;
    d.AddChild(d.Root(), L"文件测试");
    std::wstring mapPath = L"build\\test-data\\roundtrip.mindmap.json";
    Check(WriteTextFile(mapPath, d.ToJson(true), &err), "保存导图文件");
    std::wstring text;
    Check(ReadTextFile(mapPath, text, &err), "读取导图文件");
    Document d2;
    Check(d2.FromJson(text, &err) && d2.Count() == d.Count(), "导图文件往返");

    Check(!WriteTextFile(L"build\\test-data\\no-such-dir\\x.json", L"x", &err), "写入不存在的目录失败");
}

void TestImageApi() {
    std::printf("\n[图片导入 API]\n");
    std::vector<unsigned char> data = {0, 1, 2, 3, 250, 251, 252, 253, 254, 255, 42};
    std::wstring b64 = ImageApi_Base64Encode(data);
    std::vector<unsigned char> back;
    Check(ImageApi_Base64Decode(b64, &back) && back == data, "Base64 往返一致");
    Check(!ImageApi_Base64Decode(L"!!!not-base64!!!", &back), "拒绝非法 Base64");
    Check(ImageApi_IsSupportedFile(L"a.PNG") && ImageApi_IsSupportedFile(L"b.jpg") &&
              ImageApi_IsSupportedFile(L"c.JPEG") && ImageApi_IsSupportedFile(L"d.svg") &&
              !ImageApi_IsSupportedFile(L"e.json") && !ImageApi_IsSupportedFile(L"f.webp"),
          "图片扩展名识别");
    float w = 0, h = 0;
    ImageApi_DisplaySize(1000, 500, 1, &w, &h);
    Check(w > 0 && h > 0 && std::fabs(w / h - 2.0f) < 0.06f, "图片显示比例保持");

    // 图片节点 JSON 往返（含升级为中心主题后不丢图）
    Document d;
    Node* n = d.AddChild(d.Root(), L"图");
    n->imageBase64 = L"QUJD";
    n->imageName = L"pic.svg";
    n->imageFormat = L"svg";
    n->imageW = 200;
    n->imageH = 100;
    Document copy;
    std::wstring err;
    Check(copy.FromJson(d.ToJson(true), &err) && copy.NodeById(n->id) && copy.NodeById(n->id)->HasImage() &&
              copy.NodeById(n->id)->imageName == L"pic.svg" && copy.NodeById(n->id)->imageW == 200,
          "图片节点 JSON 往返");
    d.MakeCenter(n);
    Document copy2;
    Check(copy2.FromJson(d.ToJson(true), &err) && copy2.NodeById(n->id) &&
              copy2.NodeById(n->id)->HasImage() && copy2.NodeById(n->id)->imageFormat == L"svg",
          "图片节点升级为中心后仍保留图片");
}

void TestMultiCenter() {
    std::printf("\n[8] 多中心主题\n");
    Document d;
    Node* second = d.AddCenter(L"第二中心");
    Check(d.CenterCount() == 2 && second && !second->parent, "新增中心主题");
    Node* child = d.AddChild(second, L"子节点");
    Check(d.Count() == 3, "多中心节点计数");
    Check(child->color >= 0 && child->color < 6, "子节点分支配色有效");

    Document d2;
    std::wstring err;
    Check(d2.FromJson(d.ToJson(true), &err) && d2.CenterCount() == 2 && d2.Count() == 3, "多中心 JSON 往返");

    Document d3;
    Check(d3.FromJson(L"{\"root\":{\"id\":1,\"text\":\"旧格式中心\"}}", &err), "旧版单根 JSON 兼容");
    Check(d3.CenterCount() == 1 && d3.Root()->text == L"旧格式中心", "旧版中心文本");
    Check(!d3.Erase(d3.Root()), "至少保留一个中心主题");

    int secondId = second->id;
    Check(d.Erase(second), "删除多余中心主题");
    Check(d.CenterCount() == 1 && d.Root()->id != secondId, "删除后剩余中心正确");

    Document lay;
    Node* c2 = lay.AddCenter(L"第二中心");
    lay.AddChild(lay.Root(), L"A");
    lay.AddChild(c2, L"B");
    SimpleMetrics m;
    Layout layout;
    layout.Run(lay, m);
    std::vector<std::pair<float, float>> spans;
    for (const auto& c : lay.centers) {
        float top = 1e9f, bottom = -1e9f;
        std::function<void(Node*)> walk = [&](Node* n) {
            top = std::min(top, n->y);
            bottom = std::max(bottom, n->y + n->h);
            for (auto& k : n->children) walk(k.get());
        };
        walk(c.get());
        spans.emplace_back(top, bottom);
    }
    bool separated = spans.size() == 2 && spans[0].second <= spans[1].first + 1.0f;
    Check(separated, "多中心纵向不重叠");

    // 手动拖动中心：整棵子树一起移动，且可序列化 / 重置
    Document off;
    Node* secondCenter = off.AddCenter(L"偏移中心");
    Node* offChild = off.AddChild(secondCenter, L"子节点");
    layout.Run(off, m);
    float baseX = secondCenter->x;
    float baseChildX = offChild->x;
    secondCenter->offsetX = 120.0f;
    secondCenter->offsetY = 40.0f;
    layout.Run(off, m);
    Check(std::fabs(secondCenter->x - baseX - 120.0f) < 1.5f, "中心主题偏移生效");
    Check(std::fabs(offChild->x - baseChildX - 120.0f) < 1.5f, "子树跟随中心移动");

    Document offCopy;
    std::wstring offErr;
    Check(offCopy.FromJson(off.ToJson(true), &offErr) && offCopy.CenterCount() == 2 &&
              std::fabs(offCopy.centers[1]->offsetX - 120.0f) < 0.5f &&
              std::fabs(offCopy.centers[1]->offsetY - 40.0f) < 0.5f,
          "中心偏移 JSON 往返");
    Check(off.ResetNodeOffset(secondCenter), "重置中心偏移");
    layout.Run(off, m);
    Check(std::fabs(secondCenter->x - baseX) < 1.5f, "重置后回到自动排列");

    // 普通节点拖动：整棵子树跟随，并可序列化 / 重置
    Document sub;
    Node* parent = sub.AddChild(sub.Root(), L"父节点");
    Node* subChild = sub.AddChild(parent, L"子节点");
    Node* grand = sub.AddChild(subChild, L"孙节点");
    layout.Run(sub, m);
    float pX = parent->x, cX = subChild->x, gX = grand->x;
    parent->offsetX = 50.0f;
    parent->offsetY = 30.0f;
    layout.Run(sub, m);
    Check(std::fabs(parent->x - pX - 50.0f) < 1.5f, "普通节点偏移生效");
    Check(std::fabs(subChild->x - cX - 50.0f) < 1.5f && std::fabs(grand->x - gX - 50.0f) < 1.5f,
          "普通节点子树跟随移动");

    Document subCopy;
    Check(subCopy.FromJson(sub.ToJson(true), &offErr) && subCopy.NodeById(parent->id) &&
              std::fabs(subCopy.NodeById(parent->id)->offsetX - 50.0f) < 0.5f,
          "普通节点偏移 JSON 往返");
    Check(sub.ResetNodeOffset(parent), "重置普通节点偏移");
    layout.Run(sub, m);
    Check(std::fabs(parent->x - pX) < 1.5f, "重置后普通节点回到自动排列");

    // 父子分支连线曲度
    Node* edgeChild = sub.AddChild(parent, L"分支子节点");
    edgeChild->customEdge = true;
    edgeChild->e1x = 60.0f;
    edgeChild->e1y = -30.0f;
    edgeChild->e2x = -50.0f;
    edgeChild->e2y = 25.0f;
    Document edgeCopy;
    Check(edgeCopy.FromJson(sub.ToJson(true), &offErr) && edgeCopy.NodeById(edgeChild->id) &&
              edgeCopy.NodeById(edgeChild->id)->customEdge &&
              std::fabs(edgeCopy.NodeById(edgeChild->id)->e1x - 60.0f) < 0.5f,
          "分支连线曲度 JSON 往返");
    Check(sub.ResetEdgeCurve(edgeChild) && !edgeChild->customEdge, "重置分支连线曲度");
}

void TestLinks() {
    std::printf("\n[9] 自由连线\n");
    Document d;
    Node* a = d.AddChild(d.Root(), L"A");
    Node* c2 = d.AddCenter(L"C2");
    Node* b = d.AddChild(c2, L"B");
    Link* link = d.AddLink(a->id, b->id, L"依赖");
    Check(link != nullptr && link->label == L"依赖" && d.links.size() == 1, "创建连线");
    Check(d.AddLink(a->id, a->id) == nullptr, "禁止自环");
    Check(d.AddLink(a->id, 9999) == nullptr, "端点必须存在");

    link->customCurve = true;
    link->t1x = 120.0f;
    link->t1y = -40.0f;
    link->t2x = -80.0f;
    link->t2y = 30.0f;
    Document dCurve;
    std::wstring curveErr;
    Check(dCurve.FromJson(d.ToJson(true), &curveErr) && dCurve.links.size() == 1 &&
              dCurve.links[0].customCurve && std::fabs(dCurve.links[0].t1x - 120.0f) < 0.5f &&
              std::fabs(dCurve.links[0].t2y - 30.0f) < 0.5f,
          "连线曲度 JSON 往返");
    link->customCurve = false;

    Document d2;
    std::wstring err;
    Check(d2.FromJson(d.ToJson(true), &err) && d2.links.size() == 1 && d2.links[0].label == L"依赖",
          "连线 JSON 往返");
    Check(d2.links[0].from == a->id && d2.links[0].to == b->id, "连线端点一致");

    Document d3;
    d3.FromJson(
        L"{\"centers\":[{\"id\":1,\"text\":\"X\"}],\"links\":[{\"from\":1,\"to\":99,\"label\":\"坏\"}]}",
        &err);
    Check(d3.links.empty(), "丢弃端点缺失的连线");

    int linkId = d.links[0].id;
    Check(d.EraseLink(linkId) && d.links.empty(), "删除连线");
    d.AddLink(a->id, b->id, L"再次");
    Check(d.Erase(a) && d.links.empty(), "删除节点同时清理连线");
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("MindMapC.E.V. 自测\n");
    std::printf("====================\n");

    TestJson();
    TestModel();
    TestLayout();
    TestUndo();
    TestSearch();
    TestVersions();
    TestFiles();
    TestImageApi();
    TestMultiCenter();
    TestLinks();

    std::printf("\n====================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
