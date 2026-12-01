#include <algorithm>
#include <cctype>
#include <set>

#include "game.hpp"

namespace gf {

const char* blockKindName(BlockKind k) { return k == BlockKind::Project ? "Project" : k == BlockKind::Place ? "Place" : "Time"; }

Block* findBlock(GameState& g, int id) {
    for (auto& b : g.planner.blocks) if (b.id == id) return &b;
    return nullptr;
}
const Block* findBlock(const GameState& g, int id) {
    for (const auto& b : g.planner.blocks) if (b.id == id) return &b;
    return nullptr;
}

static int defaultColor(BlockKind k) { return k == BlockKind::Project ? 0 : k == BlockKind::Place ? 1 : 2; }

int plannerAddBlock(GameState& g, BlockKind kind, float x, float y, int parent) {
    if (parent >= 0 && !findBlock(g, parent)) parent = -1;
    Block b;
    b.id = g.planner.nextId++;
    b.kind = kind;
    b.title = std::string("New ") + (kind == BlockKind::Project ? "project" : kind == BlockKind::Place ? "place" : "time slot");
    b.color = defaultColor(kind);
    b.x = x;
    b.y = y;
    b.parent = parent;
    g.planner.blocks.push_back(std::move(b));
    return g.planner.nextId - 1;
}

bool plannerIsDescendant(const GameState& g, int id, int ancestor) {
    for (int guard = 0; id >= 0 && guard < 1000; ++guard) {
        if (id == ancestor) return true;
        const Block* b = findBlock(g, id);
        if (!b) return false;
        id = b->parent;
    }
    return false;
}

bool plannerRemoveBlock(GameState& g, int id) {
    if (!findBlock(g, id)) return false;
    std::vector<int> doomed;
    for (const auto& b : g.planner.blocks)
        if (plannerIsDescendant(g, b.id, id)) doomed.push_back(b.id);
    auto isDoomed = [&](int x) { return std::find(doomed.begin(), doomed.end(), x) != doomed.end(); };
    g.planner.blocks.erase(std::remove_if(g.planner.blocks.begin(), g.planner.blocks.end(), [&](const Block& b) { return isDoomed(b.id); }), g.planner.blocks.end());
    g.planner.links.erase(std::remove_if(g.planner.links.begin(), g.planner.links.end(), [&](const Link& l) { return isDoomed(l.from) || isDoomed(l.to); }), g.planner.links.end());
    return true;
}

bool plannerSetParent(GameState& g, int id, int newParent, float x, float y) {
    Block* b = findBlock(g, id);
    if (!b) return false;
    if (newParent >= 0 && (!findBlock(g, newParent) || plannerIsDescendant(g, newParent, id))) return false;  // no cycles
    b->parent = newParent;
    b->x = x;
    b->y = y;
    // A nested block must draw above its parent: move it to the end of the drawing order.
    const Block copy = *b;
    g.planner.blocks.erase(std::remove_if(g.planner.blocks.begin(), g.planner.blocks.end(), [&](const Block& o) { return o.id == id; }), g.planner.blocks.end());
    g.planner.blocks.push_back(copy);
    return true;
}

void plannerRaise(GameState& g, int id) {
    // Bring a block (and so its whole subtree, which is drawn from it) to the front among its siblings.
    for (size_t i = 0; i < g.planner.blocks.size(); ++i) {
        if (g.planner.blocks[i].id != id) continue;
        const Block copy = g.planner.blocks[i];
        g.planner.blocks.erase(g.planner.blocks.begin() + static_cast<long>(i));
        g.planner.blocks.push_back(copy);
        return;
    }
}

std::string normalizeTag(const std::string& raw) {
    std::string out;
    for (unsigned char c : raw) {
        if (c == '#' && out.empty()) continue;
        if (std::isspace(c) || c == ',') { if (!out.empty()) break; else continue; }
        out += static_cast<char>(c < 0x80 ? std::tolower(c) : c);
    }
    if (out.size() > 24) {
        out.resize(24);
        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) out.pop_back();   // don't cut a character in half
    }
    return out;
}

