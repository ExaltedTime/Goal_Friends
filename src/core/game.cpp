#include "game.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace gf {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

int baseXp(Effort e) {
    switch (e) { case Effort::S: return 10; case Effort::M: return 25; case Effort::L: return 60; default: return 120; }
}
int energyFor(Effort e) {
    switch (e) { case Effort::S: return 1; case Effort::M: return 2; case Effort::L: return 4; default: return 8; }
}
int coinsFor(Effort e) { return baseXp(e) / 5; }
const char* effortName(Effort e) {
    switch (e) { case Effort::S: return "S"; case Effort::M: return "M"; case Effort::L: return "L"; default: return "XL"; }
}

namespace {
std::mt19937 makeRng(GameState& g) {
    std::mt19937 r(g.rngSeed);
    g.rngSeed = r();
    return r;
}
int pick(std::mt19937& r, int n) { return n <= 1 ? 0 : static_cast<int>(r() % static_cast<uint32_t>(n)); }
}  // namespace

const Task* findTask(const GameState& g, int id) {
    for (const auto& t : g.tasks) if (t.id == id) return &t;
    return nullptr;
}
Task* findTask(GameState& g, int id) {
    for (auto& t : g.tasks) if (t.id == id) return &t;
    return nullptr;
}
Friend* findFriend(GameState& g, int id) {
    for (auto& f : g.friends) if (f.id == id) return &f;
    return nullptr;
}
const Friend* findFriend(const GameState& g, int id) {
    for (const auto& f : g.friends) if (f.id == id) return &f;
    return nullptr;
}

int leadFriendId(const GameState& g) {
    if (!g.party.empty()) return g.party[0];
    if (!g.friends.empty()) return g.friends[0].id;
    return -1;
}

// ---------------------------------------------------------------------------
// Scheduling
// ---------------------------------------------------------------------------

DueWindow dueWindow(const Task& t) {
    int start = 0, end = 1439;
    if (t.targetMinute >= 0) {
        start = t.targetMinute;
        end = std::min(1439, start + 120);
    } else {
        switch (t.window) {
            case Window::Morning: start = 6 * 60; end = 12 * 60; break;
            case Window::Afternoon: start = 12 * 60; end = 17 * 60; break;
            case Window::Evening: start = 17 * 60; end = 22 * 60; break;
            default: break;
        }
    }
    return DueWindow{start, end, std::min(1439, end + 120)};
}

bool occursOn(const Task& t, int day) {
    const Recurrence& r = t.rec;
    switch (r.type) {
        case RecType::Once: return day == t.dueDay;
        case RecType::Daily: return true;
        case RecType::Weekdays: return (r.weekdayMask >> tu::weekday(day)) & 1;
        case RecType::EveryN: return r.n >= 1 && day >= r.anchorDay && (day - r.anchorDay) % r.n == 0;
        case RecType::Weekly: return tu::weekday(day) == r.weekday;
        case RecType::Monthly: {
            const tu::Civil c = tu::civilFromDays(day);
            const int dim = tu::daysInMonth(c.y, c.m);
            const int target = (r.monthday <= 0 || r.monthday > dim) ? dim : r.monthday;
            return c.d == target;
        }
    }
    return false;
}

static const Completion* findCompletion(const GameState& g, int taskId, int day) {
    for (const auto& c : g.completions) if (c.taskId == taskId && c.day == day) return &c;
    return nullptr;
}
static const Completion* findAnyCompletion(const GameState& g, int taskId) {
    for (const auto& c : g.completions) if (c.taskId == taskId) return &c;
    return nullptr;
}

std::vector<Occurrence> occurrencesOn(const GameState& g, int day, int nowMinute) {
    std::vector<Occurrence> out;
    for (const auto& t : g.tasks) {
        Occurrence o;
        o.taskId = t.id;
        o.day = day;
        o.win = dueWindow(t);
        if (t.rec.type == RecType::Once) {
            const Completion* c = findAnyCompletion(g, t.id);
            if (c) {
                if (c->day != day) continue;
                o.done = true;
                o.late = c->late;
            } else {
                if (day < t.dueDay) continue;
                o.overdue = day > t.dueDay;
            }
            out.push_back(o);
            continue;
        }
        if (t.paused || day < t.createdDay || !occursOn(t, day)) continue;
        if (const Completion* c = findCompletion(g, t.id, day)) {
            o.done = true;
            o.late = c->late;
        } else {
            o.missed = nowMinute < 0 || nowMinute > o.win.graceEnd;
        }
        out.push_back(o);
    }
    return out;
}

bool isSleepy(const GameState& g, int today) { return g.everActive && today - g.lastActiveDay >= 2; }

void sweep(GameState& g, tu::Time now) {
    const int today = now.day;
    if (g.lastSweepDay < -100000) {
        g.lastSweepDay = today - 1;
    } else {
        const int from = std::max(g.lastSweepDay + 1, today - 400);
        for (int d = from; d <= today - 1; ++d) {
            for (auto& t : g.tasks) {
                if (t.rec.type == RecType::Once || t.paused || t.createdDay > d || !occursOn(t, d)) continue;
                if (!findCompletion(g, t.id, d)) t.streak = 0;
            }
        }
        g.lastSweepDay = today - 1;
    }
    if (g.everActive && today - g.lastActiveDay >= 2) g.globalStreak = 0;
}

int streakBonusPct(const Task& t, const GameState& g) {
    return std::min(50, 5 * t.streak) + std::min(20, 2 * g.globalStreak);
}

// ---------------------------------------------------------------------------
// Friends, XP, eggs
// ---------------------------------------------------------------------------

Result addXp(GameState& g, int friendId, int xp) {
    Result r;
    Friend* f = findFriend(g, friendId);
    if (!f) return r;
    r.ok = true;
    f->xp += xp;
    while (f->level < kMaxLevel && f->xp >= xpToNext(f->level)) {
        f->xp -= xpToNext(f->level);
        f->level++;
        r.messages.push_back(species(f->species).name + " reached level " + std::to_string(f->level) + "!");
        for (;;) {
            const Species& s = species(f->species);
            if (s.evolvesTo < 0 || f->level < s.evolveLevel) break;
            const std::string old = s.name;
            f->species = s.evolvesTo;
            g.dexOwned.insert(f->species);
            r.messages.push_back(old + " evolved into " + species(f->species).name + "!");
        }
    }
    if (f->level >= kMaxLevel) f->xp = 0;
    return r;
}

Result addFriend(GameState& g, int speciesId, int level) {
    Result r;
    r.ok = true;
    if (g.dexOwned.count(speciesId)) {
        const int c = 15 + level;
        g.coins += c;
        r.messages.push_back("Already have " + species(speciesId).name + ": converted to " + std::to_string(c) + " coins.");
        return r;
    }
    Friend f;
    f.id = g.nextFriendId++;
    f.species = speciesId;
    f.level = std::max(1, level);
    g.friends.push_back(f);
    g.dexOwned.insert(speciesId);
    g.dexSeen.insert(speciesId);
    if (g.party.size() < static_cast<size_t>(kPartySize)) g.party.push_back(f.id);
    r.messages.push_back(species(speciesId).name + " joined your friends!");
    return r;
}

