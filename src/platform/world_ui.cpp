// The overworld view of the adventure window: tile maps with a camera, keyboard and mouse movement, buildings you walk into, NPCs,
// wild creatures, trainers, gathering, fishing, expeditions, a journal and the dialogs for every building. The rules live in
// core/world.cpp, core/economy.cpp, core/expedition.cpp and core/quests.cpp; this file draws and turns input into those calls.
#include <windows.h>

#include <algorithm>
#include <cmath>

#include "ui.hpp"

using gfx::rgba;
using gfx::TF_BOLD;
using gfx::TF_CENTER;
using gfx::TF_RIGHT;
using gfx::TF_VCENTER;
using gfx::TF_WRAP;

namespace ui {
namespace {
const gfx::Color kText = rgba(235, 238, 245);
const gfx::Color kDim = rgba(150, 158, 176);
const gfx::Color kAccent = rgba(255, 196, 64);
const gfx::Color kGreen = rgba(70, 170, 100);
const gfx::Color kBlue = rgba(70, 120, 210);
const gfx::Color kRed = rgba(200, 72, 72);
const gfx::Color kBtn = rgba(58, 70, 104);

constexpr float kStepTime = 0.19f;  // seconds per tile

uint32_t hash2(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

struct Rgb { int r, g, b; };
gfx::Color c(const Rgb& v, int a = 255) { return rgba(v.r, v.g, v.b, a); }
}  // namespace

// ---- fights and runs started from the world -------------------------------------------------------

void Ui::worldFight(int entId) {
    if (battle_) { toast("Finish your current battle first."); return; }
    const gf::Entity* e = gf::worldEntity(entId);
    if (!e) return;
    std::string why;
    std::unique_ptr<gf::Battle> bt;
    const bool ok = e->kind == gf::EntKind::Trainer ? gf::startTrainerBattle(g_, entId, now_, bt, why) : gf::startWorldEncounter(g_, entId, now_, bt, why);
    if (!ok) { toast(why); return; }
    dungeon_ = gf::DungeonRun{};
    battle_ = std::move(bt);
    mode_ = e->kind == gf::EntKind::Trainer ? gf::BattleMode::Duel : gf::BattleMode::Wild;
    initBattleUi();
    worldFightEnt_ = entId;
    worldBattle_ = true;
    wDlg_ = WDlg::None;
    wPath_.clear();
    wPendingEnt_ = -1;
    dirty_ = true;
}

void Ui::worldStartTraining() {
    if (battle_) { toast("Finish your current battle first."); return; }
    std::string why;
    std::unique_ptr<gf::Battle> bt;
    if (!gf::startTrainingBattle(g_, now_, bt, why)) { toast(why); return; }
    dungeon_ = gf::DungeonRun{};
    battle_ = std::move(bt);
    mode_ = gf::BattleMode::Duel;
    initBattleUi();
    worldFightEnt_ = -2;
    worldBattle_ = true;
    wDlg_ = WDlg::None;
}

void Ui::worldEnterDungeon(int dungeonId) {
    if (battle_) { toast("Finish your current battle first."); return; }
    g_.lastDungeon = dungeonId;
    beginDungeon();
    if (battle_) { worldBattle_ = true; worldFightEnt_ = -1; wDlg_ = WDlg::None; wPath_.clear(); }
}

void Ui::worldStartSpecial(int kind) {
    if (battle_) { toast("Finish your current battle first."); return; }
    std::string why;
    std::unique_ptr<gf::Battle> bt;
    gf::DungeonRun run;
    if (!gf::startSpecialRun(g_, kind, now_, run, bt, why)) { toast(why); return; }
    dungeon_ = std::move(run);
    battle_ = std::move(bt);
    mode_ = gf::BattleMode::Duel;
    initBattleUi();
    worldFightEnt_ = -1;
    worldBattle_ = true;
    wDlg_ = WDlg::None;
    wPath_.clear();
    dirty_ = true;
}

void Ui::worldExpeditionFight() {
    if (battle_) { toast("Finish your current battle first."); return; }
    std::string why;
    std::unique_ptr<gf::Battle> bt;
    if (!gf::expeditionStartFight(g_, now_, bt, why)) { toast(why); return; }
    dungeon_ = gf::DungeonRun{};
    battle_ = std::move(bt);
    mode_ = gf::BattleMode::Duel;
    initBattleUi();
    worldFightEnt_ = -3;
    worldBattle_ = true;
    wDlg_ = WDlg::None;
    dirty_ = true;
}

// ---- using things on the map -------------------------------------------------------------------------

void Ui::worldInteract(int entId) {
    const gf::Entity* e = gf::worldEntity(entId);
    if (!e) return;
    wScroll_ = 0;
    wDlgEnt_ = entId;
    switch (e->kind) {
        case gf::EntKind::Npc:
            if (e->a == gf::NpcClerk) { wDlg_ = WDlg::Building; wDlgBuilding_ = e->b; wShopTab_ = 0; }
            else wDlg_ = WDlg::Talk;
            break;
        case gf::EntKind::Dungeon: wDlg_ = WDlg::Dungeon; break;
        case gf::EntKind::Gate: wDlg_ = g_.world.expedition.active && e->a == gf::GateExpedition ? WDlg::Expedition : g_.world.expedition.active && e->a == gf::GateStory && g_.world.expedition.story ? WDlg::Expedition : WDlg::Gate; break;
        case gf::EntKind::Node:
        case gf::EntKind::Fish: {
            const gf::Result r = gf::worldGather(g_, entId, now_);
            for (const auto& m : r.messages) toast(m);
            if (r.ok) dirty_ = true;
            break;
        }
        case gf::EntKind::Chest: {
            const gf::Result r = gf::worldOpenChest(g_, entId);
            for (const auto& m : r.messages) toast(m);
            if (r.ok) dirty_ = true;
            break;
        }
        case gf::EntKind::Creature:
        case gf::EntKind::Trainer: worldFight(entId); break;
        case gf::EntKind::Portal: break;
    }
}

// ---- quests ----------------------------------------------------------------------------------------------

void Ui::drawQuestRows(const Rect& r, const char* giver, bool journal) {
    gx_->pushClip(r.x, r.y, r.w, r.h);
    if (hover(r.x, r.y, r.w, r.h)) wScroll_ -= in_->wheel * 40;
    float y = r.y - wScroll_, total = 0;
    bool any = false;
    int claim = -1, accept = -1;
    for (const auto& q : gf::allQuests()) {
        if (giver && q.giver != giver) continue;
        const gf::QStatus st = gf::questStatus(g_, q.id);
        if (st == gf::QStatus::Locked || (journal && st == gf::QStatus::Available)) continue;
        any = true;
        const float h = 56.f + 16.f * static_cast<float>(q.obj.size()) + 22.f;
        gx_->fillRect(r.x, y, r.w - 10, h - 6, rgba(40, 48, 70), 10);
        gx_->text(q.name, r.x + 12, y + 4, r.w - 200, 22, 14, st == gf::QStatus::Claimed ? kDim : kText, TF_BOLD | TF_VCENTER);
        gx_->text(q.kind, r.x + 12, y + 4, r.w - 34, 22, 10, kAccent, TF_RIGHT | TF_VCENTER | TF_BOLD);
        gx_->text(q.story, r.x + 12, y + 26, r.w - 40, 30, 11, kDim, TF_WRAP);
        float oy = y + 56;
        for (size_t i = 0; i < q.obj.size(); ++i) {
            const int have = st == gf::QStatus::Available ? 0 : st == gf::QStatus::Claimed ? q.obj[i].count : gf::questProgress(g_, q.id, i);
            gx_->text("- " + q.obj[i].text + "   " + std::to_string(have) + "/" + std::to_string(q.obj[i].count), r.x + 16, oy, r.w - 200, 16, 11, have >= q.obj[i].count ? kGreen : kText);
            oy += 16;
        }
        std::string reward = std::to_string(q.coins) + " coins";
        if (q.charms) reward += ", " + std::to_string(q.charms) + " Catch Charm" + (q.charms > 1 ? "s" : "");
        if (q.eggs) reward += ", an Egg";
        if (q.item >= 0) reward += std::string(", ") + gf::itemInfo(q.item).name;
        gx_->text("Reward: " + reward, r.x + 16, oy + 2, r.w - 200, 16, 11, kAccent);
        const float bx = r.x + r.w - 130, by = y + h - 46;
        if (st == gf::QStatus::Available && button(bx, by, 110, 28, "Accept", kGreen, true, 12, true)) accept = q.id;
        else if (st == gf::QStatus::Accepted) gx_->text("In progress", bx, by, 110, 28, 12, kDim, TF_CENTER | TF_VCENTER);
        else if (st == gf::QStatus::Complete && button(bx, by, 110, 28, "Claim reward", kAccent, true, 12, true)) claim = q.id;
        else if (st == gf::QStatus::Claimed) gx_->text("Done", bx, by, 110, 28, 12, kGreen, TF_CENTER | TF_VCENTER | TF_BOLD);
        y += h;
        total += h;
    }
    if (!any) gx_->text("Nothing here right now. Come back after you have made some progress.", r.x, r.y + 6, r.w, 40, 12, kDim, TF_WRAP);
    wScroll_ = std::clamp(wScroll_, 0.f, std::max(0.f, total - r.h));
    gx_->popClip();
    if (accept >= 0) { const gf::Result res = gf::acceptQuest(g_, accept); for (const auto& m : res.messages) toast(m); dirty_ = true; }
    if (claim >= 0) { const gf::Result res = gf::claimQuest(g_, claim); for (const auto& m : res.messages) toast(m); dirty_ = true; }
}

// ---- the expedition screen -----------------------------------------------------------------------------------

void Ui::drawExpedition(const Rect& dlg) {
    gf::ExpeditionState& e = g_.world.expedition;
    if (!e.active) { wDlg_ = WDlg::None; return; }
    const auto rooms = gf::expeditionRooms(g_);
    int maxLayer = 0;
    for (const auto& r : rooms) maxLayer = std::max(maxLayer, r.layer);
    const float gx0 = dlg.x + 30, gw = dlg.w - 60, gy0 = dlg.y + 8, gh = 104;
    std::vector<int> perLayer(static_cast<size_t>(maxLayer + 1), 0), seen(static_cast<size_t>(maxLayer + 1), 0);
    for (const auto& r : rooms) perLayer[static_cast<size_t>(r.layer)]++;
    auto pos = [&](const gf::Room& r, float& px, float& py) {
        px = gx0 + (maxLayer > 0 ? gw * static_cast<float>(r.layer) / static_cast<float>(maxLayer) : 0.f);
        const int n = perLayer[static_cast<size_t>(r.layer)];
        const int i = r.id == 0 ? 0 : static_cast<int>(std::count_if(rooms.begin(), rooms.begin() + r.id, [&](const gf::Room& q) { return q.layer == r.layer; }));
        py = gy0 + gh * (static_cast<float>(i) + 0.5f) / static_cast<float>(std::max(1, n));
    };
    for (const auto& r : rooms)
        for (int nx : r.next) {
            float ax, ay, bx2, by2;
            pos(r, ax, ay); pos(rooms[static_cast<size_t>(nx)], bx2, by2);
            gx_->line(ax, ay, bx2, by2, e.visited.count(r.id) && e.visited.count(nx) ? kAccent : rgba(110, 120, 150, 160), 2.5f);
        }
    for (const auto& r : rooms) {
        float px, py;
        pos(r, px, py);
        Rgb col{120, 130, 160};
        switch (r.type) {
            case gf::RoomType::Battle: col = {200, 90, 80}; break;
            case gf::RoomType::Elite: col = {220, 60, 120}; break;
            case gf::RoomType::Puzzle: col = {120, 100, 220}; break;
            case gf::RoomType::Treasure: col = {232, 180, 50}; break;
            case gf::RoomType::Merchant: col = {70, 170, 130}; break;
            case gf::RoomType::Rest: col = {80, 170, 230}; break;
            case gf::RoomType::Boss: col = {150, 40, 60}; break;
            default: break;
        }
        const bool visible = e.visited.count(r.id) || (e.current >= 0 && std::count(rooms[static_cast<size_t>(e.current)].next.begin(), rooms[static_cast<size_t>(e.current)].next.end(), r.id));
        gx_->fillEllipse(px, py, 17, 17, visible ? c(col) : rgba(70, 76, 96));
        if (r.id == e.current) gx_->strokeRect(px - 21, py - 21, 42, 42, kAccent, 3, 21);
        if (e.cleared.count(r.id) && r.type != gf::RoomType::Entrance) gx_->text("v", px - 17, py - 17, 34, 34, 15, rgba(255, 255, 255), TF_CENTER | TF_VCENTER | TF_BOLD);
        gx_->text(visible ? gf::roomTypeName(r.type) : "?", px - 44, py + 18, 88, 14, 9, visible ? kText : kDim, TF_CENTER | TF_BOLD);
    }
    const float ay0 = dlg.y + gh + 26, aw = dlg.w;
    const gf::Room& cur = rooms[static_cast<size_t>(e.current)];
    float y = ay0;
    std::string hp;
    for (int p : e.hpPct) hp += std::to_string(p) + "%  ";
    gx_->text("Team health: " + hp + "     Loot so far: " + std::to_string(e.coins) + " coins, " + std::to_string(e.items.size()) + " item" + (e.items.size() == 1 ? "" : "s"), dlg.x, y, aw, 18, 11, kDim);
    y += 24;
    const bool done = e.cleared.count(cur.id) > 0;
    gx_->text(std::string("You are in: ") + gf::roomTypeName(cur.type), dlg.x, y, aw, 22, 14, kAccent, TF_BOLD);
    y += 26;
    if (cur.type == gf::RoomType::Battle || cur.type == gf::RoomType::Elite || cur.type == gf::RoomType::Boss) {
        if (!done) {
            gx_->text(cur.type == gf::RoomType::Boss ? "The guardian waits. Win to finish the expedition." : cur.type == gf::RoomType::Elite ? "A tough foe blocks the way, but it guards better loot." : "Enemies block the way forward.", dlg.x, y, aw, 20, 12, kText);
            if (button(dlg.x, y + 26, 150, 36, "Fight!", kRed, true, 14, true)) worldExpeditionFight();
            y += 70;
        } else if (cur.type == gf::RoomType::Boss) {
            gx_->text("The guardian is down!", dlg.x, y, aw, 20, 13, kGreen, TF_BOLD);
            if (button(dlg.x, y + 26, 220, 36, "Collect rewards and leave", kGreen, true, 14, true)) {
                const gf::Result r = gf::expeditionFinish(g_);
                for (const auto& m : r.messages) toast(m);
                dirty_ = true;
                return;
            }
            y += 70;
        }
    } else if (cur.type == gf::RoomType::Puzzle) {
        const gf::Puzzle p = gf::expeditionCurrentPuzzle(g_);
        gx_->text(done ? "The mechanism is spent." : p.question, dlg.x, y, aw, 36, 13, kText, TF_WRAP);
        if (!done) for (int i = 0; i < 3; ++i) if (button(dlg.x + static_cast<float>(i) * 196, y + 40, 188, 34, p.answers[i], kBtn, true, 12, true)) { const gf::Result r = gf::expeditionAnswer(g_, i); for (const auto& m : r.messages) toast(m); dirty_ = true; }
        y += 84;
    } else if (cur.type == gf::RoomType::Treasure) {
        gx_->text(done ? "The chest is empty." : "A chest sits in the middle of the room.", dlg.x, y, aw, 20, 12, kText);
        if (!done && button(dlg.x, y + 26, 160, 34, "Open the chest", kAccent, true, 13, true)) { const gf::Result r = gf::expeditionTreasure(g_); for (const auto& m : r.messages) toast(m); dirty_ = true; }
        y += 70;
    } else if (cur.type == gf::RoomType::Merchant) {
        gx_->text("A travelling merchant sells to you with your own coins (" + std::to_string(g_.coins) + ").", dlg.x, y, aw, 20, 12, kText);
        const auto stock = gf::expeditionMerchant(g_);
        for (size_t i = 0; i < stock.size(); ++i) {
            const bool sold = e.cleared.count(1000 + static_cast<int>(i)) > 0;
            const float bx = dlg.x + static_cast<float>(i) * 196;
            if (button(bx, y + 26, 188, 36, sold ? "Sold out" : std::string(gf::itemInfo(stock[i].id).name) + "  " + std::to_string(stock[i].price) + "c", kBtn, !sold && g_.coins >= stock[i].price, 11, true)) {
                const gf::Result r = gf::expeditionBuy(g_, i); for (const auto& m : r.messages) toast(m); dirty_ = true;
            }
        }
        y += 74;
    } else if (cur.type == gf::RoomType::Rest) {
        gx_->text(done ? "You are rested." : "A quiet corner. Your team can recover here.", dlg.x, y, aw, 20, 12, kText);
        if (!done && button(dlg.x, y + 26, 160, 34, "Rest", kGreen, true, 13, true)) { const gf::Result r = gf::expeditionRest(g_); for (const auto& m : r.messages) toast(m); dirty_ = true; }
        y += 70;
    } else {
        gx_->text("The way in. Choose where to go next.", dlg.x, y, aw, 20, 12, kText);
        y += 30;
    }
    // where next
    float bx = dlg.x;
    for (int nx : cur.next) {
        const gf::Room& nr = rooms[static_cast<size_t>(nx)];
        if (button(bx, y, 210, 34, std::string("Go on: ") + gf::roomTypeName(nr.type), kBlue, gf::expeditionCanMove(g_, nx), 12, true)) { const gf::Result r = gf::expeditionMove(g_, nx); for (const auto& m : r.messages) toast(m); }
        bx += 220;
    }
    if (button(dlg.x + dlg.w - 250, dlg.y + dlg.h - 44, 250, 32, "Leave (keep items, half the coins)", rgba(110, 80, 50), true, 11, true)) {
        const gf::Result r = gf::expeditionLeave(g_);
        for (const auto& m : r.messages) toast(m);
        wDlg_ = WDlg::None;
        dirty_ = true;
    }
}

// ---- the dialogs --------------------------------------------------------------------------------------------

void Ui::drawWorldDialog(const Rect& area) {
    const gf::Entity* ent = gf::worldEntity(wDlgEnt_);
    const float dw = std::min(720.f, area.w - 30), dh = std::min(500.f, area.h - 20);
    const float dx = area.x + (area.w - dw) / 2, dy = area.y + (area.h - dh) / 2;
    gx_->fillRect(area.x, area.y, area.w, area.h, rgba(0, 0, 0, 140), 12);
    gx_->fillRect(dx + 3, dy + 5, dw, dh, rgba(0, 0, 0, 90), 18);
    gx_->fillRect(dx, dy, dw, dh, rgba(28, 34, 50), 18);
    gx_->strokeRect(dx, dy, dw, dh, rgba(90, 104, 150), 1.5f, 18);
    std::string title = ent ? ent->name : "Journal";
    if (wDlg_ == WDlg::Building) title = gf::buildingName(wDlgBuilding_);
    if (wDlg_ == WDlg::Journal) title = "Journal";
    if (wDlg_ == WDlg::Expedition) title = g_.world.expedition.story ? "Sunken Archive" : "Expedition";
    gx_->text(title, dx + 18, dy + 10, dw - 80, 28, 18, kAccent, TF_BOLD | TF_VCENTER);
    if (button(dx + dw - 46, dy + 10, 30, 28, "x", rgba(120, 50, 50), true, 13, true) || (in_->escape && focusField_ < 0)) { wDlg_ = WDlg::None; wScroll_ = 0; return; }
    const Rect body{dx + 18, dy + 52, dw - 36, dh - 70};
    if (wDlg_ == WDlg::Expedition) { drawExpedition(body); return; }
    const gf::Entity* e = ent;
    const long long nowAbs = now_.abs();
    (void)nowAbs;

    // a scrolling list of rows, shared by the shop, crafting, market, museum, farm ...
    Rect list{};
    float ly = 0, ltotal = 0;
    auto beginList = [&](const Rect& r) {
        list = r; ltotal = 0;
        gx_->pushClip(r.x, r.y, r.w, r.h);
        if (hover(r.x, r.y, r.w, r.h)) wScroll_ -= in_->wheel * 40;
        ly = r.y - wScroll_;
    };
    auto endList = [&]() {
        wScroll_ = std::clamp(wScroll_, 0.f, std::max(0.f, ltotal - list.h));
        gx_->popClip();
    };
    auto row = [&](const std::string& name, const std::string& desc, const std::string& right, const char* label, bool enabled) -> bool {
        gx_->fillRect(list.x, ly, list.w - 10, 46, rgba(40, 48, 70), 10);
        gx_->text(name, list.x + 12, ly + 3, list.w - 250, 22, 13, kText, TF_BOLD | TF_VCENTER);
        gx_->text(desc, list.x + 12, ly + 24, list.w - 250, 18, 10, kDim, TF_VCENTER);
        gx_->text(right, list.x + list.w - 250, ly, 120, 46, 12, kAccent, TF_RIGHT | TF_VCENTER | TF_BOLD);
        const bool clicked = *label ? button(list.x + list.w - 120, ly + 8, 100, 30, label, kGreen, enabled, 12, true) : false;
        ly += 52;
        ltotal += 52;
        return clicked;
    };
    auto say = [&](const gf::Result& r) { for (const auto& m : r.messages) toast(m); dirty_ = true; };

    if (wDlg_ == WDlg::Building) {
        switch (wDlgBuilding_) {
            case gf::BStore: {
                if (button(body.x, body.y, 110, 28, "Buy", wShopTab_ == 0 ? kBlue : kBtn, true, 12, true)) { wShopTab_ = 0; wScroll_ = 0; }
                if (button(body.x + 116, body.y, 110, 28, "Sell", wShopTab_ == 1 ? kBlue : kBtn, true, 12, true)) { wShopTab_ = 1; wScroll_ = 0; }
                const int disc = gf::reputationDiscountPct(g_);
                gx_->text("Coins: " + std::to_string(g_.coins) + (disc ? "     Your reputation earns " + std::to_string(disc) + "% off" : ""), body.x, body.y, body.w, 28, 12, kAccent, TF_RIGHT | TF_VCENTER | TF_BOLD);
                beginList({body.x, body.y + 38, body.w, body.h - 38});
                if (wShopTab_ == 0) {
                    const auto& offers = gf::shopOffers();
                    for (size_t i = 0; i < offers.size(); ++i) {
                        const auto& o = offers[i];
                        const std::string desc = o.kind == 0 ? "Befriend a wild friend in battle (use it from the battle screen)." : o.kind == 1 ? "Hatches after 5 completed tasks." : gf::itemInfo(o.id).desc;
                        const int price = gf::shopPrice(g_, o);
                        if (row(gf::shopOfferName(o), desc, std::to_string(price) + " coins", "Buy", g_.coins >= price)) { say(gf::shopBuy(g_, i)); break; }
                    }
                } else {
                    bool any = false;
                    for (int m = 0; m < gf::kMaterialCount; ++m) {
                        const int n = g_.materials[static_cast<size_t>(m)];
                        if (n <= 0) continue;
                        any = true;
                        if (row(std::string(gf::materialName(m)) + "  x" + std::to_string(n), "Sells all of it.", std::to_string(n * gf::materialSellPrice(m)) + " coins", "Sell all", true)) { say(gf::shopSellMaterial(g_, m)); break; }
                    }
                    for (int it = 0; it < gf::ItCount; ++it) {
                        const int n = g_.bag[static_cast<size_t>(it)];
                        if (n <= 0) continue;
                        any = true;
                        if (row(std::string(gf::itemInfo(it).name) + "  x" + std::to_string(n), gf::itemInfo(it).desc, std::to_string(gf::itemSellPrice(it)) + " coins", "Sell one", true)) { say(gf::shopSellItem(g_, it)); break; }
                    }
                    if (!any) gx_->text("You have nothing to sell. Gather herbs, timber, ore and fish out in the wild, or find items in dungeons.", list.x, list.y + 6, list.w, 40, 12, kDim, TF_WRAP);
                }
                endList();
                break;
            }
            case gf::BCentre: {
                gx_->text("Your friends are fully healed after every battle, so there is nothing to mend. Arrange your team here: the first friend is the lead, and the first three start battles.", body.x, body.y, body.w, 44, 12, kDim, TF_WRAP);
                beginList({body.x, body.y + 52, body.w, body.h - 52});
                int swapUp = -1, swapDown = -1, toggle = -1;
                for (size_t i = 0; i < g_.friends.size(); ++i) {
                    const gf::Friend& f = g_.friends[i];
                    const auto it = std::find(g_.party.begin(), g_.party.end(), f.id);
                    const int pi = it == g_.party.end() ? -1 : static_cast<int>(it - g_.party.begin());
                    gx_->fillRect(list.x, ly, list.w - 10, 40, rgba(40, 48, 70), 10);
                    gx_->sprite(gfx::SpriteKind::Species, f.species, 0, false, list.x + 6, ly + 4, 32);
                    gx_->text(gf::species(f.species).name + "   Lv " + std::to_string(f.level), list.x + 46, ly, 230, 40, 13, kText, TF_BOLD | TF_VCENTER);
                    gx_->text(pi >= 0 ? "Party #" + std::to_string(pi + 1) + (pi == 0 ? " (lead)" : "") : "Box", list.x + 280, ly, 110, 40, 12, pi >= 0 ? kGreen : kDim, TF_VCENTER);
                    if (button(list.x + list.w - 190, ly + 6, 70, 28, pi >= 0 ? "To box" : "To party", kBtn, true, 11, true)) toggle = static_cast<int>(i);
                    if (button(list.x + list.w - 114, ly + 6, 40, 28, "<", kBtn, pi > 0, 13, true)) swapUp = pi;
                    if (button(list.x + list.w - 70, ly + 6, 40, 28, ">", kBtn, pi >= 0 && pi + 1 < static_cast<int>(g_.party.size()), 13, true)) swapDown = pi;
                    ly += 46; ltotal += 46;
                }
                endList();
                if (toggle >= 0) {
                    const gf::Friend& f = g_.friends[static_cast<size_t>(toggle)];
                    say(gf::setPartyMember(g_, f.id, std::find(g_.party.begin(), g_.party.end(), f.id) == g_.party.end()));
                }
                if (swapUp > 0 && swapUp < static_cast<int>(g_.party.size())) { std::swap(g_.party[static_cast<size_t>(swapUp)], g_.party[static_cast<size_t>(swapUp - 1)]); dirty_ = true; }
                if (swapDown >= 0 && swapDown + 1 < static_cast<int>(g_.party.size())) { std::swap(g_.party[static_cast<size_t>(swapDown)], g_.party[static_cast<size_t>(swapDown + 1)]); dirty_ = true; }
                break;
            }
            case gf::BTraining:
                gx_->text("Practice battles are free: no Energy, and no rewards. They are just for trying out moves and team orders.", body.x, body.y, body.w, 44, 12, kDim, TF_WRAP);
                if (button(body.x, body.y + 56, 220, 40, "Start a practice battle", kRed, true, 13, true)) worldStartTraining();
                break;
            case gf::BGuild: {
                if (button(body.x, body.y, 110, 28, "Quests", wShopTab_ == 0 ? kBlue : kBtn, true, 12, true)) { wShopTab_ = 0; wScroll_ = 0; }
                if (button(body.x + 116, body.y, 110, 28, "Town", wShopTab_ == 1 ? kBlue : kBtn, true, 12, true)) { wShopTab_ = 1; wScroll_ = 0; }
                if (wShopTab_ == 0) {
                    gx_->text("Quests count from the moment you accept them, and they never expire.", body.x + 240, body.y, body.w - 240, 28, 11, kDim, TF_VCENTER);
                    drawQuestRows({body.x, body.y + 36, body.w, body.h - 36}, "Guild clerk");
                } else {
                    const int tier = gf::townTier(g_);
                    static const char* names[4] = {"", "Settlement", "Prosperous town", "Regional hub"};
                    gx_->text(std::string("Home Town is a ") + names[tier] + ". Donated so far: " + std::to_string(g_.world.townFund) + " coins.", body.x, body.y + 40, body.w, 24, 14, kText, TF_BOLD);
                    const std::string goal = gf::townTierGoal(g_);
                    gx_->text(goal.empty() ? "The town is fully grown. Thank you!" : "Next: " + goal, body.x, body.y + 70, body.w, 44, 12, kDim, TF_WRAP);
                    gx_->text("Tier 2 builds the Blacksmith, Apothecary and Market. Tier 3 builds the Laboratory, Arena, Farm and Bank. Nothing is ever taken away if you stop.", body.x, body.y + 118, body.w, 44, 12, kDim, TF_WRAP);
                    const int amounts[3] = {50, 100, 250};
                    for (int i = 0; i < 3; ++i) if (button(body.x + static_cast<float>(i) * 150, body.y + 180, 140, 36, "Donate " + std::to_string(amounts[i]), kGreen, g_.coins >= amounts[i], 13, true)) say(gf::townDonate(g_, amounts[i]));
                    gx_->text("Reputation: " + std::to_string(g_.world.reputation) + "  (50 earns 5% off in shops, 150 earns 10%). Earn it from quests, trainers, alpha creatures and donations.", body.x, body.y + 232, body.w, 40, 12, kText, TF_WRAP);
                }
                break;
            }
            case gf::BHome: {
                gx_->text("Friends in your dex: " + std::to_string(g_.dexOwned.size()) + " / " + std::to_string(gf::kSpeciesCount), body.x, body.y, body.w, 24, 14, kText, TF_BOLD);
                gx_->text("Tasks finished: " + std::to_string(g_.totalTasksDone) + "     Streak: " + std::to_string(g_.globalStreak) + " days     Battles won: " + std::to_string(g_.battlesWon) + "     Dungeons cleared: " + std::to_string(g_.dungeonsCleared),
                          body.x, body.y + 30, body.w, 44, 12, kDim, TF_WRAP);
                std::string mats;
                for (int m = 0; m < gf::kMaterialCount; ++m) mats += std::string(gf::materialName(m)) + " " + std::to_string(g_.materials[static_cast<size_t>(m)]) + "    ";
                gx_->text("Materials: " + mats, body.x, body.y + 80, body.w, 24, 12, kText);
                std::string items;
                for (int it = 0; it < gf::ItCount; ++it) if (g_.bag[static_cast<size_t>(it)] > 0) items += std::string(gf::itemInfo(it).name) + " x" + std::to_string(g_.bag[static_cast<size_t>(it)]) + "   ";
                gx_->text("Items in your bag: " + (items.empty() ? std::string("none") : items), body.x, body.y + 108, body.w, 60, 12, kText, TF_WRAP);
                gx_->text("Reputation " + std::to_string(g_.world.reputation) + "     Endless Tower record: floor " + std::to_string(g_.world.bestEndless) + "     Town tier " + std::to_string(gf::townTier(g_)) + "     Bank: " + std::to_string(g_.world.bank) + " coins",
                          body.x, body.y + 176, body.w, 40, 12, kAccent, TF_WRAP);
                gx_->text("Give items to friends in the Friends tab of the strip. Your companions are always happy to see you home.", body.x, body.y + 222, body.w, 40, 11, kDim, TF_WRAP);
                break;
            }
            case gf::BSmith:
            case gf::BApothecary: {
                gx_->text(wDlgBuilding_ == gf::BSmith ? "Craft held items from what you gather. Crafting never pays better than just selling the materials." : "Brews and trinkets from herbs, timber and fish.", body.x, body.y, body.w, 34, 12, kDim, TF_WRAP);
                gx_->text("Herb " + std::to_string(g_.materials[0]) + "   Timber " + std::to_string(g_.materials[1]) + "   Ore " + std::to_string(g_.materials[2]) + "   Fish " + std::to_string(g_.materials[3]) + "   Coins " + std::to_string(g_.coins), body.x, body.y + 34, body.w, 20, 11, kAccent, TF_BOLD);
                beginList({body.x, body.y + 60, body.w, body.h - 60});
                const auto& rs = gf::recipes();
                for (size_t i = 0; i < rs.size(); ++i) {
                    const gf::Recipe& r = rs[i];
                    if (r.building != wDlgBuilding_) continue;
                    std::string cost;
                    auto add = [&](int n, const char* nm) { if (n > 0) cost += std::to_string(n) + " " + nm + "  "; };
                    add(r.herb, "Herb"); add(r.wood, "Timber"); add(r.ore, "Ore"); add(r.fish, "Fish");
                    if (r.coins) cost += std::to_string(r.coins) + " coins";
                    const bool can = g_.materials[0] >= r.herb && g_.materials[1] >= r.wood && g_.materials[2] >= r.ore && g_.materials[3] >= r.fish && g_.coins >= r.coins;
                    const std::string desc = r.output >= 0 ? std::string(gf::itemInfo(r.output).desc) : r.output == -1 ? "Befriend a wild friend in battle." : "Hatches after 5 completed tasks.";
                    if (row(gf::recipeName(r), desc + "   Needs: " + cost, "", can ? "Craft" : "Craft", can)) { say(gf::craft(g_, i)); break; }
                }
                endList();
                break;
            }
            case gf::BMarket: {
                if (button(body.x, body.y, 110, 28, "Goods", wShopTab_ == 0 ? kBlue : kBtn, true, 12, true)) { wShopTab_ = 0; wScroll_ = 0; }
                if (button(body.x + 116, body.y, 130, 28, "Treasure maps", wShopTab_ == 1 ? kBlue : kBtn, true, 12, true)) { wShopTab_ = 1; wScroll_ = 0; }
                gx_->text("Rumour: " + gf::marketRumour(now_.day), body.x + 256, body.y, body.w - 256, 28, 10, kDim, TF_VCENTER | TF_WRAP);
                beginList({body.x, body.y + 38, body.w, body.h - 38});
                if (wShopTab_ == 0) {
                    const auto stock = gf::marketStock(g_, now_.day);
                    for (size_t i = 0; i < stock.size(); ++i) {
                        const int price = std::max(1, stock[i].price * (100 - gf::reputationDiscountPct(g_)) / 100);
                        if (row(gf::shopOfferName(stock[i]), std::string(gf::itemInfo(stock[i].id).desc) + "   (today only)", std::to_string(price) + " coins", "Buy", g_.coins >= price)) { say(gf::marketBuy(g_, i, now_.day)); break; }
                    }
                } else {
                    for (int m = 1; m < gf::kOutdoorMaps; ++m) {
                        const bool own = g_.world.flags.count(100 + m) > 0;
                        if (row(std::string("Treasure map: ") + gf::worldMap(m).name, own ? "Something is buried there. Look for a glint on the map." : "Reveals buried treasure in that region.", std::to_string(gf::treasureMapPrice()) + " coins", own ? "Owned" : "Buy", !own && g_.coins >= gf::treasureMapPrice())) { say(gf::buyTreasureMap(g_, m)); break; }
                    }
                }
                endList();
                break;
            }
            case gf::BLab: {
                gx_->text("The museum rewards a growing collection. You have " + std::to_string(g_.dexOwned.size()) + " friends in your dex.", body.x, body.y, body.w, 24, 12, kDim);
                beginList({body.x, body.y + 30, body.w, body.h - 30});
                const auto& ms = gf::museumMilestones();
                for (size_t i = 0; i < ms.size(); ++i) {
                    const bool claimed = g_.world.museumClaimed.count(static_cast<int>(i)) > 0;
                    std::string rw = std::to_string(ms[i].coins) + " coins";
                    if (ms[i].eggs) rw += ", " + std::to_string(ms[i].eggs) + " Egg" + (ms[i].eggs > 1 ? "s" : "");
                    if (ms[i].item >= 0) rw += std::string(", ") + gf::itemInfo(ms[i].item).name;
                    const bool can = !claimed && static_cast<int>(g_.dexOwned.size()) >= ms[i].owned;
                    if (row("Collect " + std::to_string(ms[i].owned) + " friends", "Reward: " + rw, claimed ? "Done" : "", claimed ? "" : "Claim", can)) { say(gf::museumClaim(g_, i)); break; }
                }
                endList();
                break;
            }
            case gf::BArena:
                gx_->text("A three-round tournament against strong teams. HP carries from round to round, and winning pays coins, reputation and a prize. It costs 3 Energy (you have " + std::to_string(g_.energy) + ").", body.x, body.y, body.w, 60, 12, kDim, TF_WRAP);
                if (button(body.x, body.y + 70, 220, 40, "Enter the tournament", kRed, g_.energy >= 3, 14, true)) worldStartSpecial(2);
                break;
            case gf::BFarm: {
                gx_->text("Plant a herb and it grows while you work. A plot is ready after four hours and gives 3 herbs and 1 timber.", body.x, body.y, body.w, 34, 12, kDim, TF_WRAP);
                beginList({body.x, body.y + 40, body.w, body.h - 40});
                for (int p = 0; p < gf::kFarmPlots; ++p) {
                    const long long ready = g_.world.farmReady[p];
                    std::string state = ready == 0 ? "Empty" : now_.abs() >= ready ? "Ready to harvest" : "Growing: " + std::to_string((ready - now_.abs() + 59) / 60) + " h left";
                    const bool canAct = ready == 0 ? g_.materials[gf::MatHerb] >= 1 : now_.abs() >= ready;
                    if (row("Plot " + std::to_string(p + 1), state, "", ready == 0 ? "Plant (1 herb)" : "Harvest", canAct)) { say(ready == 0 ? gf::farmPlant(g_, p, now_) : gf::farmHarvest(g_, p, now_)); break; }
                }
                endList();
                break;
            }
            case gf::BBank: {
                gf::bankSettle(g_, now_.day);
                gx_->text("Savings: " + std::to_string(g_.world.bank) + " coins     In your pocket: " + std::to_string(g_.coins), body.x, body.y, body.w, 26, 15, kAccent, TF_BOLD);
                gx_->text("The bank pays 1% a day, at most 20 coins a day, for up to three days at a time.", body.x, body.y + 30, body.w, 24, 12, kDim);
                const int amts[3] = {50, 200, 1000};
                for (int i = 0; i < 3; ++i) {
                    if (button(body.x + static_cast<float>(i) * 170, body.y + 70, 160, 34, "Deposit " + std::to_string(amts[i]), kGreen, g_.coins >= amts[i], 12, true)) say(gf::bankDeposit(g_, amts[i], now_.day));
                    if (button(body.x + static_cast<float>(i) * 170, body.y + 112, 160, 34, "Withdraw " + std::to_string(amts[i]), kBtn, g_.world.bank >= amts[i], 12, true)) say(gf::bankWithdraw(g_, amts[i], now_.day));
                }
                if (button(body.x, body.y + 160, 160, 34, "Withdraw all", kBtn, g_.world.bank > 0, 12, true)) say(gf::bankWithdraw(g_, g_.world.bank, now_.day));
                break;
            }
            default: break;
        }
    } else if (wDlg_ == WDlg::Talk && e) {
        if (e->a == gf::NpcElder) {
            gx_->text("\"Welcome, friend. Out here the world rewards a team that works hard back home. Every task you finish makes your friends stronger, and the wild is yours to explore.\"", body.x, body.y, body.w, 50, 12, kText, TF_WRAP);
            drawQuestRows({body.x, body.y + 56, body.w, body.h - 56}, "Elder Moss");
        } else if (e->a == gf::NpcRanger) {
            gx_->text("\"Wild friends turn up again about twenty minutes after you beat or befriend one, herbs, timber and ore regrow after half an hour, and alpha creatures take a day. Some only come out at night, or only when it rains. "
                      "Friends with a strong hit can smash loose rocks, and ones that slip through water can cross the fords. Dungeons are the doorways you can see: each shows its Energy cost before you go in.\"", body.x, body.y, body.w, 150, 13, kText, TF_WRAP);
        } else {
            gx_->text("\"Rumour has it: " + gf::marketRumour(now_.day) + "\"", body.x, body.y, body.w, 90, 13, kText, TF_WRAP);
        }
    } else if (wDlg_ == WDlg::Dungeon && e) {
        const gf::DungeonDef& d = gf::dungeon(e->a);
        const bool unlocked = gf::dungeonUnlocked(g_, e->a);
        gx_->text(d.desc, body.x, body.y, body.w, 40, 13, kText, TF_WRAP);
        gx_->text(std::to_string(d.floors) + " floors, ending with a guardian. Foes around level +" + std::to_string(d.levelBonus) + ". Items and coins on every floor.", body.x, body.y + 46, body.w, 40, 12, kDim, TF_WRAP);
        gx_->text("Cost: " + std::to_string(d.energy) + " Energy (you have " + std::to_string(g_.energy) + ")", body.x, body.y + 96, body.w, 24, 14, g_.energy >= d.energy ? kAccent : rgba(230, 140, 140), TF_BOLD);
        if (!unlocked) gx_->text("Locked: win " + std::to_string(d.unlockWins) + " battles first (you have " + std::to_string(g_.battlesWon) + ").", body.x, body.y + 124, body.w, 24, 12, rgba(230, 140, 140));
        if (button(body.x, body.y + 160, 180, 40, "Enter the dungeon", kRed, unlocked && g_.energy >= d.energy, 14, true)) worldEnterDungeon(e->a);
        if (button(body.x + 190, body.y + 160, 120, 40, "Not now", kBtn, true, 13, true)) wDlg_ = WDlg::None;
    } else if (wDlg_ == WDlg::Gate && e) {
        if (e->a == gf::GateEndless) {
            gx_->text("A tower of endless floors. Each floor is harder than the last, HP carries over, coins on every floor and a milestone item every fifth. Leave whenever you like (half the coins), or fall trying.", body.x, body.y, body.w, 70, 12, kText, TF_WRAP);
            gx_->text("Your record: floor " + std::to_string(g_.world.bestEndless) + ".   Cost: 3 Energy (you have " + std::to_string(g_.energy) + ")", body.x, body.y + 80, body.w, 24, 14, kAccent, TF_BOLD);
            if (button(body.x, body.y + 120, 200, 40, "Climb the tower", kRed, g_.energy >= 3, 14, true)) worldStartSpecial(1);
        } else if (e->a == gf::GateStory) {
            gx_->text("The Sunken Archive: a handcrafted dungeon with a fight, a puzzle, a treasure room, a tough guardian, a rest site and a final boss. Clearing it for the first time breaks the Archive's seal for good, with a permanent reward.", body.x, body.y, body.w, 70, 12, kText, TF_WRAP);
            gx_->text(std::string(g_.world.flags.count(200) ? "You have already broken the seal; it can still be run for loot." : "The seal is unbroken.") + "   Cost: 3 Energy (you have " + std::to_string(g_.energy) + ")", body.x, body.y + 80, body.w, 40, 13, kAccent, TF_BOLD | TF_WRAP);
            if (button(body.x, body.y + 130, 220, 40, "Enter the Archive", kRed, g_.energy >= 3, 14, true)) { const gf::Result r = gf::expeditionStart(g_, true, now_); say(r); if (r.ok) wDlg_ = WDlg::Expedition; }
        } else {
            gx_->text("An expedition through a fresh, seeded set of rooms: fights, a puzzle, treasure or a merchant or an elite foe, a rest site, then a boss. Choose your route. Your progress is saved, so you can stop and come back.", body.x, body.y, body.w, 70, 12, kText, TF_WRAP);
            gx_->text("Cost: 4 Energy (you have " + std::to_string(g_.energy) + "). If your team is beaten you keep the items and half the coins.", body.x, body.y + 80, body.w, 40, 13, kAccent, TF_BOLD | TF_WRAP);
            if (button(body.x, body.y + 130, 220, 40, "Set out", kRed, g_.energy >= 4, 14, true)) { const gf::Result r = gf::expeditionStart(g_, false, now_); say(r); if (r.ok) wDlg_ = WDlg::Expedition; }
        }
    } else if (wDlg_ == WDlg::Journal) {
        gx_->text("Quests you have accepted or finished, and where you have been.", body.x, body.y, body.w, 22, 12, kDim, TF_VCENTER);
        if (g_.world.expedition.active && button(body.x + body.w - 200, body.y, 200, 24, "Resume the expedition", kBlue, true, 11, true)) { wDlg_ = WDlg::Expedition; return; }
        drawQuestRows({body.x, body.y + 28, body.w, body.h - 28 - 48}, nullptr, true);
        std::string places = "Discovered: ";
        for (int m : g_.world.visited) if (m < gf::kOutdoorMaps) places += gf::worldMap(m).name + "   ";
        gx_->text(places, body.x, body.y + body.h - 40, body.w, 40, 11, kDim, TF_WRAP);
    }
}

// ---- the map ---------------------------------------------------------------------------------------------------

void Ui::drawOverworld(const Rect& b) {
    advAnimating_ = true;
    const long long nowAbs = now_.abs();
    const bool calm = g_.settings.calmWorld;
    const float k = g_.settings.largeWorld ? 1.5f : 1.f, tile = 48.f * k;
    if (!battle_) {
        worldBattle_ = false;
        worldFightEnt_ = -1;
        if (wReturnToExp_) { wReturnToExp_ = false; if (g_.world.expedition.active) wDlg_ = WDlg::Expedition; }
    }

    // A battle takes over the view. It needs the same room as in the strip's panel.
    if (battle_ && worldBattle_) {
        const float bw = 968, bh = 450;
        advNeedW_ = bw + 40;
        advNeedH_ = bh + 120;
        const Rect br{b.x + std::max(0.f, (b.w - bw) / 2), b.y + std::max(0.f, (b.h - bh) / 2), bw, bh};
        inAdv_ = true;
        drawBattle(br);
        inAdv_ = false;
        if (!battle_) { worldBattle_ = false; worldFightEnt_ = -1; }
        return;
    }
    if (battle_ && !worldBattle_) {
        gx_->text("A battle is in progress in the strip's Battle tab. Finish it first.", b.x, b.y + b.h / 2 - 20, b.w, 40, 15, kDim, TF_CENTER | TF_VCENTER);
        return;
    }

    if (!wInit_ || g_.world.x < 0) {   // first time here, or the saved position needs checking
        gf::worldPlace(g_, g_.world.map, g_.world.x, g_.world.y, now_);
        wInit_ = true;
        wLastMap_ = -1;
        dirty_ = true;
    }
    const gf::MapDef& md = gf::worldMap(g_.world.map);
    if (wLastMap_ != g_.world.map) { wLastMap_ = g_.world.map; wBannerT_ = 2.5f; wPath_.clear(); wPendingEnt_ = -1; wPendX_ = -1; wMoving_ = false; wTrail_.clear(); }
    wBannerT_ = std::max(0.f, wBannerT_ - dt_);
    wHintT_ = std::max(0.f, wHintT_ - dt_);

    const bool dialog = wDlg_ != WDlg::None;
    if (in_->journal && !dialog) { wDlg_ = WDlg::Journal; wScroll_ = 0; wDlgEnt_ = -1; }
    auto hint = [&](const std::string& m) { if (wHintT_ <= 0) { toast(m); wHintT_ = 3.f; } };

    // ---- movement ----
    auto step = [&](int nx, int ny) {
        wFromX_ = g_.world.x; wFromY_ = g_.world.y; wToX_ = nx; wToY_ = ny;
        wDirX_ = nx - g_.world.x; wDirY_ = ny - g_.world.y;
        if (wDirX_ != 0) wFace_ = wDirX_;
        wMoving_ = true;
        wMoveT_ = 0;
    };
    // Tries to walk onto a tile; smashes a rock or explains a closed way instead when that is what is in the road.
    auto tryStep = [&](int nx, int ny) -> bool {
        const gf::Tile t = gf::worldTile(g_, g_.world.map, nx, ny);
        if (t == gf::Tile::Rock) {
            if (gf::worldBreakRock(g_, g_.world.map, nx, ny)) { toast("You smash the rock!"); dirty_ = true; }
            else hint("A loose rock. A friend with a strong hit (Heavy Hitter, Brawn Power, Reckless or Guts) could smash it.");
            return false;
        }
        if (t == gf::Tile::Ford && !gf::partyCan(g_, gf::FieldSwim)) { hint("Deep water. A friend that slips through water (Slippery, Dew Skin, Regenerator or Wound Heal) could lead you across."); return false; }
        if (!gf::worldWalkable(g_, g_.world.map, nx, ny, nowAbs)) return false;
        if (const gf::Entity* pe = gf::worldEntityAt(g_, g_.world.map, nx, ny, nowAbs)) {
            const std::string why = gf::portalBlockedReason(g_, *pe);
            if (!why.empty()) { hint(why); return false; }
        }
        step(nx, ny);
        return true;
    };
    float px = static_cast<float>(g_.world.x), py = static_cast<float>(g_.world.y);
    if (wMoving_) {
        wMoveT_ += dt_ / kStepTime;
        if (wMoveT_ >= 1.f) {
            wTrail_.insert(wTrail_.begin(), {g_.world.x, g_.world.y});
            if (wTrail_.size() > 8) wTrail_.pop_back();
            g_.world.x = wToX_;
            g_.world.y = wToY_;
            wMoving_ = false;
            dirty_ = true;
            const gf::Entity* here = gf::worldEntityAt(g_, g_.world.map, g_.world.x, g_.world.y, nowAbs);
            if (here && here->kind == gf::EntKind::Portal) {
                gf::worldPlace(g_, here->a, here->b, here->c, now_);
                wPath_.clear();
                wPendingEnt_ = -1;
                wPendX_ = -1;
                return;
            }
            px = static_cast<float>(g_.world.x); py = static_cast<float>(g_.world.y);
        } else {
            px = static_cast<float>(wFromX_) + static_cast<float>(wToX_ - wFromX_) * wMoveT_;
            py = static_cast<float>(wFromY_) + static_cast<float>(wToY_ - wFromY_) * wMoveT_;
        }
    }
    auto adjacentTo = [&](int ex2, int ey2) { return std::abs(ex2 - g_.world.x) + std::abs(ey2 - g_.world.y) == 1; };
    const int minute = now_.minute;
    auto entPos = [&](const gf::Entity& e, int& ex2, int& ey2) { gf::worldEntityPos(e, minute, ex2, ey2); };
    if (!wMoving_ && !dialog) {
        if (wPath_.empty() && (wPendingEnt_ >= 0 || wPendX_ >= 0)) {
            const int id = wPendingEnt_, tx = wPendX_, ty = wPendY_;
            wPendingEnt_ = -1; wPendX_ = -1;
            if (id >= 0) {
                const gf::Entity* pe = gf::worldEntity(id);
                int ex2 = 0, ey2 = 0;
                if (pe) entPos(*pe, ex2, ey2);
                if (pe && adjacentTo(ex2, ey2) && gf::worldEntityActive(g_, *pe, nowAbs)) { wDirX_ = ex2 - g_.world.x; wDirY_ = ey2 - g_.world.y; worldInteract(id); }
            } else if (adjacentTo(tx, ty)) {
                wDirX_ = tx - g_.world.x; wDirY_ = ty - g_.world.y;
                tryStep(tx, ty);
            }
        } else if (!wPath_.empty()) {
            const auto nxt = wPath_.front();
            wPath_.erase(wPath_.begin());
            if (!tryStep(nxt.first, nxt.second)) { wPath_.clear(); wPendingEnt_ = -1; wPendX_ = -1; }
        } else {
            int dx = 0, dy = 0;
            if (in_->kLeft) dx = -1; else if (in_->kRight) dx = 1; else if (in_->kUp) dy = -1; else if (in_->kDown) dy = 1;
            if (dx || dy) {
                wDirX_ = dx; wDirY_ = dy;
                if (dx) wFace_ = dx;
                const int nx = g_.world.x + dx, ny = g_.world.y + dy;
                if (!tryStep(nx, ny)) {
                    const gf::Entity* be = gf::worldEntityAt(g_, g_.world.map, nx, ny, nowAbs);   // walking into creatures, nodes and chests uses them
                    if (be && (be->kind == gf::EntKind::Creature || be->kind == gf::EntKind::Node || be->kind == gf::EntKind::Chest || be->kind == gf::EntKind::Fish || be->kind == gf::EntKind::Trainer)) worldInteract(be->id);
                }
            }
        }
        if (in_->interact && wDlg_ == WDlg::None && !wMoving_) {
            // the thing you are facing first, then anything else beside you
            const int dirs[5][2] = {{wDirX_, wDirY_}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            bool done = false;
            for (const auto& d : dirs) {
                if (done || (!d[0] && !d[1])) continue;
                const gf::Entity* te = gf::worldEntityAt(g_, g_.world.map, g_.world.x + d[0], g_.world.y + d[1], nowAbs);
                if (te && te->kind != gf::EntKind::Portal) { worldInteract(te->id); done = true; }
                else if (!te && gf::worldTile(g_, g_.world.map, g_.world.x + d[0], g_.world.y + d[1]) == gf::Tile::Rock) { tryStep(g_.world.x + d[0], g_.world.y + d[1]); done = true; }
            }
        }
    }

    // ---- camera ----
    const float mapW = static_cast<float>(md.w) * tile, mapH = static_cast<float>(md.h) * tile;
    float camX = (px + 0.5f) * tile - b.w / 2, camY = (py + 0.5f) * tile - b.h / 2;
    camX = mapW <= b.w ? -(b.w - mapW) / 2 : std::clamp(camX, 0.f, mapW - b.w);
    camY = mapH <= b.h ? -(b.h - mapH) / 2 : std::clamp(camY, 0.f, mapH - b.h);
    const float ox = b.x - camX, oy = b.y - camY;
    const bool indoors = md.interior;
    const int biome = md.id;   // trees look different in the mountains, on the coast and in the ruins

    gx_->fillRect(b.x, b.y, b.w, b.h, rgba(16, 22, 18), 14);
    gx_->pushClip(b.x, b.y, b.w, b.h);
    const int tx0 = std::max(0, static_cast<int>(std::floor(camX / tile))), tx1 = std::min(md.w - 1, static_cast<int>(std::floor((camX + b.w) / tile)));
    const int ty0 = std::max(0, static_cast<int>(std::floor(camY / tile))), ty1 = std::min(md.h - 1, static_cast<int>(std::floor((camY + b.h) / tile)));
    auto fr = [&](float x, float y, float ax, float ay, float w, float h, const gfx::Color& col, float rad = 0) { gx_->fillRect(x + ax * k, y + ay * k, w * k, h * k, col, rad * k); };
    auto fe = [&](float x, float y, float cx, float cy, float rx, float ry, const gfx::Color& col) { gx_->fillEllipse(x + cx * k, y + cy * k, rx * k, ry * k, col); };
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const float x = ox + static_cast<float>(tx) * tile, y = oy + static_cast<float>(ty) * tile;
            const uint32_t h = hash2(tx, ty);
            const gf::Tile t = gf::worldTile(g_, md.id, tx, ty);
            const Rgb grass{94 + static_cast<int>(h % 9), 168 + static_cast<int>((h >> 4) % 11), 88 + static_cast<int>((h >> 8) % 8)};
            switch (t) {
                case gf::Tile::Path:
                    fr(x, y, 0, 0, 48, 48, rgba(208 + static_cast<int>(h % 8), 182 + static_cast<int>((h >> 3) % 8), 124));
                    if (h % 5 == 0) fr(x, y, static_cast<float>(h % 30) + 4, static_cast<float>((h >> 5) % 30) + 4, 4, 4, rgba(170, 146, 98));
                    break;
                case gf::Tile::Water: {
                    fr(x, y, 0, 0, 48, 48, rgba(64, 128, 208));
                    const float wv = calm ? 0.f : std::sin(animT_ * 2.f + static_cast<float>(tx) * 0.9f + static_cast<float>(ty) * 0.5f);
                    fr(x, y, 8 + wv * 4, 14, 20, 3, rgba(150, 200, 250, 150));
                    fr(x, y, 20 - wv * 4, 32, 16, 3, rgba(150, 200, 250, 110));
                    break;
                }
                case gf::Tile::Ford:
                    fr(x, y, 0, 0, 48, 48, rgba(88, 156, 222));
                    fr(x, y, 8, 12, 14, 10, rgba(160, 160, 170), 5); fr(x, y, 26, 26, 14, 10, rgba(150, 150, 162), 5);
                    break;
                case gf::Tile::Wall:
                    if (indoors) {
                        fr(x, y, 0, 0, 48, 48, rgba(104, 70, 48));
                        fr(x, y, 0, 0, 48, 8, rgba(140, 96, 64));
                        fr(x, y, 0, 40, 48, 8, rgba(78, 52, 36));
                    } else {
                        fr(x, y, 0, 0, 48, 48, rgba(214, 156, 112));
                        for (int ly = 8; ly < 48; ly += 12) fr(x, y, 0, static_cast<float>(ly), 48, 2, rgba(180, 124, 84));
                        if (md.at(tx, ty - 1) != gf::Tile::Wall) {
                            int lx = tx;
                            while (lx > 0 && md.at(lx - 1, ty) == gf::Tile::Wall) --lx;
                            const Rgb roof = (hash2(lx, ty) & 1) ? Rgb{176, 70, 66} : Rgb{70, 98, 170};
                            fr(x, y, 0, 0, 48, 30, c(roof));
                            fr(x, y, 0, 26, 48, 4, rgba(0, 0, 0, 50));
                        } else if (h % 3 == 0) {
                            fr(x, y, 12, 10, 24, 20, rgba(120, 190, 232));
                            gx_->strokeRect(x + 12 * k, y + 10 * k, 24 * k, 20 * k, rgba(90, 60, 40), 2);
                        }
                    }
                    break;
                case gf::Tile::Floor:
                    fr(x, y, 0, 0, 48, 48, rgba(186 + static_cast<int>(h % 6), 142 + static_cast<int>(h % 6), 98));
                    fr(x, y, 0, 0, 48, 2, rgba(150, 110, 74)); fr(x, y, 0, 24, 48, 2, rgba(150, 110, 74));
                    break;
                case gf::Tile::Snow:
                    fr(x, y, 0, 0, 48, 48, rgba(226 + static_cast<int>(h % 8), 236 + static_cast<int>(h % 6), 246));
                    if (h % 6 == 0) fr(x, y, 10, 30, 12, 3, rgba(190, 206, 226));
                    break;
                case gf::Tile::Sand:
                    fr(x, y, 0, 0, 48, 48, rgba(228 + static_cast<int>(h % 8), 208 + static_cast<int>(h % 8), 150));
                    if (h % 7 == 0) fr(x, y, 14, 20, 4, 4, rgba(196, 172, 118));
                    break;
                case gf::Tile::Stone:
                    fr(x, y, 0, 0, 48, 48, rgba(150 + static_cast<int>(h % 8), 148 + static_cast<int>(h % 8), 156));
                    if (h % 4 == 0) { fr(x, y, 0, 23, 48, 2, rgba(120, 118, 128)); fr(x, y, 23, 0, 2, 23, rgba(120, 118, 128)); }
                    break;
                case gf::Tile::Rock:
                    fr(x, y, 0, 0, 48, 48, rgba(120, 118, 124));
                    fe(x, y, 24, 28, 18, 14, rgba(150, 148, 156)); fe(x, y, 19, 24, 8, 6, rgba(176, 174, 182));
                    break;
                default:
                    fr(x, y, 0, 0, 48, 48, c(grass));
                    if (h % 6 == 0) { fr(x, y, 10, 26, 3, 8, rgba(64, 140, 70)); fr(x, y, 15, 22, 3, 12, rgba(64, 140, 70)); }
                    if (t == gf::Tile::Flower) {
                        const Rgb fc = (h & 1) ? Rgb{250, 220, 90} : Rgb{240, 130, 170};
                        fr(x, y, 20, 20, 8, 8, c(fc), 4);
                        fr(x, y, 23, 23, 2, 2, rgba(255, 255, 255));
                    }
                    break;
            }
            if (t == gf::Tile::Tree) {
                if (biome == 3) {          // snowy pines
                    fr(x, y, 21, 32, 7, 14, rgba(96, 66, 44));
                    fe(x, y, 24, 22, 16, 18, rgba(40, 104, 84)); fe(x, y, 24, 12, 11, 11, rgba(52, 124, 100)); fe(x, y, 24, 8, 8, 5, rgba(240, 246, 252));
                } else if (biome == 5) {   // broken pillars
                    fr(x, y, 14, 12, 20, 34, rgba(176, 174, 182), 3); fr(x, y, 10, 8, 28, 8, rgba(196, 194, 202), 3); fr(x, y, 18, 16, 3, 28, rgba(140, 138, 148));
                } else if (biome == 4) {   // palms and bushes
                    fr(x, y, 22, 22, 5, 24, rgba(150, 110, 70)); fe(x, y, 14, 18, 12, 6, rgba(60, 160, 90)); fe(x, y, 34, 18, 12, 6, rgba(60, 160, 90)); fe(x, y, 24, 12, 8, 8, rgba(80, 180, 100));
                } else {
                    fr(x, y, 20, 28, 9, 18, rgba(110, 72, 42));
                    fe(x, y, 24, 20, 21, 20, rgba(48, 120, 64)); fe(x, y, 18, 16, 11, 10, rgba(68, 148, 80));
                }
            }
        }
    }