bool addTag(std::vector<std::string>& tags, const std::string& raw) {
    const std::string t = normalizeTag(raw);
    if (t.empty() || tags.size() >= 8 || std::find(tags.begin(), tags.end(), t) != tags.end()) return false;
    tags.push_back(t);
    return true;
}

void removeTag(std::vector<std::string>& tags, const std::string& tag) {
    tags.erase(std::remove(tags.begin(), tags.end(), tag), tags.end());
}

std::vector<std::string> extractTags(std::string& title) {
    std::vector<std::string> tags;
    std::string kept;
    size_t i = 0;
    while (i < title.size()) {
        while (i < title.size() && std::isspace(static_cast<unsigned char>(title[i]))) ++i;
        size_t j = i;
        while (j < title.size() && !std::isspace(static_cast<unsigned char>(title[j]))) ++j;
        if (j == i) break;
        const std::string word = title.substr(i, j - i);
        if (word.size() > 1 && word[0] == '#') addTag(tags, word);
        else kept += (kept.empty() ? "" : " ") + word;
        i = j;
    }
    title = kept;
    return tags;
}

std::vector<std::string> allTags(const GameState& g) {
    std::set<std::string> s;
    for (const auto& t : g.tasks) for (const auto& x : t.tags) s.insert(x);
    for (const auto& b : g.planner.blocks) for (const auto& x : b.tags) s.insert(x);
    return {s.begin(), s.end()};
}

int plannerAddItem(GameState& g, int blockId, const std::string& rawTitle, Effort effort, tu::Time now) {
    Block* b = findBlock(g, blockId);
    std::string title = rawTitle;
    const std::vector<std::string> tags = extractTags(title);
    if (!b || title.empty()) return -1;
    Task t;
    t.title = title;
    t.tags = tags;
    t.effort = effort;
    t.rec.type = RecType::Once;
    t.category = std::string(blockKindName(b->kind)) + ": " + b->title;
    const int id = addTask(g, t, now);
    b = findBlock(g, blockId);
    b->items.push_back(id);
    return id;
}

void plannerRemoveItem(GameState& g, int blockId, int taskId, int day) {
    Block* b = findBlock(g, blockId);
    if (!b) return;
    b->items.erase(std::remove(b->items.begin(), b->items.end(), taskId), b->items.end());
    // An item that was never finished disappears with its block entry; finished ones stay in the history.
    if (plannerItemState(g, taskId, day) == ItemState::Open) removeTask(g, taskId);
}

ItemState plannerItemState(const GameState& g, int taskId, int day) {
    const Task* t = findTask(g, taskId);
    if (!t) return ItemState::Gone;
    bool done = false;
    for (const auto& c : g.completions)
        if (c.taskId == taskId && (t->rec.type == RecType::Once || c.day == day)) { done = true; break; }
    if (done) return ItemState::Done;
    return t->archived ? ItemState::Gone : ItemState::Open;
}

bool plannerAddLink(GameState& g, int from, int to) {
    if (from == to || !findBlock(g, from) || !findBlock(g, to)) return false;
    for (const auto& l : g.planner.links) if (l.from == from && l.to == to) return false;
    g.planner.links.push_back({from, to});
    return true;
}

void plannerRemoveLink(GameState& g, int from, int to) {
    g.planner.links.erase(std::remove_if(g.planner.links.begin(), g.planner.links.end(), [&](const Link& l) { return l.from == from && l.to == to; }), g.planner.links.end());
}

void plannerPrune(GameState& g, int day) {
    for (auto& b : g.planner.blocks)
        b.items.erase(std::remove_if(b.items.begin(), b.items.end(), [&](int id) { return plannerItemState(g, id, day) == ItemState::Gone; }), b.items.end());
}

}  // namespace gf