Result setPartyMember(GameState& g, int friendId, bool inParty) {
    Result r;
    auto it = std::find(g.party.begin(), g.party.end(), friendId);
    if (inParty) {
        if (it != g.party.end()) { r.ok = true; return r; }
        if (g.party.size() >= static_cast<size_t>(kPartySize)) { r.messages.push_back("Your party is full (6)."); return r; }
        if (!findFriend(g, friendId)) return r;
        g.party.push_back(friendId);
    } else {
        if (it == g.party.end()) { r.ok = true; return r; }
        if (g.party.size() <= 1) { r.messages.push_back("You need at least one friend in the party."); return r; }
        g.party.erase(it);
    }
    r.ok = true;
    return r;
}

static int hatchSpecies(GameState& g) {
    auto rng = makeRng(g);
    const auto bases = baseSpecies();
    std::vector<int> common, rare;
    for (int id : bases) (species(id).rare ? rare : common).push_back(id);
    int chosen = -1;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const bool wantRare = pick(rng, 100) < 6;
        const auto& pool = (wantRare && !rare.empty()) ? rare : common;
        chosen = pool[static_cast<size_t>(pick(rng, static_cast<int>(pool.size())))];
        if (!g.dexOwned.count(chosen)) break;
    }
    return chosen;
}

Result chooseStarter(GameState& g, int speciesId, tu::Time now) {
    Result r;
    if (g.started || !species(speciesId).starter) return r;
    g.started = true;
    r = addFriend(g, speciesId, 1);
    g.eggs.push_back(Egg{});
    g.coins += 20;
    g.lastSweepDay = now.day - 1;
    r.messages.push_back("You also received an Egg and 20 coins. Finish tasks to hatch it!");
    r.ok = true;
    return r;
}

Result buyEgg(GameState& g) {
    Result r;
    if (g.coins < kEggCost) { r.messages.push_back("Not enough coins."); return r; }
    g.coins -= kEggCost;
    g.eggs.push_back(Egg{});
    r.ok = true;
    r.messages.push_back("Bought an Egg. It hatches after 5 completed tasks.");
    return r;
}

Result buyCharm(GameState& g) {
    Result r;
    if (g.coins < kCharmCost) { r.messages.push_back("Not enough coins."); return r; }
    g.coins -= kCharmCost;
    g.charms++;
    r.ok = true;
    r.messages.push_back("Bought a Catch Charm.");
    return r;
}

// ---------------------------------------------------------------------------
// Tasks
// ---------------------------------------------------------------------------

int addTask(GameState& g, Task t, tu::Time now) {
    t.id = g.nextTaskId++;
    t.createdDay = now.day;
    if (t.rec.type == RecType::Once && t.dueDay == 0) t.dueDay = now.day;
    if (t.rec.type == RecType::EveryN) { if (t.rec.n < 1) t.rec.n = 1; t.rec.anchorDay = now.day; }
    g.tasks.push_back(std::move(t));
    return g.nextTaskId - 1;
}

void removeTask(GameState& g, int taskId) {
    g.tasks.erase(std::remove_if(g.tasks.begin(), g.tasks.end(), [&](const Task& t) { return t.id == taskId; }), g.tasks.end());
}

static void markActive(GameState& g, int day) {
    if (g.lastActiveDay == day) return;
    if (g.lastActiveDay == day - 1) g.globalStreak++;
    else g.globalStreak = 1;
    g.lastActiveDay = day;
    g.everActive = true;
}

Result completeTask(GameState& g, int taskId, tu::Time now) {
    Result r;
    Task* t = findTask(g, taskId);
    if (!t) return r;
    const bool once = t->rec.type == RecType::Once;
    if (once) {
        if (findAnyCompletion(g, taskId)) { r.messages.push_back("Already done."); return r; }
    } else {
        if (t->paused || !occursOn(*t, now.day) || now.day < t->createdDay) { r.messages.push_back("This task isn't due today."); return r; }
        if (findCompletion(g, taskId, now.day)) { r.messages.push_back("Already done today."); return r; }
    }
    const DueWindow w = dueWindow(*t);
    const bool late = !once && w.end < 1439 && now.minute > w.end;

    const int bonus = streakBonusPct(*t, g);
    double xp = baseXp(t->effort) * (1.0 + bonus / 100.0);
    if (late) xp *= 0.5;
    const int xpInt = std::max(1, static_cast<int>(xp));

    if (!once) t->streak++;
    markActive(g, now.day);
    g.totalTasksDone++;
    g.completions.push_back(Completion{taskId, now.day, now.minute, late});
    questEvent(g, QEvent::TaskCompleted, -1, 1);

    const int energy = energyFor(t->effort);
    const int coins = coinsFor(t->effort);
    g.energy += energy;
    g.coins += coins;
    r.ok = true;
    r.messages.push_back("Done: " + t->title + (late ? " (late, half XP)" : ""));
    std::string reward = "+" + std::to_string(xpInt) + " XP, +" + std::to_string(energy) + " Energy, +" + std::to_string(coins) + " coins";
    if (bonus > 0) reward += " (streak +" + std::to_string(bonus) + "%)";
    r.messages.push_back(reward);

    int target = t->assignedTo;
    if (!findFriend(g, target)) target = leadFriendId(g);
    if (target >= 0) {
        const Result xr = addXp(g, target, xpInt);
        r.messages.insert(r.messages.end(), xr.messages.begin(), xr.messages.end());
    }

    for (size_t i = 0; i < g.eggs.size();) {
        if (++g.eggs[i].progress >= g.eggs[i].needed) {
            g.eggs.erase(g.eggs.begin() + static_cast<long>(i));
            const int sid = hatchSpecies(g);
            r.messages.push_back("An egg hatched!");
            const Result hr = addFriend(g, sid, 1);
            r.messages.insert(r.messages.end(), hr.messages.begin(), hr.messages.end());
        } else {
            ++i;
        }
    }
    return r;
}

// ---------------------------------------------------------------------------
// Reminders
// ---------------------------------------------------------------------------

bool inQuietHours(const Settings& s, int minute) {
    if (s.quietStart == s.quietEnd) return false;
    if (s.quietStart > s.quietEnd) return minute >= s.quietStart || minute < s.quietEnd;
    return minute >= s.quietStart && minute < s.quietEnd;
}

static ReminderState& reminderFor(GameState& g, int taskId, int day) {
    for (auto& r : g.reminders) if (r.taskId == taskId && r.day == day) return r;
    g.reminders.push_back(ReminderState{taskId, day, 0, 0, false});
    return g.reminders.back();
}

