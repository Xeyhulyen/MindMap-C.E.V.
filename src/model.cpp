// ============================================================================
//  文档模型、自动布局、撤销栈、历史版本库
// ============================================================================
#include "mm.h"
#include "image_api.h"

#include <cstdio>
#include <cwchar>

namespace mm {

// ---------------------------------------------------------------------------
//  Node
// ---------------------------------------------------------------------------
Node* Node::ChildAt(int i) const {
    if (i < 0 || i >= (int)children.size()) return nullptr;
    return children[(size_t)i].get();
}

Node* Node::AddChild(std::unique_ptr<Node> c) {
    c->parent = this;
    children.push_back(std::move(c));
    return children.back().get();
}

std::unique_ptr<Node> Node::TakeChild(Node* c) {
    for (auto it = children.begin(); it != children.end(); ++it) {
        if (it->get() == c) {
            std::unique_ptr<Node> out = std::move(*it);
            children.erase(it);
            out->parent = nullptr;
            return out;
        }
    }
    return nullptr;
}

bool Node::IsAncestorOf(const Node* n) const {
    for (const Node* p = n; p; p = p->parent)
        if (p == this) return true;
    return false;
}

// ---------------------------------------------------------------------------
//  Document
// ---------------------------------------------------------------------------
Document::Document() {
    nextId = 1;
    AddCenter(L"中心主题");
    nextId = 2;
    createdAt = FormatStamp(NowMs());
    updatedAt = createdAt;
    dirty = false;
}

Node* Document::NodeById(int id) const {
    std::function<Node*(Node*)> walk = [&](Node* n) -> Node* {
        if (n->id == id) return n;
        for (auto& c : n->children) {
            if (Node* hit = walk(c.get())) return hit;
        }
        return nullptr;
    };
    for (const auto& c : centers) {
        if (Node* hit = walk(const_cast<Node*>(c.get()))) return hit;
    }
    return nullptr;
}

Node* Document::AddChild(Node* parent, const std::wstring& text) {
    if (!parent) parent = Root();
    if (!parent) return nullptr;
    auto n = std::make_unique<Node>();
    n->id = nextId++;
    n->text = text;
    n->parent = parent;
    n->color = parent->parent == nullptr ? (int)(parent->children.size() % 6) : parent->color;
    Node* out = parent->AddChild(std::move(n));
    Touch();
    return out;
}

Node* Document::AddCenter(const std::wstring& text) {
    auto n = std::make_unique<Node>();
    n->id = nextId++;
    n->text = text;
    n->parent = nullptr;
    n->color = (int)(centers.size() % 6);
    Node* out = n.get();
    centers.push_back(std::move(n));
    Touch();
    return out;
}

Node* Document::AddSibling(Node* node, const std::wstring& text) {
    if (!node) return AddChild(Root(), text);
    if (!node->parent) return AddCenter(text);   // 中心主题的“同级”就是新的中心主题
    Node* parent = node->parent;
    auto n = std::make_unique<Node>();
    n->id = nextId++;
    n->text = text;
    n->color = node->color;
    for (auto it = parent->children.begin(); it != parent->children.end(); ++it) {
        if (it->get() == node) {
            n->parent = parent;
            parent->children.insert(it + 1, std::move(n));
            Touch();
            return (it + 1)->get();
        }
    }
    return AddChild(parent, text);
}

bool Document::Erase(Node* node) {
    if (!node) return false;
    std::vector<int> doomed;
    std::function<void(Node*)> collect = [&](Node* n) {
        doomed.push_back(n->id);
        for (auto& c : n->children) collect(c.get());
    };
    collect(node);

    if (!node->parent) {
        if (centers.size() <= 1) return false;   // 至少保留一个中心主题
        auto it = std::find_if(centers.begin(), centers.end(),
                               [&](const std::unique_ptr<Node>& c) { return c.get() == node; });
        if (it == centers.end()) return false;
        centers.erase(it);
    } else {
        if (!node->parent->TakeChild(node)) return false;
    }

    links.erase(std::remove_if(links.begin(), links.end(),
                               [&](const Link& l) {
                                   return std::find(doomed.begin(), doomed.end(), l.from) != doomed.end() ||
                                          std::find(doomed.begin(), doomed.end(), l.to) != doomed.end();
                               }),
                links.end());
    Touch();
    return true;
}

bool Document::Reparent(Node* node, Node* newParent) {
    if (!node || !newParent || !node->parent) return false;   // 中心主题不能被拖动改父级
    if (node == newParent) return false;
    if (node->IsAncestorOf(newParent)) return false;
    if (node->parent == newParent) return false;

    std::unique_ptr<Node> taken = node->parent->TakeChild(node);
    if (!taken) return false;
    taken->parent = newParent;
    newParent->AddChild(std::move(taken));
    Touch();
    return true;
}

bool Document::Promote(Node* node) {
    if (!node || !node->parent) return false;
    Node* parent = node->parent;
    if (!parent->parent) return false;
    Node* grand = parent->parent;

    std::unique_ptr<Node> owned = parent->TakeChild(node);
    if (!owned) return false;
    owned->parent = grand;
    owned->color = parent->color;

    auto it = std::find_if(grand->children.begin(), grand->children.end(),
                           [&](const std::unique_ptr<Node>& c) { return c.get() == parent; });
    if (it == grand->children.end()) {
        grand->children.push_back(std::move(owned));
    } else {
        grand->children.insert(it + 1, std::move(owned));
    }
    Touch();
    return true;
}

bool Document::Demote(Node* node) {
    if (!node || !node->parent) return false;
    Node* parent = node->parent;
    int index = -1;
    for (int i = 0; i < (int)parent->children.size(); ++i) {
        if (parent->children[(size_t)i].get() == node) {
            index = i;
            break;
        }
    }
    if (index <= 0) return false;

    Node* prev = parent->children[(size_t)index - 1].get();
    std::unique_ptr<Node> owned = parent->TakeChild(node);
    if (!owned) return false;
    owned->parent = prev;
    owned->color = prev->color;
    prev->children.push_back(std::move(owned));
    prev->collapsed = false;
    Touch();
    return true;
}

bool Document::MakeCenter(Node* node) {
    if (!node || !node->parent) return false;
    std::unique_ptr<Node> owned = node->parent->TakeChild(node);
    if (!owned) return false;
    owned->parent = nullptr;
    owned->color = (int)(centers.size() % 6);
    centers.push_back(std::move(owned));
    Touch();
    return true;
}

bool Document::ResetNodeOffset(Node* node) {
    if (!node) return false;
    if (std::fabs(node->offsetX) < 0.01f && std::fabs(node->offsetY) < 0.01f) return false;
    node->offsetX = 0;
    node->offsetY = 0;
    Touch();
    return true;
}

bool Document::MoveAmongSiblings(Node* node, int delta) {
    if (!node || !node->parent) return false;
    auto& sibs = node->parent->children;
    int index = -1;
    for (int i = 0; i < (int)sibs.size(); ++i) {
        if (sibs[(size_t)i].get() == node) { index = i; break; }
    }
    if (index < 0) return false;
    int target = index + delta;
    if (target < 0 || target >= (int)sibs.size()) return false;
    std::swap(sibs[(size_t)index], sibs[(size_t)target]);
    Touch();
    return true;
}

int Document::Count() const {
    std::function<int(const Node*)> walk = [&](const Node* n) -> int {
        int total = 1;
        for (auto& c : n->children) total += walk(c.get());
        return total;
    };
    int total = 0;
    for (const auto& c : centers) total += walk(c.get());
    return total;
}

bool Document::ResetEdgeCurve(Node* node) {
    if (!node || !node->parent) return false;
    if (!node->customEdge) return false;
    node->customEdge = false;
    node->e1x = node->e1y = 0;
    node->e2x = node->e2y = 0;
    Touch();
    return true;
}

Link* Document::AddLink(int from, int to, const std::wstring& label) {
    if (from == to) return nullptr;
    if (!NodeById(from) || !NodeById(to)) return nullptr;
    Link l;
    l.id = nextLinkId++;
    l.from = from;
    l.to = to;
    l.label = label;
    l.color = (int)(links.size() % 6);
    links.push_back(l);
    Touch();
    return &links.back();
}

Link* Document::LinkById(int id) {
    for (auto& l : links) {
        if (l.id == id) return &l;
    }
    return nullptr;
}

bool Document::EraseLink(int id) {
    for (auto it = links.begin(); it != links.end(); ++it) {
        if (it->id == id) {
            links.erase(it);
            Touch();
            return true;
        }
    }
    return false;
}

void Document::Touch() {
    dirty = true;
    updatedAt = FormatStamp(NowMs());
}

static Json NodeToJson(const Node* n) {
    Json j = Json::Object();
    j.Put(L"id", Json::Number(n->id));
    j.Put(L"text", Json::String(n->text));
    j.Put(L"collapsed", Json::Boolean(n->collapsed));
    j.Put(L"color", Json::Number(n->color));
    if (std::fabs(n->offsetX) > 0.01f || std::fabs(n->offsetY) > 0.01f) {
        j.Put(L"ox", Json::Number(n->offsetX));
        j.Put(L"oy", Json::Number(n->offsetY));
    }
    if (n->parent != nullptr && n->customEdge) {
        Json edge = Json::Object();
        edge.Put(L"t1x", Json::Number(n->e1x));
        edge.Put(L"t1y", Json::Number(n->e1y));
        edge.Put(L"t2x", Json::Number(n->e2x));
        edge.Put(L"t2y", Json::Number(n->e2y));
        j.Put(L"edge", std::move(edge));
    }
    if (n->HasImage()) {
        Json img = Json::Object();
        img.Put(L"name", Json::String(n->imageName));
        img.Put(L"format", Json::String(n->imageFormat));
        img.Put(L"w", Json::Number(n->imageW));
        img.Put(L"h", Json::Number(n->imageH));
        img.Put(L"data", Json::String(n->imageBase64));
        j.Put(L"image", std::move(img));
    }
    if (!n->children.empty()) {
        Json kids = Json::Array();
        for (auto& c : n->children) kids.arr.push_back(NodeToJson(c.get()));
        j.Put(L"children", std::move(kids));
    }
    return j;
}

std::wstring Document::ToJson(bool pretty) const {
    Json j = Json::Object();
    j.Put(L"app", Json::String(L"MindMapBuilder"));
    j.Put(L"format", Json::Number(2));
    j.Put(L"title", Json::String(title));
    j.Put(L"created", Json::String(createdAt));
    j.Put(L"updated", Json::String(updatedAt));
    Json view = Json::Object();
    view.Put(L"scale", Json::Number(viewScale));
    view.Put(L"x", Json::Number(viewX));
    view.Put(L"y", Json::Number(viewY));
    j.Put(L"view", std::move(view));

    Json centersArr = Json::Array();
    for (const auto& c : centers) centersArr.arr.push_back(NodeToJson(c.get()));
    j.Put(L"centers", std::move(centersArr));

    if (!links.empty()) {
        Json linkArr = Json::Array();
        for (const auto& l : links) {
            Json o = Json::Object();
            o.Put(L"id", Json::Number(l.id));
            o.Put(L"from", Json::Number(l.from));
            o.Put(L"to", Json::Number(l.to));
            o.Put(L"label", Json::String(l.label));
            o.Put(L"color", Json::Number(l.color));
            if (l.customCurve) {
                Json curve = Json::Object();
                curve.Put(L"t1x", Json::Number(l.t1x));
                curve.Put(L"t1y", Json::Number(l.t1y));
                curve.Put(L"t2x", Json::Number(l.t2x));
                curve.Put(L"t2y", Json::Number(l.t2y));
                o.Put(L"curve", std::move(curve));
            }
            linkArr.arr.push_back(std::move(o));
        }
        j.Put(L"links", std::move(linkArr));
    }
    return JsonDump(j, pretty);
}

static bool NodeFromJson(const Json& j, Node* parent, int& nextId, std::wstring* err) {
    if (!j.IsObj() || !parent) {
        if (err) *err = L"节点数据格式不正确";
        return false;
    }
    auto n = std::make_unique<Node>();
    n->parent = parent;
    if (const Json* idv = j.Get(L"id"); idv && idv->type == Json::Num) n->id = (int)idv->num;
    if (n->id <= 0 || n->id >= 100000000) n->id = nextId;
    n->text = j.StrOr(L"text", L"");
    n->collapsed = j.BoolOr(L"collapsed", false);
    n->color = (int)j.NumOr(L"color", 0);
    if (n->color < 0 || n->color > 5) n->color = 0;
    n->offsetX = std::clamp((float)j.NumOr(L"ox", 0.0), -100000.0f, 100000.0f);
    n->offsetY = std::clamp((float)j.NumOr(L"oy", 0.0), -100000.0f, 100000.0f);
    if (const Json* edge = j.Get(L"edge"); edge && edge->IsObj()) {
        n->customEdge = true;
        n->e1x = std::clamp((float)edge->NumOr(L"t1x", 0.0), -10000.0f, 10000.0f);
        n->e1y = std::clamp((float)edge->NumOr(L"t1y", 0.0), -10000.0f, 10000.0f);
        n->e2x = std::clamp((float)edge->NumOr(L"t2x", 0.0), -10000.0f, 10000.0f);
        n->e2y = std::clamp((float)edge->NumOr(L"t2y", 0.0), -10000.0f, 10000.0f);
    }
    if (const Json* img = j.Get(L"image"); img && img->IsObj()) {
        n->imageName = img->StrOr(L"name", L"图片");
        n->imageFormat = img->StrOr(L"format", L"png");
        n->imageW = std::clamp((int)img->NumOr(L"w", 0), 1, 20000);
        n->imageH = std::clamp((int)img->NumOr(L"h", 0), 1, 20000);
        n->imageBase64 = img->StrOr(L"data", L"");
        if (n->imageBase64.empty() || n->imageW <= 0 || n->imageH <= 0) {
            n->imageBase64.clear();
            n->imageW = n->imageH = 0;
        }
    }
    nextId = std::max(nextId, n->id + 1);

    if (const Json* kids = j.Get(L"children"); kids && kids->IsArr()) {
        for (const auto& k : kids->arr) {
            if (!NodeFromJson(k, n.get(), nextId, err)) return false;
        }
    }
    parent->children.push_back(std::move(n));
    return true;
}

static std::unique_ptr<Node> CenterFromJson(const Json& j, int& nextId, std::wstring* err) {
    if (!j.IsObj()) {
        if (err) *err = L"中心主题数据格式不正确";
        return nullptr;
    }
    auto n = std::make_unique<Node>();
    n->id = (int)j.NumOr(L"id", nextId);
    if (n->id <= 0 || n->id >= 100000000) n->id = nextId;
    nextId = std::max(nextId, n->id + 1);
    n->text = j.StrOr(L"text", L"中心主题");
    n->collapsed = j.BoolOr(L"collapsed", false);
    n->color = (int)j.NumOr(L"color", 0);
    if (n->color < 0 || n->color > 5) n->color = 0;
    n->offsetX = std::clamp((float)j.NumOr(L"ox", 0.0), -100000.0f, 100000.0f);
    n->offsetY = std::clamp((float)j.NumOr(L"oy", 0.0), -100000.0f, 100000.0f);
    if (const Json* img = j.Get(L"image"); img && img->IsObj()) {
        n->imageName = img->StrOr(L"name", L"图片");
        n->imageFormat = img->StrOr(L"format", L"png");
        n->imageW = std::clamp((int)img->NumOr(L"w", 0), 1, 20000);
        n->imageH = std::clamp((int)img->NumOr(L"h", 0), 1, 20000);
        n->imageBase64 = img->StrOr(L"data", L"");
        if (n->imageBase64.empty() || n->imageW <= 0 || n->imageH <= 0) {
            n->imageBase64.clear();
            n->imageW = n->imageH = 0;
        }
    }
    if (const Json* kids = j.Get(L"children"); kids && kids->IsArr()) {
        for (const auto& k : kids->arr) {
            if (!NodeFromJson(k, n.get(), nextId, err)) return nullptr;
        }
    }
    return n;
}

bool Document::FromJson(const std::wstring& text, std::wstring* err) {
    Json j;
    std::wstring parseErr;
    if (!JsonRead(text, j, &parseErr)) {
        if (err) *err = L"JSON 解析失败：" + parseErr;
        return false;
    }
    if (!j.IsObj()) {
        if (err) *err = L"不是有效的思维导图文件：顶层应为 JSON 对象";
        return false;
    }

    const Json* centersJson = j.Get(L"centers");
    const Json* rootJson = j.Get(L"root");
    if (!centersJson && !rootJson) {
        if (err) *err = L"不是有效的思维导图文件：缺少 centers 或 root 字段";
        return false;
    }

    Document tmp;
    tmp.centers.clear();
    tmp.links.clear();
    int nextId = 1;

    if (centersJson) {
        if (!centersJson->IsArr()) {
            if (err) *err = L"centers 字段格式不正确";
            return false;
        }
        for (const auto& cj : centersJson->arr) {
            auto c = CenterFromJson(cj, nextId, err);
            if (!c) return false;
            tmp.centers.push_back(std::move(c));
        }
    } else if (rootJson) {
        auto c = CenterFromJson(*rootJson, nextId, err);
        if (!c) return false;
        tmp.centers.push_back(std::move(c));
    }

    if (tmp.centers.empty()) {
        auto c = std::make_unique<Node>();
        c->id = nextId++;
        c->text = L"中心主题";
        tmp.centers.push_back(std::move(c));
    }

    tmp.nextId = std::max(nextId, 2);
    tmp.title = j.StrOr(L"title", L"思维导图");
    tmp.createdAt = j.StrOr(L"created", FormatStamp(NowMs()));
    tmp.updatedAt = j.StrOr(L"updated", tmp.createdAt);
    if (const Json* view = j.Get(L"view"); view && view->IsObj()) {
        tmp.viewScale = (float)view->NumOr(L"scale", 1.0);
        tmp.viewX = (float)view->NumOr(L"x", 0.0);
        tmp.viewY = (float)view->NumOr(L"y", 0.0);
        if (tmp.viewScale < 0.1f || tmp.viewScale > 5.0f) tmp.viewScale = 1.0f;
    }
    tmp.path = path;
    tmp.dirty = false;

    // 校验 id 唯一性：重复时重新编号，避免选择/撤销错乱
    std::vector<int> seen;
    std::function<void(Node*)> fix = [&](Node* n) {
        if (std::find(seen.begin(), seen.end(), n->id) != seen.end() || n->id <= 0) {
            n->id = tmp.nextId++;
        }
        seen.push_back(n->id);
        for (auto& c : n->children) fix(c.get());
    };
    for (auto& c : tmp.centers) fix(c.get());

    // 连线：丢弃端点缺失 / 自环的数据，重排重复 id
    int maxLink = 1;
    if (const Json* linksJson = j.Get(L"links"); linksJson && linksJson->IsArr()) {
        for (const auto& lj : linksJson->arr) {
            if (!lj.IsObj()) continue;
            Link l;
            l.from = (int)lj.NumOr(L"from", 0);
            l.to = (int)lj.NumOr(L"to", 0);
            if (l.from == l.to) continue;
            if (!tmp.NodeById(l.from) || !tmp.NodeById(l.to)) continue;
            l.id = (int)lj.NumOr(L"id", 0);
            l.label = lj.StrOr(L"label", L"");
            l.color = (int)lj.NumOr(L"color", 0);
            if (l.color < 0 || l.color > 5) l.color = 0;
            if (const Json* curve = lj.Get(L"curve"); curve && curve->IsObj()) {
                l.customCurve = true;
                l.t1x = std::clamp((float)curve->NumOr(L"t1x", 0.0), -10000.0f, 10000.0f);
                l.t1y = std::clamp((float)curve->NumOr(L"t1y", 0.0), -10000.0f, 10000.0f);
                l.t2x = std::clamp((float)curve->NumOr(L"t2x", 0.0), -10000.0f, 10000.0f);
                l.t2y = std::clamp((float)curve->NumOr(L"t2y", 0.0), -10000.0f, 10000.0f);
            }
            tmp.links.push_back(std::move(l));
        }
    }
    std::vector<int> usedLinkIds;
    for (auto& l : tmp.links) {
        while (l.id <= 0 || std::find(usedLinkIds.begin(), usedLinkIds.end(), l.id) != usedLinkIds.end()) {
            l.id = maxLink++;
        }
        usedLinkIds.push_back(l.id);
        maxLink = std::max(maxLink, l.id + 1);
    }
    tmp.nextLinkId = maxLink;

    *this = std::move(tmp);
    return true;
}

// ---------------------------------------------------------------------------
//  自动布局
// ---------------------------------------------------------------------------
namespace {

RectF LayoutSingleCenter(Node* root, TextMetrics& tm, float hGap, float vGap) {
    std::function<void(Node*, int)> measure = [&](Node* n, int depth) {
        n->depth = depth;
        if (n->HasImage()) {
            float iw = 0, ih = 0;
            ImageApi_DisplaySize(n->imageW, n->imageH, depth, &iw, &ih);
            n->imageDispW = iw;
            n->imageDispH = ih;
            float pad = depth == 0 ? 12.0f : 8.0f;
            float capFont = std::max(9.0f, NodeFontSize(depth) * 0.72f);
            Gdiplus::SizeF cs = tm.Measure(n->text.empty() ? L" " : n->text, capFont, std::max(120.0f, iw));
            float capH = n->text.empty() ? 0.0f : cs.Height + 3.0f;
            float w = std::max(iw, cs.Width) + pad * 2.0f;
            float h = ih + pad * 2.0f + capH;
            n->w = std::round(std::max(w, depth == 0 ? 168.0f : 96.0f));
            n->h = std::round(std::max(h, depth == 0 ? 64.0f : 42.0f));
        } else {
            n->imageDispW = n->imageDispH = 0;
            Gdiplus::SizeF ts =
                tm.Measure(n->text.empty() ? L" " : n->text, NodeFontSize(depth), NodeMaxTextW(depth));
            float w = std::max(ts.Width + NodePadX(depth) * 2.0f, depth == 0 ? 168.0f : 96.0f);
            float h = ts.Height + NodePadY(depth) * 2.0f;
            n->w = std::round(w);
            n->h = std::round(std::max(h, depth == 0 ? 64.0f : 42.0f));
        }
        n->collapsed = n->collapsed && !n->children.empty();
        for (auto& c : n->children) {
            c->parent = n;
            measure(c.get(), depth + 1);
        }
    };
    measure(root, 0);

    std::function<float(Node*)> content = [&](Node* n) -> float {
        if (n->children.empty() || n->collapsed) {
            n->contentH = n->h;
            return n->contentH;
        }
        float sum = 0;
        for (size_t i = 0; i < n->children.size(); ++i) {
            sum += content(n->children[i].get());
            if (i + 1 < n->children.size()) sum += vGap;
        }
        n->contentH = std::max(n->h, sum);
        return n->contentH;
    };
    content(root);

    std::vector<Node*> right, left;
    float rhs = 0, lhs = 0;
    for (auto& c : root->children) {
        float occupy = c->contentH + vGap;
        if (right.empty() && left.empty()) {
            right.push_back(c.get());
            rhs += occupy;
        } else if (rhs <= lhs) {
            right.push_back(c.get());
            rhs += occupy;
        } else {
            left.push_back(c.get());
            lhs += occupy;
        }
    }

    std::function<void(Node*, float, float, bool)> place = [&](Node* n, float x, float centerY, bool isLeft) {
        n->x = x;
        n->y = centerY - n->h / 2.0f;
        n->leftSide = isLeft;
        if (n->children.empty() || n->collapsed) return;

        float total = 0;
        for (size_t i = 0; i < n->children.size(); ++i) {
            total += n->children[i]->contentH;
            if (i + 1 < n->children.size()) total += vGap;
        }
        float cursor = n->y + n->h / 2.0f - total / 2.0f;
        for (auto& c : n->children) {
            float childX = isLeft ? (n->x - hGap - c->w) : (n->x + n->w + hGap);
            place(c.get(), childX, cursor + c->contentH / 2.0f, isLeft);
            cursor += c->contentH + vGap;
        }
    };

    root->x = -root->w / 2.0f;
    root->y = -root->h / 2.0f;
    root->leftSide = false;
    root->depth = 0;

    auto layoutSide = [&](std::vector<Node*>& kids, bool isLeft) {
        float total = 0;
        for (size_t i = 0; i < kids.size(); ++i) {
            total += kids[i]->contentH;
            if (i + 1 < kids.size()) total += vGap;
        }
        float cursor = -total / 2.0f;
        for (Node* k : kids) {
            float childX = isLeft ? (root->x - hGap - k->w) : (root->x + root->w + hGap);
            place(k, childX, cursor + k->contentH / 2.0f, isLeft);
            cursor += k->contentH + vGap;
        }
    };
    layoutSide(right, false);
    layoutSide(left, true);

    RectF b;
    bool first = true;
    std::function<void(Node*)> unionBounds = [&](Node* n) {
        if (first) {
            b = n->Rect();
            first = false;
        } else {
            float x0 = std::min(b.X, n->x);
            float y0 = std::min(b.Y, n->y);
            float x1 = std::max(b.X + b.Width, n->x + n->w);
            float y1 = std::max(b.Y + b.Height, n->y + n->h);
            b = RectF(x0, y0, x1 - x0, y1 - y0);
        }
        if (n->collapsed) return;
        for (auto& c : n->children) unionBounds(c.get());
    };
    unionBounds(root);
    return b;
}

void ShiftSubtreeXY(Node* n, float dx, float dy) {
    n->x += dx;
    n->y += dy;
    for (auto& c : n->children) ShiftSubtreeXY(c.get(), dx, dy);
}

}  // namespace

void Layout::Run(Document& doc, TextMetrics& tm) {
    bounds = RectF(0, 0, 0, 0);
    bool first = true;
    float nextTop = 0.0f;
    const float centerGap = 84.0f;

    // 1) 自动排版（尚未叠加手动偏移）：中心主题按前一个的自动位置纵向排列
    for (auto& center : doc.centers) {
        RectF b = LayoutSingleCenter(center.get(), tm, HGap, VGap);
        float dy = first ? 0.0f : (nextTop - b.Y);
        RectF sb(b.X, b.Y + dy, b.Width, b.Height);
        nextTop = sb.Y + sb.Height + centerGap;
        if (std::fabs(dy) > 0.01f) ShiftSubtreeXY(center.get(), 0.0f, dy);
        first = false;
    }

    // 2) 叠加手动拖动偏移：父节点的偏移会累积到整棵子树
    std::function<void(Node*, float, float)> applyOffsets = [&](Node* n, float px, float py) {
        float ox = px + n->offsetX;
        float oy = py + n->offsetY;
        n->x += ox;
        n->y += oy;
        for (auto& c : n->children) applyOffsets(c.get(), ox, oy);
    };
    for (auto& center : doc.centers) applyOffsets(center.get(), 0.0f, 0.0f);

    // 3) 以偏移后的实际位置计算包围盒
    bool has = false;
    std::function<void(Node*)> include = [&](Node* n) {
        if (!has) {
            bounds = n->Rect();
            has = true;
        } else {
            float x0 = std::min(bounds.X, n->x);
            float y0 = std::min(bounds.Y, n->y);
            float x1 = std::max(bounds.X + bounds.Width, n->x + n->w);
            float y1 = std::max(bounds.Y + bounds.Height, n->y + n->h);
            bounds = RectF(x0, y0, x1 - x0, y1 - y0);
        }
        if (n->collapsed) return;
        for (auto& c : n->children) include(c.get());
    };
    for (auto& center : doc.centers) include(center.get());
}

// ---------------------------------------------------------------------------
//  撤销 / 重做
// ---------------------------------------------------------------------------
void UndoStack::Record(const Document& doc, const std::wstring& label, int selectedId) {
    UndoEntry e;
    e.label = label;
    e.snapshot = doc.ToJson(false);
    e.selectedId = selectedId;
    undos.push_back(std::move(e));
    if (undos.size() > kLimit) undos.erase(undos.begin());
    redos.clear();
}

bool UndoStack::Undo(Document& doc, int& selectedId, std::wstring* label) {
    if (undos.empty()) return false;
    UndoEntry e = undos.back();
    undos.pop_back();
    redos.push_back({e.label, doc.ToJson(false), selectedId});
    if (redos.size() > kLimit) redos.erase(redos.begin());

    Document restored;
    std::wstring err;
    if (!restored.FromJson(e.snapshot, &err)) return false;
    restored.path = doc.path;
    restored.dirty = true;
    doc = std::move(restored);
    selectedId = e.selectedId;
    if (label) *label = e.label;
    return true;
}

bool UndoStack::Redo(Document& doc, int& selectedId, std::wstring* label) {
    if (redos.empty()) return false;
    UndoEntry e = redos.back();
    redos.pop_back();
    undos.push_back({e.label, doc.ToJson(false), selectedId});

    Document restored;
    std::wstring err;
    if (!restored.FromJson(e.snapshot, &err)) return false;
    restored.path = doc.path;
    restored.dirty = true;
    doc = std::move(restored);
    selectedId = e.selectedId;
    if (label) *label = e.label;
    return true;
}

// ---------------------------------------------------------------------------
//  历史版本库
// ---------------------------------------------------------------------------
VersionStore::VersionStore() {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = ::GetEnvironmentVariableW(L"MINDMAP_DATA_DIR", buf, MAX_PATH * 2);
    baseDir = (n > 0) ? AbsolutePath(std::wstring(buf, n)) : AppDataDir();
}

static std::wstring SanitizeKey(const std::wstring& in) {
    std::wstring out;
    for (wchar_t c : in) {
        if ((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
            c == L'_' || c == L'-' || c > 127) {
            out += c;
        } else {
            out += L'_';
        }
        if (out.size() >= 40) break;
    }
    if (out.empty()) out = L"map";
    return out;
}

static std::wstring HexHash(uint64_t v) {
    wchar_t buf[24];
    swprintf_s(buf, L"%016llx", (unsigned long long)v);
    return buf;
}

void VersionStore::Bind(const Document& doc) {
    std::wstring identity = doc.path.empty() ? std::wstring(L"untitled") : doc.path;
    key = SanitizeKey(doc.path.empty() ? L"untitled" : FileStem(doc.path)) + L"-" + HexHash(Fnv1a(ToLower(identity)));

    // 数据目录不可写时（例如受限账户 / 沙箱），退回工作目录下的历史文件夹
    std::wstring root = JoinPath(baseDir, L"versions");
    bool writable = EnsureDir(root);
    if (writable) {
        std::wstring probe = JoinPath(root, L".write-probe-" + std::to_wstring(GetCurrentProcessId()));
        writable = WriteTextFile(probe, L"ok", nullptr);
        if (writable) ::DeleteFileW(probe.c_str());
    }
    if (!writable) {
        std::wstring alt = AbsolutePath(L".mindmap-history");
        if (EnsureDir(alt)) baseDir = alt;
    }
}

std::wstring VersionStore::Dir() const {
    return JoinPath(JoinPath(baseDir, L"versions"), key);
}

std::wstring VersionStore::RecoveryFile() const {
    return JoinPath(JoinPath(baseDir, L"recovery"), key + L".json");
}

std::vector<VersionInfo> VersionStore::List() const {
    std::vector<VersionInfo> out;
    if (key.empty()) return out;
    for (const auto& file : ListFiles(Dir(), L"*.json")) {
        std::wstring text, err;
        if (!ReadTextFile(file, text, &err)) continue;
        Json j;
        if (!JsonRead(text, j, nullptr) || !j.IsObj()) continue;
        VersionInfo vi;
        vi.file = file;
        vi.ms = (long long)j.NumOr(L"ms", 0);
        vi.label = j.StrOr(L"label", L"版本");
        vi.stamp = j.StrOr(L"stamp", FormatStamp(vi.ms));
        vi.nodes = (int)j.NumOr(L"nodes", 0);
        out.push_back(std::move(vi));
    }
    std::sort(out.begin(), out.end(), [](const VersionInfo& a, const VersionInfo& b) { return a.ms > b.ms; });
    return out;
}

bool VersionStore::Save(const Document& doc, const std::wstring& label, VersionInfo* out) {
    if (key.empty()) Bind(doc);
    std::wstring dir = Dir();
    if (!EnsureDir(dir)) return false;

    long long ms = NowMs();
    std::wstring file = JoinPath(dir, std::to_wstring(ms) + L".json");
    int guard = 0;
    while (FileExists(file) && guard++ < 100) {
        file = JoinPath(dir, std::to_wstring(++ms) + L".json");
    }

    Json wrapper = Json::Object();
    wrapper.Put(L"format", Json::Number(1));
    wrapper.Put(L"label", Json::String(label));
    wrapper.Put(L"stamp", Json::String(FormatStamp(ms)));
    wrapper.Put(L"ms", Json::Number((double)ms));
    wrapper.Put(L"nodes", Json::Number(doc.Count()));
    Json body;
    if (!JsonRead(doc.ToJson(false), body, nullptr)) return false;
    wrapper.Put(L"document", std::move(body));

    std::wstring err;
    if (!WriteTextFile(file, JsonDump(wrapper, true), &err)) return false;

    // 每个文档最多保留 120 个版本
    auto all = List();
    for (size_t i = 120; i < all.size(); ++i) ::DeleteFileW(all[i].file.c_str());

    if (out) {
        out->file = file;
        out->label = label;
        out->ms = ms;
        out->stamp = FormatStamp(ms);
        out->nodes = doc.Count();
    }
    return true;
}

bool VersionStore::Load(const VersionInfo& vi, Document& out) const {
    std::wstring text, err;
    if (!ReadTextFile(vi.file, text, &err)) return false;
    Json j;
    if (!JsonRead(text, j, nullptr)) return false;
    const Json* docJson = j.Get(L"document");
    if (!docJson) return false;
    return out.FromJson(JsonDump(*docJson, false), &err);
}

bool VersionStore::Erase(const VersionInfo& vi) const {
    return ::DeleteFileW(vi.file.c_str()) != 0;
}

bool VersionStore::WriteRecovery(const Document& doc) const {
    if (key.empty()) return false;
    std::wstring dir = JoinPath(baseDir, L"recovery");
    if (!EnsureDir(dir)) return false;
    Json wrapper = Json::Object();
    wrapper.Put(L"ms", Json::Number((double)NowMs()));
    wrapper.Put(L"stamp", Json::String(FormatStamp(NowMs())));
    wrapper.Put(L"nodes", Json::Number(doc.Count()));
    Json body;
    if (!JsonRead(doc.ToJson(false), body, nullptr)) return false;
    wrapper.Put(L"document", std::move(body));
    std::wstring err;
    return WriteTextFile(RecoveryFile(), JsonDump(wrapper, false), &err);
}

bool VersionStore::HasRecovery() const {
    return !key.empty() && FileExists(RecoveryFile());
}

bool VersionStore::ReadRecovery(Document& out) const {
    std::wstring text, err;
    if (!ReadTextFile(RecoveryFile(), text, &err)) return false;
    Json j;
    if (!JsonRead(text, j, nullptr)) return false;
    const Json* docJson = j.Get(L"document");
    if (!docJson) return false;
    return out.FromJson(JsonDump(*docJson, false), &err);
}

void VersionStore::ClearRecovery() const {
    if (!key.empty()) ::DeleteFileW(RecoveryFile().c_str());
}

// ---------------------------------------------------------------------------
//  搜索
// ---------------------------------------------------------------------------
std::vector<int> SearchMatches(const Document& doc, const std::wstring& query) {
    std::vector<int> out;
    std::wstring q = Trim(query);
    if (q.empty()) return out;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (IContains(n->text, q)) out.push_back(n->id);
        for (auto& c : n->children) walk(c.get());
    };
    for (const auto& c : doc.centers) walk(const_cast<Node*>(c.get()));
    return out;
}

// ---------------------------------------------------------------------------
//  主题
// ---------------------------------------------------------------------------
Theme MakeTheme() {
    Theme t;
    t.bgTop = Color(255, 246, 248, 253);
    t.bgBottom = Color(255, 234, 238, 248);
    t.grid = Color(70, 130, 146, 180);
    t.header = Color(255, 255, 255, 255);
    t.headerLine = Color(255, 229, 234, 244);
    t.status = Color(255, 255, 255, 255);
    t.statusLine = Color(255, 230, 234, 244);

    t.card = Color(255, 255, 255, 255);
    t.cardBorder = Color(255, 227, 232, 242);

    t.text = Color(255, 30, 36, 50);
    t.textDim = Color(255, 108, 116, 134);
    t.textFaint = Color(255, 154, 162, 178);

    t.accent = Color(255, 74, 125, 255);
    t.accentDeep = Color(255, 45, 94, 220);
    t.accentSoft = Color(255, 233, 240, 255);
    t.accentText = Color(255, 45, 94, 220);

    t.shadow = Color(28, 24, 36, 60);
    t.danger = Color(255, 224, 72, 77);
    t.dangerSoft = Color(255, 253, 236, 237);

    t.nodeFill = Color(255, 255, 255, 255);
    t.nodeBorder = Color(255, 219, 225, 238);
    t.nodeText = Color(255, 34, 40, 54);
    t.nodeHint = Color(255, 147, 155, 172);

    t.searchHit = Color(255, 255, 214, 102);
    t.searchCur = Color(255, 255, 159, 28);

    t.branch[0] = Color(255, 76, 125, 255);
    t.branch[1] = Color(255, 242, 153, 74);
    t.branch[2] = Color(255, 39, 174, 96);
    t.branch[3] = Color(255, 155, 81, 224);
    t.branch[4] = Color(255, 235, 87, 87);
    t.branch[5] = Color(255, 18, 181, 176);
    return t;
}

}  // namespace mm
