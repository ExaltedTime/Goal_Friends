// The planner screen: a full-window canvas of rounded, coloured blocks. Items inside blocks are real tasks, blocks nest
// inside blocks, and plain arrows join blocks. Everything is immediate mode like the rest of the UI.
#include <windows.h>

#include <algorithm>
#include <cmath>

#include "ui.hpp"

using gfx::rgba;
using gfx::TF_BOLD;
using gfx::TF_CENTER;
using gfx::TF_VCENTER;

namespace ui {
namespace {
const gfx::Color kText = rgba(235, 238, 245);
const gfx::Color kDim = rgba(150, 158, 176);
const gfx::Color kAccent = rgba(255, 196, 64);
const gfx::Color kGreen = rgba(70, 170, 100);
const gfx::Color kBlue = rgba(70, 120, 210);
const gfx::Color kBtn = rgba(58, 70, 104);

constexpr float kHdr = 32, kRow = 27, kAddH = 30, kPad = 9, kMinW = 200, kMaxW = 720, kRadius = 14;

struct RGB { int r, g, b; };
// Eight block colours: blue, green, amber, red, purple, teal, pink, slate.
const RGB kPalette[gf::kBlockColors] = {{78, 126, 232}, {72, 178, 110}, {232, 168, 56}, {224, 88, 88}, {158, 108, 222}, {56, 174, 190}, {226, 112, 168}, {118, 134, 160}};

gfx::Color pal(int i, int a = 255) { const RGB& c = kPalette[std::clamp(i, 0, gf::kBlockColors - 1)]; return rgba(c.r, c.g, c.b, a); }
// Dark tinted body colour for a block: the palette colour mixed 80% into the canvas colour.
gfx::Color body(int i) {
    const RGB& c = kPalette[std::clamp(i, 0, gf::kBlockColors - 1)];
    return rgba((c.r * 20 + 24 * 80) / 100, (c.g * 20 + 28 * 80) / 100, (c.b * 20 + 40 * 80) / 100);
}
const char* kEffortName[4] = {"S", "M", "L", "XL"};
const gfx::Color kEffortCol[4] = {rgba(90, 150, 110), rgba(80, 130, 200), rgba(200, 130, 60), rgba(200, 80, 90)};

// Where the segment from the centre of `r` towards (tx, ty) leaves the rectangle.
void edgePoint(float rx, float ry, float rw, float rh, float tx, float ty, float& ox, float& oy) {
    const float cx = rx + rw / 2, cy = ry + rh / 2, dx = tx - cx, dy = ty - cy;
    if (std::fabs(dx) < 0.001f && std::fabs(dy) < 0.001f) { ox = cx; oy = cy; return; }
    const float sx = std::fabs(dx) > 0.001f ? (rw / 2) / std::fabs(dx) : 1e9f, sy = std::fabs(dy) > 0.001f ? (rh / 2) / std::fabs(dy) : 1e9f;
    const float s = std::min(sx, sy);
    ox = cx + dx * s;
    oy = cy + dy * s;
}

float segDist(float px, float py, float ax, float ay, float bx, float by) {
    const float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0;
    t = std::clamp(t, 0.f, 1.f);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}
}  // namespace

// ---- layout ----------------------------------------------------------------

Ui::PlSize Ui::plSize(int id) {
    auto it = plSizes_.find(id);
    if (it != plSizes_.end()) return it->second;
    const gf::Block* b = gf::findBlock(g_, id);
    PlSize s{kMinW, kHdr};
    if (!b) return s;
    const float zoneY = kHdr + kPad + static_cast<float>(b->items.size()) * kRow + kAddH + 4;
    float w = std::clamp(b->w, kMinW, kMaxW), ext = 0, extW = 0;
    bool any = false;
    for (const auto& c : g_.planner.blocks) {
        if (c.parent != id || c.id == plDrag_) continue;
        const PlSize cs = plSize(c.id);
        ext = std::max(ext, c.y + cs.h);
        extW = std::max(extW, c.x + cs.w);
        any = true;
    }
    w = std::max(w, extW + 2 * kPad);
    s.w = w;
    s.h = zoneY + (any ? std::max(ext, 16.f) + kPad : kPad);
    plSizes_[id] = s;
    return s;
}

void Ui::plPlace(int id, float ax, float ay) {
    const gf::Block* b = gf::findBlock(g_, id);
    if (!b) return;
    const PlSize s = plSize(id);
    const float zoneY = kHdr + kPad + static_cast<float>(b->items.size()) * kRow + kAddH + 4;
    plRects_[id] = {ax, ay, s.w, s.h, zoneY};
    for (const auto& c : g_.planner.blocks)
        if (c.parent == id) plPlace(c.id, ax + kPad + c.x, ay + zoneY + c.y);
}

// ---- one block (and, recursively, everything inside it) ----------------------

void Ui::plDraw(int id, const Rect& canvas) {
    const gf::Block* bp = gf::findBlock(g_, id);
    if (!bp) return;
    const int bid = bp->id;
    const PlRect r = plRects_[bid];
    if (r.x > canvas.x + canvas.w || r.y > canvas.y + canvas.h || r.x + r.w < canvas.x || r.y + r.h < canvas.y) return;   // off screen

    const int col = bp->color;
    const gfx::Color c = pal(col), bodyCol = body(col);
    const bool dragging = plDrag_ == bid;
    gx_->fillRect(r.x + 3, r.y + 5, r.w, r.h, rgba(0, 0, 0, dragging ? 110 : 70), kRadius + 2);   // soft shadow
    gx_->fillRect(r.x, r.y, r.w, r.h, bodyCol, kRadius);
    gx_->fillRect(r.x, r.y, r.w, kHdr + 12, c, kRadius);
    gx_->fillRect(r.x, r.y + kHdr, r.w, 12, bodyCol);                  // squares off the lower corners of the header
    gx_->strokeRect(r.x, r.y, r.w, r.h, pal(col, dragging ? 255 : 170), dragging ? 2.5f : 1.5f, kRadius);
    if (plTarget_ == bid) gx_->strokeRect(r.x - 3, r.y - 3, r.w + 6, r.h + 6, kAccent, 3, kRadius + 3);

    // header: colour swatch, title, type chip, delete
    const gfx::Color onHdr = rgba(255, 255, 255);
    const bool linkMode = plLink_;
    const float sw = 16, swx = r.x + 9, swy = r.y + (kHdr - sw) / 2;
    gx_->fillRect(swx, swy, sw, sw, rgba(255, 255, 255, 235), 8);
    gx_->fillRect(swx + 4, swy + 4, sw - 8, sw - 8, rgba(0, 0, 0, 70), 4);   // a little button: click it to change the colour
    if (!linkMode && button(swx - 2, swy - 2, sw + 4, sw + 4, "", rgba(0, 0, 0, 0), true, 10)) {
        if (gf::Block* m = gf::findBlock(g_, bid)) m->color = (m->color + 1) % gf::kBlockColors;
        dirty_ = true;
    }
    const float xW = 24, chipW = 62;
    const float titleX = r.x + 32, titleW = r.w - 32 - chipW - xW - 14;
    if (plEdit_ == bid) {
        gf::Block* m = gf::findBlock(g_, bid);
        if (m && textField(1000 + bid, titleX - 2, r.y + 4, titleW + 2, 24, m->title, "Title")) { plEdit_ = -1; focusField_ = -1; dirty_ = true; }
        if (m && !in_->down) dirty_ = true;
    } else {
        std::string shown = bp->title.empty() ? "Untitled" : bp->title;
        gx_->text(shown, titleX, r.y, titleW, kHdr, 13, onHdr, TF_VCENTER | TF_BOLD);
    }
    if (!linkMode && button(r.x + r.w - chipW - xW - 10, r.y + 6, chipW, 20, gf::blockKindName(bp->kind), rgba(0, 0, 0, 60), true, 10)) {
        if (gf::Block* m = gf::findBlock(g_, bid)) m->kind = static_cast<gf::BlockKind>((static_cast<int>(m->kind) + 1) % 3);
        dirty_ = true;
    }
    if (!linkMode && button(r.x + r.w - xW - 6, r.y + 6, xW, 20, "x", rgba(0, 0, 0, 60), true, 11)) {
        const bool hadKids = [&] { for (const auto& k : g_.planner.blocks) if (k.parent == bid) return true; return false; }();
        gf::plannerRemoveBlock(g_, bid);
        toast(hadKids ? "Block and the blocks inside it removed. Their tasks are still in your task list." : "Block removed. Its tasks are still in your task list.");
        dirty_ = true;
        return;
    }
    // Header press: start moving (or, if the mouse is released without moving, edit the title).
    if (!linkMode && !blocked_ && !consumed_ && in_->pressed && hover(r.x, r.y, r.w, kHdr)) {
        consumed_ = true;
        plDrag_ = bid;
        plGrabX_ = in_->mx - r.x;
        plGrabY_ = in_->my - r.y;
        plMoved_ = false;
        plPressX_ = in_->mx;
        plPressY_ = in_->my;
        plOnTitle_ = in_->mx >= titleX && in_->mx < titleX + titleW;
        plRaise_ = bid;
    }

    // items (real tasks)
    float y0 = r.y + kHdr + kPad;
    const std::vector<int> items = bp->items;
    for (size_t i = 0; i < items.size(); ++i) {
        const int tid = items[i];
        const gf::ItemState st = gf::plannerItemState(g_, tid, now_.day);
        const gf::Task* t = gf::findTask(g_, tid);
        const float ry = y0 + static_cast<float>(i) * kRow;
        if (!t) continue;
        gx_->fillRect(r.x + 7, ry, r.w - 14, kRow - 4, rgba(255, 255, 255, st == gf::ItemState::Done ? 10 : 22), 8);
        const float cx = r.x + 13, cy = ry + (kRow - 4 - 16) / 2;
        gx_->fillRect(cx, cy, 16, 16, st == gf::ItemState::Done ? kGreen : rgba(14, 17, 26), 6);
        gx_->strokeRect(cx, cy, 16, 16, st == gf::ItemState::Done ? kGreen : pal(col), 1.5f, 6);
        if (st == gf::ItemState::Done) gx_->text("v", cx, cy, 16, 16, 11, rgba(255, 255, 255), TF_CENTER | TF_VCENTER | TF_BOLD);
        else if (!linkMode && button(cx - 2, cy - 2, 20, 20, "", rgba(0, 0, 0, 0), true, 10)) completeNow(tid);
        const float rightEdge = r.x + r.w - 14;
        const float xx = rightEdge - 18, chipX = xx - 34;
        gx_->text(t->title, r.x + 36, ry, chipX - (r.x + 36) - 4, kRow - 4, 12, st == gf::ItemState::Done ? kDim : kText, TF_VCENTER);
        const int ef = static_cast<int>(t->effort);
        if (!linkMode && st == gf::ItemState::Open && button(chipX, ry + 3, 30, 16, kEffortName[ef], kEffortCol[ef], true, 9)) {
            if (gf::Task* m = gf::findTask(g_, tid)) m->effort = static_cast<gf::Effort>((ef + 1) % 4);
            dirty_ = true;
        } else if (st == gf::ItemState::Done) {
            gx_->fillRect(chipX, ry + 3, 30, 16, rgba(255, 255, 255, 18), 8);
            gx_->text(kEffortName[ef], chipX, ry + 3, 30, 16, 9, kDim, TF_CENTER | TF_VCENTER | TF_BOLD);
        }
        if (!linkMode && button(xx, ry + 3, 18, 16, "x", rgba(0, 0, 0, 70), true, 9)) {
            gf::plannerRemoveItem(g_, bid, tid, now_.day);
            dirty_ = true;
        }
    }
    // add-item row
    const float ay = y0 + static_cast<float>(items.size()) * kRow;
    std::string& buf = plAdd_[bid];
    if (!linkMode && textField(2000 + bid, r.x + 7, ay + 1, r.w - 14, 25, buf, "+ Add item (Enter)")) {
        std::string title = buf;
        while (!title.empty() && title.back() == ' ') title.pop_back();
        if (!title.empty() && gf::plannerAddItem(g_, bid, title, gf::Effort::M, now_) > 0) { buf.clear(); dirty_ = true; }
    }

    // nested blocks, drawn inside this one
    std::vector<int> kids;   // ids first: drawing a child can remove blocks
    for (const auto& ch : g_.planner.blocks) if (ch.parent == bid) kids.push_back(ch.id);
    for (int cid : kids) {
        plDraw(cid, canvas);
        if (!gf::findBlock(g_, bid)) return;
    }

    // resize grip (width only; the height always fits the content)
    const float gx0 = r.x + r.w - 16, gy0 = r.y + r.h - 16;
    const bool gripHover = !blocked_ && hover(gx0 - 2, gy0 - 2, 18, 18);
    gx_->line(gx0 + 4, gy0 + 12, gx0 + 12, gy0 + 4, gripHover ? kAccent : rgba(255, 255, 255, 110), 1.5f);
    gx_->line(gx0 + 8, gy0 + 12, gx0 + 12, gy0 + 8, gripHover ? kAccent : rgba(255, 255, 255, 110), 1.5f);
    if (!linkMode && gripHover && !consumed_ && in_->pressed) { consumed_ = true; plResize_ = bid; }

    // Anywhere else on the block: pick it as an arrow end, or just keep the click from panning the canvas.
    if (!blocked_ && !consumed_ && in_->pressed && hover(r.x, r.y, r.w, r.h)) {
        consumed_ = true;
        if (linkMode) {
            if (plLinkFrom_ < 0) plLinkFrom_ = bid;
            else if (plLinkFrom_ != bid) {
                if (gf::plannerAddLink(g_, plLinkFrom_, bid)) dirty_ = true;
                plLinkFrom_ = -1;
                plLink_ = false;
            }
        }
        plRaise_ = bid;
    }
}

// ---- the planner window ---------------------------------------------------------

void Ui::framePlanner(gfx::Gfx& gx, float W, float H, Input& in, double /*dt*/, long long nowMs, tu::Time now) {
    gx_ = &gx; in_ = &in; W_ = W; H_ = H;
    consumed_ = false; blocked_ = false; fieldClicked_ = false;
    backgroundTick(nowMs, now);
    if (in.escape && focusField_ >= 0) focusField_ = -1;
    gx.fillRect(0, 0, W, H, rgba(20, 24, 36));
    drawPlanner({12, 10, W - 24, H - 20});
    float ty = H - 40 - 28.f * static_cast<float>(toasts_.size());
    for (const auto& t : toasts_) {   // the same toasts as the strip shows, so ticking an item gives visible feedback here too
        const float w = std::min(W - 20, gx.textWidth(t.text, 13, true) + 28);
        const float a = std::min(1.f, t.life / 1.f);
        gx.fillRect((W - w) / 2, ty, w, 24, gfx::withAlpha(rgba(10, 14, 24), 0.95f * a), 12);
        gx.text(t.text, (W - w) / 2, ty, w, 24, 13, gfx::withAlpha(kText, a), TF_CENTER | TF_VCENTER | gfx::TF_BOLD);
        ty += 28;
    }
    if (in.pressed && !fieldClicked_) focusField_ = -1;
}

// ---- the whole screen ---------------------------------------------------------

void Ui::drawPlanner(const Rect& b) {
    gf::plannerPrune(g_, now_.day);
    if (plRaise_ >= 0) { gf::plannerRaise(g_, plRaise_); plRaise_ = -1; }

    // toolbar
    const float ty = b.y;
    float tx = b.x;
    auto addBlock = [&](gf::BlockKind k) {
        // Spread new blocks over a loose grid so they don't pile up on each other.
        const int n = static_cast<int>(g_.planner.blocks.size()) % 12;
        const int nid = gf::plannerAddBlock(g_, k, 20 - plPanX_ + static_cast<float>(n % 4) * 300, 20 - plPanY_ + static_cast<float>(n / 4) * 170);
        plEdit_ = nid;
        focusField_ = 1000 + nid;
        fieldClicked_ = true;
        dirty_ = true;
    };
    if (button(tx, ty, 104, 30, "+ Project", pal(0), true, 12)) addBlock(gf::BlockKind::Project);
    tx += 110;
    if (button(tx, ty, 90, 30, "+ Place", pal(1), true, 12)) addBlock(gf::BlockKind::Place);
    tx += 96;
    if (button(tx, ty, 90, 30, "+ Time", pal(2), true, 12)) addBlock(gf::BlockKind::Time);
    tx += 106;
    if (button(tx, ty, 132, 30, plLink_ ? (plLinkFrom_ < 0 ? "Arrow: pick start" : "Arrow: pick end") : "Draw arrow", plLink_ ? kAccent : kBtn, true, 12)) {
        plLink_ = !plLink_;
        plLinkFrom_ = -1;
    }
    tx += 138;
    if (button(tx, ty, 100, 30, "Reset view", kBtn, true, 12)) { plPanX_ = 0; plPanY_ = 0; }
    tx += 112;
    gx_->text("Drag a header to move a block, drop it on another block to put it inside, drag the corner to resize. Items are real tasks.",
              tx, ty, std::max(0.f, b.x + b.w - tx), 30, 11, kDim, TF_VCENTER);

    // canvas
    const Rect canvas{b.x, b.y + 40, b.w, b.h - 40};
    gx_->fillRect(canvas.x, canvas.y, canvas.w, canvas.h, rgba(14, 18, 28), 16);
    gx_->pushClip(canvas.x, canvas.y, canvas.w, canvas.h);
    {   // faint dot grid that scrolls with the canvas
        const float step = 40;
        const float ox = std::fmod(plPanX_, step), oy = std::fmod(plPanY_, step);
        for (float gx = canvas.x + (ox < 0 ? ox + step : ox); gx < canvas.x + canvas.w; gx += step)
            for (float gy = canvas.y + (oy < 0 ? oy + step : oy); gy < canvas.y + canvas.h; gy += step)
                gx_->fillRect(gx - 1, gy - 1, 2, 2, rgba(255, 255, 255, 26), 1);
    }

    // moving, resizing and panning while the mouse is down
    if (plDrag_ >= 0 && !gf::findBlock(g_, plDrag_)) plDrag_ = -1;
    if (plDrag_ >= 0 && in_->down) {
        if (!plMoved_ && std::hypot(in_->mx - plPressX_, in_->my - plPressY_) > 4) plMoved_ = true;
        if (plMoved_) {
            gf::Block* m = gf::findBlock(g_, plDrag_);
            float px = canvas.x + plPanX_, py = canvas.y + plPanY_;   // origin of the area the block's coordinates are relative to
            if (m->parent >= 0 && plRects_.count(m->parent)) { px = plRects_[m->parent].x + kPad; py = plRects_[m->parent].y + plRects_[m->parent].zoneY; }
            m->x = in_->mx - plGrabX_ - px;
            m->y = in_->my - plGrabY_ - py;
            dirty_ = true;
        }
    }
    if (plResize_ >= 0) {
        if (!in_->down || !gf::findBlock(g_, plResize_) || !plRects_.count(plResize_)) plResize_ = -1;
        else {
            gf::findBlock(g_, plResize_)->w = std::clamp(in_->mx - plRects_[plResize_].x + 8, kMinW, kMaxW);
            dirty_ = true;
        }
    }
    if (plPanning_) {
        if (!in_->down) plPanning_ = false;
        else { plPanX_ += in_->mx - plPrevX_; plPanY_ += in_->my - plPrevY_; }
    }
    plPrevX_ = in_->mx;
    plPrevY_ = in_->my;
    if (hover(canvas.x, canvas.y, canvas.w, canvas.h) && !blocked_ && in_->wheel != 0) plPanY_ += in_->wheel * 48;

    // layout, then which block a dragged one would land in
    plSizes_.clear();
    plRects_.clear();
    for (const auto& blk : g_.planner.blocks)
        if (blk.parent < 0) plPlace(blk.id, canvas.x + plPanX_ + blk.x, canvas.y + plPanY_ + blk.y);
    plTarget_ = -1;
    if (plDrag_ >= 0 && plMoved_) {
        int bestDepth = -1;
        for (const auto& blk : g_.planner.blocks) {
            if (gf::plannerIsDescendant(g_, blk.id, plDrag_) || !plRects_.count(blk.id)) continue;
            const PlRect& pr = plRects_[blk.id];
            if (in_->mx < pr.x || in_->my < pr.y || in_->mx >= pr.x + pr.w || in_->my >= pr.y + pr.h) continue;
            int depth = 0;
            for (int cur = blk.parent, guard = 0; cur >= 0 && guard < 100; ++guard) { ++depth; const gf::Block* p = gf::findBlock(g_, cur); cur = p ? p->parent : -1; }
            if (depth >= bestDepth) { bestDepth = depth; plTarget_ = blk.id; }
        }
        const gf::Block* m = gf::findBlock(g_, plDrag_);
        if (m && plTarget_ == m->parent) plTarget_ = -1;   // already inside it: no highlight
    }

    // draw blocks, top-level in order, each with what is inside it
    std::vector<int> tops;
    for (const auto& blk : g_.planner.blocks) if (blk.parent < 0) tops.push_back(blk.id);
    for (int tid : tops) plDraw(tid, canvas);

    // arrows go on top of the blocks
    const int nLinks = static_cast<int>(g_.planner.links.size());
    for (int i = 0; i < nLinks && i < static_cast<int>(g_.planner.links.size()); ++i) {
        const gf::Link l = g_.planner.links[static_cast<size_t>(i)];
        if (!plRects_.count(l.from) || !plRects_.count(l.to)) continue;
        const PlRect &a = plRects_[l.from], &c = plRects_[l.to];
        float x1, y1, x2, y2;
        edgePoint(a.x, a.y, a.w, a.h, c.x + c.w / 2, c.y + c.h / 2, x1, y1);
        edgePoint(c.x, c.y, c.w, c.h, a.x + a.w / 2, a.y + a.h / 2, x2, y2);
        const bool sel = plSelLink_ == i;
        const gfx::Color lc = sel ? kAccent : rgba(190, 200, 230, 210);
        gx_->line(x1, y1, x2, y2, lc, sel ? 3.5f : 2.5f);
        const float ang = std::atan2(y2 - y1, x2 - x1), hl = 13;
        gx_->line(x2, y2, x2 - hl * std::cos(ang - 0.45f), y2 - hl * std::sin(ang - 0.45f), lc, sel ? 3.5f : 2.5f);
        gx_->line(x2, y2, x2 - hl * std::cos(ang + 0.45f), y2 - hl * std::sin(ang + 0.45f), lc, sel ? 3.5f : 2.5f);
        if (!blocked_ && !consumed_ && in_->pressed && !plLink_ && hover(canvas.x, canvas.y, canvas.w, canvas.h) && segDist(in_->mx, in_->my, x1, y1, x2, y2) < 7) {
            consumed_ = true;
            plSelLink_ = i;
        }
        if (sel) {
            const float mx = (x1 + x2) / 2, my = (y1 + y2) / 2;
            if (button(mx - 11, my - 11, 22, 22, "x", rgba(200, 72, 72), true, 11)) { gf::plannerRemoveLink(g_, l.from, l.to); plSelLink_ = -1; dirty_ = true; break; }
        }
    }
    if (plLink_ && plLinkFrom_ >= 0 && plRects_.count(plLinkFrom_)) {   // rubber band while picking the arrow end
        const PlRect& a = plRects_[plLinkFrom_];
        float x1, y1;
        edgePoint(a.x, a.y, a.w, a.h, in_->mx, in_->my, x1, y1);
        gx_->line(x1, y1, in_->mx, in_->my, kAccent, 2.5f);
    }

    // clicking empty canvas pans it (and clears the arrow selection)
    if (!blocked_ && !consumed_ && in_->pressed && hover(canvas.x, canvas.y, canvas.w, canvas.h)) {
        consumed_ = true;
        plPanning_ = true;
        plSelLink_ = -1;
    }
    gx_->popClip();

    if (g_.planner.blocks.empty()) {
        gx_->text("An empty canvas. Add a Project, Place or Time block above, then add items to it: every item is a real task that pays XP, Energy and Coins when you tick it.",
                  canvas.x + 60, canvas.y + canvas.h / 2 - 40, canvas.w - 120, 80, 14, kDim, TF_CENTER | gfx::TF_WRAP);
    }

    // mouse released: finish a move (maybe into or out of another block) or a title click
    if (plDrag_ >= 0 && !in_->down) {
        const int id = plDrag_;
        plDrag_ = -1;
        gf::Block* m = gf::findBlock(g_, id);
        if (m) {
            if (!plMoved_) {
                if (plOnTitle_) { plEdit_ = id; focusField_ = 1000 + id; consumed_ = true; fieldClicked_ = true; }
            } else {
                if (plTarget_ >= 0 && plRects_.count(plTarget_)) {
                    const PlRect& tr = plRects_[plTarget_];
                    const float relX = std::max(0.f, in_->mx - plGrabX_ - (tr.x + kPad)), relY = std::max(0.f, in_->my - plGrabY_ - (tr.y + tr.zoneY));
                    gf::plannerSetParent(g_, id, plTarget_, relX, relY);
                } else if (m->parent >= 0 && !(plRects_.count(m->parent) && in_->mx >= plRects_[m->parent].x && in_->mx < plRects_[m->parent].x + plRects_[m->parent].w &&
                                               in_->my >= plRects_[m->parent].y && in_->my < plRects_[m->parent].y + plRects_[m->parent].h)) {
                    // dropped outside its parent: it becomes a top-level block where it is
                    gf::plannerSetParent(g_, id, -1, in_->mx - plGrabX_ - (canvas.x + plPanX_), in_->my - plGrabY_ - (canvas.y + plPanY_));
                } else if (m->parent >= 0) {
                    m->x = std::max(0.f, m->x);
                    m->y = std::max(0.f, m->y);
                }
                dirty_ = true;
            }
        }
        plTarget_ = -1;
    }
    if (plEdit_ >= 0 && focusField_ != 1000 + plEdit_ && !in_->pressed) plEdit_ = -1;
}

}  // namespace ui