std::vector<ReminderMsg> pollReminders(GameState& g, tu::Time now) {
    std::vector<ReminderMsg> out;
    g.reminders.erase(std::remove_if(g.reminders.begin(), g.reminders.end(), [&](const ReminderState& r) { return r.day < now.day - 2; }), g.reminders.end());
    if (inQuietHours(g.settings, now.minute)) return out;

    for (const auto& t : g.tasks) {
        if (!t.remind || t.paused || (t.targetMinute < 0 && t.window == Window::Any)) continue;
        if (t.rec.type != RecType::Once ? (now.day < t.createdDay || !occursOn(t, now.day)) : (now.day != t.dueDay)) continue;
        if (t.rec.type == RecType::Once ? findAnyCompletion(g, t.id) != nullptr : findCompletion(g, t.id, now.day) != nullptr) continue;
        const DueWindow w = dueWindow(t);
        if (now.minute > w.graceEnd) continue;

        ReminderState& st = reminderFor(g, t.id, now.day);
        if (st.dismissed) continue;
        if (st.snoozeUntil > 0) {
            if (now.abs() < st.snoozeUntil) continue;
            st.snoozeUntil = 0;
            out.push_back({t.id, "Snoozed reminder: " + t.title});
            continue;
        }
        std::vector<int> times = {w.start, w.start + 30, w.start + 120};
        if (w.end < 1439 && w.end - 15 > w.start + 120) times.push_back(w.end - 15);
        int latest = -1;
        for (size_t i = 0; i < times.size(); ++i)
            if (times[i] <= now.minute && static_cast<int>(i) >= st.stage) latest = static_cast<int>(i);
        if (latest < 0) continue;
        out.push_back({t.id, (latest == 0 ? "Time for: " : "Still to do: ") + t.title});
        st.stage = latest + 1;
    }
    return out;
}

void snoozeReminder(GameState& g, int taskId, int day, tu::Time now, int minutes) {
    ReminderState& st = reminderFor(g, taskId, day);
    st.snoozeUntil = now.abs() + minutes;
}

void dismissReminder(GameState& g, int taskId, int day) { reminderFor(g, taskId, day).dismissed = true; }

// ---------------------------------------------------------------------------
// Battles
// ---------------------------------------------------------------------------

int energyCost(BattleMode m) { return m == BattleMode::Wild ? 1 : m == BattleMode::Duel ? 2 : 5; }
bool bossUnlocked(const GameState& g) { return g.globalStreak >= 3; }
bool areaUnlocked(const GameState& g, int areaId) {
    return areaId >= 0 && areaId < kAreaCount && g.battlesWon >= area(areaId).unlockWins;
}

namespace {
int entryLevel(const Species& s) {
    if (s.stage <= 1) return 1;
    for (const auto& p : allSpecies())
        if (p.evolvesTo == s.id) return p.evolveLevel;
    return 1;
}

// One species per line that is valid at this level (its current evolution form), plus optionally rares.
std::vector<int> candidatesFor(int level, bool rares, bool finalsOnly, int habitat) {
    std::vector<int> out;
    for (const auto& s : allSpecies()) {
        if ((s.habitats & habitat) == 0) continue;
        if (s.rare) { if (rares && level >= 5) out.push_back(s.id); continue; }
        if (finalsOnly) { if (s.evolvesTo < 0) out.push_back(s.id); continue; }
        if (entryLevel(s) <= level && (s.evolvesTo < 0 || level < s.evolveLevel)) out.push_back(s.id);
    }
    return out;
}
}  // namespace

std::vector<int> creaturePool(int level, bool rares, bool finalsOnly, int habitatMask) { return candidatesFor(level, rares, finalsOnly, habitatMask); }

bool startBattle(GameState& g, BattleMode mode, int areaId, tu::Time now, std::unique_ptr<Battle>& out, std::string& why) {
    std::vector<Fighter> mine;
    int levelSum = 0;
    const bool sleepy = isSleepy(g, now.day);
    for (int id : g.party) {
        const Friend* f = findFriend(g, id);
        if (!f) continue;
        mine.push_back(makeFighter(f->species, f->level, sleepy, f->id, f->item));
        levelSum += f->level;
    }
    if (mine.empty()) { why = "You need at least one friend first."; return false; }
    if (!areaUnlocked(g, areaId)) { why = "That area isn't unlocked yet."; return false; }
    if (mode == BattleMode::Boss && !bossUnlocked(g)) { why = "Bosses unlock with a 3-day streak."; return false; }
    const int cost = energyCost(mode);
    if (g.energy < cost) { why = "Need " + std::to_string(cost) + " Energy (you have " + std::to_string(g.energy) + ")."; return false; }
    g.energy -= cost;
    g.lastArea = areaId;
    const Area& ar = area(areaId);

    auto rng = makeRng(g);
    const int avg = std::max(1, static_cast<int>(std::lround(static_cast<double>(levelSum) / static_cast<double>(mine.size()))));
    std::vector<Fighter> foes;
    int count = 1;
    switch (mode) {
        // Foes scale with your team so a lone early friend isn't thrown at three wild friends at once.
        case BattleMode::Wild: count = std::min(1 + pick(rng, 3), static_cast<int>(mine.size())); break;
        case BattleMode::Duel: count = static_cast<int>(mine.size()); break;
        case BattleMode::Boss: count = static_cast<int>(mine.size()) + 1; break;
    }
    count = std::min(count, kPartySize);
    for (int i = 0; i < count; ++i) {
        int level;
        std::vector<int> pool;
        if (mode == BattleMode::Boss) {
            level = std::min(kMaxLevel, avg + 4 + ar.levelBonus);
            pool = candidatesFor(std::max(level, 33), true, true, ar.habitat);
        } else {
            level = std::min(kMaxLevel, std::max(1, avg + ar.levelBonus + (mode == BattleMode::Wild ? pick(rng, 3) - 1 : pick(rng, 3))));
            pool = candidatesFor(level, pick(rng, 100) < 8, false, ar.habitat);
        }
        if (pool.empty()) pool = candidatesFor(level, true, false, 63);
        const int sid = pool[static_cast<size_t>(pick(rng, static_cast<int>(pool.size())))];
        foes.push_back(makeFighter(sid, level));
        g.dexSeen.insert(sid);
    }
    out = std::make_unique<Battle>(std::move(mine), std::move(foes), static_cast<uint32_t>(rng()), mode == BattleMode::Wild, mode == BattleMode::Boss);
    out->autoReplacePlayer = false;
    out->areaId = areaId;
    return true;
}

double catchChance(const Fighter& foe) {
    return std::clamp(0.25 + 0.55 * (1.0 - foe.hpPct()), 0.1, 0.9);
}

bool useCharm(GameState& g, Battle& b, int foeSlot) {
    if (g.charms <= 0 || !b.wild || !b.slotFilled(1, foeSlot)) return false;
    g.charms--;
    return b.tryCatch(foeSlot, catchChance(b.fighter(1, foeSlot)));
}

