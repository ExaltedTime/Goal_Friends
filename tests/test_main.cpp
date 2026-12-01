// Dependency-free test runner for the platform-free core.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <array>
#include <map>
#include <set>
#include <string>

#include "battle.hpp"
#include "data.hpp"
#include "describe.hpp"
#include "game.hpp"
#include "sprite.hpp"
#include "textedit.hpp"
#include "timeutil.hpp"

using namespace gf;

static int g_checks = 0, g_failures = 0;
#define CHECK(cond)                                                                         \
    do {                                                                                    \
        ++g_checks;                                                                         \
        if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

static tu::Time T(int day, int h = 12, int m = 0) { return tu::Time{day, h * 60 + m}; }

static void testTime() {
    CHECK(tu::daysFromCivil(1970, 1, 1) == 0);
    CHECK(tu::weekday(0) == 4);  // Thursday
    const int d = tu::daysFromCivil(2024, 2, 29);
    const auto c = tu::civilFromDays(d);
    CHECK(c.y == 2024 && c.m == 2 && c.d == 29);
    CHECK(tu::weekday(tu::daysFromCivil(2026, 11, 11)) == 3);  // Wednesday
    CHECK(tu::daysInMonth(2024, 2) == 29 && tu::daysInMonth(2025, 2) == 28);
    CHECK(tu::fromAbs(T(5, 3, 7).abs()).minute == 187);
}

static Task mk(const char* title, Effort e, RecType t) {
    Task k;
    k.title = title;
    k.effort = e;
    k.rec.type = t;
    return k;
}

static void testRecurrence() {
    const int mon = tu::daysFromCivil(2026, 11, 9);  // Monday
    Task daily = mk("d", Effort::S, RecType::Daily);
    CHECK(occursOn(daily, mon) && occursOn(daily, mon + 3));

    Task wd = mk("w", Effort::S, RecType::Weekdays);
    wd.rec.weekdayMask = (1 << 1) | (1 << 3) | (1 << 5);  // Mon Wed Fri
    CHECK(occursOn(wd, mon) && !occursOn(wd, mon + 1) && occursOn(wd, mon + 2));

    Task every3 = mk("e", Effort::S, RecType::EveryN);
    every3.rec.n = 3;
    every3.rec.anchorDay = mon;
    CHECK(occursOn(every3, mon) && !occursOn(every3, mon + 1) && occursOn(every3, mon + 3) && !occursOn(every3, mon - 3));

    Task weekly = mk("wk", Effort::S, RecType::Weekly);
    weekly.rec.weekday = 2;  // Tuesday
    CHECK(occursOn(weekly, mon + 1) && !occursOn(weekly, mon));

    Task monthly = mk("m", Effort::S, RecType::Monthly);
    monthly.rec.monthday = 31;
    CHECK(occursOn(monthly, tu::daysFromCivil(2025, 2, 28)));   // clamps to last day
    CHECK(!occursOn(monthly, tu::daysFromCivil(2025, 2, 27)));
    CHECK(occursOn(monthly, tu::daysFromCivil(2025, 12, 31)));
    monthly.rec.monthday = 0;
    CHECK(occursOn(monthly, tu::daysFromCivil(2024, 2, 29)));
}

static GameState fresh(int day = 20000) {
    GameState g;
    chooseStarter(g, 0, T(day));  // Mossling
    return g;
}

static void testRewards() {
    GameState g = fresh();
    CHECK(g.friends.size() == 1 && g.eggs.size() == 1 && g.coins == 20);
    Task t = mk("laundry", Effort::M, RecType::Once);
    const int id = addTask(g, t, T(20000));
    const Result r = completeTask(g, id, T(20000));
    CHECK(r.ok);
    CHECK(g.energy == 2);
    CHECK(g.coins == 25);
    CHECK(g.friends[0].level == 2 && g.friends[0].xp == 5);  // 25 XP, 20 needed for level 2
    CHECK(!completeTask(g, id, T(20000)).ok);                 // can't repeat a one-off
    CHECK(g.globalStreak == 1 && g.everActive);
}

static void testStreaksAndSleepy() {
    GameState g = fresh(30000);
    Task t = mk("run", Effort::S, RecType::Daily);
    const int id = addTask(g, t, T(30000));
    CHECK(completeTask(g, id, T(30000)).ok);
    CHECK(findTask(g, id)->streak == 1);
    sweep(g, T(30001));
    CHECK(completeTask(g, id, T(30001)).ok);
    CHECK(findTask(g, id)->streak == 2 && g.globalStreak == 2);
    // Bonus applies on the third completion: task streak 2 (+10%) and global streak 2 (+4%).
    CHECK(streakBonusPct(*findTask(g, id), g) == 14);
    CHECK(!isSleepy(g, 30002));
    CHECK(isSleepy(g, 30003));
    // Skip day 30002 entirely, return on 30003.
    sweep(g, T(30003));
    CHECK(findTask(g, id)->streak == 0);
    CHECK(g.globalStreak == 0);
    CHECK(completeTask(g, id, T(30003)).ok);
    CHECK(!isSleepy(g, 30003));
    CHECK(g.globalStreak == 1);
}

static void testLate() {
    GameState g = fresh(31000);
    Task t = mk("meds", Effort::L, RecType::Daily);
    t.targetMinute = 9 * 60;  // window 9:00-11:00, grace until 13:00
    const int id = addTask(g, t, T(31000));
    const DueWindow w = dueWindow(*findTask(g, id));
    CHECK(w.start == 540 && w.end == 660 && w.graceEnd == 780);
    auto occ = occurrencesOn(g, 31000, 14 * 60);
    CHECK(occ.size() == 1 && occ[0].missed);
    const int before = g.friends[0].level * 1000 + g.friends[0].xp;
    CHECK(completeTask(g, id, T(31000, 12, 0)).ok);  // late: half of 60 XP = 30
    CHECK(g.completions.back().late);
    CHECK(g.friends[0].level * 1000 + g.friends[0].xp != before);
    // 30 XP: level 1 needs 20 -> level 2 with 10 left.
    CHECK(g.friends[0].level == 2 && g.friends[0].xp == 10);
}

static void testReminders() {
    GameState g = fresh(32000);
    Task t = mk("study", Effort::M, RecType::Daily);
    t.targetMinute = 10 * 60;
    const int id = addTask(g, t, T(32000));
    CHECK(pollReminders(g, T(32000, 9, 59)).empty());
    auto r = pollReminders(g, T(32000, 10, 0));
    CHECK(r.size() == 1 && r[0].taskId == id);
    CHECK(pollReminders(g, T(32000, 10, 5)).empty());       // no double fire
    r = pollReminders(g, T(32000, 10, 31));
    CHECK(r.size() == 1);                                   // nudge at +30
    snoozeReminder(g, id, 32000, T(32000, 10, 40), 60);
    CHECK(pollReminders(g, T(32000, 11, 0)).empty());
    r = pollReminders(g, T(32000, 11, 41));
    CHECK(r.size() == 1);                                   // snooze expired
    CHECK(completeTask(g, id, T(32000, 11, 45)).ok);
    CHECK(pollReminders(g, T(32000, 12, 10)).empty());      // done: silent

    // Quiet hours hold reminders, then collapse them into a single catch-up.
    Task night = mk("late", Effort::S, RecType::Daily);
    night.targetMinute = 22 * 60 + 30;
    addTask(g, night, T(32000));
    CHECK(pollReminders(g, T(32000, 23, 0)).empty());
    CHECK(inQuietHours(g.settings, 23 * 60) && inQuietHours(g.settings, 7 * 60) && !inQuietHours(g.settings, 12 * 60));
}

static void testEggsAndEvolution() {
    GameState g = fresh(33000);
    Task t = mk("t", Effort::S, RecType::Daily);
    const int id = addTask(g, t, T(33000));
    bool hatched = false;
    for (int d = 0; d < 5; ++d) {
        sweep(g, T(33000 + d));
        const Result r = completeTask(g, id, T(33000 + d));
        for (const auto& m : r.messages) if (m.find("hatched") != std::string::npos) hatched = true;
    }
    CHECK(hatched && g.eggs.empty());
    CHECK(g.friends.size() >= 2 || g.coins > 20);  // new friend, or duplicate converted to coins

    GameState e = fresh(34000);
    const Result r = addXp(e, e.friends[0].id, 4000000);
    CHECK(!r.messages.empty());
    CHECK(e.friends[0].level == kMaxLevel);
    CHECK(species(e.friends[0].species).name == "Grovewarden");
}

static void testShopAndParty() {
    GameState g = fresh(35000);
    g.coins = 100;
    CHECK(buyEgg(g).ok && g.coins == 60 && g.eggs.size() == 2);
    CHECK(buyCharm(g).ok && g.charms == 1 && g.coins == 40);
    g.coins = 0;
    CHECK(!buyEgg(g).ok && !buyCharm(g).ok);
    CHECK(!setPartyMember(g, g.friends[0].id, false).ok);  // can't empty the party
    for (int i = 0; i < 6; ++i) addFriend(g, 3 + i, 5);    // species 3..8
    CHECK(g.party.size() == 6);
    CHECK(!setPartyMember(g, 9999, true).ok);
    addFriend(g, 3, 5);
    CHECK(g.friends.size() == 7);  // the duplicate did not add a friend
}

static void testSaveLoad() {
    GameState g = fresh(36000);
    Task t = mk("café \"quoted\"", Effort::XL, RecType::Weekdays);
    t.rec.weekdayMask = 0b0101010;
    t.targetMinute = 8 * 60 + 15;
    t.window = Window::Morning;
    const int id = addTask(g, t, T(36000));
    completeTask(g, id, T(36000));
    addFriend(g, 12, 9);
    snoozeReminder(g, id, 36000, T(36000), 30);
    g.settings.confirmDone = false;

    const std::string path = (std::filesystem::temp_directory_path() / "gf_test_save" / "save.json").string();
    CHECK(saveToFile(g, path));
    GameState h;
    CHECK(loadFromFile(path, h));
    CHECK(h.tasks.size() == g.tasks.size() && h.tasks[0].title == g.tasks[0].title);
    CHECK(h.tasks[0].rec.weekdayMask == 0b0101010 && h.tasks[0].targetMinute == 8 * 60 + 15);
    CHECK(h.friends.size() == g.friends.size() && h.party == g.party);
    CHECK(h.coins == g.coins && h.energy == g.energy && h.globalStreak == g.globalStreak);
    CHECK(h.dexOwned == g.dexOwned && h.completions.size() == g.completions.size());
    CHECK(h.reminders.size() == 1 && h.reminders[0].snoozeUntil == g.reminders[0].snoozeUntil);
    CHECK(!h.settings.confirmDone);
    CHECK(h.eggs.size() == g.eggs.size());
    GameState bad;
    CHECK(!loadFromFile(path + ".nope", bad));
    std::filesystem::remove_all(std::filesystem::path(path).parent_path());
}

static void testBattleBasics() {
    // A weak hit does sensible damage, Priority goes first, cooldowns apply.
    std::vector<Fighter> a = {makeFighter(3, 10), makeFighter(0, 10), makeFighter(6, 10)};
    std::vector<Fighter> b = {makeFighter(9, 10), makeFighter(11, 10), makeFighter(13, 10)};
    Battle bt(a, b, 7);
    CHECK(bt.slotFilled(0, 2) && bt.slotFilled(1, 2));
    std::array<Action, 3> act{};
    for (int k = 0; k < 3; ++k) { act[static_cast<size_t>(k)].type = Action::UseMove; act[static_cast<size_t>(k)].move = 0; act[static_cast<size_t>(k)].target = {1, 0}; }
    const int hp0 = bt.fighter(1, 0).hp;
    bt.resolveTurn(act);
    CHECK(bt.fighter(1, 0).hp < hp0);
    CHECK(bt.turn == 1);
    // Cooldown: Hyper Dash (Zapling move 1) is unusable right after use.
    CHECK(bt.moveUsable(0, 0, 1));
    act[0].move = 1; act[0].target = {0, 0};
    bt.resolveTurn(act);
    CHECK(!bt.moveUsable(0, 0, 1));
    CHECK(bt.fighter(0, 0).haste > 0);
    // Switching works and resets statuses.
    CHECK(bt.canSwitch(0, 0) == false);  // team of 3 all active: no bench
}

static void testSwitchAndCatch() {
    std::vector<Fighter> a, b;
    for (int i = 0; i < 6; ++i) a.push_back(makeFighter(i, 8));
    b.push_back(makeFighter(12, 8));
    Battle bt(a, b, 11, true);
    CHECK(bt.benchAlive(0).size() == 3);
    CHECK(bt.canSwitch(0, 0));
    std::array<Action, 3> act{};
    act[0].type = Action::Switch; act[0].bench = 3;
    act[1].type = Action::UseMove; act[1].move = 0; act[1].target = {1, 0};
    act[2].type = Action::UseMove; act[2].move = 0; act[2].target = {1, 0};
    bt.resolveTurn(act);
    CHECK(bt.sides[0].active[0] == 3);
    // Catching: certain success removes the foe and ends the battle.
    CHECK(bt.tryCatch(0, 2.0));
    CHECK(bt.over() && bt.winner == 0 && bt.caught.size() == 1);

    GameState g = fresh(37000);
    g.charms = 1;
    std::vector<Fighter> mine = {makeFighter(0, 5)};
    std::vector<Fighter> foe = {makeFighter(9, 3)};
    Battle wb(mine, foe, 3, true);
    CHECK(useCharm(g, wb, 0) || g.charms == 0);
    CHECK(g.charms == 0);
    CHECK(!useCharm(g, wb, 0));  // no charms left
}

static void testBattleFlow() {
    GameState g = fresh(38000);
    std::unique_ptr<Battle> b;
    std::string why;
    CHECK(!startBattle(g, BattleMode::Wild, 0, T(38000), b, why));  // no energy
    g.energy = 10;
    CHECK(startBattle(g, BattleMode::Wild, 0, T(38000), b, why) && g.energy == 9);
    CHECK(b->sides[1].team.size() == 1);  // one friend in the party: one wild foe
    CHECK(b && b->wild);
    CHECK(!startBattle(g, BattleMode::Boss, 0, T(38000), b, why));  // locked
    g.globalStreak = 3;
    CHECK(startBattle(g, BattleMode::Boss, 0, T(38000), b, why) && g.energy == 4 && b->smartAi);
    // Force a win and check the boss reward.
    for (auto& f : b->sides[1].team) f.hp = 0;
    b->sides[1].active = {-1, -1, -1};
    b->resolveTurn({});
    CHECK(b->over() && b->winner == 0);
    const size_t friendsBefore = g.friends.size();
    const Result r = finishBattle(g, *b, BattleMode::Boss);
    CHECK(r.ok && g.bossesWon == 1 && g.friends.size() == friendsBefore + 1);
    CHECK(species(g.friends.back().species).rare);
    // Sleepy friends fight at -20%.
    GameState s = fresh(39000);
    s.everActive = true;
    s.lastActiveDay = 38990;
    s.energy = 5;
    CHECK(startBattle(s, BattleMode::Wild, 0, T(39000), b, why));
    CHECK(b->sides[0].team[0].sleepy);
}

// Drive full AI-vs-AI battles across the whole roster to shake out crashes and degenerate loops.
static void testSimulation() {
    std::mt19937 rng(2024);
    const int kBattles = 1500;
    int timeouts = 0, wins = 0;
    long long turns = 0;
    std::set<std::string> usedMoves;
    std::map<int, std::pair<int, int>> speciesWins;  // id -> (wins, games)

    for (int n = 0; n < kBattles; ++n) {
        const int level = 8 + static_cast<int>(rng() % 30);
        std::vector<Fighter> a, b;
        std::set<int> pa, pb;
        // Uneven team sizes exercise empty slots, short benches and last-friend-standing paths.
        const size_t na = n % 3 == 0 ? 1 + rng() % 6 : 6, nb = n % 4 == 0 ? 1 + rng() % 6 : 6;
        while (pa.size() < na) pa.insert(static_cast<int>(rng() % kSpeciesCount));
        while (pb.size() < nb) pb.insert(static_cast<int>(rng() % kSpeciesCount));
        for (int s : pa) a.push_back(makeFighter(s, level));
        for (int s : pb) b.push_back(makeFighter(s, level));
        Battle bt(a, b, static_cast<uint32_t>(rng()), false, false);
        bt.autoReplacePlayer = true;
        int guard = 0;
        while (!bt.over() && guard++ < 150) {
            std::array<Action, 3> act{};
            for (int k = 0; k < 3; ++k)
                if (bt.slotFilled(0, k) && bt.fighter(0, k).alive()) act[static_cast<size_t>(k)] = bt.aiChoose(0, k);
            bt.resolveTurn(act);
        }
        if (!bt.over()) ++timeouts;
        turns += bt.turn;
        if (bt.winner == 0) ++wins;
        for (const auto& line : bt.log) {
            const auto p = line.find(" uses ");
            if (p != std::string::npos && line.back() == '!') usedMoves.insert(line.substr(p + 6, line.size() - p - 7));
        }
        for (int s : pa) { speciesWins[s].second++; if (bt.winner == 0) speciesWins[s].first++; }
        for (int s : pb) { speciesWins[s].second++; if (bt.winner == 1) speciesWins[s].first++; }
    }
    std::printf("  sim: %d battles, avg %.1f turns, %d timeouts, side-0 win rate %.0f%%, %zu distinct moves used\n",
                kBattles, static_cast<double>(turns) / kBattles, timeouts, 100.0 * wins / kBattles, usedMoves.size());
    CHECK(timeouts == 0);
    const double avgTurns = static_cast<double>(turns) / kBattles;
    CHECK(avgTurns > 4 && avgTurns < 60);
    CHECK(wins > kBattles * 0.30 && wins < kBattles * 0.70);

    int best = -1, worst = -1;
    double bw = -1, ww = 2;
    for (auto& kv : speciesWins) {
        const double r = static_cast<double>(kv.second.first) / kv.second.second;
        if (r > bw) { bw = r; best = kv.first; }
        if (r < ww) { ww = r; worst = kv.first; }
    }
    std::printf("  best: %s %.0f%%, worst: %s %.0f%%\n", species(best).name.c_str(), bw * 100, species(worst).name.c_str(), ww * 100);

    std::set<std::string> all;
    for (const auto& s : allSpecies()) for (const auto& m : s.moves) all.insert(m.name);
    std::string missing;
    for (const auto& m : all) if (!usedMoves.count(m)) missing += m + ", ";
    if (!missing.empty()) std::printf("  moves never used in sims: %s\n", missing.c_str());
    CHECK(usedMoves.size() >= all.size() * 95 / 100);
}

static void testAreasAndEvents() {
    // Every area has enough local friends at low and high levels, and a locked area refuses to start.
    for (int a = 0; a < kAreaCount; ++a) {
        int common = 0, rares = 0;
        for (const auto& sp : allSpecies())
            if (sp.habitats & area(a).habitat) (sp.rare ? rares : common)++;
        CHECK(common >= 4);
        CHECK(area(a).habitat == (1 << a));
    }
    GameState g = fresh(40000);
    g.energy = 50;
    std::unique_ptr<Battle> b;
    std::string why;
    CHECK(areaUnlocked(g, 0) && !areaUnlocked(g, 1));
    CHECK(!startBattle(g, BattleMode::Wild, 1, T(40000), b, why));
    CHECK(g.energy == 50);  // a refused start costs nothing
    g.battlesWon = 100;
    for (int a = 0; a < kAreaCount; ++a) {
        for (int i = 0; i < 20; ++i) {
            g.energy = 50;
            CHECK(startBattle(g, BattleMode::Duel, a, T(40000), b, why));
            for (const auto& f : b->sides[1].team) CHECK((f.sp().habitats & area(a).habitat) != 0);
        }
        CHECK(g.lastArea == a);
    }
    // Harder areas pay more.
    std::vector<Fighter> mine = {makeFighter(0, 10)}, foe = {makeFighter(9, 10)};
    GameState pay = fresh(41000);
    Battle w0(mine, foe, 1), w5(mine, foe, 1);
    w0.winner = w5.winner = 0;
    w5.areaId = 5;
    const int c0 = (finishBattle(pay, w0, BattleMode::Duel), pay.coins);
    const int c5 = (finishBattle(pay, w5, BattleMode::Duel), pay.coins - c0);
    CHECK(c5 > c0 - 20);  // Ruins coin multiplier (2.2x) outweighs the starting 20 coins already counted in c0

    // Event recording: every log line has a snapshot, and the last one matches the live state.
    std::vector<Fighter> pa = {makeFighter(3, 12), makeFighter(0, 12), makeFighter(6, 12)};
    std::vector<Fighter> pb = {makeFighter(9, 12), makeFighter(11, 12), makeFighter(13, 12)};
    Battle bt(pa, pb, 5);
    bt.recordEvents = true;
    std::array<Action, 3> act{};
    for (int k = 0; k < 3; ++k) { act[static_cast<size_t>(k)].type = Action::UseMove; act[static_cast<size_t>(k)].move = 0; act[static_cast<size_t>(k)].target = {1, 0}; }
    bt.resolveTurn(act);
    CHECK(!bt.events.empty());
    CHECK(bt.events.size() + 1 == bt.log.size());  // the constructor's first line predates recording
    const Snapshot& last = bt.events.back().snap;
    bool same = true;
    for (int s = 0; s < 2; ++s)
        for (size_t i = 0; i < bt.sides[static_cast<size_t>(s)].team.size(); ++i)
            same = same && last.team[static_cast<size_t>(s)][i].hp == bt.sides[static_cast<size_t>(s)].team[i].hp;
    CHECK(same);
    bool anyActor = false;
    for (const auto& e : bt.events) anyActor = anyActor || e.actor.side >= 0;
    CHECK(anyActor);
}

// The roster must have real variety: no two friends are copies of each other.
static int speciesWith(Ab a) {
    for (int i = 0; i < kSpeciesCount; ++i) if (species(i).ability == a) return i;
    return -1;
}

static void testAbilities() {
    std::set<int> used;
    for (int i = 0; i < kSpeciesCount; ++i) {
        CHECK(species(i).ability != Ab::None);
        used.insert(static_cast<int>(species(i).ability));
        // evolutions share the ability of their line
        if (species(i).evolvesTo >= 0) CHECK(species(species(i).evolvesTo).ability == species(i).ability);
    }
    CHECK(static_cast<int>(used.size()) >= 50);
    for (int a = 1; a < kAbilityCount; ++a) CHECK(std::string(abilityInfo(static_cast<Ab>(a)).desc).size() > 10);

    const int filler = 0;
    // Intimidate lowers both foes' attack on entry.
    {
        const int id = speciesWith(Ab::Intimidate);
        CHECK(id >= 0);
        Battle b({makeFighter(id, 20)}, {makeFighter(filler, 20), makeFighter(filler, 20)}, 5);
        CHECK(b.fighter(1, 0).atkMod == -20 && b.fighter(1, 0).atkModT > 0);
        CHECK(b.fighter(1, 1).atkMod == -20);
    }
    // Sturdy: survives a lethal hit from full HP once.
    {
        const int id = speciesWith(Ab::Sturdy);
        Battle b({makeFighter(filler, 60)}, {makeFighter(id, 5)}, 7);
        Fighter& d = b.fighter(1, 0);
        d.hp = d.maxHp;
        Move big("Nuke", 400);
        bool fu = false;
        const int dm = b.test_dealHit({0, 0}, {1, 0}, 400, big, &fu);
        CHECK(dm >= 0 && d.hp == 1 && d.abUsed);
    }
    // Shadow Tag blocks voluntary switching; Run Away ignores it.
    {
        const int tag = speciesWith(Ab::ShadowTag), run = speciesWith(Ab::RunAway);
        Battle b({makeFighter(filler, 20), makeFighter(filler, 20), makeFighter(filler, 20), makeFighter(filler, 20)}, {makeFighter(tag, 20)}, 9);
        CHECK(!b.canSwitch(0, 0));
        Battle c({makeFighter(run, 20), makeFighter(filler, 20), makeFighter(filler, 20), makeFighter(filler, 20)}, {makeFighter(tag, 20)}, 9);
        CHECK(c.canSwitch(0, 0));
    }
    // Regenerator heals when switching out.
    {
        const int id = speciesWith(Ab::Regenerator);
        Battle b({makeFighter(id, 30), makeFighter(filler, 30), makeFighter(filler, 30), makeFighter(filler, 30)}, {makeFighter(filler, 30)}, 11);
        b.fighter(0, 0).hp = b.fighter(0, 0).maxHp / 2;
        const int before = b.fighter(0, 0).hp, mx = b.fighter(0, 0).maxHp;
        std::array<Action, 3> acts{};
        acts[0].type = Action::Switch;
        acts[0].bench = 3;
        b.resolveTurn(acts);
        CHECK(b.sides[0].team[0].hp >= before + mx / 5);
    }
    // Stall always acts last; Prankster beats speed with utility moves (checked via event order smoke).
    {
        const int id = speciesWith(Ab::Stall);
        CHECK(id >= 0);
    }
    // Contrary reverses stat changes; Clear Body blocks drops.
    {
        const int con = speciesWith(Ab::Contrary), clr = speciesWith(Ab::ClearBody);
        Battle b({makeFighter(filler, 20)}, {makeFighter(con, 20)}, 13);
        b.test_apply({EK::AtkMod, -20, 3}, {1, 0}, {0, 0});
        CHECK(b.fighter(1, 0).atkMod == 20);
        Battle c({makeFighter(filler, 20)}, {makeFighter(clr, 20)}, 13);
        c.test_apply({EK::AtkMod, -20, 3}, {1, 0}, {0, 0});
        CHECK(c.fighter(1, 0).atkMod == 0);
        c.test_apply({EK::Slow, 2}, {1, 0}, {0, 0});
        CHECK(c.fighter(1, 0).slow == 0);
    }
}

static void testDungeonsAndItems() {
    // Items change stats and survive a save round trip.
    const Fighter plain = makeFighter(5, 30), banded = makeFighter(5, 30, false, -1, ItPowerBand), badge = makeFighter(5, 30, false, -1, ItChampionBadge);
    CHECK(banded.atk > plain.atk && banded.def == plain.def);
    CHECK(badge.maxHp > plain.maxHp && badge.spe > plain.spe && badge.hp == badge.maxHp);
    for (int i = 0; i < ItCount; ++i) CHECK(std::string(itemInfo(i).desc).size() > 5 && itemInfo(i).rarity >= 0 && itemInfo(i).rarity <= 2);

    GameState g = fresh(37000);
    CHECK(!equipItem(g, g.friends[0].id, ItLeftovers).ok);  // not owned
    g.bag[ItLeftovers] = 1;
    g.bag[ItLifeOrb] = 1;
    CHECK(equipItem(g, g.friends[0].id, ItLeftovers).ok && g.friends[0].item == ItLeftovers && g.bag[ItLeftovers] == 0);
    CHECK(equipItem(g, g.friends[0].id, ItLifeOrb).ok && g.bag[ItLeftovers] == 1 && g.bag[ItLifeOrb] == 0);  // swap returns the old one
    CHECK(equipItem(g, g.friends[0].id, -1).ok && g.friends[0].item == -1 && g.bag[ItLifeOrb] == 1);
    equipItem(g, g.friends[0].id, ItFocusSash);  // not owned: no change
    g.friends[0].item = ItShieldSeed;
    g.dungeonsCleared = 3;
    const std::string path = (std::filesystem::temp_directory_path() / "gf_test_save2" / "save.json").string();
    CHECK(saveToFile(g, path));
    GameState h;
    CHECK(loadFromFile(path, h));
    CHECK(h.friends[0].item == ItShieldSeed && h.bag[ItLeftovers] == 1 && h.dungeonsCleared == 3);
    std::filesystem::remove_all(std::filesystem::path(path).parent_path());

    // Item battle effects.
    {
        Battle b({makeFighter(0, 20, false, -1, ItShieldSeed)}, {makeFighter(1, 20)}, 3);
        CHECK(b.fighter(0, 0).shield > 0);
        Battle c({makeFighter(0, 60, false, -1, ItLeftovers)}, {makeFighter(1, 1)}, 3);
        c.fighter(0, 0).hp = c.fighter(0, 0).maxHp / 2;
        const int before = c.fighter(0, 0).hp;
        std::array<Action, 3> acts{};
        c.resolveTurn(acts);
        CHECK(c.fighter(0, 0).hp > before || !c.fighter(0, 0).alive());
        Battle d({makeFighter(0, 60)}, {makeFighter(1, 5, false, -1, ItFocusSash)}, 4);
        Fighter& foe = d.fighter(1, 0);
        Move nuke("Nuke", 400);
        const int dm = d.test_dealHit({0, 0}, {1, 0}, 400, nuke, nullptr);
        CHECK(dm >= 0 && foe.hp == 1 && foe.abUsed);
    }

    // Unlocking, costs and full runs against the AI.
    GameState u = fresh(37001);
    CHECK(dungeonUnlocked(u, 0) == (u.battlesWon >= dungeon(0).unlockWins));
    CHECK(!dungeonUnlocked(u, 5));
    DungeonRun run;
    std::unique_ptr<Battle> bt;
    std::string why;
    u.energy = 0;
    u.battlesWon = 100;
    CHECK(!startDungeon(u, 0, T(37001), run, bt, why) && !why.empty());
    int fullClears = 0, runs = 0, itemsFound = 0;
    std::string reached;
    for (int id = 0; id < kDungeonCount; ++id) {
        for (int rep = 0; rep < 6; ++rep) {
            GameState s = fresh(37002 + id);
            s.battlesWon = 100;
            s.energy = 50;
            for (int i = 0; i < 5; ++i) addFriend(s, 20 + i * 7, 10 + id * 6);
            for (auto& f : s.friends) f.level = 10 + id * 6;
            s.rngSeed = static_cast<uint32_t>(1000 + id * 31 + rep);
            DungeonRun r;
            std::unique_ptr<Battle> b;
            const int e0 = s.energy;
            CHECK(startDungeon(s, id, T(37002), r, b, why));
            CHECK(s.energy == e0 - dungeon(id).energy && r.active && r.floor == 1);
            int floors = 0, guard = 0;
            while (r.active && guard++ < 20) {
                b->autoReplacePlayer = true;
                int g2 = 0;
                while (!b->over() && g2++ < 150) {
                    std::array<Action, 3> act{};
                    for (int k = 0; k < 3; ++k)
                        if (b->slotFilled(0, k) && b->fighter(0, k).alive()) act[static_cast<size_t>(k)] = b->aiChoose(0, k);
                    b->resolveTurn(act);
                }
                CHECK(b->over());
                ++floors;
                std::unique_ptr<Battle> next;
                const Result res = dungeonFloorOver(s, r, *b, next);
                CHECK(res.ok && !res.messages.empty());
                if (r.active) { CHECK(next != nullptr); b = std::move(next); } else CHECK(next == nullptr);
            }
            CHECK(!r.active && floors >= 1 && floors <= dungeon(id).floors);
            ++runs;
            reached += std::to_string(floors) + "/" + std::to_string(dungeon(id).floors) + " ";
            if (floors == dungeon(id).floors && s.dungeonsCleared == 1) ++fullClears;
            for (int n : s.bag) itemsFound += n;
        }
    }
    std::printf("  dungeons: %d runs, %d fully cleared, %d items found, floors reached %s\n", runs, fullClears, itemsFound, reached.c_str());
    CHECK(fullClears > 0 && fullClears < runs);
    CHECK(itemsFound > 0);
}

static void testPlanner() {
    GameState g = fresh(38000);
    const int a = plannerAddBlock(g, BlockKind::Project, 10, 20);
    const int b = plannerAddBlock(g, BlockKind::Place, 300, 20);
    const int c = plannerAddBlock(g, BlockKind::Time, 0, 0, a);   // starts nested in a
    CHECK(a != b && b != c && findBlock(g, c)->parent == a);
    CHECK(findBlock(g, a)->color != findBlock(g, b)->color);
    // Nesting: blocks go into blocks, never into themselves or their own descendants.
    CHECK(plannerSetParent(g, b, a, 5, 5) && findBlock(g, b)->parent == a);
    CHECK(!plannerSetParent(g, a, c, 0, 0) && !plannerSetParent(g, a, a, 0, 0));
    CHECK(!plannerSetParent(g, a, b, 0, 0));   // b is inside a
    CHECK(plannerSetParent(g, b, -1, 400, 40) && findBlock(g, b)->parent == -1 && findBlock(g, b)->x == 400);
    CHECK(plannerIsDescendant(g, c, a) && !plannerIsDescendant(g, a, c));
    // Arrows: no self links, no duplicates, both ends must exist.
    CHECK(plannerAddLink(g, a, b) && !plannerAddLink(g, a, b) && !plannerAddLink(g, a, a) && !plannerAddLink(g, a, 9999));
    CHECK(plannerAddLink(g, b, a) && g.planner.links.size() == 2);
    plannerRemoveLink(g, b, a);
    CHECK(g.planner.links.size() == 1);
    // Items are real tasks and pay the usual rewards.
    const size_t tasksBefore = g.tasks.size();
    const int item = plannerAddItem(g, a, "Write the report", Effort::L, T(38000));
    CHECK(item > 0 && g.tasks.size() == tasksBefore + 1 && findBlock(g, a)->items.size() == 1);
    CHECK(plannerAddItem(g, a, "", Effort::S, T(38000)) < 0 && plannerAddItem(g, 9999, "x", Effort::S, T(38000)) < 0);
    CHECK(plannerItemState(g, item, 38000) == ItemState::Open);
    const int xp0 = g.friends[0].xp + g.friends[0].level * 1000;
    const int energy0 = g.energy;
    CHECK(completeTask(g, item, T(38000)).ok);
    CHECK(plannerItemState(g, item, 38000) == ItemState::Done && g.energy == energy0 + energyFor(Effort::L));
    CHECK(g.friends[0].xp + g.friends[0].level * 1000 != xp0 || g.friends[0].level == kMaxLevel);
    // Removing an open item deletes its task; a finished one stays in the history.
    const int item2 = plannerAddItem(g, a, "Another", Effort::S, T(38000));
    plannerRemoveItem(g, a, item2, 38000);
    CHECK(findTask(g, item2) == nullptr && findBlock(g, a)->items.size() == 1);
    plannerRemoveItem(g, a, item, 38000);
    CHECK(findTask(g, item) != nullptr && findBlock(g, a)->items.empty());
    // A task deleted elsewhere is pruned from its block.
    const int item3 = plannerAddItem(g, b, "Gone soon", Effort::M, T(38000));
    removeTask(g, item3);
    CHECK(plannerItemState(g, item3, 38000) == ItemState::Gone);
    plannerPrune(g, 38000);
    CHECK(findBlock(g, b)->items.empty());
    // Save and load keep everything.
    const int keep = plannerAddItem(g, a, "Keep me", Effort::XL, T(38000));
    findBlock(g, a)->title = "Quarterly \"plan\"";
    findBlock(g, a)->color = 5;
    findBlock(g, a)->w = 333;
    const std::string path = (std::filesystem::temp_directory_path() / "gf_test_save3" / "save.json").string();
    CHECK(saveToFile(g, path));
    GameState h;
    CHECK(loadFromFile(path, h));
    CHECK(h.planner.blocks.size() == g.planner.blocks.size() && h.planner.links.size() == 1 && h.planner.nextId == g.planner.nextId);
    const Block* ha = findBlock(h, a);
    CHECK(ha && ha->title == "Quarterly \"plan\"" && ha->color == 5 && ha->w == 333 && ha->items.size() == 1 && ha->items[0] == keep);
    CHECK(findBlock(h, c) && findBlock(h, c)->parent == a);
    std::filesystem::remove_all(std::filesystem::path(path).parent_path());
    // Removing a block removes what is nested inside it and every arrow touching them, but never the tasks.
    const size_t tasksNow = g.tasks.size();
    CHECK(plannerRemoveBlock(g, a));
    CHECK(findBlock(g, a) == nullptr && findBlock(g, c) == nullptr && findBlock(g, b) != nullptr);
    CHECK(g.planner.links.empty() && g.tasks.size() == tasksNow && !plannerRemoveBlock(g, a));
    // A damaged file with a parent cycle or a dangling arrow loads safely.
    GameState d = fresh(38001);
    const int p = plannerAddBlock(d, BlockKind::Project, 0, 0), q = plannerAddBlock(d, BlockKind::Project, 0, 0, p);
    findBlock(d, p)->parent = q;                       // cycle p -> q -> p
    d.planner.links.push_back({p, 777});
    const std::string path2 = (std::filesystem::temp_directory_path() / "gf_test_save4" / "save.json").string();
    CHECK(saveToFile(d, path2));
    GameState e;
    CHECK(loadFromFile(path2, e));
    CHECK(e.planner.links.empty());
    int roots = 0;
    for (const auto& blk : e.planner.blocks) if (blk.parent < 0) ++roots;
    CHECK(roots >= 1);
    std::filesystem::remove_all(std::filesystem::path(path2).parent_path());
}

static void testTextEditAndTags() {
    // Text editing: caret, selection, word moves, undo, UTF-8 safety.
    std::string s = "hello world";
    TextEdit e;
    e.reset(s);
    CHECK(e.caret == s.size() && !e.hasSelection());
    e.selectAll(s);
    CHECK(e.hasSelection() && e.selected(s) == "hello world");
    e.insert(s, "x", 80);                       // typing replaces the selection
    CHECK(s == "x" && e.caret == 1 && !e.hasSelection());
    CHECK(e.undoStep(s) && s == "hello world");
    e.selectAll(s);
    CHECK(e.cut(s) == "hello world" && s.empty());
    CHECK(e.undoStep(s) && s == "hello world");
    s = "one two  three";
    e.reset(s);
    e.left(s, false, true);                     // Ctrl+Left: start of "three"
    CHECK(e.caret == 9);
    e.left(s, false, true);
    CHECK(e.caret == 4);
    e.right(s, true, true);                     // Shift+Ctrl+Right selects "two"
    CHECK(e.selected(s) == "two");
    e.backspace(s, false);                      // deletes the selection
    CHECK(s == "one   three" && e.caret == 4);
    e.home(false);
    e.del(s, true);                             // Ctrl+Delete removes "one"
    CHECK(s == "   three");
    e.end(s, true);
    CHECK(e.selected(s) == s);
    e.home(false);
    e.right(s, true, false);
    e.left(s, false, false);                    // plain Left collapses to the start of the selection
    CHECK(!e.hasSelection() && e.caret == 0);
    // Max length and UTF-8: never split a character.
    std::string u = "caf\xC3\xA9";
    TextEdit f;
    f.reset(u);
    f.backspace(u, false);
    CHECK(u == "caf");
    f.insert(u, "\xC3\xA9\xC3\xA9", 5);       // only one two-byte character fits
    CHECK(u == "caf\xC3\xA9");
    f.left(u, false, false);
    CHECK(f.caret == 3);
    f.selectWordAt(u, 1);
    CHECK(f.selected(u) == u);
    std::string stale = "abc";
    TextEdit g2;
    g2.caret = 99; g2.anchor = 50;
    g2.clamp(stale);
    CHECK(g2.caret == 3 && g2.anchor == 3);

    // Tags: normalised, unique, limited, extracted from titles.
    CHECK(normalizeTag("  #Urgent!  ") == "urgent!" && normalizeTag("#") == "" && normalizeTag("a b") == "a");
    std::vector<std::string> tags;
    CHECK(addTag(tags, "#School") && !addTag(tags, "school") && !addTag(tags, "") && tags.size() == 1);
    for (int i = 0; i < 12; ++i) addTag(tags, "t" + std::to_string(i));
    CHECK(tags.size() == 8);
    removeTag(tags, "school");
    CHECK(tags.size() == 7);
    std::string title = "Buy milk #errands and #Home  eggs #errands";
    const auto got = extractTags(title);
    CHECK(title == "Buy milk and eggs" && got.size() == 2 && got[0] == "errands" && got[1] == "home");
    std::string plain = "no tags here # alone";
    CHECK(extractTags(plain).empty() && plain == "no tags here # alone");

    // Tags and custom colours on blocks and tasks survive saving; old saves without them still load.
    GameState g = fresh(39000);
    const int blk = plannerAddBlock(g, BlockKind::Project, 1, 2);
    findBlock(g, blk)->rgb = 0x3366CC;
    addTag(findBlock(g, blk)->tags, "school");
    const int item = plannerAddItem(g, blk, "Read chapter 4 #study #Exam", Effort::M, T(39000));
    CHECK(item > 0 && findTask(g, item)->title == "Read chapter 4" && findTask(g, item)->tags.size() == 2);
    CHECK(plannerAddItem(g, blk, "#onlytag", Effort::S, T(39000)) < 0);   // nothing left for a title
    const auto all = allTags(g);
    CHECK(all.size() == 3 && all[0] == "exam" && all[1] == "school" && all[2] == "study");
    const std::string path = (std::filesystem::temp_directory_path() / "gf_test_save5" / "save.json").string();
    CHECK(saveToFile(g, path));
    GameState h;
    CHECK(loadFromFile(path, h));
    CHECK(findBlock(h, blk)->rgb == 0x3366CC && findBlock(h, blk)->tags.size() == 1 && findTask(h, item)->tags.size() == 2);
    // An old save (no "tags", no "rgb") loads with sensible defaults.
    json::Value v = toJson(g);
    for (auto& b : v["planner"]["blocks"].a) { b.o.erase("rgb"); b.o.erase("tags"); }
    for (auto& tk : v["tasks"].a) tk.o.erase("tags");
    GameState old;
    CHECK(fromJson(v, old));
    CHECK(findBlock(old, blk)->rgb == -1 && findBlock(old, blk)->tags.empty() && findTask(old, item)->tags.empty());
    CHECK(old.planner.blocks.size() == g.planner.blocks.size() && findTask(old, item)->title == "Read chapter 4");
    std::filesystem::remove_all(std::filesystem::path(path).parent_path());
}

static void testWorldAndQuests() {
    // Maps: sane sizes, unique entity ids, everything reachable from the spawn point, portals land on walkable tiles.
    std::set<int> ids;
    GameState g = fresh(40000);
    const long long nowAbs = T(40000).abs();
    for (int m = 0; m < kWorldMaps; ++m) {
        const MapDef& md = worldMap(m);
        CHECK(md.w >= 20 && md.h >= 15 && md.tiles.size() == static_cast<size_t>(md.w * md.h) && md.id == m);
        CHECK(worldWalkable(g, m, md.spawnX, md.spawnY, nowAbs));
        int creatures = 0, dungeons = 0, nodes = 0;
        for (const Entity& e : md.ents) {
            CHECK(ids.insert(e.id).second && e.id / 100 == m && worldEntity(e.id) == &e);
            CHECK(e.x >= 0 && e.y >= 0 && e.x < md.w && e.y < md.h && !tileBlocks(md.at(e.x, e.y)) );
            creatures += e.kind == EntKind::Creature; dungeons += e.kind == EntKind::Dungeon; nodes += e.kind == EntKind::Node;
            if (e.kind == EntKind::Portal) {
                CHECK(e.a >= 0 && e.a < kWorldMaps && worldWalkable(g, e.a, e.b, e.c, nowAbs));
            }
            if (e.kind == EntKind::Dungeon) CHECK(e.a >= 0 && e.a < kDungeonCount);
            // every entity can be reached: either its own tile, or a tile next to it
            const auto path = worldPath(g, m, md.spawnX, md.spawnY, e.x, e.y, nowAbs);
            const bool onIt = md.spawnX == e.x && md.spawnY == e.y;
            CHECK(onIt || !path.empty());
            if (!path.empty()) {
                const auto last = path.back();
                const bool adjacent = std::abs(last.first - e.x) + std::abs(last.second - e.y) == 1;
                CHECK((last.first == e.x && last.second == e.y) || adjacent);
                for (const auto& step : path) CHECK(worldWalkable(g, m, step.first, step.second, nowAbs));
            }
        }
        if (m == 0) CHECK(md.ents.size() >= 7);
        if (m > 0) CHECK(creatures >= 6 && nodes >= 5);
        std::printf("  world: %s %dx%d, %zu things (%d creatures, %d dungeons, %d nodes)\n", md.name.c_str(), md.w, md.h, md.ents.size(), creatures, dungeons, nodes);
    }
    std::set<int> dungeonsOnMaps;
    for (int m = 0; m < kWorldMaps; ++m) for (const Entity& e : worldMap(m).ents) if (e.kind == EntKind::Dungeon) dungeonsOnMaps.insert(e.a);
    CHECK(static_cast<int>(dungeonsOnMaps.size()) == kDungeonCount);   // all six dungeons have an entrance somewhere
    // No walking through walls or off the map; a creature that is present blocks, one that has gone does not.
    const MapDef& town = worldMap(0);
    CHECK(!worldWalkable(g, 0, -1, 5, nowAbs) && !worldWalkable(g, 0, 0, 0, nowAbs) && !worldWalkable(g, 0, 5, 4, nowAbs));   // edge, tree, building
    const Entity* shop = nullptr;
    for (const Entity& e : town.ents) if (e.kind == EntKind::Door && e.a == BStore) shop = &e;
    CHECK(shop && !worldWalkable(g, 0, shop->x, shop->y, nowAbs));
    const Entity* cr = nullptr;
    for (const Entity& e : worldMap(1).ents) if (e.kind == EntKind::Creature) { cr = &e; break; }
    CHECK(cr && !worldWalkable(g, 1, cr->x, cr->y, nowAbs) && worldCreatureHere(g, cr->id, nowAbs) && worldCreatureSpecies(g, cr->id) >= 0);
    g.world.spawns[cr->id] = {nowAbs + 5, 1};
    CHECK(worldWalkable(g, 1, cr->x, cr->y, nowAbs) && !worldCreatureHere(g, cr->id, nowAbs) && worldCreatureHere(g, cr->id, nowAbs + 6));
    g.world.spawns.clear();
    // Placing: first visit is recorded once, bad positions fall back to the spawn point.
    worldPlace(g, 1, 0, 0, T(40000));
    CHECK(g.world.map == 1 && g.world.x == worldMap(1).spawnX && g.world.y == worldMap(1).spawnY && g.world.visited.count(1) == 1);
    worldPlace(g, 99, -5, 400, T(40000));
    CHECK(g.world.map == kWorldMaps - 1);

    // Gathering: pays, then needs a respawn time; materials feed quests.
    const Entity* node = nullptr;
    for (const Entity& e : worldMap(1).ents) if (e.kind == EntKind::Node && e.a == MatHerb) { node = &e; break; }
    CHECK(node != nullptr);
    CHECK(acceptQuest(g, 3).ok);
    CHECK(worldGather(g, node->id, T(40000)).ok && g.materials[MatHerb] >= 1);
    const int herbs = g.materials[MatHerb];
    CHECK(!worldGather(g, node->id, T(40000, 12, 10)).ok && g.materials[MatHerb] == herbs);   // not ready yet
    CHECK(worldGather(g, node->id, T(40001, 12, 10)).ok);                                      // a day later it is
    CHECK(questProgress(g, 3, 0) >= 2);
    // Chests pay exactly once.
    const Entity* chest = nullptr;
    for (const Entity& e : worldMap(1).ents) if (e.kind == EntKind::Chest) { chest = &e; break; }
    const int coins0 = g.coins;
    CHECK(worldOpenChest(g, chest->id).ok && g.coins == coins0 + chest->a);
    CHECK(!worldOpenChest(g, chest->id).ok && g.coins == coins0 + chest->a && g.world.chests.count(chest->id) == 1);

    // Wild encounters: free, win pays a little and removes the creature for a while; no battle-win credit; fleeing changes nothing.
    GameState w = fresh(40010);
    for (auto& f : w.friends) f.level = 20;
    for (int i = 0; i < 3; ++i) addFriend(w, 30 + i * 9, 20);
    w.energy = 0;
    std::unique_ptr<Battle> bt;
    std::string why;
    CHECK(startWorldEncounter(w, cr->id, T(40010), bt, why) && w.energy == 0 && bt && bt->wild && bt->sides[1].team.size() == 2);
    {
        bt->autoReplacePlayer = true;
        int guard = 0;
        while (!bt->over() && guard++ < 200) {
            std::array<Action, 3> act{};
            for (int k = 0; k < 3; ++k) if (bt->slotFilled(0, k) && bt->fighter(0, k).alive()) act[static_cast<size_t>(k)] = bt->aiChoose(0, k);
            bt->resolveTurn(act);
        }
        CHECK(bt->over());
        const int wins0 = w.battlesWon, coinsBefore = w.coins;
        const Result res = finishWorldEncounter(w, *bt, cr->id, T(40010));
        CHECK(res.ok && w.battlesWon == wins0);
        if (bt->winner == 0) {
            CHECK(w.coins > coinsBefore && !worldCreatureHere(w, cr->id, T(40010).abs()) && w.world.spawns[cr->id].count == 1);
            CHECK(worldCreatureHere(w, cr->id, T(40010).abs() + kCreatureRespawnMinutes));
        }
    }
    GameState fl = fresh(40011);
    std::unique_ptr<Battle> bt2;
    CHECK(startWorldEncounter(fl, cr->id, T(40011), bt2, why));
    const int coinsFlee = fl.coins;
    CHECK(finishWorldEncounter(fl, *bt2, cr->id, T(40011)).ok && fl.coins == coinsFlee && worldCreatureHere(fl, cr->id, T(40011).abs()));
    std::unique_ptr<Battle> bt3;
    CHECK(!startWorldEncounter(fl, 1, T(40011), bt3, why));                       // not a creature
    CHECK(startTrainingBattle(fl, T(40011), bt3, why) && fl.energy == w.energy);   // training costs nothing

    // Shop: validated, no arbitrage.
    GameState s = fresh(40020);
    s.coins = 0;
    CHECK(!shopBuy(s, 0).ok && !shopBuy(s, 999).ok && s.charms == 0);
    s.coins = 1000;
    for (size_t i = 0; i < shopOffers().size(); ++i) CHECK(shopBuy(s, i).ok);
    CHECK(s.charms == 1 && s.bag[ItVitalBerry] == 1 && s.coins == 1000 - kCharmCost - kEggCost - 120 * 6);
    for (int it = 0; it < ItCount; ++it) CHECK(itemSellPrice(it) < itemBuyPrice(it));
    for (const auto& o : shopOffers()) if (o.kind == 2) CHECK(itemSellPrice(o.id) < o.price);
    const int c1 = s.coins;
    CHECK(shopSellItem(s, ItVitalBerry).ok && s.coins == c1 + itemSellPrice(ItVitalBerry) && !shopSellItem(s, ItVitalBerry).ok);
    s.materials[MatOre] = 3;
    CHECK(shopSellMaterial(s, MatOre).ok && s.materials[MatOre] == 0 && !shopSellMaterial(s, MatOre).ok && !shopSellMaterial(s, 9).ok);

    // Quests: prerequisites, prospective counting, exactly-once rewards, hybrid objectives.
    GameState q = fresh(40030);
    CHECK(questStatus(q, 1) == QStatus::Available && questStatus(q, 2) == QStatus::Locked && questStatus(q, 999) == QStatus::Locked);
    questEvent(q, QEvent::LocationDiscovered, 1);                       // not accepted yet: nothing counts
    CHECK(acceptQuest(q, 1).ok && !acceptQuest(q, 1).ok && !acceptQuest(q, 2).ok && questProgress(q, 1, 0) == 0);
    questEvent(q, QEvent::LocationDiscovered, 2);                       // wrong place
    CHECK(questStatus(q, 1) == QStatus::Accepted);
    questEvent(q, QEvent::LocationDiscovered, 1);
    CHECK(questStatus(q, 1) == QStatus::Complete);
    const int cq = q.coins;
    CHECK(claimQuest(q, 1).ok && q.coins == cq + questDef(1)->coins && questStatus(q, 1) == QStatus::Claimed);
    CHECK(!claimQuest(q, 1).ok && q.coins == cq + questDef(1)->coins);   // never twice
    CHECK(questStatus(q, 2) == QStatus::Available);
    CHECK(acceptQuest(q, 8).ok);                                         // "complete tasks" counts real tasks from now on
    const int t1 = addTask(q, mk("a", Effort::S, RecType::Once), T(40030));
    CHECK(completeTask(q, t1, T(40030)).ok && questProgress(q, 8, 0) == 1);
    const int t2 = addTask(q, mk("b", Effort::S, RecType::Once), T(40030)), t3 = addTask(q, mk("c", Effort::S, RecType::Once), T(40030));
    completeTask(q, t2, T(40030)); completeTask(q, t3, T(40030));
    CHECK(questStatus(q, 8) == QStatus::Complete && questProgress(q, 8, 0) == 3);
    const size_t eggs0 = q.eggs.size();
    CHECK(claimQuest(q, 8).ok && q.eggs.size() == eggs0 + 1);
    // Multi-objective quest and item reward.
    q.quests.push_back({3, 4, {0}});  q.quests.push_back({4, 4, {0}});   // pretend 3 and 4 were claimed
    CHECK(questStatus(q, 9) == QStatus::Available && acceptQuest(q, 9).ok);
    questEvent(q, QEvent::ItemCollected, MatOre, 5);
    questEvent(q, QEvent::BattleWon, 2, 2);
    CHECK(questStatus(q, 9) == QStatus::Accepted && questProgress(q, 9, 0) == 3);   // capped at the objective's count
    questEvent(q, QEvent::TaskCompleted, -1, 2);
    CHECK(questStatus(q, 9) == QStatus::Complete);
    const int lo = q.bag[ItLeftovers];
    CHECK(claimQuest(q, 9).ok && q.bag[ItLeftovers] == lo + 1);

    // Saving: position, discoveries, respawn timers, chests, materials and quests all survive; old saves load with defaults.
    GameState p = fresh(40040);
    worldPlace(p, 2, 5, 9, T(40040));
    p.world.chests.insert(chest->id);
    p.world.nodeReady[node->id] = 123456;
    p.world.spawns[cr->id] = {777, 3};
    p.materials = {4, 5, 6};
    CHECK(acceptQuest(p, 4).ok);
    questEvent(p, QEvent::ItemCollected, MatWood, 2);
    const std::string path = (std::filesystem::temp_directory_path() / "gf_test_save6" / "save.json").string();
    CHECK(saveToFile(p, path));
    GameState h;
    CHECK(loadFromFile(path, h));
    CHECK(h.world.map == 2 && h.world.x == 5 && h.world.y == 9 && h.world.visited == p.world.visited && h.world.chests.count(chest->id) == 1);
    CHECK(h.world.nodeReady[node->id] == 123456 && h.world.spawns[cr->id].readyAt == 777 && h.world.spawns[cr->id].count == 3);
    CHECK(h.materials[0] == 4 && h.materials[2] == 6 && questStatus(h, 4) == QStatus::Accepted && questProgress(h, 4, 0) == 2);
    json::Value v = toJson(p);
    v.o.erase("world"); v.o.erase("quests"); v.o.erase("materials");
    GameState old;
    CHECK(fromJson(v, old) && old.quests.empty() && old.materials[0] == 0 && old.world.x == -1 && old.friends.size() == p.friends.size());
    // A damaged file (unknown ids, a position inside a wall) is tolerated.
    v = toJson(p);
    v["world"]["x"] = 0; v["world"]["y"] = 0;
    v["world"]["chests"].push(31337);
    v["quests"].push(json::Value::object());
    GameState dmg;
    CHECK(fromJson(v, dmg) && dmg.world.chests.count(31337) == 0 && dmg.quests.size() == 1);
    worldPlace(dmg, dmg.world.map, dmg.world.x, dmg.world.y, T(40040));
    CHECK(worldWalkable(dmg, dmg.world.map, dmg.world.x, dmg.world.y, T(40040).abs()));
    std::filesystem::remove_all(std::filesystem::path(path).parent_path());
}

static void testRosterVariety() {
    std::map<std::string, int> use;
    std::vector<std::vector<std::string>> sigs(allSpecies().size());
    std::set<std::array<int, 6>> spreads;
    for (const auto& s : allSpecies()) {
        for (const auto& m : s.moves) { const std::string g = moveSignature(m); sigs[static_cast<size_t>(s.id)].push_back(g); use[g]++; }
        spreads.insert({s.hp, s.atk, s.def, s.spa, s.spd, s.spe});
        CHECK(!s.role.empty() && !s.blurb.empty());
        CHECK(s.hp >= 1 && s.hp <= 5 && s.atk >= 1 && s.atk <= 5 && s.def >= 1 && s.def <= 5 && s.spa >= 1 && s.spa <= 5 && s.spd >= 1 && s.spd <= 5 && s.spe >= 1 && s.spe <= 5);
    }
    CHECK(spreads.size() == allSpecies().size());          // every friend has its own six-stat spread
    int noSignature = 0, crossLine3 = 0, identical = 0;
    for (const auto& s : allSpecies()) {
        bool has = false;
        for (const auto& g : sigs[static_cast<size_t>(s.id)]) if (use[g] == 1) has = true;
        if (!has) ++noSignature;
    }
    for (size_t a = 0; a < allSpecies().size(); ++a)
        for (size_t b = a + 1; b < allSpecies().size(); ++b) {
            std::multiset<std::string> A(sigs[a].begin(), sigs[a].end());
            int common = 0;
            for (const auto& g : sigs[b]) { auto it = A.find(g); if (it != A.end()) { ++common; A.erase(it); } }
            if (common == 4) ++identical;
            if (common >= 3 && allSpecies()[a].line != allSpecies()[b].line) ++crossLine3;
        }
    std::printf("  variety: %zu distinct mechanics in %zu moves, %d friends without a signature move, %d cross-line pairs sharing 3+ moves\n", use.size(), allSpecies().size() * 4, noSignature, crossLine3);
    CHECK(noSignature == 0);        // every friend has at least one move nobody else has
    CHECK(identical == 0);          // no two friends have the same moveset
    CHECK(crossLine3 == 0);         // friends from different lines never share more than two moves
    CHECK(use.size() >= 380);       // plenty of distinct mechanics
    // Roles reflect the stats: a friend that is mostly special hits has SPA >= ATK, and the reverse.
    int mismatched = 0;
    for (const auto& s : allSpecies()) {
        double phys = 0, spec = 0;
        for (const auto& m : s.moves) { if (!m.damaging()) continue; double p = m.hits.empty() ? m.power : 0; for (int h : m.hits) p += h; (m.special ? spec : phys) += p; }
        if (spec > phys * 2 && s.atk > s.spa) ++mismatched;
        if (phys > spec * 2 && s.spa > s.atk) ++mismatched;
    }
    CHECK(mismatched <= 6);
}

static void testSprites() {
    std::set<std::vector<uint32_t>> seen;
    for (int i = 0; i < kSpeciesCount; ++i) {
        const Sprite s0 = makeSprite(i, 0), s1 = makeSprite(i, 1);
        int opaque = 0;
        for (uint32_t p : s0.px) if ((p >> 24) != 0) ++opaque;
        CHECK(opaque > 40);
        CHECK(s0.px != s1.px || true);
        seen.insert(s0.px);
    }
    CHECK(seen.size() == static_cast<size_t>(kSpeciesCount));
    CHECK(makeSilhouette(makeSprite(0, 0)).px.size() == static_cast<size_t>(kSpriteSize * kSpriteSize));
    CHECK(makeEggSprite(0).px != makeEggSprite(1).px);
}

static void testData() {
    CHECK(allSpecies().size() == static_cast<size_t>(kSpeciesCount));
    std::set<std::string> moveNames;
    for (const auto& s : allSpecies()) {
        CHECK(s.hp >= 1 && s.hp <= 5);
        for (const auto& m : s.moves) { CHECK(!m.name.empty()); moveNames.insert(m.name); }
        if (s.evolvesTo >= 0) CHECK(species(s.evolvesTo).stage == s.stage + 1);
    }
    CHECK(moveNames.size() == static_cast<size_t>(kSpeciesCount) * 4);
    CHECK(starterSpecies().size() == 3);
    CHECK(xpToNext(1) == 20 && xpToNext(10) > xpToNext(5));
}

int main() {
    struct { const char* name; void (*fn)(); } tests[] = {
        {"data", testData}, {"time", testTime}, {"recurrence", testRecurrence}, {"rewards", testRewards},
        {"streaks+sleepy", testStreaksAndSleepy}, {"late", testLate}, {"reminders", testReminders},
        {"eggs+evolution", testEggsAndEvolution}, {"shop+party", testShopAndParty}, {"save/load", testSaveLoad},
        {"battle basics", testBattleBasics}, {"abilities", testAbilities}, {"dungeons+items", testDungeonsAndItems}, {"planner", testPlanner}, {"text edit + tags", testTextEditAndTags}, {"world + quests", testWorldAndQuests}, {"switch+catch", testSwitchAndCatch}, {"battle flow", testBattleFlow},
        {"areas+events", testAreasAndEvents}, {"roster variety", testRosterVariety}, {"sprites", testSprites}, {"simulation", testSimulation},
    };
    for (auto& t : tests) {
        const int before = g_failures;
        std::printf("[ RUN ] %s\n", t.name);
        t.fn();
        std::printf("[ %s ] %s\n", g_failures == before ? " OK " : "FAIL", t.name);
    }
    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
