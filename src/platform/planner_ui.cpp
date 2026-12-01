// The planner screen: a full-window canvas of rounded, coloured blocks. Items inside blocks are real tasks, blocks nest
// inside blocks, and plain arrows join blocks. Everything is immediate mode like the rest of the UI.
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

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

constexpr float kHdr = 32, kRow = 27, kAddH = 30, kPad = 9, kMinW = 200, kMaxW = 720, kRadius = 14, kTagRow = 24;

struct RGB { int r, g, b; };
// Eight block colours: blue, green, amber, red, purple, teal, pink, slate.
const RGB kPalette[gf::kBlockColors] = {{78, 126, 232}, {72, 178, 110}, {232, 168, 56}, {224, 88, 88}, {158, 108, 222}, {56, 174, 190}, {226, 112, 168}, {118, 134, 160}};

gfx::Color pal(int i, int a = 255) { const RGB& c = kPalette[std::clamp(i, 0, gf::kBlockColors - 1)]; return rgba(c.r, c.g, c.b, a); }
// The sixteen swatches of the colour popup: the eight classic block colours first, then eight more.
const RGB kSwatches[16] = {{78, 126, 232}, {72, 178, 110}, {232, 168, 56}, {224, 88, 88}, {158, 108, 222}, {56, 174, 190}, {226, 112, 168}, {118, 134, 160},
                           {240, 128, 60}, {150, 200, 70}, {90, 190, 240}, {96, 90, 210}, {200, 70, 170}, {160, 110, 70}, {70, 80, 100}, {225, 225, 235}};
RGB blockRgb(const gf::Block& b) {
    if (b.rgb >= 0) return {(b.rgb >> 16) & 255, (b.rgb >> 8) & 255, b.rgb & 255};
    return kPalette[std::clamp(b.color, 0, gf::kBlockColors - 1)];
}
int packRgb(const RGB& c) { return (c.r << 16) | (c.g << 8) | c.b; }
gfx::Color col(const RGB& c, int a = 255) { return rgba(c.r, c.g, c.b, a); }
// Dark tinted body colour for a block: its colour mixed 20% into the canvas colour.
gfx::Color bodyOf(const RGB& c) { return rgba((c.r * 20 + 24 * 80) / 100, (c.g * 20 + 28 * 80) / 100, (c.b * 20 + 40 * 80) / 100); }
bool isLight(const RGB& c) { return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b > 165; }

void hsvToRgb(float h, float s, float v, RGB& out) {
    h = std::fmod(h, 360.f); if (h < 0) h += 360.f;
    const float c = v * s, x = c * (1 - std::fabs(std::fmod(h / 60.f, 2.f) - 1)), m = v - c;
    float r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; } else if (h < 120) { r = x; g = c; } else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; } else if (h < 300) { r = x; b = c; } else { r = c; b = x; }
    out = {static_cast<int>((r + m) * 255 + 0.5f), static_cast<int>((g + m) * 255 + 0.5f), static_cast<int>((b + m) * 255 + 0.5f)};
}
void rgbToHsv(const RGB& c, float& h, float& s, float& v) {
    const float r = c.r / 255.f, g = c.g / 255.f, b = c.b / 255.f, mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    v = mx;
    s = mx > 0 ? d / mx : 0;
    if (d < 0.0001f) { h = 0; return; }
    if (mx == r) h = 60.f * std::fmod((g - b) / d, 6.f);
    else if (mx == g) h = 60.f * ((b - r) / d + 2);
    else h = 60.f * ((r - g) / d + 4);
    if (h < 0) h += 360.f;
}
std::string hexOf(const RGB& c) { char b[16]; std::snprintf(b, sizeof b, "#%02X%02X%02X", c.r, c.g, c.b); return b; }
bool parseHex(const std::string& s, RGB& out) {
    std::string t = s;
    if (!t.empty() && t[0] == '#') t.erase(0, 1);
    if (t.size() != 6) return false;
    for (char ch : t) if (!std::isxdigit(static_cast<unsigned char>(ch))) return false;
    const unsigned v = static_cast<unsigned>(std::strtoul(t.c_str(), nullptr, 16));
    out = {static_cast<int>((v >> 16) & 255), static_cast<int>((v >> 8) & 255), static_cast<int>(v & 255)};
    return true;
}
// Each tag gets a stable colour from its name.
RGB tagRgb(const std::string& tag) {
    unsigned hsh = 2166136261u;
    for (unsigned char ch : tag) hsh = (hsh ^ ch) * 16777619u;
    RGB c;
    hsvToRgb(static_cast<float>(hsh % 360), 0.55f, 0.82f, c);
    return c;
}
bool hasTag(const std::vector<std::string>& tags, const std::string& t) { return std::find(tags.begin(), tags.end(), t) != tags.end(); }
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
    const float zoneY = kHdr + (b->tags.empty() ? 0.f : kTagRow) + kPad + static_cast<float>(b->items.size()) * kRow + kAddH + 4;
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
    const float zoneY = kHdr + (b->tags.empty() ? 0.f : kTagRow) + kPad + static_cast<float>(b->items.size()) * kRow + kAddH + 4;
    plRects_[id] = {ax, ay, s.w, s.h, zoneY};
    for (const auto& c : g_.planner.blocks)
        if (c.parent == id) plPlace(c.id, ax + kPad + c.x, ay + zoneY + c.y);
}