Result finishBattle(GameState& g, const Battle& b, BattleMode mode) {
    Result r;
    r.ok = true;
    for (const auto& c : b.caught) {
        const Result cr = addFriend(g, c.species, c.level);
        r.messages.insert(r.messages.end(), cr.messages.begin(), cr.messages.end());
        questEvent(g, QEvent::CreatureCaught, -1, 1);
    }
    if (!b.over()) return r;
    g.battlesPlayed++;
    if (b.winner != 0) {
        r.messages.push_back("You were defeated. Your friends are okay and fully healed.");
        return r;
    }
    g.battlesWon++;
    questEvent(g, QEvent::BattleWon, -100, 1);
    int lvlSum = 0, n = 0;
    for (const auto& f : b.sides[1].team) { lvlSum += f.level; ++n; }
    const int avg = n > 0 ? lvlSum / n : 1;
    int coins = 0;
    switch (mode) {
        case BattleMode::Wild: coins = 4 * n + avg; break;
        case BattleMode::Duel: coins = 20 + 2 * avg; break;
        case BattleMode::Boss: coins = 60 + 3 * avg; break;
    }
    coins = static_cast<int>(coins * area(b.areaId).coinMult);
    g.coins += coins;
    r.messages.push_back("Victory! +" + std::to_string(coins) + " coins.");
    auto rng = makeRng(g);
    if (mode == BattleMode::Duel && pick(rng, 100) < 35) {
        g.eggs.push_back(Egg{});
        r.messages.push_back("The trainer gave you an Egg!");
    }
    if (mode == BattleMode::Boss) {
        g.bossesWon++;
        std::vector<int> unowned;
        for (const auto& s : allSpecies())
            if (s.rare && !g.dexOwned.count(s.id)) unowned.push_back(s.id);
        if (unowned.empty()) {
            g.coins += 100;
            r.messages.push_back("Boss reward: +100 coins.");
        } else {
            const int sid = unowned[static_cast<size_t>(pick(rng, static_cast<int>(unowned.size())))];
            const Result cr = addFriend(g, sid, std::max(5, avg - 2));
            r.messages.insert(r.messages.end(), cr.messages.begin(), cr.messages.end());
        }
    }
    return r;
}

// ---------------------------------------------------------------------------
// Items and dungeons
// ---------------------------------------------------------------------------

Result equipItem(GameState& g, int friendId, int itemId) {
    Result r;
    Friend* f = findFriend(g, friendId);
    if (!f) return r;
    if (itemId >= ItCount) return r;
    if (itemId >= 0 && g.bag[static_cast<size_t>(itemId)] <= 0) { r.messages.push_back("You don't have that item."); return r; }
    if (f->item >= 0) g.bag[static_cast<size_t>(f->item)]++;
    f->item = -1;
    if (itemId >= 0) {
        g.bag[static_cast<size_t>(itemId)]--;
        f->item = itemId;
    }
    r.ok = true;
    return r;
}

const DungeonDef& dungeon(int id) {
    static const DungeonDef defs[kDungeonCount] = {
        {0, "Mossy Burrow", "A cosy tangle of roots and tunnels under the meadow.", 0, 3, 0, 2, 3},
        {1, "Mushroom Hollow", "Spore-filled caves where the damp never lifts.", 1, 4, 1, 6, 4},
        {2, "Crystal Depths", "Echoing galleries of glittering stone and old machinery.", 2, 4, 2, 12, 4},
        {3, "Sunken Grotto", "A flooded temple under the shore; watch your footing.", 3, 5, 3, 18, 5},
        {4, "Frostbound Spire", "A frozen tower that climbs into the storm.", 4, 5, 4, 26, 5},
        {5, "Ember Vault", "The sealed treasury of the ruins, guarded by time itself.", 5, 6, 6, 36, 6},
    };
    return defs[std::clamp(id, 0, kDungeonCount - 1)];
}

bool dungeonUnlocked(const GameState& g, int id) {
    return id >= 0 && id < kDungeonCount && g.battlesWon >= dungeon(id).unlockWins;
}

namespace {
int rollItem(std::mt19937& rng, int tier, int minRarity) {
    // Rarer loot becomes more likely in deeper dungeons.
    const int w[3] = {std::max(5, 60 - 6 * tier), 30 + 2 * tier, 10 + 4 * tier};
    for (int tries = 0; tries < 20; ++tries) {
        int roll = pick(rng, w[0] + w[1] + w[2]);
        int rarity = roll < w[0] ? 0 : roll < w[0] + w[1] ? 1 : 2;
        if (rarity < minRarity) rarity = minRarity;
        std::vector<int> pool;
        for (int i = 0; i < ItCount; ++i) if (itemInfo(i).rarity == rarity) pool.push_back(i);
        if (!pool.empty()) return pool[static_cast<size_t>(pick(rng, static_cast<int>(pool.size())))];
    }
    return 0;
}

std::unique_ptr<Battle> buildSpecialFloor(GameState& g, const DungeonRun& run, std::mt19937& rng) {
    int levelSum = 0;
    for (const auto& f : run.team) levelSum += f.level;
    const int n = std::max(1, static_cast<int>(run.team.size()));
    const int avg = std::max(1, static_cast<int>(std::lround(static_cast<double>(levelSum) / n)));
    const bool arena = run.kind == 2;
    const bool last = arena ? run.floor >= 3 : run.floor % 5 == 0;   // the arena's final round, or every fifth floor of the tower
    const int level = std::clamp(arena ? avg + run.floor : avg + run.floor * 3 / 2, 1, kMaxLevel);
    const int count = std::clamp(std::min(n, 3) + (!arena && run.floor >= 10 ? 1 : 0), 1, 4);
    std::vector<Fighter> foes;
    std::vector<int> pool = candidatesFor(std::max(level, last ? 33 : level), last, last && !arena, 63);
    if (pool.empty()) pool = candidatesFor(level, true, false, 63);
    for (int i = 0; i < count; ++i) {
        const int sid = pool[static_cast<size_t>(pick(rng, static_cast<int>(pool.size())))];
        foes.push_back(makeFighter(sid, std::clamp(level + (last ? 2 : pick(rng, 3) - 1), 1, kMaxLevel)));
        g.dexSeen.insert(sid);
    }
    auto b = std::make_unique<Battle>(run.team, std::move(foes), static_cast<uint32_t>(rng()), false, last);
    b->autoReplacePlayer = false;
    return b;
}

std::unique_ptr<Battle> buildFloor(GameState& g, const DungeonRun& run, std::mt19937& rng) {
    if (run.kind != 0) return buildSpecialFloor(g, run, rng);
    const DungeonDef& d = dungeon(run.dungeon);
    const Area& ar = area(d.area);
    const bool last = run.floor >= d.floors;
    int levelSum = 0, alive = 0;
    for (const auto& f : run.team) { levelSum += f.level; if (f.alive()) ++alive; }
    const int n = std::max(1, static_cast<int>(run.team.size()));
    const int avg = std::max(1, static_cast<int>(std::lround(static_cast<double>(levelSum) / n)));
    // Regular floors are 2 to 3 foes (never more than your party); the guardian is a team of 3.
    int count = last ? std::min(n, 3) : std::min(n, 2 + run.floor / 3);
    count = std::max(1, count);
    count = std::min(count, kPartySize);
    std::vector<Fighter> foes;
    for (int i = 0; i < count; ++i) {
        const int level = std::min(kMaxLevel, std::max(1, avg + d.levelBonus + (run.floor - 1) / 2 + (last ? 2 : pick(rng, 3) - 1)));
        std::vector<int> pool = candidatesFor(level, last || pick(rng, 100) < 10, false, ar.habitat);
        if (pool.empty()) pool = candidatesFor(level, true, false, 63);
        const int sid = pool[static_cast<size_t>(pick(rng, static_cast<int>(pool.size())))];
        foes.push_back(makeFighter(sid, level));
        g.dexSeen.insert(sid);
    }
    auto b = std::make_unique<Battle>(run.team, std::move(foes), static_cast<uint32_t>(rng()), false, last);
    b->autoReplacePlayer = false;
    b->areaId = d.area;
    return b;
}
}  // namespace