    // ---- things on the map ----
    const int mx = in_->mx >= 0 ? static_cast<int>(std::floor((in_->mx - ox) / tile)) : -1, my = in_->my >= 0 ? static_cast<int>(std::floor((in_->my - oy) / tile)) : -1;
    const bool mouseInMap = !dialog && !blocked_ && hover(b.x, b.y, b.w, b.h);
    auto label = [&](const std::string& s, float cx, float y, const gfx::Color& col) {
        const float w = gx_->textWidth(s, 11, true) + 14;
        gx_->fillRect(cx - w / 2, y, w, 18, rgba(10, 14, 24, 215), 9);
        gx_->text(s, cx - w / 2, y, w, 18, 11, col, TF_CENTER | TF_VCENTER | TF_BOLD);
    };
    const int tier = gf::townTier(g_);
    for (const gf::Entity& e : md.ents) {
        int ex2, ey2;
        entPos(e, ex2, ey2);
        if (ex2 < tx0 - 1 || ex2 > tx1 + 1 || ey2 < ty0 - 1 || ey2 > ty1 + 1) continue;
        const float x = ox + static_cast<float>(ex2) * tile, y = oy + static_cast<float>(ey2) * tile;
        const bool active = gf::worldEntityActive(g_, e, nowAbs);
        const bool close = std::abs(ex2 - g_.world.x) + std::abs(ey2 - g_.world.y) <= 2;
        const bool hov = mouseInMap && mx == ex2 && my == ey2;
        if (!active) {
            if (e.kind == gf::EntKind::Portal && tier < e.minTier) {   // a building that has not been built yet
                fr(x, y, 20, 18, 5, 28, rgba(120, 84, 52)); fr(x, y, 8, 12, 32, 14, rgba(190, 140, 80), 3);
                if (close || hov) label(std::string(e.name) + " (town tier " + std::to_string(e.minTier) + ")", x + tile / 2, y - 14 * k, kDim);
            }
            continue;
        }
        switch (e.kind) {
            case gf::EntKind::Portal: {
                const bool intoRoom = e.a >= gf::kOutdoorMaps;
                const bool toTown = md.interior;
                if (intoRoom) {
                    fr(x, y, 10, 6, 28, 40, rgba(110, 70, 40), 12); fr(x, y, 12, 10, 24, 36, rgba(142, 94, 56), 10);
                    fe(x, y, 32, 28, 2.5f, 2.5f, rgba(255, 210, 90));
                    label(e.name, x + tile / 2, y - 16 * k, kAccent);
                } else if (toTown) {
                    fr(x, y, 4, 8, 40, 32, rgba(150, 40, 40), 6); fr(x, y, 8, 12, 32, 24, rgba(190, 70, 60), 4);
                    if (close || hov) label("Out to the street", x + tile / 2, y - 14 * k, kAccent);
                } else {
                    const float pulse = calm ? 0.5f : 0.5f + 0.5f * std::sin(animT_ * 3.f);
                    const bool closed = !gf::portalBlockedReason(g_, e).empty();
                    fr(x, y, 4, 4, 40, 40, closed ? rgba(200, 80, 80, 90) : rgba(255, 220, 110, static_cast<int>(50 + 60 * pulse)), 10);
                    if (close || hov) label(e.name + (closed ? " (closed)" : ""), x + tile / 2, y - 14 * k, closed ? rgba(240, 150, 150) : kAccent);
                }
                break;
            }
            case gf::EntKind::Npc:
            case gf::EntKind::Trainer: {
                const bool clerk = e.kind == gf::EntKind::Npc && e.a == gf::NpcClerk;
                static const Rgb clerkCol[gf::kBuildingCount] = {{200, 120, 60}, {230, 120, 150}, {190, 70, 70}, {120, 90, 170}, {90, 140, 200}, {120, 120, 130}, {80, 160, 110}, {220, 170, 60}, {100, 170, 200}, {200, 90, 60}, {110, 160, 70}, {70, 110, 170}};
                Rgb body = e.kind == gf::EntKind::Trainer ? Rgb{200, 60, 60} : clerk ? clerkCol[std::clamp(e.b, 0, gf::kBuildingCount - 1)] : e.a == gf::NpcElder ? Rgb{120, 90, 170} : e.a == gf::NpcRanger ? Rgb{70, 130, 100} : Rgb{220, 150, 60};
                fe(x, y, 24, 42, 14, 4, rgba(0, 0, 0, 60));
                fr(x, y, 14, 20, 20, 22, c(body), 8);
                fe(x, y, 24, 15, 9, 9, rgba(240, 206, 170));
                fr(x, y, 15, 5, 18, 7, e.kind == gf::EntKind::Npc && e.a == gf::NpcElder ? rgba(230, 230, 235) : rgba(120, 76, 40), 4);
                fr(x, y, 20, 14, 2, 2, rgba(30, 30, 40)); fr(x, y, 27, 14, 2, 2, rgba(30, 30, 40));
                if (e.kind == gf::EntKind::Trainer && !calm) gx_->text("!", x, y - 22 * k, tile, 18 * k, 15, kAccent, TF_CENTER | TF_BOLD);
                if (close || hov) label(e.name, x + tile / 2, y - 14 * k, e.kind == gf::EntKind::Trainer ? rgba(255, 150, 130) : kText);
                break;
            }
            case gf::EntKind::Dungeon: {
                const bool unlocked = gf::dungeonUnlocked(g_, e.a);
                fe(x, y, 24, 34, 26, 20, rgba(90, 86, 96)); fe(x, y, 24, 36, 19, 14, rgba(14, 10, 20));
                fr(x, y, 4, 22, 8, 10, rgba(120, 116, 126), 3); fr(x, y, 36, 22, 8, 10, rgba(120, 116, 126), 3);
                label(e.name, x + tile / 2, y - 16 * k, unlocked ? rgba(255, 150, 120) : kDim);
                break;
            }
            case gf::EntKind::Gate: {
                fr(x, y, 4, 6, 8, 40, rgba(150, 146, 160), 3); fr(x, y, 36, 6, 8, 40, rgba(150, 146, 160), 3); fr(x, y, 2, 2, 44, 10, rgba(176, 172, 188), 4);
                fr(x, y, 12, 14, 24, 32, e.a == gf::GateEndless ? rgba(90, 60, 150) : e.a == gf::GateStory ? rgba(30, 90, 120) : rgba(40, 120, 80));
                label(e.name, x + tile / 2, y - 18 * k, kAccent);
                break;
            }
            case gf::EntKind::Fish: {
                const bool ready = gf::worldNodeReady(g_, e.id, nowAbs);
                fr(x, y, 22, 14, 4, 30, rgba(130, 90, 56)); fr(x, y, 22, 14, 18, 3, rgba(130, 90, 56));
                gx_->line(x + 40 * k, y + 17 * k, x + 40 * k, y + 34 * k, rgba(240, 240, 240, 200), 1.5f);
                fe(x, y, 40, 36, 3, 3, ready ? rgba(230, 70, 70) : rgba(150, 150, 150));
                if (close || hov) label(ready ? "Fish here" : "Fishing spot (quiet)", x + tile / 2, y - 12 * k, ready ? kText : kDim);
                break;
            }
            case gf::EntKind::Node: {
                const bool ready = gf::worldNodeReady(g_, e.id, nowAbs);
                const int a = ready ? 255 : 90;
                if (e.a == gf::MatHerb) {
                    fe(x, y, 17, 30, 8, 11, rgba(60, 176, 84, a)); fe(x, y, 31, 30, 8, 11, rgba(60, 176, 84, a)); fe(x, y, 24, 24, 8, 12, rgba(100, 210, 110, a));
                    fe(x, y, 24, 14, 3, 3, rgba(255, 240, 120, a));
                } else if (e.a == gf::MatWood) {
                    fr(x, y, 8, 30, 32, 9, rgba(130, 88, 52, a), 4); fr(x, y, 12, 21, 28, 9, rgba(150, 102, 60, a), 4);
                    fe(x, y, 11, 34, 4, 4, rgba(200, 160, 110, a));
                } else {
                    fr(x, y, 8, 24, 20, 18, rgba(120, 124, 138, a), 6); fr(x, y, 22, 18, 18, 24, rgba(150, 154, 168, a), 6);
                    if (ready) fr(x, y, 30, 24, 4, 4, rgba(150, 220, 255), 2);
                }
                if (close || hov) label(e.name + std::string(ready ? "" : " (growing back)"), x + tile / 2, y - 14 * k, ready ? kText : kDim);
                break;
            }
            case gf::EntKind::Chest: {
                const bool opened = g_.world.chests.count(e.id) > 0;
                fr(x, y, 8, 18, 32, 24, opened ? rgba(130, 96, 64, 140) : rgba(150, 98, 52), 6);
                fr(x, y, 8, 18, 32, 8, opened ? rgba(170, 130, 90, 140) : rgba(190, 128, 70), 6);
                fr(x, y, 22, 24, 5, 8, rgba(255, 210, 90, opened ? 120 : 255), 2);
                if (e.reqFlag && !opened && !calm) fr(x, y, 34, 8, 4, 4, rgba(255, 255, 200), 2);   // a glint where the map says to dig
                if ((close || hov) && !opened) label(e.name, x + tile / 2, y - 12 * k, kText);
                break;
            }
            case gf::EntKind::Creature: {
                const int sp = gf::worldCreatureSpecies(g_, e.id);
                if (sp < 0) break;
                const bool alpha = e.c == 1;
                const float bob = calm ? 0.f : std::sin(animT_ * 3.f + static_cast<float>(e.id)) * 2.f * k;
                fe(x, y, 24, 42, alpha ? 20 : 15, 4, rgba(0, 0, 0, 60));
                if (alpha) gx_->strokeRect(x - 2, y - 8 * k + bob, tile + 4, tile + 4, rgba(255, 70, 70, calm ? 160 : static_cast<int>(120 + 100 * std::sin(animT_ * 4))), 3, 14 * k);
                gx_->sprite(gfx::SpriteKind::Species, sp, idleFrameFor(e.id), (e.id & 1) != 0, x, y - 6 * k + bob, tile);
                if (close || hov || alpha) label((alpha ? "Alpha " : "") + gf::species(sp).name, x + tile / 2, y - 22 * k, alpha ? rgba(255, 140, 120) : kText);
                break;
            }
        }
    }