// A small rounded tag label. Returns the width used (plus a gap); *clicked is set when it was pressed.
float Ui::plChip(const std::string& tag, float x, float y, bool active, bool* clicked, bool withX) {
    const float w = gx_->textWidth(tag, 10, true) + 14 + (withX ? 12.f : 0.f);
    const RGB rc = tagRgb(tag);
    const bool hv = !blocked_ && hover(x, y, w, 16);
    gx_->fillRect(x, y, w, 16, col(rc, hv ? 255 : 215), 8);
    if (active) gx_->strokeRect(x - 1.5f, y - 1.5f, w + 3, 19, kAccent, 2, 10);
    gx_->text(tag, x + 7, y, w, 16, 10, rgba(255, 255, 255), TF_VCENTER | TF_BOLD);
    if (withX) gx_->text("x", x + w - 14, y, 12, 16, 10, rgba(255, 255, 255, 220), TF_CENTER | TF_VCENTER | TF_BOLD);
    if (clicked && hv && in_->pressed && !consumed_) { consumed_ = true; *clicked = true; }
    return w + 4;
}

bool Ui::plSubtreeMatches(int id) const {
    if (plTagFilter_.empty()) return true;
    const gf::Block* b = gf::findBlock(g_, id);
    if (!b) return false;
    if (hasTag(b->tags, plTagFilter_)) return true;
    for (int tid : b->items) {
        const gf::Task* t = gf::findTask(g_, tid);
        if (t && hasTag(t->tags, plTagFilter_)) return true;
    }
    for (const auto& c : g_.planner.blocks)
        if (c.parent == id && plSubtreeMatches(c.id)) return true;
    return false;
}

// ---- one block (and, recursively, everything inside it) ----------------------