bool startDungeon(GameState& g, int id, tu::Time now, DungeonRun& run, std::unique_ptr<Battle>& out, std::string& why) {
    if (!dungeonUnlocked(g, id)) { why = "That dungeon isn't unlocked yet."; return false; }
    const DungeonDef& d = dungeon(id);
    if (g.energy < d.energy) { why = "Need " + std::to_string(d.energy) + " Energy (you have " + std::to_string(g.energy) + ")."; return false; }
    run = DungeonRun{};
    const bool sleepy = isSleepy(g, now.day);
    for (int fid : g.party) {
        const Friend* f = findFriend(g, fid);
        if (f) run.team.push_back(makeFighter(f->species, f->level, sleepy, f->id, f->item));
    }
    if (run.team.empty()) { why = "You need at least one friend first."; return false; }
    g.energy -= d.energy;
    g.lastDungeon = id;
    run.active = true;
    run.dungeon = id;
    run.floor = 1;
    auto rng = makeRng(g);
    out = buildFloor(g, run, rng);
    return true;
}

bool startSpecialRun(GameState& g, int kind, tu::Time now, DungeonRun& run, std::unique_ptr<Battle>& out, std::string& why) {
    const int cost = 3;
    if (g.energy < cost) { why = "Need " + std::to_string(cost) + " Energy (you have " + std::to_string(g.energy) + ")."; return false; }
    run = DungeonRun{};
    const bool sleepy = isSleepy(g, now.day);
    for (int fid : g.party) {
        const Friend* f = findFriend(g, fid);
        if (f) run.team.push_back(makeFighter(f->species, f->level, sleepy, f->id, f->item));
    }
    if (run.team.empty()) { why = "You need at least one friend first."; return false; }
    g.energy -= cost;
    run.active = true;
    run.kind = kind;
    run.floor = 1;
    auto rng = makeRng(g);
    out = buildFloor(g, run, rng);
    return true;
}

std::string runName(const DungeonRun& run) { return run.kind == 1 ? "Endless Tower" : run.kind == 2 ? "Arena" : dungeon(run.dungeon).name; }
int runFloors(const DungeonRun& run) { return run.kind == 1 ? 0 : run.kind == 2 ? 3 : dungeon(run.dungeon).floors; }

Result dungeonCollect(GameState& g, DungeonRun& run, bool cleared) {
    Result r;
    r.ok = true;
    int coins = run.coins;
    if (!cleared) coins /= 2;
    g.coins += coins;
    if (coins > 0) r.messages.push_back("Loot: +" + std::to_string(coins) + " coins.");
    for (int it : run.items) {
        g.bag[static_cast<size_t>(it)]++;
        r.messages.push_back(std::string("Loot: ") + itemInfo(it).name + " (" + rarityName(itemInfo(it).rarity) + ")");
    }
    if (cleared) for (int i = 0; i < run.eggs; ++i) { g.eggs.push_back(Egg{}); r.messages.push_back("Loot: an Egg!"); }
    if (cleared && run.kind == 0) { g.dungeonsCleared++; questEvent(g, QEvent::DungeonCleared, run.dungeon, 1); }
    if (cleared && run.kind == 2) questEvent(g, QEvent::DungeonCleared, 200, 1);
    run.active = false;
    run.coins = 0;
    run.items.clear();
    run.eggs = 0;
    return r;
}

Result dungeonFloorOver(GameState& g, DungeonRun& run, const Battle& b, std::unique_ptr<Battle>& next) {
    Result r;
    r.ok = true;
    next.reset();
    g.battlesPlayed++;
    if (b.winner != 0) {
        r.messages.push_back("Your party was driven out of the dungeon. Half the coins and all the items you found are kept.");
        const Result c = dungeonCollect(g, run, false);
        r.messages.insert(r.messages.end(), c.messages.begin(), c.messages.end());
        return r;
    }
    g.battlesWon++;
    const DungeonDef& d = dungeon(run.dungeon);
    auto rng = makeRng(g);
    if (run.kind != 0) {   // the tower and the arena
        const bool arena = run.kind == 2;
        const bool last = arena && run.floor >= 3;
        const int coins = arena ? 25 * run.floor : 8 + 4 * run.floor + (run.floor % 5 == 0 ? 40 : 0);
        run.coins += coins;
        r.messages.push_back((arena ? "Round " : "Floor ") + std::to_string(run.floor) + " cleared: " + std::to_string(coins) + " coins.");
        if (!arena) {
            g.world.bestEndless = std::max(g.world.bestEndless, run.floor);
            if (run.floor % 5 == 0) {
                const int it = rollItem(rng, std::min(5, run.floor / 5), run.floor >= 10 ? 1 : 0);
                run.items.push_back(it);
                r.messages.push_back(std::string("Milestone! Found: ") + itemInfo(it).name + " (" + rarityName(itemInfo(it).rarity) + ")");
            }
        }
        if (last) {
            run.coins += 150;
            g.world.reputation += 10;
            r.messages.push_back("You win the tournament! +150 coins and +10 reputation.");
            const Result c = dungeonCollect(g, run, true);
            r.messages.insert(r.messages.end(), c.messages.begin(), c.messages.end());
            return r;
        }
        run.team = b.sides[0].team;
        for (Fighter& f : run.team) {
            f.clearStatuses();
            for (int& cdv : f.cd) cdv = 0;
            for (bool& u : f.used) u = false;
            f.lastMove = -1; f.lastDamageTaken = 0; f.abUsed = false;
            if (f.alive()) f.hp = std::min(f.maxHp, f.hp + std::max(1, f.maxHp * 25 / 100));
        }
        run.floor++;
        next = buildFloor(g, run, rng);
        r.messages.push_back("Your party recovers a little and goes on to " + std::string(arena ? "round " : "floor ") + std::to_string(run.floor) + ".");
        return r;
    }
    const int tier = run.dungeon;
    const bool last = run.floor >= d.floors;
    const int coins = static_cast<int>((10 + 5 * run.floor) * (1.0 + 0.35 * tier)) + (last ? 40 + 10 * tier : 0);
    run.coins += coins;
    r.messages.push_back("Floor " + std::to_string(run.floor) + " cleared: found " + std::to_string(coins) + " coins.");
    if (last || pick(rng, 100) < 30 + 5 * tier) {
        const int it = rollItem(rng, tier, last ? 1 : 0);
        run.items.push_back(it);
        r.messages.push_back(std::string("Found: ") + itemInfo(it).name + " (" + rarityName(itemInfo(it).rarity) + ")");
    }
    if (last) {
        if (pick(rng, 100) < 20 + 5 * tier) run.items.push_back(rollItem(rng, tier, 0));
        if (pick(rng, 100) < 30) run.eggs++;
        r.messages.push_back("The guardian falls. The dungeon is cleared!");
        const Result c = dungeonCollect(g, run, true);
        r.messages.insert(r.messages.end(), c.messages.begin(), c.messages.end());
        return r;
    }
    // Carry the party into the next floor: HP stays, with a little recovery; statuses and cooldowns reset.
    run.team = b.sides[0].team;
    for (Fighter& f : run.team) {
        f.clearStatuses();
        for (int& c : f.cd) c = 0;
        for (bool& u : f.used) u = false;
        f.lastMove = -1;
        f.lastDamageTaken = 0;
        f.abUsed = false;
        if (f.alive()) f.hp = std::min(f.maxHp, f.hp + std::max(1, f.maxHp * 25 / 100));
    }
    run.floor++;
    next = buildFloor(g, run, rng);
    r.messages.push_back("Your party recovers a little and descends to floor " + std::to_string(run.floor) + ".");
    return r;
}