    // ---- companions and the player ----
    if (mouseInMap && mx >= 0 && my >= 0 && mx < md.w && my < md.h) gx_->strokeRect(ox + static_cast<float>(mx) * tile + 1, oy + static_cast<float>(my) * tile + 1, tile - 2, tile - 2, rgba(255, 255, 255, 120), 2, 8);
    {
        const int lead = gf::leadFriendId(g_);
        const gf::Friend* lf = lead >= 0 ? gf::findFriend(g_, lead) : nullptr;
        if (!indoors || true) {   // up to two more party friends trail behind, a few steps back
            for (size_t i = 1; i <= 2 && i < g_.party.size(); ++i) {
                const gf::Friend* cf = gf::findFriend(g_, g_.party[i]);
                const size_t ti = i * 2 - 1;
                if (!cf || ti >= wTrail_.size()) continue;
                const float x = ox + static_cast<float>(wTrail_[ti].first) * tile, y = oy + static_cast<float>(wTrail_[ti].second) * tile;
                fe(x, y, 24, 42, 13, 4, rgba(0, 0, 0, 60));
                gx_->sprite(gfx::SpriteKind::Species, cf->species, idleFrameFor(static_cast<int>(i) + 3), wFace_ < 0, x, y - 6 * k, tile);
            }
        }
        const float x = ox + px * tile, y = oy + py * tile;
        fe(x, y, 24, 42, 15, 4, rgba(0, 0, 0, 70));
        if (lf) {
            static const int kWalk[4] = {2, 0, 3, 1};
            const int frame = wMoving_ ? kWalk[static_cast<int>(wMoveT_ * 2 + static_cast<float>(g_.world.x + g_.world.y)) % 4] : idleFrameFor(7);
            gx_->sprite(gfx::SpriteKind::Species, lf->species, frame, wFace_ < 0, x, y - 6 * k - (wMoving_ && !calm ? std::fabs(std::sin(wMoveT_ * 3.14159f)) * 4.f * k : 0.f), tile);
        }
    }

