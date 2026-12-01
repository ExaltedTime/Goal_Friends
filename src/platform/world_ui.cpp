// The overworld view of the adventure window: a tile map with a camera, keyboard and mouse movement, buildings, NPCs, wild
// creatures, gathering, dungeon entrances, a journal and the dialogs for the shop, guild and so on. The rules live in
// core/world.cpp and core/quests.cpp; this file only draws and turns input into those calls.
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

constexpr float kTile = 48.f;       // 24-pixel sprites at exactly 2x
constexpr float kStepTime = 0.19f;  // seconds per tile

uint32_t hash2(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

struct Rgb { int r, g, b; };
gfx::Color c(const Rgb& v, int a = 255) { return rgba(v.r, v.g, v.b, a); }

}  // namespace

// ---- fights started from the world ---------------------------------------------------------------

void Ui::worldFight(int entId) {
    if (battle_) { toast("Finish your current battle first."); return; }
    std::string why;
    std::unique_ptr<gf::Battle> bt;
    if (!gf::startWorldEncounter(g_, entId, now_, bt, why)) { toast(why); return; }
    dungeon_ = gf::DungeonRun{};
    battle_ = std::move(bt);
    mode_ = gf::BattleMode::Wild;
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

// ---- interacting with things on the map ----------------------------------------------------------

void Ui::worldInteract(int entId) {
    const gf::Entity* e = gf::worldEntity(entId);
    if (!e) return;
    wScroll_ = 0;
    wDlgEnt_ = entId;
    switch (e->kind) {
        case gf::EntKind::Door:
            // (the training hall uses the Centre dialog too; drawWorldDialog tells them apart by the building)
            wDlg_ = e->a == gf::BStore ? WDlg::Shop : (e->a == gf::BCentre || e->a == gf::BTraining) ? WDlg::Centre : e->a == gf::BGuild ? WDlg::Guild : WDlg::Home;
            if (e->a == gf::BStore) wShopTab_ = 0;
            break;
        case gf::EntKind::Npc: wDlg_ = WDlg::Talk; break;
        case gf::EntKind::Dungeon: wDlg_ = WDlg::Dungeon; break;
        case gf::EntKind::Node: {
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
        case gf::EntKind::Creature: worldFight(entId); break;
        case gf::EntKind::Portal: break;
    }
}

// ---- the dialogs -------------------------------------------------------------------------------------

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
        if (st == gf::QStatus::Available && button(bx, by, 110, 28, "Accept", kGreen, true, 12)) accept = q.id;
        else if (st == gf::QStatus::Accepted) gx_->text("In progress", bx, by, 110, 28, 12, kDim, TF_CENTER | TF_VCENTER);
        else if (st == gf::QStatus::Complete && button(bx, by, 110, 28, "Claim reward", kAccent, true, 12)) claim = q.id;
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

void Ui::drawWorldDialog(const Rect& area) {
    const gf::Entity* ent = gf::worldEntity(wDlgEnt_);
    const float dw = std::min(640.f, area.w - 40), dh = std::min(470.f, area.h - 30);
    const float dx = area.x + (area.w - dw) / 2, dy = area.y + (area.h - dh) / 2;
    gx_->fillRect(area.x, area.y, area.w, area.h, rgba(0, 0, 0, 140), 12);
    gx_->fillRect(dx + 3, dy + 5, dw, dh, rgba(0, 0, 0, 90), 18);
    gx_->fillRect(dx, dy, dw, dh, rgba(28, 34, 50), 18);
    gx_->strokeRect(dx, dy, dw, dh, rgba(90, 104, 150), 1.5f, 18);
    std::string title = ent ? ent->name : "Journal";
    if (wDlg_ == WDlg::Journal) title = "Journal";
    gx_->text(title, dx + 18, dy + 10, dw - 80, 28, 18, kAccent, TF_BOLD | TF_VCENTER);
    if (button(dx + dw - 46, dy + 10, 30, 28, "x", rgba(120, 50, 50), true, 13, true) || (in_->escape && focusField_ < 0)) { wDlg_ = WDlg::None; wScroll_ = 0; return; }
    const Rect body{dx + 18, dy + 52, dw - 36, dh - 70};
    const gf::Entity* e = ent;

    if (wDlg_ == WDlg::Shop) {
        if (button(body.x, body.y, 110, 28, "Buy", wShopTab_ == 0 ? kBlue : kBtn, true, 12, true)) { wShopTab_ = 0; wScroll_ = 0; }
        if (button(body.x + 116, body.y, 110, 28, "Sell", wShopTab_ == 1 ? kBlue : kBtn, true, 12, true)) { wShopTab_ = 1; wScroll_ = 0; }
        gx_->text("Coins: " + std::to_string(g_.coins), body.x, body.y, body.w, 28, 13, kAccent, TF_RIGHT | TF_VCENTER | TF_BOLD);
        const Rect list{body.x, body.y + 38, body.w, body.h - 38};
        gx_->pushClip(list.x, list.y, list.w, list.h);
        if (hover(list.x, list.y, list.w, list.h)) wScroll_ -= in_->wheel * 40;
        float y = list.y - wScroll_, total = 0;
        auto row = [&](const std::string& name, const std::string& desc, const std::string& price, const char* label, bool enabled, bool& clicked) {
            gx_->fillRect(list.x, y, list.w - 10, 46, rgba(40, 48, 70), 10);
            gx_->text(name, list.x + 12, y + 3, list.w - 220, 22, 13, kText, TF_BOLD | TF_VCENTER);
            gx_->text(desc, list.x + 12, y + 24, list.w - 220, 18, 10, kDim, TF_VCENTER);
            gx_->text(price, list.x + list.w - 220, y, 90, 46, 12, kAccent, TF_RIGHT | TF_VCENTER | TF_BOLD);
            clicked = button(list.x + list.w - 120, y + 8, 100, 30, label, kGreen, enabled, 12, true);
            y += 52;
            total += 52;
        };
        if (wShopTab_ == 0) {
            const auto& offers = gf::shopOffers();
            for (size_t i = 0; i < offers.size(); ++i) {
                const auto& o = offers[i];
                const std::string desc = o.kind == 0 ? "Befriend a wild friend in battle (use it from the battle screen)." : o.kind == 1 ? "Hatches after 5 completed tasks." : gf::itemInfo(o.id).desc;
                bool clicked = false;
                row(gf::shopOfferName(o), desc, std::to_string(o.price) + " coins", "Buy", g_.coins >= o.price, clicked);
                if (clicked) { const gf::Result r = gf::shopBuy(g_, i); for (const auto& m : r.messages) toast(m); dirty_ = true; break; }
            }
        } else {
            bool any = false;
            for (int m = 0; m < gf::kMaterialCount; ++m) {
                const int n = g_.materials[static_cast<size_t>(m)];
                if (n <= 0) continue;
                any = true;
                bool clicked = false;
                row(std::string(gf::materialName(m)) + "  x" + std::to_string(n), "Sells all of it.", std::to_string(n * gf::materialSellPrice(m)) + " coins", "Sell all", true, clicked);
                if (clicked) { const gf::Result r = gf::shopSellMaterial(g_, m); for (const auto& s : r.messages) toast(s); dirty_ = true; break; }
            }
            for (int it = 0; it < gf::ItCount; ++it) {
                const int n = g_.bag[static_cast<size_t>(it)];
                if (n <= 0) continue;
                any = true;
                bool clicked = false;
                row(std::string(gf::itemInfo(it).name) + "  x" + std::to_string(n), gf::itemInfo(it).desc, std::to_string(gf::itemSellPrice(it)) + " coins", "Sell one", true, clicked);
                if (clicked) { const gf::Result r = gf::shopSellItem(g_, it); for (const auto& s : r.messages) toast(s); dirty_ = true; break; }
            }
            if (!any) gx_->text("You have nothing to sell. Gather herbs, timber and ore out in the wild, or find items in dungeons.", list.x, list.y + 6, list.w, 40, 12, kDim, TF_WRAP);
        }
        wScroll_ = std::clamp(wScroll_, 0.f, std::max(0.f, total - list.h));
        gx_->popClip();
    } else if (wDlg_ == WDlg::Centre && e && e->a == gf::BTraining) {
        gx_->text("Practice battles are free: no Energy, and no rewards. They are just for trying out moves and team orders.", body.x, body.y, body.w, 44, 12, kDim, TF_WRAP);
        if (button(body.x, body.y + 56, 200, 40, "Start a practice battle", kRed, true, 13, true)) worldStartTraining();
    } else if (wDlg_ == WDlg::Centre) {
        gx_->text("Your friends are fully healed after every battle, so there is nothing to mend. Arrange your team here: the first friend is the lead, and the first three start battles.",
                  body.x, body.y, body.w, 44, 12, kDim, TF_WRAP);
        const Rect list{body.x, body.y + 52, body.w, body.h - 52};
        gx_->pushClip(list.x, list.y, list.w, list.h);
        if (hover(list.x, list.y, list.w, list.h)) wScroll_ -= in_->wheel * 40;
        float y = list.y - wScroll_;
        const size_t nf = g_.friends.size();
        int swapUp = -1, swapDown = -1, toggle = -1;
        for (size_t i = 0; i < nf; ++i) {
            const gf::Friend& f = g_.friends[i];
            const auto it = std::find(g_.party.begin(), g_.party.end(), f.id);
            const int pi = it == g_.party.end() ? -1 : static_cast<int>(it - g_.party.begin());
            gx_->fillRect(list.x, y, list.w - 10, 40, rgba(40, 48, 70), 10);
            gx_->sprite(gfx::SpriteKind::Species, f.species, 0, false, list.x + 6, y + 4, 32);
            gx_->text(gf::species(f.species).name + "   Lv " + std::to_string(f.level), list.x + 46, y, 230, 40, 13, kText, TF_BOLD | TF_VCENTER);
            gx_->text(pi >= 0 ? "Party #" + std::to_string(pi + 1) + (pi == 0 ? " (lead)" : "") : "Box", list.x + 280, y, 110, 40, 12, pi >= 0 ? kGreen : kDim, TF_VCENTER);
            if (button(list.x + list.w - 190, y + 6, 70, 28, pi >= 0 ? "To box" : "To party", kBtn, true, 11, true)) toggle = static_cast<int>(i);
            if (button(list.x + list.w - 114, y + 6, 40, 28, "<", kBtn, pi > 0, 13, true)) swapUp = pi;
            if (button(list.x + list.w - 70, y + 6, 40, 28, ">", kBtn, pi >= 0 && pi + 1 < static_cast<int>(g_.party.size()), 13, true)) swapDown = pi;
            y += 46;
        }
        wScroll_ = std::clamp(wScroll_, 0.f, std::max(0.f, static_cast<float>(nf) * 46.f - list.h));
        gx_->popClip();
        if (toggle >= 0) {
            const gf::Friend& f = g_.friends[static_cast<size_t>(toggle)];
            const bool inParty = std::find(g_.party.begin(), g_.party.end(), f.id) != g_.party.end();
            const gf::Result r = gf::setPartyMember(g_, f.id, !inParty);
            for (const auto& m : r.messages) toast(m);
            dirty_ = true;
        }
        if (swapUp > 0 && swapUp < static_cast<int>(g_.party.size())) { std::swap(g_.party[static_cast<size_t>(swapUp)], g_.party[static_cast<size_t>(swapUp - 1)]); dirty_ = true; }
        if (swapDown >= 0 && swapDown + 1 < static_cast<int>(g_.party.size())) { std::swap(g_.party[static_cast<size_t>(swapDown)], g_.party[static_cast<size_t>(swapDown + 1)]); dirty_ = true; }
    } else if (wDlg_ == WDlg::Guild) {
        gx_->text("Quest board. Quests count from the moment you accept them, and they never expire.", body.x, body.y, body.w, 22, 12, kDim, TF_VCENTER);
        drawQuestRows({body.x, body.y + 28, body.w, body.h - 28}, "Guild clerk");
    } else if (wDlg_ == WDlg::Talk && e && e->a == gf::NpcElder) {
        gx_->text("\"Welcome, friend. Out here the world rewards a team that works hard back home. Every task you finish makes your friends stronger, and the wild is yours to explore.\"",
                  body.x, body.y, body.w, 50, 12, kText, TF_WRAP);
        drawQuestRows({body.x, body.y + 56, body.w, body.h - 56}, "Elder Moss");
    } else if (wDlg_ == WDlg::Talk) {
        gx_->text("\"Wild friends turn up again about twenty minutes after you beat or befriend one, and herbs, timber and ore grow back after half an hour. "
                  "Dungeons are the doorways you can see on these plains: each shows its Energy cost before you go in. Good luck out there!\"",
                  body.x, body.y, body.w, 110, 13, kText, TF_WRAP);
    } else if (wDlg_ == WDlg::Dungeon && e) {
        const gf::DungeonDef& d = gf::dungeon(e->a);
        const bool unlocked = gf::dungeonUnlocked(g_, e->a);
        gx_->text(d.desc, body.x, body.y, body.w, 40, 13, kText, TF_WRAP);
        gx_->text(std::to_string(d.floors) + " floors, ending with a guardian. Foes around level +" + std::to_string(d.levelBonus) + ". Items and coins on every floor.", body.x, body.y + 46, body.w, 40, 12, kDim, TF_WRAP);
        gx_->text("Cost: " + std::to_string(d.energy) + " Energy (you have " + std::to_string(g_.energy) + ")", body.x, body.y + 96, body.w, 24, 14, g_.energy >= d.energy ? kAccent : rgba(230, 140, 140), TF_BOLD);
        if (!unlocked) gx_->text("Locked: win " + std::to_string(d.unlockWins) + " battles first (you have " + std::to_string(g_.battlesWon) + ").", body.x, body.y + 124, body.w, 24, 12, rgba(230, 140, 140));
        if (button(body.x, body.y + 160, 180, 40, "Enter the dungeon", kRed, unlocked && g_.energy >= d.energy, 14, true)) worldEnterDungeon(e->a);
        if (button(body.x + 190, body.y + 160, 120, 40, "Not now", kBtn, true, 13, true)) wDlg_ = WDlg::None;
    } else if (wDlg_ == WDlg::Home) {
        int owned = static_cast<int>(g_.dexOwned.size());
        gx_->text("Friends in your dex: " + std::to_string(owned) + " / " + std::to_string(gf::kSpeciesCount), body.x, body.y, body.w, 24, 14, kText, TF_BOLD);
        gx_->text("Tasks finished: " + std::to_string(g_.totalTasksDone) + "     Streak: " + std::to_string(g_.globalStreak) + " days     Battles won: " + std::to_string(g_.battlesWon) + "     Dungeons cleared: " + std::to_string(g_.dungeonsCleared),
                  body.x, body.y + 30, body.w, 44, 12, kDim, TF_WRAP);
        std::string mats;
        for (int m = 0; m < gf::kMaterialCount; ++m) mats += std::string(gf::materialName(m)) + " " + std::to_string(g_.materials[static_cast<size_t>(m)]) + "    ";
        gx_->text("Materials: " + mats, body.x, body.y + 82, body.w, 24, 12, kText);
        std::string items;
        for (int it = 0; it < gf::ItCount; ++it) if (g_.bag[static_cast<size_t>(it)] > 0) items += std::string(gf::itemInfo(it).name) + " x" + std::to_string(g_.bag[static_cast<size_t>(it)]) + "   ";
        gx_->text("Items in your bag: " + (items.empty() ? std::string("none") : items), body.x, body.y + 110, body.w, 60, 12, kText, TF_WRAP);
        gx_->text("Give items to friends in the Friends tab of the strip. Your companions are always happy to see you home.", body.x, body.y + 176, body.w, 40, 11, kDim, TF_WRAP);
    } else if (wDlg_ == WDlg::Journal) {
        gx_->text("Quests you have accepted or finished, and where you have been.", body.x, body.y, body.w, 22, 12, kDim, TF_VCENTER);
        // reuse the row drawer for every giver, showing only quests that are not locked
        drawQuestRows({body.x, body.y + 28, body.w, body.h - 28 - 48}, nullptr, true);
        std::string places = "Discovered: ";
        for (int m : g_.world.visited) places += gf::worldMap(m).name + "   ";
        gx_->text(places, body.x, body.y + body.h - 40, body.w, 40, 11, kDim, TF_WRAP);
    }
}

// ---- the map ---------------------------------------------------------------------------------------------

void Ui::drawOverworld(const Rect& b) {
    advAnimating_ = true;
    const long long nowAbs = now_.abs();
    if (!battle_) { worldBattle_ = false; worldFightEnt_ = -1; }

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
    if (wLastMap_ != g_.world.map) { wLastMap_ = g_.world.map; wBannerT_ = 2.5f; wPath_.clear(); wPendingEnt_ = -1; wMoving_ = false; }
    wBannerT_ = std::max(0.f, wBannerT_ - dt_);

    const bool dialog = wDlg_ != WDlg::None;
    if (in_->journal && !dialog) { wDlg_ = WDlg::Journal; wScroll_ = 0; wDlgEnt_ = -1; }

    // ---- movement ----
    auto step = [&](int nx, int ny) {
        wFromX_ = g_.world.x; wFromY_ = g_.world.y; wToX_ = nx; wToY_ = ny;
        wDirX_ = nx - g_.world.x; wDirY_ = ny - g_.world.y;
        if (wDirX_ != 0) wFace_ = wDirX_;
        wMoving_ = true;
        wMoveT_ = 0;
    };
    float px = static_cast<float>(g_.world.x), py = static_cast<float>(g_.world.y);
    if (wMoving_) {
        wMoveT_ += dt_ / kStepTime;
        if (wMoveT_ >= 1.f) {
            g_.world.x = wToX_;
            g_.world.y = wToY_;
            wMoving_ = false;
            dirty_ = true;
            const gf::Entity* here = gf::entityAt(g_.world.map, g_.world.x, g_.world.y);
            if (here && here->kind == gf::EntKind::Portal) {
                gf::worldPlace(g_, here->a, here->b, here->c, now_);
                wPath_.clear();
                wPendingEnt_ = -1;
                return;
            }
            px = static_cast<float>(g_.world.x); py = static_cast<float>(g_.world.y);
        } else {
            px = static_cast<float>(wFromX_) + static_cast<float>(wToX_ - wFromX_) * wMoveT_;
            py = static_cast<float>(wFromY_) + static_cast<float>(wToY_ - wFromY_) * wMoveT_;
        }
    }
    // A pending interaction (clicked on something) fires once the route has brought you next to it.
    auto adjacent = [&](const gf::Entity& e) { return std::abs(e.x - g_.world.x) + std::abs(e.y - g_.world.y) == 1; };
    if (!wMoving_ && !dialog) {
        if (wPath_.empty() && wPendingEnt_ >= 0) {
            const gf::Entity* pe = gf::worldEntity(wPendingEnt_);
            const int id = wPendingEnt_;
            wPendingEnt_ = -1;
            if (pe && adjacent(*pe)) { wDirX_ = pe->x - g_.world.x; wDirY_ = pe->y - g_.world.y; worldInteract(id); }
        } else if (!wPath_.empty()) {
            const auto nxt = wPath_.front();
            wPath_.erase(wPath_.begin());
            if (gf::worldWalkable(g_, g_.world.map, nxt.first, nxt.second, nowAbs)) step(nxt.first, nxt.second);
            else { wPath_.clear(); wPendingEnt_ = -1; }
        } else {
            int dx = 0, dy = 0;
            if (in_->kLeft) dx = -1; else if (in_->kRight) dx = 1; else if (in_->kUp) dy = -1; else if (in_->kDown) dy = 1;
            if (dx || dy) {
                wDirX_ = dx; wDirY_ = dy;
                if (dx) wFace_ = dx;
                const int nx = g_.world.x + dx, ny = g_.world.y + dy;
                if (gf::worldWalkable(g_, g_.world.map, nx, ny, nowAbs)) step(nx, ny);
                else if (const gf::Entity* be = gf::entityAt(g_.world.map, nx, ny)) {   // walking into creatures, nodes and chests uses them
                    const bool present = be->kind != gf::EntKind::Creature || gf::worldCreatureHere(g_, be->id, nowAbs);
                    if (present && (be->kind == gf::EntKind::Creature || be->kind == gf::EntKind::Node || be->kind == gf::EntKind::Chest)) worldInteract(be->id);
                }
            }
        }
        if (in_->interact && !dialog && wDlg_ == WDlg::None) {
            // the thing you are facing first, then anything else beside you
            const int dirs[4][2] = {{wDirX_, wDirY_}, {1, 0}, {-1, 0}, {0, 1}};
            const int dirs2[1][2] = {{0, -1}};
            auto tryDir = [&](int dx, int dy) {
                const gf::Entity* te = gf::entityAt(g_.world.map, g_.world.x + dx, g_.world.y + dy);
                if (!te || te->kind == gf::EntKind::Portal) return false;
                if (te->kind == gf::EntKind::Creature && !gf::worldCreatureHere(g_, te->id, nowAbs)) return false;
                worldInteract(te->id);
                return true;
            };
            bool done = false;
            for (const auto& d : dirs) { if (!done && (d[0] || d[1])) done = tryDir(d[0], d[1]); }
            if (!done) tryDir(dirs2[0][0], dirs2[0][1]);
        }
    }

    // ---- camera ----
    const float mapW = md.w * kTile, mapH = md.h * kTile;
    float camX = (px + 0.5f) * kTile - b.w / 2, camY = (py + 0.5f) * kTile - b.h / 2;
    camX = mapW <= b.w ? -(b.w - mapW) / 2 : std::clamp(camX, 0.f, mapW - b.w);
    camY = mapH <= b.h ? -(b.h - mapH) / 2 : std::clamp(camY, 0.f, mapH - b.h);
    const float ox = b.x - camX, oy = b.y - camY;

    gx_->fillRect(b.x, b.y, b.w, b.h, rgba(16, 22, 18), 14);
    gx_->pushClip(b.x, b.y, b.w, b.h);
    const int tx0 = std::max(0, static_cast<int>(std::floor(camX / kTile))), tx1 = std::min(md.w - 1, static_cast<int>(std::floor((camX + b.w) / kTile)));
    const int ty0 = std::max(0, static_cast<int>(std::floor(camY / kTile))), ty1 = std::min(md.h - 1, static_cast<int>(std::floor((camY + b.h) / kTile)));
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const float x = ox + static_cast<float>(tx) * kTile, y = oy + static_cast<float>(ty) * kTile;
            const uint32_t h = hash2(tx, ty);
            const gf::Tile t = md.at(tx, ty);
            const Rgb grass{94 + static_cast<int>(h % 9), 168 + static_cast<int>((h >> 4) % 11), 88 + static_cast<int>((h >> 8) % 8)};
            switch (t) {
                case gf::Tile::Path:
                    gx_->fillRect(x, y, kTile, kTile, rgba(208 + static_cast<int>(h % 8), 182 + static_cast<int>((h >> 3) % 8), 124));
                    if (h % 5 == 0) gx_->fillRect(x + static_cast<float>(h % 30) + 4, y + static_cast<float>((h >> 5) % 30) + 4, 4, 4, rgba(170, 146, 98));
                    break;
                case gf::Tile::Water: {
                    gx_->fillRect(x, y, kTile, kTile, rgba(64, 128, 208));
                    const float wv = std::sin(animT_ * 2.f + static_cast<float>(tx) * 0.9f + static_cast<float>(ty) * 0.5f);
                    gx_->fillRect(x + 8 + wv * 4, y + 14, 20, 3, rgba(150, 200, 250, 150));
                    gx_->fillRect(x + 20 - wv * 4, y + 32, 16, 3, rgba(150, 200, 250, 110));
                    break;
                }
                case gf::Tile::Wall: {
                    gx_->fillRect(x, y, kTile, kTile, rgba(214, 156, 112));
                    for (int ly = 8; ly < 48; ly += 12) gx_->fillRect(x, y + static_cast<float>(ly), kTile, 2, rgba(180, 124, 84));
                    if (md.at(tx, ty - 1) != gf::Tile::Wall) {   // the top row of a building is its roof
                        int lx = tx;   // one roof colour per building: take it from the building's left edge
                        while (lx > 0 && md.at(lx - 1, ty) == gf::Tile::Wall) --lx;
                        const Rgb roof = (hash2(lx, ty) & 1) ? Rgb{176, 70, 66} : Rgb{70, 98, 170};
                        gx_->fillRect(x, y, kTile, 30, c(roof));
                        gx_->fillRect(x, y + 26, kTile, 4, rgba(0, 0, 0, 50));
                    } else if (h % 3 == 0) {
                        gx_->fillRect(x + 12, y + 10, 24, 20, rgba(120, 190, 232));
                        gx_->strokeRect(x + 12, y + 10, 24, 20, rgba(90, 60, 40), 2);
                    }
                    break;
                }
                default:
                    gx_->fillRect(x, y, kTile, kTile, c(grass));
                    if (h % 6 == 0) { gx_->fillRect(x + 10, y + 26, 3, 8, rgba(64, 140, 70)); gx_->fillRect(x + 15, y + 22, 3, 12, rgba(64, 140, 70)); }
                    if (t == gf::Tile::Flower) {
                        const Rgb fc = (h & 1) ? Rgb{250, 220, 90} : Rgb{240, 130, 170};
                        gx_->fillRect(x + 20, y + 20, 8, 8, c(fc), 4);
                        gx_->fillRect(x + 23, y + 23, 2, 2, rgba(255, 255, 255));
                    }
                    break;
            }
            if (t == gf::Tile::Tree) {
                gx_->fillRect(x + 20, y + 28, 9, 18, rgba(110, 72, 42));
                gx_->fillEllipse(x + 24, y + 20, 21, 20, rgba(48, 120, 64));
                gx_->fillEllipse(x + 18, y + 16, 11, 10, rgba(68, 148, 80));
            }
        }
    }

    // ---- things on the map ----
    const int mx = in_->mx >= 0 ? static_cast<int>(std::floor((in_->mx - ox) / kTile)) : -1, my = in_->my >= 0 ? static_cast<int>(std::floor((in_->my - oy) / kTile)) : -1;
    const bool mouseInMap = !dialog && !blocked_ && hover(b.x, b.y, b.w, b.h);
    auto label = [&](const std::string& s, float cx, float y, const gfx::Color& col) {
        const float w = gx_->textWidth(s, 11, true) + 14;
        gx_->fillRect(cx - w / 2, y, w, 18, rgba(10, 14, 24, 215), 9);
        gx_->text(s, cx - w / 2, y, w, 18, 11, col, TF_CENTER | TF_VCENTER | TF_BOLD);
    };
    for (const gf::Entity& e : md.ents) {
        if (e.x < tx0 - 1 || e.x > tx1 + 1 || e.y < ty0 - 1 || e.y > ty1 + 1) continue;
        const float x = ox + static_cast<float>(e.x) * kTile, y = oy + static_cast<float>(e.y) * kTile;
        const bool close = std::abs(e.x - g_.world.x) + std::abs(e.y - g_.world.y) <= 2;
        const bool hov = mouseInMap && mx == e.x && my == e.y;
        switch (e.kind) {
            case gf::EntKind::Door: {
                gx_->fillRect(x + 10, y + 6, 28, 40, rgba(110, 70, 40), 12);
                gx_->fillRect(x + 12, y + 10, 24, 36, rgba(142, 94, 56), 10);
                gx_->fillEllipse(x + 32, y + 28, 2.5f, 2.5f, rgba(255, 210, 90));
                label(e.name, x + kTile / 2, y - 16, kAccent);
                break;
            }
            case gf::EntKind::Npc: {
                const Rgb body = e.a == gf::NpcElder ? Rgb{120, 90, 170} : Rgb{70, 130, 100};
                gx_->fillEllipse(x + 24, y + 42, 14, 4, rgba(0, 0, 0, 60));
                gx_->fillRect(x + 14, y + 20, 20, 22, c(body), 8);
                gx_->fillEllipse(x + 24, y + 15, 9, 9, rgba(240, 206, 170));
                gx_->fillRect(x + 15, y + 5, 18, 7, e.a == gf::NpcElder ? rgba(230, 230, 235) : rgba(120, 76, 40), 4);
                gx_->fillRect(x + 20, y + 14, 2, 2, rgba(30, 30, 40)); gx_->fillRect(x + 27, y + 14, 2, 2, rgba(30, 30, 40));
                if (close || hov) label(e.name, x + kTile / 2, y - 14, kText);
                break;
            }
            case gf::EntKind::Dungeon: {
                const bool unlocked = gf::dungeonUnlocked(g_, e.a);
                gx_->fillEllipse(x + 24, y + 34, 26, 20, rgba(90, 86, 96));
                gx_->fillEllipse(x + 24, y + 36, 19, 14, rgba(14, 10, 20));
                gx_->fillRect(x + 4, y + 22, 8, 10, rgba(120, 116, 126), 3);
                gx_->fillRect(x + 36, y + 22, 8, 10, rgba(120, 116, 126), 3);
                label(e.name, x + kTile / 2, y - 16, unlocked ? rgba(255, 150, 120) : kDim);
                break;
            }
            case gf::EntKind::Node: {
                const bool ready = gf::worldNodeReady(g_, e.id, nowAbs);
                const int a = ready ? 255 : 90;
                if (e.a == gf::MatHerb) {
                    gx_->fillEllipse(x + 17, y + 30, 8, 11, rgba(60, 176, 84, a)); gx_->fillEllipse(x + 31, y + 30, 8, 11, rgba(60, 176, 84, a)); gx_->fillEllipse(x + 24, y + 24, 8, 12, rgba(100, 210, 110, a));
                    gx_->fillEllipse(x + 24, y + 14, 3, 3, rgba(255, 240, 120, a));
                } else if (e.a == gf::MatWood) {
                    gx_->fillRect(x + 8, y + 30, 32, 9, rgba(130, 88, 52, a), 4); gx_->fillRect(x + 12, y + 21, 28, 9, rgba(150, 102, 60, a), 4);
                    gx_->fillEllipse(x + 11, y + 34, 4, 4, rgba(200, 160, 110, a));
                } else {
                    gx_->fillRect(x + 8, y + 24, 20, 18, rgba(120, 124, 138, a), 6); gx_->fillRect(x + 22, y + 18, 18, 24, rgba(150, 154, 168, a), 6);
                    if (ready) gx_->fillRect(x + 30, y + 24, 4, 4, rgba(150, 220, 255), 2);
                }
                if ((close || hov) ) label(std::string(e.name) + (ready ? "" : " (growing back)"), x + kTile / 2, y - 14, ready ? kText : kDim);
                break;
            }
            case gf::EntKind::Chest: {
                const bool opened = g_.world.chests.count(e.id) > 0;
                gx_->fillRect(x + 8, y + 18, 32, 24, opened ? rgba(130, 96, 64, 140) : rgba(150, 98, 52), 6);
                gx_->fillRect(x + 8, y + 18, 32, 8, opened ? rgba(170, 130, 90, 140) : rgba(190, 128, 70), 6);
                gx_->fillRect(x + 22, y + 24, 5, 8, rgba(255, 210, 90, opened ? 120 : 255), 2);
                if ((close || hov) && !opened) label(e.name, x + kTile / 2, y - 12, kText);
                break;
            }
            case gf::EntKind::Creature: {
                if (!gf::worldCreatureHere(g_, e.id, nowAbs)) break;
                const int sp = gf::worldCreatureSpecies(g_, e.id);
                if (sp < 0) break;
                const float bob = std::sin(animT_ * 3.f + static_cast<float>(e.id)) * 2.f;
                gx_->fillEllipse(x + 24, y + 42, 15, 4, rgba(0, 0, 0, 60));
                gx_->sprite(gfx::SpriteKind::Species, sp, idleFrameFor(e.id), (e.id & 1) != 0, x, y - 6 + bob, kTile);
                if (close || hov) label(gf::species(sp).name, x + kTile / 2, y - 22, kText);
                break;
            }
            case gf::EntKind::Portal: {
                const float pulse = 0.5f + 0.5f * std::sin(animT_ * 3.f);
                gx_->fillRect(x + 4, y + 4, kTile - 8, kTile - 8, rgba(255, 220, 110, static_cast<int>(50 + 60 * pulse)), 10);
                if (close || hov) label(e.name, x + kTile / 2, y - 14, kAccent);
                break;
            }
        }
    }

    // ---- hover marker and the player ----
    if (mouseInMap && mx >= 0 && my >= 0 && mx < md.w && my < md.h) gx_->strokeRect(ox + static_cast<float>(mx) * kTile + 1, oy + static_cast<float>(my) * kTile + 1, kTile - 2, kTile - 2, rgba(255, 255, 255, 120), 2, 8);
    {
        const float x = ox + px * kTile, y = oy + py * kTile;
        const int lead = gf::leadFriendId(g_);
        const gf::Friend* lf = lead >= 0 ? gf::findFriend(g_, lead) : nullptr;
        gx_->fillEllipse(x + 24, y + 42, 15, 4, rgba(0, 0, 0, 70));
        if (lf) {
            static const int kWalk[4] = {2, 0, 3, 1};
            const int frame = wMoving_ ? kWalk[static_cast<int>(wMoveT_ * 2 + static_cast<float>(g_.world.x + g_.world.y)) % 4] : idleFrameFor(7);
            gx_->sprite(gfx::SpriteKind::Species, lf->species, frame, wFace_ < 0, x, y - 6 - (wMoving_ ? std::fabs(std::sin(wMoveT_ * 3.14159f)) * 4.f : 0.f), kTile);
        }
    }
    gx_->popClip();

    // ---- clicking: walk there (or walk up to the thing and use it) ----
    if (mouseInMap && in_->pressed && !consumed_ && mx >= 0 && my >= 0 && mx < md.w && my < md.h && !wMoving_) {
        consumed_ = true;
        const gf::Entity* te = gf::entityAt(g_.world.map, mx, my);
        wPath_ = gf::worldPath(g_, g_.world.map, g_.world.x, g_.world.y, mx, my, nowAbs);
        wPendingEnt_ = (te && te->kind != gf::EntKind::Portal && !(te->kind == gf::EntKind::Creature && !gf::worldCreatureHere(g_, te->id, nowAbs))) ? te->id : -1;
        if (wPath_.empty() && wPendingEnt_ < 0) wPendingEnt_ = -1;
    } else if (in_->pressed && mouseInMap && wMoving_) {
        consumed_ = true;   // a click while stepping is ignored rather than falling through
    }

    // ---- heads-up display ----
    gx_->fillRect(b.x + 10, b.y + 10, 270, 34, rgba(10, 14, 24, 205), 17);
    gx_->text(md.name, b.x + 22, b.y + 10, 250, 34, 15, kText, TF_BOLD | TF_VCENTER);
    std::string stat = "Energy " + std::to_string(g_.energy) + "   Coins " + std::to_string(g_.coins) + "   Herb " + std::to_string(g_.materials[0]) + "  Timber " + std::to_string(g_.materials[1]) + "  Ore " + std::to_string(g_.materials[2]);
    const float sw = gx_->textWidth(stat, 12, true) + 30;
    gx_->fillRect(b.x + b.w - sw - 120, b.y + 10, sw, 34, rgba(10, 14, 24, 205), 17);
    gx_->text(stat, b.x + b.w - sw - 120, b.y + 10, sw, 34, 12, kAccent, TF_CENTER | TF_VCENTER | TF_BOLD);
    if (button(b.x + b.w - 108, b.y + 10, 98, 34, "Journal (J)", kBtn, !dialog, 12)) { wDlg_ = WDlg::Journal; wScroll_ = 0; wDlgEnt_ = -1; }
    gx_->text("Move: WASD / arrows or click    Use: E, Space or click    Journal: J", b.x, b.y + b.h - 26, b.w, 22, 11, rgba(255, 255, 255, 170), TF_CENTER | TF_VCENTER);
    if (wBannerT_ > 0) {
        const float a = std::min(1.f, wBannerT_);
        const float bw2 = gx_->textWidth(md.name, 26, true) + 60;
        gx_->fillRect(b.x + (b.w - bw2) / 2, b.y + 70, bw2, 50, gfx::withAlpha(rgba(10, 14, 24), 0.8f * a), 25);
        gx_->text(md.name, b.x + (b.w - bw2) / 2, b.y + 70, bw2, 50, 26, gfx::withAlpha(kAccent, a), TF_CENTER | TF_VCENTER | TF_BOLD);
    }
    if (dialog) drawWorldDialog(b);
}

}  // namespace ui