// ---------------------------------------------------------------------------
// Save / load
// ---------------------------------------------------------------------------

json::Value toJson(const GameState& g) {
    using json::Value;
    Value o = Value::object();
    o["version"] = g.version;
    o["started"] = g.started;
    o["energy"] = g.energy;
    o["coins"] = g.coins;
    o["charms"] = g.charms;
    o["globalStreak"] = g.globalStreak;
    o["lastActiveDay"] = g.lastActiveDay;
    o["everActive"] = g.everActive;
    o["nextTaskId"] = g.nextTaskId;
    o["nextFriendId"] = g.nextFriendId;
    o["lastSweepDay"] = g.lastSweepDay;
    o["totalTasksDone"] = g.totalTasksDone;
    o["bossesWon"] = g.bossesWon;
    o["battlesWon"] = g.battlesWon;
    o["battlesPlayed"] = g.battlesPlayed;
    o["lastArea"] = g.lastArea;
    o["lastDungeon"] = g.lastDungeon;
    {
        Value w = Value::object();
        w["map"] = g.world.map; w["x"] = g.world.x; w["y"] = g.world.y;
        auto ints = [](const std::set<int>& s) { Value v = Value::array(); for (int n : s) v.push(n); return v; };
        w["visited"] = ints(g.world.visited);
        w["chests"] = ints(g.world.chests);
        w["flags"] = ints(g.world.flags);
        w["trainers"] = ints(g.world.trainersBeaten);
        w["rocks"] = ints(g.world.rocksBroken);
        w["museum"] = ints(g.world.museumClaimed);
        Value nr = Value::array();
        for (const auto& kv : g.world.nodeReady) { Value p = Value::array(); p.push(kv.first); p.push(kv.second); nr.push(p); }
        w["nodes"] = nr;
        Value sp = Value::array();
        for (const auto& kv : g.world.spawns) { Value p = Value::array(); p.push(kv.first); p.push(kv.second.readyAt); p.push(kv.second.count); sp.push(p); }
        w["spawns"] = sp;
        w["townFund"] = g.world.townFund; w["reputation"] = g.world.reputation; w["bestEndless"] = g.world.bestEndless;
        w["bank"] = g.world.bank; w["bankDay"] = g.world.bankDay; w["expCounter"] = g.world.expeditionCounter;
        Value farm = Value::array();
        for (long long f : g.world.farmReady) farm.push(f);
        w["farm"] = farm;
        {
            const ExpeditionState& e = g.world.expedition;
            Value x = Value::object();
            x["active"] = e.active; x["story"] = e.story; x["seed"] = static_cast<long long>(e.seed); x["current"] = e.current;
            x["visited"] = ints(e.visited); x["cleared"] = ints(e.cleared);
            x["coins"] = e.coins; x["paid"] = e.rewardPaid; x["boss"] = e.bossDown;
            Value it = Value::array(); for (int n : e.items) it.push(n); x["items"] = it;
            Value hp = Value::array(); for (int n : e.hpPct) hp.push(n); x["hp"] = hp;
            w["expedition"] = x;
        }
        o["world"] = w;
        Value mats = Value::array();
        for (int n : g.materials) mats.push(n);
        o["materials"] = mats;
        Value qs = Value::array();
        for (const auto& q : g.quests) {
            Value v = Value::object();
            v["id"] = q.id; v["status"] = q.status;
            Value pr = Value::array();
            for (int p : q.progress) pr.push(p);
            v["progress"] = pr;
            qs.push(v);
        }
        o["quests"] = qs;
    }
    {
        Value pl = Value::object();
        pl["nextId"] = g.planner.nextId;
        Value blocks = Value::array();
        for (const auto& b : g.planner.blocks) {
            Value v = Value::object();
            v["id"] = b.id; v["kind"] = static_cast<int>(b.kind); v["title"] = b.title; v["color"] = b.color; v["rgb"] = b.rgb;
            { Value tg = Value::array(); for (const auto& x : b.tags) tg.push(x); v["tags"] = tg; }
            v["x"] = static_cast<double>(b.x); v["y"] = static_cast<double>(b.y); v["w"] = static_cast<double>(b.w); v["parent"] = b.parent;
            Value items = Value::array();
            for (int t : b.items) items.push(t);
            v["items"] = items;
            blocks.push(v);
        }
        pl["blocks"] = blocks;
        Value links = Value::array();
        for (const auto& l : g.planner.links) { Value v = Value::array(); v.push(l.from); v.push(l.to); links.push(v); }
        pl["links"] = links;
        o["planner"] = pl;
    }
    o["dungeonsCleared"] = g.dungeonsCleared;
    {
        Value bag = Value::array();
        for (int n : g.bag) bag.push(n);
        o["bag"] = bag;
    }
    o["rngSeed"] = static_cast<long long>(g.rngSeed);

    Value st = Value::object();
    st["confirmDone"] = g.settings.confirmDone;
    st["notifications"] = g.settings.notifications;
    st["calmWorld"] = g.settings.calmWorld;
    st["largeWorld"] = g.settings.largeWorld;
    st["quietStart"] = g.settings.quietStart;
    st["quietEnd"] = g.settings.quietEnd;
    o["settings"] = st;

    Value tasks = Value::array();
    for (const auto& t : g.tasks) {
        Value v = Value::object();
        v["id"] = t.id;
        v["title"] = t.title;
        v["effort"] = static_cast<int>(t.effort);
        v["category"] = t.category;
        { Value tg = Value::array(); for (const auto& x : t.tags) tg.push(x); v["tags"] = tg; }
        v["assignedTo"] = t.assignedTo;
        v["targetMinute"] = t.targetMinute;
        v["window"] = static_cast<int>(t.window);
        v["remind"] = t.remind;
        v["paused"] = t.paused;
        v["streak"] = t.streak;
        v["createdDay"] = t.createdDay;
        v["dueDay"] = t.dueDay;
        v["recType"] = static_cast<int>(t.rec.type);
        v["recMask"] = t.rec.weekdayMask;
        v["recN"] = t.rec.n;
        v["recWeekday"] = t.rec.weekday;
        v["recMonthday"] = t.rec.monthday;
        v["recAnchor"] = t.rec.anchorDay;
        tasks.push(v);
    }
    o["tasks"] = tasks;

    Value comps = Value::array();
    for (const auto& c : g.completions) {
        Value v = Value::array();
        v.push(c.taskId); v.push(c.day); v.push(c.minute); v.push(c.late);
        comps.push(v);
    }
    o["completions"] = comps;

    Value friends = Value::array();
    for (const auto& f : g.friends) {
        Value v = Value::object();
        v["id"] = f.id; v["species"] = f.species; v["level"] = f.level; v["xp"] = f.xp; v["item"] = f.item;
        friends.push(v);
    }
    o["friends"] = friends;

    Value party = Value::array();
    for (int id : g.party) party.push(id);
    o["party"] = party;

    Value eggs = Value::array();
    for (const auto& e : g.eggs) {
        Value v = Value::object();
        v["progress"] = e.progress; v["needed"] = e.needed;
        eggs.push(v);
    }
    o["eggs"] = eggs;

    Value owned = Value::array(), seen = Value::array();
    for (int s : g.dexOwned) owned.push(s);
    for (int s : g.dexSeen) seen.push(s);
    o["dexOwned"] = owned;
    o["dexSeen"] = seen;

    Value rem = Value::array();
    for (const auto& r : g.reminders) {
        Value v = Value::object();
        v["taskId"] = r.taskId; v["day"] = r.day; v["stage"] = r.stage;
        v["snoozeUntil"] = r.snoozeUntil; v["dismissed"] = r.dismissed;
        rem.push(v);
    }
    o["reminders"] = rem;
    return o;
}