    // ---- time of day and weather (outdoors only) ----
    if (!indoors) {
        int nightA = 0;
        if (minute >= 21 * 60 || minute < 5 * 60) nightA = 125;
        else if (minute >= 19 * 60) nightA = 125 * (minute - 19 * 60) / 120;
        else if (minute < 7 * 60) nightA = 125 * (7 * 60 - minute) / 120;
        if (nightA > 0) gx_->fillRect(b.x, b.y, b.w, b.h, rgba(8, 12, 52, nightA));
        const int weather = gf::worldWeather(now_.day);
        if (weather == 1) {
            gx_->fillRect(b.x, b.y, b.w, b.h, rgba(60, 80, 120, 40));
            if (!calm) for (int i = 0; i < 90; ++i) {
                const uint32_t h = hash2(i, 7);
                const float rx = b.x + std::fmod(static_cast<float>(h % 4096) / 4096.f * b.w + animT_ * 40.f, b.w), ry = b.y + std::fmod(static_cast<float>((h >> 12) % 4096) / 4096.f * b.h + animT_ * 420.f, b.h);
                gx_->line(rx, ry, rx - 4, ry + 14, rgba(190, 210, 255, 120), 1.5f);
            }
        } else if (weather == 2) {
            gx_->fillRect(b.x, b.y, b.w, b.h, rgba(215, 224, 232, 55));
        }
    }
    gx_->popClip();