void Ui::plDraw(int id, const Rect& canvas) {
    const gf::Block* bp = gf::findBlock(g_, id);
    if (!bp) return;
    const int bid = bp->id;
    const PlRect r = plRects_[bid];
    if (r.x > canvas.x + canvas.w || r.y > canvas.y + canvas.h || r.x + r.w < canvas.x || r.y + r.h < canvas.y) return;   // off screen

    const RGB cr = blockRgb(*bp);
    const gfx::Color c = col(cr), bodyCol = bodyOf(cr);
    const bool dragging = plDrag_ == bid;
    gx_->fillRect(r.x + 3, r.y + 5, r.w, r.h, rgba(0, 0, 0, dragging ? 110 : 70), kRadius + 2);   // soft shadow
    gx_->fillRect(r.x, r.y, r.w, r.h, bodyCol, kRadius);
    gx_->fillRect(r.x, r.y, r.w, kHdr + 12, c, kRadius);
    gx_->fillRect(r.x, r.y + kHdr, r.w, 12, bodyCol);                  // squares off the lower corners of the header
    gx_->strokeRect(r.x, r.y, r.w, r.h, col(cr, dragging ? 255 : 170), dragging ? 2.5f : 1.5f, kRadius);
    if (plTarget_ == bid) gx_->strokeRect(r.x - 3, r.y - 3, r.w + 6, r.h + 6, kAccent, 3, kRadius + 3);

    // header: colour button, title, tag button, type chip, delete
    const gfx::Color onHdr = isLight(cr) ? rgba(24, 28, 40) : rgba(255, 255, 255);
    const gfx::Color hdrBtn = isLight(cr) ? rgba(0, 0, 0, 38) : rgba(0, 0, 0, 60);
    const bool linkMode = plLink_;
    const float sw = 16, swx = r.x + 9, swy = r.y + (kHdr - sw) / 2;
    gx_->fillRect(swx, swy, sw, sw, rgba(255, 255, 255, 235), 8);
    gx_->fillRect(swx + 4, swy + 4, sw - 8, sw - 8, rgba(0, 0, 0, 70), 4);   // a little button: click it to pick the colour
    if (!linkMode && button(swx - 2, swy - 2, sw + 4, sw + 4, "", rgba(0, 0, 0, 0), true, 10)) {
        if (plColorFor_ == bid) plColorFor_ = -1;
        else { plColorFor_ = bid; plTagBlock_ = plTagItem_ = -1; rgbToHsv(cr, plHue_, plSat_, plVal_); plHex_ = hexOf(cr); }
    }
    if (plColorFor_ == bid) { plPopX_ = swx; plPopY_ = swy + sw + 8; }
    const float xW = 24, chipW = 62, hashW = 24;
    const float titleX = r.x + 32, titleW = r.w - 32 - chipW - xW - hashW - 18;
    if (plEdit_ == bid) {
        gf::Block* m = gf::findBlock(g_, bid);
        if (m && textField(1000 + bid, titleX - 2, r.y + 4, titleW + 2, 24, m->title, "Title")) { plEdit_ = -1; focusField_ = -1; dirty_ = true; }
        if (m && !in_->down) dirty_ = true;
    } else {
        std::string shown = bp->title.empty() ? "Untitled" : bp->title;
        gx_->text(shown, titleX, r.y, titleW, kHdr, 13, onHdr, TF_VCENTER | TF_BOLD);
    }
    if (!linkMode && button(r.x + r.w - chipW - xW - hashW - 14, r.y + 6, hashW, 20, "#", hdrBtn, true, 11)) {
        if (plTagBlock_ == bid && plTagItem_ < 0) plTagBlock_ = -1;
        else { plTagBlock_ = bid; plTagItem_ = -1; plColorFor_ = -1; plTagBuf_.clear(); focusField_ = 3100; fieldClicked_ = true; }
    }
    if (plTagBlock_ == bid && plTagItem_ < 0) { plPopX_ = r.x + r.w - chipW - xW - hashW - 14; plPopY_ = r.y + kHdr + 4; }
    if (!linkMode && button(r.x + r.w - chipW - xW - 10, r.y + 6, chipW, 20, gf::blockKindName(bp->kind), hdrBtn, true, 10)) {
        if (gf::Block* m = gf::findBlock(g_, bid)) m->kind = static_cast<gf::BlockKind>((static_cast<int>(m->kind) + 1) % 3);
        dirty_ = true;
    }
    if (!linkMode && button(r.x + r.w - xW - 6, r.y + 6, xW, 20, "x", hdrBtn, true, 11)) {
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

    // the block's own tags, as chips under the header (click one to filter by it)
    float tagRow = 0;
    if (!bp->tags.empty()) {
        tagRow = kTagRow;
        float cx = r.x + 10;
        for (const std::string& tg : std::vector<std::string>(bp->tags)) {
            const float cw = gx_->textWidth(tg, 10, true) + 18;
            if (cx + cw > r.x + r.w - 8) break;
            bool clicked = false;
            cx += plChip(tg, cx, r.y + kHdr + 4, plTagFilter_ == tg, linkMode ? nullptr : &clicked);
            if (clicked) plTagFilter_ = plTagFilter_ == tg ? std::string() : tg;
        }
    }

    // items (real tasks)
    float y0 = r.y + kHdr + tagRow + kPad;
    const std::vector<int> items = bp->items;
    const bool filtering = !plTagFilter_.empty();
    for (size_t i = 0; i < items.size(); ++i) {
        const int tid = items[i];
        const gf::ItemState st = gf::plannerItemState(g_, tid, now_.day);
        const gf::Task* t = gf::findTask(g_, tid);
        const float ry = y0 + static_cast<float>(i) * kRow;
        if (!t) continue;
        const bool match = filtering && hasTag(t->tags, plTagFilter_);
        gx_->fillRect(r.x + 7, ry, r.w - 14, kRow - 4, rgba(255, 255, 255, st == gf::ItemState::Done ? 10 : 22), 8);
        const float cx = r.x + 13, cy = ry + (kRow - 4 - 16) / 2;
        gx_->fillRect(cx, cy, 16, 16, st == gf::ItemState::Done ? kGreen : rgba(14, 17, 26), 6);
        gx_->strokeRect(cx, cy, 16, 16, st == gf::ItemState::Done ? kGreen : col(cr), 1.5f, 6);
        if (st == gf::ItemState::Done) gx_->text("v", cx, cy, 16, 16, 11, rgba(255, 255, 255), TF_CENTER | TF_VCENTER | TF_BOLD);
        else if (!linkMode && button(cx - 2, cy - 2, 20, 20, "", rgba(0, 0, 0, 0), true, 10)) completeNow(tid);
        const float rightEdge = r.x + r.w - 14;
        const float xx = rightEdge - 18, sizeX = xx - 34, hashX = sizeX - 22;
        // tag chips sit just left of the # button; as many as fit while leaving room for the title
        float chipsW = 0;
        std::vector<std::string> shownTags;
        for (const std::string& tg : t->tags) {
            const float cw = gx_->textWidth(tg, 10, true) + 18;
            if (hashX - 4 - (chipsW + cw) < r.x + 36 + 70) break;
            chipsW += cw;
            shownTags.push_back(tg);
        }
        const float chipsX = hashX - 4 - chipsW;
        gx_->text(t->title, r.x + 36, ry, std::max(10.f, (shownTags.empty() ? hashX - 4 : chipsX - 4) - (r.x + 36)), kRow - 4, 12, st == gf::ItemState::Done ? kDim : kText, TF_VCENTER);
        float tx = chipsX;
        for (const std::string& tg : shownTags) {
            bool clicked = false;
            tx += plChip(tg, tx, ry + 3, plTagFilter_ == tg, linkMode ? nullptr : &clicked);
            if (clicked) plTagFilter_ = plTagFilter_ == tg ? std::string() : tg;
        }
        if (!linkMode && button(hashX, ry + 3, 18, 16, "#", rgba(0, 0, 0, 70), true, 9)) {
            if (plTagBlock_ == bid && plTagItem_ == tid) plTagBlock_ = plTagItem_ = -1;
            else { plTagBlock_ = bid; plTagItem_ = tid; plColorFor_ = -1; plTagBuf_.clear(); focusField_ = 3100; fieldClicked_ = true; }
        }
        if (plTagBlock_ == bid && plTagItem_ == tid) { plPopX_ = hashX; plPopY_ = ry + kRow; }
        const int ef = static_cast<int>(t->effort);
        if (!linkMode && st == gf::ItemState::Open && button(sizeX, ry + 3, 30, 16, kEffortName[ef], kEffortCol[ef], true, 9)) {
            if (gf::Task* m = gf::findTask(g_, tid)) m->effort = static_cast<gf::Effort>((ef + 1) % 4);
            dirty_ = true;
        } else if (st == gf::ItemState::Done) {
            gx_->fillRect(sizeX, ry + 3, 30, 16, rgba(255, 255, 255, 18), 8);
            gx_->text(kEffortName[ef], sizeX, ry + 3, 30, 16, 9, kDim, TF_CENTER | TF_VCENTER | TF_BOLD);
        }
        if (!linkMode && button(xx, ry + 3, 18, 16, "x", rgba(0, 0, 0, 70), true, 9)) {
            gf::plannerRemoveItem(g_, bid, tid, now_.day);
            dirty_ = true;
        }
        if (filtering) {   // matching items stand out, the rest fade
            if (match) gx_->strokeRect(r.x + 6, ry - 1, r.w - 12, kRow - 2, kAccent, 1.5f, 9);
            else gx_->fillRect(r.x + 7, ry, r.w - 14, kRow - 4, rgba(14, 18, 28, 150), 8);
        }
    }
    // add-item: a small + button that turns into a text box while you add
    const float ay = y0 + static_cast<float>(items.size()) * kRow;
    if (plAddOpen_ == bid) {
        std::string& buf = plAdd_[bid];
        if (!linkMode && textField(2000 + bid, r.x + 7, ay + 1, r.w - 14, 25, buf, "New item   (#tag to tag it, Enter to add)")) {
            std::string title = buf;
            while (!title.empty() && title.back() == ' ') title.pop_back();
            if (!title.empty() && gf::plannerAddItem(g_, bid, title, gf::Effort::M, now_) > 0) { buf.clear(); dirty_ = true; }
        }
    } else {
        const float bx = r.x + 9, by = ay + 3, bs = 22;
        const bool hv = !blocked_ && !linkMode && hover(bx, by, bs, bs);
        gx_->fillRect(bx, by, bs, bs, hv ? col(cr, 255) : rgba(255, 255, 255, 28), 8);
        gx_->text("+", bx, by - 1, bs, bs, 15, hv ? onHdr : rgba(235, 238, 245, 200), TF_CENTER | TF_VCENTER | TF_BOLD);
        if (hv && in_->pressed && !consumed_) { consumed_ = true; plAddOpen_ = bid; focusField_ = 2000 + bid; fieldClicked_ = true; }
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
    // While a tag filter is on, blocks with nothing that matches fade away.
    if (filtering && !plSubtreeMatches(bid)) gx_->fillRect(r.x, r.y, r.w, r.h, rgba(14, 18, 28, 175), kRadius);
}

// ---- popups ---------------------------------------------------------------------

void Ui::plColorPopup(const Rect& canvas) {
    if (plColorFor_ < 0) return;
    gf::Block* b = gf::findBlock(g_, plColorFor_);
    if (!b) { plColorFor_ = -1; return; }
    const float w = 248, h = 214;
    const float px = std::clamp(plPopX_ - 6, canvas.x + 4, std::max(canvas.x + 4, canvas.x + canvas.w - w - 4));
    const float py = std::clamp(plPopY_, canvas.y + 4, std::max(canvas.y + 4, canvas.y + canvas.h - h - 4));
    plPop_ = {px, py, w, h};
    gx_->fillRect(px + 3, py + 5, w, h, rgba(0, 0, 0, 90), 16);
    gx_->fillRect(px, py, w, h, rgba(28, 34, 50), 16);
    gx_->strokeRect(px, py, w, h, rgba(90, 104, 150), 1.5f, 16);
    gx_->text("Block color", px + 14, py + 6, w - 28, 22, 13, kText, TF_VCENTER | TF_BOLD);
    auto apply = [&](const RGB& c) { b->rgb = packRgb(c); plHex_ = hexOf(c); dirty_ = true; };
    for (int i = 0; i < 16; ++i) {
        const float sx = px + 14 + static_cast<float>(i % 8) * 28, sy = py + 32 + static_cast<float>(i / 8) * 28;
        const RGB& c = kSwatches[i];
        const bool cur = b->rgb == packRgb(c);
        gx_->fillRect(sx, sy, 24, 24, col(c), 8);
        if (cur) gx_->strokeRect(sx - 1.5f, sy - 1.5f, 27, 27, rgba(255, 255, 255), 2, 9);
        if (hover(sx, sy, 24, 24) && in_->pressed && !consumed_) { consumed_ = true; apply(c); rgbToHsv(c, plHue_, plSat_, plVal_); }
    }
    // three bars: hue, saturation and brightness, for any colour at all
    const float bx = px + 14, bw = w - 28, bh = 16;
    struct Bar { const char* name; float y; };
    const Bar bars[3] = {{"Hue", py + 92}, {"Saturation", py + 116}, {"Brightness", py + 140}};
    const int segs = 56;
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i < segs; ++i) {
            const float t = static_cast<float>(i) / (segs - 1);
            RGB c;
            if (k == 0) hsvToRgb(t * 359.f, std::max(plSat_, 0.5f), std::max(plVal_, 0.6f), c);
            else if (k == 1) hsvToRgb(plHue_, t, plVal_, c);
            else hsvToRgb(plHue_, plSat_, 0.15f + 0.85f * t, c);
            gx_->fillRect(bx + bw * static_cast<float>(i) / segs, bars[k].y, bw / segs + 1, bh, col(c));
        }
        gx_->strokeRect(bx, bars[k].y, bw, bh, rgba(0, 0, 0, 120), 1, 6);
        const float v = k == 0 ? plHue_ / 359.f : k == 1 ? plSat_ : (plVal_ - 0.15f) / 0.85f;
        const float mx = bx + std::clamp(v, 0.f, 1.f) * bw;
        gx_->fillRect(mx - 3, bars[k].y - 3, 6, bh + 6, rgba(255, 255, 255), 3);
        if (hover(bx, bars[k].y - 3, bw, bh + 6) && in_->pressed && !consumed_) { consumed_ = true; plBarDrag_ = k + 1; }
    }
    if (plBarDrag_ > 0) {
        if (!in_->down) plBarDrag_ = 0;
        else {
            const float t = std::clamp((in_->mx - bx) / bw, 0.f, 1.f);
            if (plBarDrag_ == 1) plHue_ = t * 359.f;
            else if (plBarDrag_ == 2) plSat_ = t;
            else plVal_ = 0.15f + 0.85f * t;
            RGB c;
            hsvToRgb(plHue_, plSat_, plVal_, c);
            apply(c);
        }
    }
    // exact value: type #RRGGBB (applied as soon as it is complete)
    textField(3000, px + 14, py + 170, 130, 28, plHex_, "#RRGGBB");
    RGB typed;
    if (focusField_ == 3000 && parseHex(plHex_, typed) && packRgb(typed) != b->rgb) { b->rgb = packRgb(typed); rgbToHsv(typed, plHue_, plSat_, plVal_); dirty_ = true; }
    else if (focusField_ != 3000 && plBarDrag_ == 0 && b->rgb >= 0) { RGB cur = blockRgb(*b); const std::string hx = hexOf(cur); if (plHex_ != hx) plHex_ = hx; }
    if (button(px + 152, py + 170, 82, 28, "Default", kBtn, true, 11)) { b->rgb = -1; plHex_ = hexOf(blockRgb(*b)); dirty_ = true; }
}