bool fromJson(const json::Value& o, GameState& g) {
    if (o.type != json::Value::Type::Object) return false;
    GameState n;
    n.version = o.at("version").asInt(1);
    n.started = o.at("started").asBool();
    n.energy = o.at("energy").asInt();
    n.coins = o.at("coins").asInt();
    n.charms = o.at("charms").asInt();
    n.globalStreak = o.at("globalStreak").asInt();
    n.lastActiveDay = o.at("lastActiveDay").asInt(-1000000);
    n.everActive = o.at("everActive").asBool();
    n.nextTaskId = o.at("nextTaskId").asInt(1);
    n.nextFriendId = o.at("nextFriendId").asInt(1);
    n.lastSweepDay = o.at("lastSweepDay").asInt(-1000000);
    n.totalTasksDone = o.at("totalTasksDone").asInt();
    n.bossesWon = o.at("bossesWon").asInt();
    n.battlesWon = o.at("battlesWon").asInt();
    n.battlesPlayed = o.at("battlesPlayed").asInt();
    n.lastArea = std::clamp(o.at("lastArea").asInt(), 0, kAreaCount - 1);
    n.lastDungeon = std::clamp(o.at("lastDungeon").asInt(), 0, kDungeonCount - 1);
    {   // overworld, materials and quests: all optional, so older saves simply start with defaults
        const auto& w = o.at("world");
        n.world.map = std::clamp(w.at("map").asInt(0), 0, kWorldMaps - 1);
        n.world.x = w.at("x").asInt(-1);
        n.world.y = w.at("y").asInt(-1);
        for (const auto& v : w.at("visited").arr()) { const int m = v.asInt(-1); if (m >= 0 && m < kWorldMaps) n.world.visited.insert(m); }
        for (const auto& v : w.at("chests").arr()) { const Entity* e = worldEntity(v.asInt(-1)); if (e && e->kind == EntKind::Chest) n.world.chests.insert(e->id); }
        for (const auto& v : w.at("flags").arr()) { const int f = v.asInt(-1); if (f >= 100 && f < 300) n.world.flags.insert(f); }
        for (const auto& v : w.at("trainers").arr()) { const Entity* e = worldEntity(v.asInt(-1)); if (e && e->kind == EntKind::Trainer) n.world.trainersBeaten.insert(e->id); }
        for (const auto& v : w.at("rocks").arr()) {
            const int k = v.asInt(-1), m = k / 10000, y = (k / 100) % 100, x = k % 100;
            if (k >= 0 && m < kWorldMaps && worldMap(m).at(x, y) == Tile::Rock) n.world.rocksBroken.insert(k);
        }
        for (const auto& v : w.at("museum").arr()) { const int i = v.asInt(-1); if (i >= 0 && i < static_cast<int>(museumMilestones().size())) n.world.museumClaimed.insert(i); }
        for (const auto& v : w.at("nodes").arr()) {
            const Entity* e = v.arr().size() >= 2 ? worldEntity(v.arr()[0].asInt(-1)) : nullptr;
            if (e && (e->kind == EntKind::Node || e->kind == EntKind::Fish)) n.world.nodeReady[e->id] = v.arr()[1].asInt64();
        }
        for (const auto& v : w.at("spawns").arr()) {
            const Entity* e = v.arr().size() >= 3 ? worldEntity(v.arr()[0].asInt(-1)) : nullptr;
            if (e && e->kind == EntKind::Creature) n.world.spawns[e->id] = SpawnState{v.arr()[1].asInt64(), std::max(0, v.arr()[2].asInt())};
        }
        n.world.townFund = std::max(0, w.at("townFund").asInt());
        n.world.reputation = std::max(0, w.at("reputation").asInt());
        n.world.bestEndless = std::max(0, w.at("bestEndless").asInt());
        n.world.bank = std::max(0, w.at("bank").asInt());
        n.world.bankDay = w.at("bankDay").asInt();
        n.world.expeditionCounter = std::max(0, w.at("expCounter").asInt());
        for (size_t i = 0; i < w.at("farm").arr().size() && i < static_cast<size_t>(kFarmPlots); ++i) n.world.farmReady[i] = std::max<long long>(0, w.at("farm").arr()[i].asInt64());
        {
            const auto& x = w.at("expedition");
            ExpeditionState e;
            e.active = x.at("active").asBool();
            e.story = x.at("story").asBool();
            e.seed = static_cast<uint32_t>(x.at("seed").asInt64());
            e.current = x.at("current").asInt();
            for (const auto& v : x.at("visited").arr()) e.visited.insert(v.asInt());
            for (const auto& v : x.at("cleared").arr()) e.cleared.insert(v.asInt());
            e.coins = std::max(0, x.at("coins").asInt());
            e.rewardPaid = x.at("paid").asBool();
            e.bossDown = x.at("boss").asBool();
            for (const auto& v : x.at("items").arr()) { const int it = v.asInt(-1); if (it >= 0 && it < ItCount) e.items.push_back(it); }
            for (const auto& v : x.at("hp").arr()) e.hpPct.push_back(std::clamp(v.asInt(100), 0, 100));
            const auto rooms = buildExpeditionRooms(e.seed, e.story);
            if (e.active && (e.current < 0 || e.current >= static_cast<int>(rooms.size()) || e.rewardPaid)) e = ExpeditionState{};   // a damaged run is dropped rather than trusted
            n.world.expedition = std::move(e);
        }
        for (size_t i = 0; i < o.at("materials").arr().size() && i < n.materials.size(); ++i) n.materials[i] = std::max(0, o.at("materials").arr()[i].asInt());
        for (const auto& v : o.at("quests").arr()) {
            const QuestDef* d = questDef(v.at("id").asInt(-1));
            if (!d) continue;
            QuestState s;
            s.id = d->id;
            s.status = std::clamp(v.at("status").asInt(2), 2, 4);
            for (const auto& p : v.at("progress").arr()) s.progress.push_back(std::max(0, p.asInt()));
            s.progress.resize(d->obj.size(), 0);
            n.quests.push_back(std::move(s));
        }
    }
    {
        const auto& pl = o.at("planner");
        n.planner.nextId = std::max(1, pl.at("nextId").asInt(1));
        for (const auto& v : pl.at("blocks").arr()) {
            Block b;
            b.id = v.at("id").asInt();
            b.kind = static_cast<BlockKind>(std::clamp(v.at("kind").asInt(), 0, 2));
            b.title = v.at("title").asStr();
            b.color = std::clamp(v.at("color").asInt(), 0, kBlockColors - 1);
            b.rgb = v.at("rgb").asInt(-1);
            if (b.rgb < 0 || b.rgb > 0xFFFFFF) b.rgb = -1;
            for (const auto& x : v.at("tags").arr()) addTag(b.tags, x.asStr());
            b.x = static_cast<float>(v.at("x").asNum());
            b.y = static_cast<float>(v.at("y").asNum());
            b.w = std::clamp(static_cast<float>(v.at("w").asNum(260)), 180.f, 900.f);
            b.parent = v.at("parent").asInt(-1);
            for (const auto& it : v.at("items").arr()) b.items.push_back(it.asInt());
            if (b.id > 0) { n.planner.nextId = std::max(n.planner.nextId, b.id + 1); n.planner.blocks.push_back(std::move(b)); }
        }
        // Drop dangling parents and arrows so a damaged file can never create a cycle or a missing reference.
        for (auto& b : n.planner.blocks) {
            bool ok = b.parent < 0;
            for (const auto& p : n.planner.blocks) if (p.id == b.parent && p.id != b.id) ok = true;
            if (!ok) b.parent = -1;
        }
        for (auto& b : n.planner.blocks) {
            int cur = b.parent, guard = 0;
            while (cur >= 0 && guard++ < 1000) {
                if (cur == b.id) { b.parent = -1; break; }
                int next = -1;
                for (const auto& p : n.planner.blocks) if (p.id == cur) next = p.parent;
                cur = next;
            }
        }
        for (const auto& v : pl.at("links").arr()) {
            if (v.arr().size() < 2) continue;
            const int a = v.arr()[0].asInt(), c2 = v.arr()[1].asInt();
            bool ha = false, hc = false;
            for (const auto& b : n.planner.blocks) { if (b.id == a) ha = true; if (b.id == c2) hc = true; }
            if (ha && hc && a != c2) n.planner.links.push_back({a, c2});
        }
    }
    n.dungeonsCleared = o.at("dungeonsCleared").asInt();
    for (size_t i = 0; i < o.at("bag").arr().size() && i < n.bag.size(); ++i) n.bag[i] = std::max(0, o.at("bag").arr()[i].asInt());
    n.rngSeed = static_cast<uint32_t>(o.at("rngSeed").asInt64(12345));
    n.settings.confirmDone = o.at("settings").at("confirmDone").asBool(true);
    n.settings.notifications = o.at("settings").at("notifications").asBool(false);
    n.settings.calmWorld = o.at("settings").at("calmWorld").asBool(false);
    n.settings.largeWorld = o.at("settings").at("largeWorld").asBool(false);
    n.settings.quietStart = o.at("settings").at("quietStart").asInt(22 * 60);
    n.settings.quietEnd = o.at("settings").at("quietEnd").asInt(8 * 60);

    for (const auto& v : o.at("tasks").arr()) {
        Task t;
        t.id = v.at("id").asInt();
        t.title = v.at("title").asStr();
        t.effort = static_cast<Effort>(std::clamp(v.at("effort").asInt(1), 0, 3));
        t.category = v.at("category").asStr();
        for (const auto& x : v.at("tags").arr()) addTag(t.tags, x.asStr());
        t.assignedTo = v.at("assignedTo").asInt(-1);
        t.targetMinute = v.at("targetMinute").asInt(-1);
        t.window = static_cast<Window>(std::clamp(v.at("window").asInt(0), 0, 3));
        t.remind = v.at("remind").asBool(true);
        t.paused = v.at("paused").asBool();
        t.streak = v.at("streak").asInt();
        t.createdDay = v.at("createdDay").asInt();
        t.dueDay = v.at("dueDay").asInt();
        t.rec.type = static_cast<RecType>(std::clamp(v.at("recType").asInt(), 0, 5));
        t.rec.weekdayMask = v.at("recMask").asInt();
        t.rec.n = v.at("recN").asInt(1);
        t.rec.weekday = v.at("recWeekday").asInt(1);
        t.rec.monthday = v.at("recMonthday").asInt(1);
        t.rec.anchorDay = v.at("recAnchor").asInt();
        n.tasks.push_back(std::move(t));
    }
    for (const auto& v : o.at("completions").arr()) {
        if (v.arr().size() < 4) continue;
        n.completions.push_back(Completion{v.arr()[0].asInt(), v.arr()[1].asInt(), v.arr()[2].asInt(), v.arr()[3].asBool()});
    }
    for (const auto& v : o.at("friends").arr()) {
        Friend f;
        f.id = v.at("id").asInt();
        f.species = std::clamp(v.at("species").asInt(), 0, kSpeciesCount - 1);
        f.level = std::clamp(v.at("level").asInt(1), 1, kMaxLevel);
        f.xp = v.at("xp").asInt();
        f.item = v.at("item").asInt(-1);
        if (f.item < 0 || f.item >= ItCount) f.item = -1;
        n.friends.push_back(f);
    }
    for (const auto& v : o.at("party").arr()) n.party.push_back(v.asInt());
    for (const auto& v : o.at("eggs").arr()) n.eggs.push_back(Egg{v.at("progress").asInt(), v.at("needed").asInt(5)});
    for (const auto& v : o.at("dexOwned").arr()) n.dexOwned.insert(v.asInt());
    for (const auto& v : o.at("dexSeen").arr()) n.dexSeen.insert(v.asInt());
    for (const auto& v : o.at("reminders").arr())
        n.reminders.push_back(ReminderState{v.at("taskId").asInt(), v.at("day").asInt(), v.at("stage").asInt(), v.at("snoozeUntil").asInt64(), v.at("dismissed").asBool()});
    g = std::move(n);
    return true;
}

bool saveToFile(const GameState& g, const std::string& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << json::dump(toJson(g), 1);
        f.flush();
        if (!f) return false;
    }
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(p, ec);
        ec.clear();
        fs::rename(tmp, p, ec);
    }
    return !ec;
}

bool loadFromFile(const std::string& path, GameState& g) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    json::Value v;
    if (!json::parse(ss.str(), v)) return false;
    return fromJson(v, g);
}

}  // namespace gf