    // ---- heads-up display ----
    gx_->fillRect(b.x + 10, b.y + 10, 300, 34, rgba(10, 14, 24, 205), 17);
    gx_->text(md.name, b.x + 22, b.y + 10, 190, 34, 15, kText, TF_BOLD | TF_VCENTER);
    if (!indoors) {
        const int wthr = gf::worldWeather(now_.day);
        const std::string tod = gf::worldIsNight(minute) ? "Night" : "Day";
        gx_->text(tod + (wthr == 1 ? ", rain" : wthr == 2 ? ", fog" : ""), b.x + 196, b.y + 10, 108, 34, 11, kDim, TF_RIGHT | TF_VCENTER);
    }
    std::string stat = "Energy " + std::to_string(g_.energy) + "   Coins " + std::to_string(g_.coins) + "   Herb " + std::to_string(g_.materials[0]) + "  Timber " + std::to_string(g_.materials[1]) + "  Ore " + std::to_string(g_.materials[2]) + "  Fish " + std::to_string(g_.materials[3]);
    const float sw = gx_->textWidth(stat, 12, true) + 30;
    float rx = b.x + b.w - 108;
    if (button(rx, b.y + 10, 98, 34, "Journal (J)", kBtn, !dialog, 12)) { wDlg_ = WDlg::Journal; wScroll_ = 0; wDlgEnt_ = -1; }
    rx -= 92;
    if (button(rx, b.y + 10, 84, 34, g_.settings.calmWorld ? "Calm: on" : "Calm: off", g_.settings.calmWorld ? kGreen : kBtn, !dialog, 11)) { g_.settings.calmWorld = !g_.settings.calmWorld; dirty_ = true; }
    rx -= 92;
    if (button(rx, b.y + 10, 84, 34, g_.settings.largeWorld ? "Large: on" : "Large: off", g_.settings.largeWorld ? kGreen : kBtn, !dialog, 11)) { g_.settings.largeWorld = !g_.settings.largeWorld; dirty_ = true; }
    rx -= 12;
    if (g_.world.expedition.active) {
        rx -= 130;
        if (button(rx, b.y + 10, 124, 34, "Expedition", kBlue, !dialog, 12)) { wDlg_ = WDlg::Expedition; wScroll_ = 0; }
        rx -= 8;
    }
    gx_->fillRect(rx - sw, b.y + 10, sw, 34, rgba(10, 14, 24, 205), 17);
    gx_->text(stat, rx - sw, b.y + 10, sw, 34, 12, kAccent, TF_CENTER | TF_VCENTER | TF_BOLD);
    gx_->text("Move: WASD / arrows or click    Use: E, Space or click    Journal: J", b.x, b.y + b.h - 26, b.w, 22, 11, rgba(255, 255, 255, 170), TF_CENTER | TF_VCENTER);
    if (wBannerT_ > 0) {
        const float a = calm ? 1.f : std::min(1.f, wBannerT_);
        const float bw2 = gx_->textWidth(md.name, 26, true) + 60;
        gx_->fillRect(b.x + (b.w - bw2) / 2, b.y + 70, bw2, 50, gfx::withAlpha(rgba(10, 14, 24), 0.8f * a), 25);
        gx_->text(md.name, b.x + (b.w - bw2) / 2, b.y + 70, bw2, 50, 26, gfx::withAlpha(kAccent, a), TF_CENTER | TF_VCENTER | TF_BOLD);
    }
    // (after the buttons above, so a click on a button is never also a click on the map)
    // ---- clicking: walk there, or walk up to the thing and use it ----
    if (mouseInMap && in_->pressed && !consumed_ && mx >= 0 && my >= 0 && mx < md.w && my < md.h && !wMoving_) {
        consumed_ = true;
        const gf::Entity* te = gf::worldEntityAt(g_, md.id, mx, my, nowAbs);
        const gf::Tile tt = gf::worldTile(g_, md.id, mx, my);
        wPath_ = gf::worldPath(g_, md.id, g_.world.x, g_.world.y, mx, my, nowAbs);
        wPendingEnt_ = (te && te->kind != gf::EntKind::Portal) ? te->id : -1;
        wPendX_ = (!te && (tt == gf::Tile::Rock || tt == gf::Tile::Ford)) ? mx : -1;
        wPendY_ = wPendX_ >= 0 ? my : -1;
    } else if (in_->pressed && mouseInMap && wMoving_) {
        consumed_ = true;
    }

    if (dialog) drawWorldDialog(b);
}

}  // namespace ui