void Ui::plTagPopup(const Rect& canvas) {
    if (plTagBlock_ < 0) return;
    gf::Block* bl = gf::findBlock(g_, plTagBlock_);
    gf::Task* tk = plTagItem_ >= 0 ? gf::findTask(g_, plTagItem_) : nullptr;
    if (!bl || (plTagItem_ >= 0 && !tk)) { plTagBlock_ = plTagItem_ = -1; return; }
    std::vector<std::string>& tags = tk ? tk->tags : bl->tags;
    const std::string owner = tk ? tk->title : (bl->title.empty() ? "Untitled" : bl->title);
    std::vector<std::string> sugg;
    for (const std::string& s : gf::allTags(g_)) if (!hasTag(tags, s) && sugg.size() < 14) sugg.push_back(s);
    const float w = 290;
    auto rowsFor = [&](const std::vector<std::string>& v, bool withX) {   // how many wrapped rows the chips need
        int rows = v.empty() ? 0 : 1;
        float cx = 0;
        for (const auto& s : v) {
            const float cw = gx_->textWidth(s, 10, true) + 18 + (withX ? 12.f : 0.f);
            if (cx + cw > w - 28) { ++rows; cx = 0; }
            cx += cw;
        }
        return rows;
    };
    const float h = 40 + 30 + static_cast<float>(rowsFor(tags, true)) * 24 + (sugg.empty() ? 0.f : 22.f + static_cast<float>(rowsFor(sugg, false)) * 24) + 12;
    const float px = std::clamp(plPopX_ - w + 40, canvas.x + 4, std::max(canvas.x + 4, canvas.x + canvas.w - w - 4));
    const float py = std::clamp(plPopY_, canvas.y + 4, std::max(canvas.y + 4, canvas.y + canvas.h - h - 4));
    plPop_ = {px, py, w, h};
    gx_->fillRect(px + 3, py + 5, w, h, rgba(0, 0, 0, 90), 16);
    gx_->fillRect(px, py, w, h, rgba(28, 34, 50), 16);
    gx_->strokeRect(px, py, w, h, rgba(90, 104, 150), 1.5f, 16);
    gx_->text(std::string("Tags: ") + owner, px + 14, py + 6, w - 28, 22, 12, kText, TF_VCENTER | TF_BOLD);
    if (textField(3100, px + 14, py + 32, w - 28, 28, plTagBuf_, tags.size() >= 8 ? "8 tags is the limit" : "Type a tag and press Enter")) {
        if (gf::addTag(tags, plTagBuf_)) dirty_ = true;
        plTagBuf_.clear();
        focusField_ = 3100;
    }
    float cy = py + 70;
    std::string remove;
    float cx = px + 14;
    for (const std::string& s : tags) {
        const float cw = gx_->textWidth(s, 10, true) + 18 + 12;
        if (cx + cw > px + w - 14) { cx = px + 14; cy += 24; }
        bool clicked = false;
        cx += plChip(s, cx, cy, plTagFilter_ == s, &clicked, true);
        if (clicked) remove = s;
    }
    if (tags.empty()) gx_->text("No tags yet", px + 14, cy - 2, w - 28, 20, 11, kDim, TF_VCENTER);
    cy += 24;
    if (!remove.empty()) { gf::removeTag(tags, remove); dirty_ = true; }
    if (!sugg.empty()) {
        gx_->text("Already used elsewhere (click to add):", px + 14, cy, w - 28, 18, 10, kDim, TF_VCENTER);
        cy += 22;
        cx = px + 14;
        std::string add;
        for (const std::string& s : sugg) {
            const float cw = gx_->textWidth(s, 10, true) + 18;
            if (cx + cw > px + w - 14) { cx = px + 14; cy += 24; }
            bool clicked = false;
            cx += plChip(s, cx, cy, false, &clicked);
            if (clicked) add = s;
        }
        if (!add.empty() && gf::addTag(tags, add)) dirty_ = true;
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
    {   // tag filter: click a tag to dim everything without it, click it again to clear
        const std::vector<std::string> all = gf::allTags(g_);
        if (all.empty()) {
            gx_->text("Tip: write #tag in an item's name, or use the # buttons, to tag things.", tx, ty, std::max(0.f, b.x + b.w - tx), 30, 11, kDim, TF_VCENTER);
        } else {
            gx_->text("Filter:", tx, ty, 44, 30, 11, kDim, TF_VCENTER);
            float fx = tx + 46;
            for (const std::string& tg : all) {
                const float cw = gx_->textWidth(tg, 10, true) + 22;
                if (fx + cw > b.x + b.w) break;
                bool clicked = false;
                fx += plChip(tg, fx, ty + 7, plTagFilter_ == tg, &clicked);
                if (clicked) plTagFilter_ = plTagFilter_ == tg ? std::string() : tg;
            }
        }
    }
    if (!plTagFilter_.empty() && !hasTag(gf::allTags(g_), plTagFilter_)) plTagFilter_.clear();

    // canvas
    const Rect canvas{b.x, b.y + 40, b.w, b.h - 40};
    const bool popupOpen = plColorFor_ >= 0 || plTagBlock_ >= 0;
    const bool wasBlocked = blocked_;
    if (popupOpen) blocked_ = true;   // everything under an open popup ignores the mouse; clicking outside it closes it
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

    blocked_ = wasBlocked;
    plColorPopup(canvas);
    plTagPopup(canvas);
    if (popupOpen && in_->pressed && !consumed_ && !hover(plPop_.x, plPop_.y, plPop_.w, plPop_.h)) {
        plColorFor_ = -1;
        plTagBlock_ = plTagItem_ = -1;
        consumed_ = true;
    }
    if (plColorFor_ < 0 && plTagBlock_ < 0) plBarDrag_ = 0;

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
    if (plAddOpen_ >= 0 && focusField_ != 2000 + plAddOpen_ && !in_->pressed) plAddOpen_ = -1;
}

}  // namespace ui
