#include <algorithm>
#include <random>

#include "game.hpp"

namespace gf {

const char* roomTypeName(RoomType t) {
    switch (t) {
        case RoomType::Entrance: return "Entrance";
        case RoomType::Battle: return "Battle";
        case RoomType::Elite: return "Elite fight";
        case RoomType::Puzzle: return "Puzzle";
        case RoomType::Treasure: return "Treasure";
        case RoomType::Merchant: return "Merchant";
        case RoomType::Rest: return "Rest site";
        default: return "Boss";
    }
}

std::vector<Room> buildExpeditionRooms(uint32_t seed, bool story) {
    std::vector<Room> rooms;
    auto add = [&](RoomType t, int layer) { Room r; r.id = static_cast<int>(rooms.size()); r.type = t; r.layer = layer; rooms.push_back(r); return r.id; };
    if (story) {   // the handcrafted dungeon: a fixed, linear route
        const RoomType seq[] = {RoomType::Entrance, RoomType::Battle, RoomType::Puzzle, RoomType::Treasure, RoomType::Elite, RoomType::Rest, RoomType::Boss};
        for (int i = 0; i < 7; ++i) add(seq[i], i);
        for (int i = 0; i + 1 < 7; ++i) rooms[static_cast<size_t>(i)].next = {i + 1};
        return rooms;
    }
    std::mt19937 rng(seed * 2654435761u + 17u);
    add(RoomType::Entrance, 0);
    const bool battleFirst = (rng() & 1) != 0;
    const int a = add(battleFirst ? RoomType::Battle : RoomType::Puzzle, 1), b = add(battleFirst ? RoomType::Puzzle : RoomType::Battle, 1);
    std::vector<RoomType> mid = {RoomType::Treasure, RoomType::Merchant, RoomType::Elite};
    std::shuffle(mid.begin(), mid.end(), rng);
    const int c = add(mid[0], 2), d = add(mid[1], 2);
    const int rest = add(RoomType::Rest, 3), boss = add(RoomType::Boss, 4);
    rooms[0].next = {a, b};
    rooms[static_cast<size_t>(a)].next = {c, d};
    rooms[static_cast<size_t>(b)].next = {c, d};
    rooms[static_cast<size_t>(c)].next = {rest};
    rooms[static_cast<size_t>(d)].next = {rest};
    rooms[static_cast<size_t>(rest)].next = {boss};
    return rooms;
}

Puzzle expeditionPuzzle(uint32_t seed, int roomId) {
    struct Riddle { const char* q; const char* right; const char* w1; const char* w2; };
    static const Riddle riddles[] = {
        {"What has keys but cannot open a single lock?", "A piano", "A map", "A clock"},
        {"The more of me you take, the more you leave behind. What am I?", "Footsteps", "Coins", "Shadows"},
        {"What gets wetter the more it dries?", "A towel", "A sponge", "A stone"},
        {"What runs but never walks, and has a mouth but never talks?", "A river", "A clock", "A dog"},
        {"I have hands but cannot clap. What am I?", "A clock", "A statue", "A glove"},
        {"What can fill a room but takes up no space?", "Light", "A balloon", "A box"},
        {"Which is heavier: a kilogram of feathers or a kilogram of stone?", "They weigh the same", "The feathers", "The stone"},
        {"What has a head and a tail but no body?", "A coin", "A snake", "A comet"}};
    std::mt19937 rng(seed * 2246822519u + static_cast<uint32_t>(roomId) * 3266489917u + 5u);
    const Riddle& r = riddles[rng() % (sizeof(riddles) / sizeof(riddles[0]))];
    Puzzle p;
    p.question = r.q;
    const char* answers[3] = {r.right, r.w1, r.w2};
    int order[3] = {0, 1, 2};
    std::shuffle(order, order + 3, rng);
    for (int i = 0; i < 3; ++i) { p.answers[i] = answers[order[i]]; if (order[i] == 0) p.correct = i; }
    return p;
}

// ---- the run ---------------------------------------------------------------------------------------------------------------

static ExpeditionState& ex(GameState& g) { return g.world.expedition; }
static const ExpeditionState& ex(const GameState& g) { return g.world.expedition; }

const std::vector<Room>& expeditionRooms(const GameState& g) {
    static thread_local std::vector<Room> cache;
    static thread_local uint32_t cacheSeed = 0;
    static thread_local bool cacheStory = false, valid = false;
    const ExpeditionState& e = ex(g);
    if (!valid || cacheSeed != e.seed || cacheStory != e.story) { cache = buildExpeditionRooms(e.seed, e.story); cacheSeed = e.seed; cacheStory = e.story; valid = true; }
    return cache;
}

static const Room* roomOf(const GameState& g, int id) {
    const auto& rs = expeditionRooms(g);
    return id >= 0 && id < static_cast<int>(rs.size()) ? &rs[static_cast<size_t>(id)] : nullptr;
}

Result expeditionStart(GameState& g, bool story, tu::Time now) {
    Result r;
    if (ex(g).active) { r.ok = true; r.messages.push_back("You are already on an expedition."); return r; }
    if (g.party.empty()) { r.messages.push_back("You need at least one friend first."); return r; }
    const int cost = story ? 3 : 4;
    if (g.energy < cost) { r.messages.push_back("Need " + std::to_string(cost) + " Energy (you have " + std::to_string(g.energy) + ")."); return r; }
    g.energy -= cost;
    ExpeditionState e;
    e.active = true;
    e.story = story;
    e.seed = story ? 0x5A17Du : static_cast<uint32_t>(++g.world.expeditionCounter) * 2654435761u + static_cast<uint32_t>(now.day);
    e.current = 0;
    e.visited = {0};
    e.cleared = {0};
    e.hpPct.assign(g.party.size(), 100);
    ex(g) = std::move(e);
    r.ok = true;
    r.messages.push_back(story ? "You step into the Sunken Archive." : "The expedition sets out.");
    return r;
}

static bool optionalRoom(RoomType t) { return t == RoomType::Treasure || t == RoomType::Merchant || t == RoomType::Rest || t == RoomType::Entrance; }

bool expeditionCanMove(const GameState& g, int room) {
    if (!ex(g).active) return false;
    const Room* cur = roomOf(g, ex(g).current);
    if (!cur || std::find(cur->next.begin(), cur->next.end(), room) == cur->next.end()) return false;
    return optionalRoom(cur->type) || ex(g).cleared.count(cur->id) > 0;
}

Result expeditionMove(GameState& g, int room) {
    Result r;
    if (!expeditionCanMove(g, room)) { r.messages.push_back("You can't go there yet. Finish what is in this room first."); return r; }
    ex(g).current = room;
    ex(g).visited.insert(room);
    r.ok = true;
    r.messages.push_back(std::string("Entered: ") + roomTypeName(roomOf(g, room)->type));
    return r;
}

bool expeditionNeedsFight(const GameState& g) {
    if (!ex(g).active) return false;
    const Room* r = roomOf(g, ex(g).current);
    return r && (r->type == RoomType::Battle || r->type == RoomType::Elite || r->type == RoomType::Boss) && !ex(g).cleared.count(r->id);
}

bool expeditionStartFight(GameState& g, tu::Time now, std::unique_ptr<Battle>& out, std::string& why) {
    if (!expeditionNeedsFight(g)) { why = "There is nothing to fight here."; return false; }
    ExpeditionState& e = ex(g);
    const Room* room = roomOf(g, e.current);
    std::vector<Fighter> mine;
    int sum = 0;
    const bool sleepy = isSleepy(g, now.day);
    e.hpPct.resize(g.party.size(), 100);
    size_t slot = 0;
    for (int id : g.party) {
        const Friend* f = findFriend(g, id);
        if (!f) { ++slot; continue; }
        Fighter fi = makeFighter(f->species, f->level, sleepy, f->id, f->item);
        fi.hp = std::clamp(fi.maxHp * e.hpPct[slot] / 100, 0, fi.maxHp);
        mine.push_back(fi);
        sum += f->level;
        ++slot;
    }
    bool anyAlive = false;
    for (const auto& f : mine) anyAlive = anyAlive || f.alive();
    if (!anyAlive) { why = "Your team is exhausted. Find a rest site or leave the expedition."; return false; }
    const int avg = std::max(1, sum / static_cast<int>(std::max<size_t>(1, mine.size())));
    const bool boss = room->type == RoomType::Boss, elite = room->type == RoomType::Elite;
    std::mt19937 rng(e.seed * 747796405u + static_cast<uint32_t>(room->id) * 2891336453u + 11u);
    const int bonus = 1 + room->layer + (elite ? 2 : 0) + (boss ? 4 : 0) + (e.story ? 2 : 0);
    const size_t n = std::clamp<size_t>(mine.size() + (elite || boss ? 1 : 0), 2, 4);
    std::vector<int> pool = creaturePool(std::max(avg + bonus, boss ? 33 : 10), boss || elite, boss, 63);
    if (pool.empty()) pool = creaturePool(10, true, false, 63);
    std::vector<Fighter> foes;
    for (size_t i = 0; i < n; ++i) { foes.push_back(makeFighter(pool[rng() % pool.size()], std::clamp(avg + bonus, 1, kMaxLevel))); g.dexSeen.insert(foes.back().speciesId); }
    out = std::make_unique<Battle>(std::move(mine), std::move(foes), static_cast<uint32_t>(rng()), false, boss);
    out->autoReplacePlayer = false;
    return true;
}

static void leaveRun(GameState& g, bool full, Result& r) {
    ExpeditionState& e = ex(g);
    if (e.rewardPaid) { e = ExpeditionState{}; return; }
    e.rewardPaid = true;   // set first: the payout below can only ever happen once
    const int coins = full ? e.coins : e.coins / 2;
    g.coins += coins;
    for (int it : e.items) g.bag[static_cast<size_t>(it)]++;
    if (coins > 0) r.messages.push_back("Loot: +" + std::to_string(coins) + " coins.");
    for (int it : e.items) r.messages.push_back(std::string("Loot: ") + itemInfo(it).name);
    e = ExpeditionState{};
}

static int lootItem(uint32_t salt, int minRarity) {
    std::mt19937 rng(salt * 2654435761u + 3u);
    for (int tries = 0; tries < 30; ++tries) {
        const int it = static_cast<int>(rng() % ItCount);
        if (itemInfo(it).rarity >= minRarity) return it;
    }
    return ItPowerBand;
}

Result expeditionFightOver(GameState& g, const Battle& b) {
    Result r;
    r.ok = true;
    ExpeditionState& e = ex(g);
    const Room* room = roomOf(g, e.current);
    if (!e.active || !room) return r;
    // carry the team's health into the next room (party order is the team order)
    for (size_t i = 0; i < b.sides[0].team.size() && i < e.hpPct.size(); ++i)
        e.hpPct[i] = b.sides[0].team[i].maxHp > 0 ? std::clamp(b.sides[0].team[i].hp * 100 / b.sides[0].team[i].maxHp, 0, 100) : 0;
    g.battlesPlayed++;
    if (!b.over()) { r.messages.push_back("You pulled back. The fight is still waiting."); return r; }
    if (b.winner != 0) {
        r.messages.push_back("Your team was beaten and carried out. Half the coins and every item you found are kept.");
        leaveRun(g, false, r);
        return r;
    }
    e.cleared.insert(room->id);
    const bool elite = room->type == RoomType::Elite, boss = room->type == RoomType::Boss;
    const int coins = static_cast<int>((14 + 9 * room->layer) * (elite ? 1.8 : boss ? 3.0 : 1.0));
    e.coins += coins;
    r.messages.push_back("Victory! Found " + std::to_string(coins) + " coins.");
    if (elite || boss) {
        const int it = lootItem(e.seed + static_cast<uint32_t>(room->id) * 31u, boss ? 1 : 0);
        e.items.push_back(it);
        r.messages.push_back(std::string("Found: ") + itemInfo(it).name);
    }
    if (boss) { e.bossDown = true; r.messages.push_back("The guardian falls. Collect your rewards to finish the expedition."); }
    questEvent(g, QEvent::BattleWon, -300, 1);
    return r;
}

Puzzle expeditionCurrentPuzzle(const GameState& g) { return expeditionPuzzle(ex(g).seed, ex(g).current); }

Result expeditionAnswer(GameState& g, int answer) {
    Result r;
    ExpeditionState& e = ex(g);
    const Room* room = roomOf(g, e.current);
    if (!e.active || !room || room->type != RoomType::Puzzle || e.cleared.count(room->id)) return r;
    const Puzzle p = expeditionPuzzle(e.seed, room->id);
    e.cleared.insert(room->id);
    r.ok = true;
    if (answer == p.correct) {
        const int coins = 30 + 10 * room->layer;
        e.coins += coins;
        r.messages.push_back("Correct! The mechanism opens: " + std::to_string(coins) + " coins.");
        if (room->layer >= 2) { const int it = lootItem(e.seed + 77u, 0); e.items.push_back(it); r.messages.push_back(std::string("And a ") + itemInfo(it).name + "."); }
    } else {
        r.messages.push_back("Wrong. The way onward opens anyway, but the prize stays locked.");
    }
    return r;
}

Result expeditionTreasure(GameState& g) {
    Result r;
    ExpeditionState& e = ex(g);
    const Room* room = roomOf(g, e.current);
    if (!e.active || !room || room->type != RoomType::Treasure || e.cleared.count(room->id)) return r;
    e.cleared.insert(room->id);
    const int coins = 40 + 15 * room->layer;
    const int it = lootItem(e.seed + static_cast<uint32_t>(room->id) * 13u, e.story ? 1 : 0);
    e.coins += coins;
    e.items.push_back(it);
    r.ok = true;
    r.messages.push_back("Treasure! " + std::to_string(coins) + " coins and a " + itemInfo(it).name + ".");
    return r;
}

std::vector<ShopOffer> expeditionMerchant(const GameState& g) {
    std::vector<ShopOffer> out;
    for (int i = 0; i < 3; ++i) {
        const int it = lootItem(ex(g).seed + 900u + static_cast<uint32_t>(i) * 7u, i == 2 ? 1 : 0);
        out.push_back({2, it, itemBuyPrice(it) * 15 / 10});
    }
    return out;
}

Result expeditionBuy(GameState& g, size_t idx) {
    Result r;
    ExpeditionState& e = ex(g);
    const Room* room = roomOf(g, e.current);
    const auto stock = expeditionMerchant(g);
    if (!e.active || !room || room->type != RoomType::Merchant || idx >= stock.size()) return r;
    if (e.cleared.count(1000 + static_cast<int>(idx))) { r.messages.push_back("Sold out."); return r; }
    if (g.coins < stock[idx].price) { r.messages.push_back("Not enough coins."); return r; }
    g.coins -= stock[idx].price;
    e.cleared.insert(1000 + static_cast<int>(idx));
    g.bag[static_cast<size_t>(stock[idx].id)]++;
    r.ok = true;
    r.messages.push_back(std::string("Bought ") + itemInfo(stock[idx].id).name + ".");
    return r;
}

Result expeditionRest(GameState& g) {
    Result r;
    ExpeditionState& e = ex(g);
    const Room* room = roomOf(g, e.current);
    if (!e.active || !room || room->type != RoomType::Rest || e.cleared.count(room->id)) return r;
    e.cleared.insert(room->id);
    for (int& p : e.hpPct) p = p <= 0 ? 25 : std::min(100, p + 50);
    r.ok = true;
    r.messages.push_back("Your team rests and recovers.");
    return r;
}

Result expeditionLeave(GameState& g) {
    Result r;
    if (!ex(g).active) return r;
    r.ok = true;
    r.messages.push_back("You leave the expedition. Half the coins and every item you found are kept.");
    leaveRun(g, false, r);
    return r;
}

Result expeditionFinish(GameState& g) {
    Result r;
    ExpeditionState& e = ex(g);
    if (!e.active || !e.bossDown || e.rewardPaid) return r;
    const bool story = e.story;
    const uint32_t seed = e.seed;
    e.coins += story ? 200 : 80;
    if (story && !g.world.flags.count(200)) {   // the permanent reward comes once
        g.world.flags.insert(200);
        e.items.push_back(ItChampionBadge);
        g.world.reputation += 25;
        r.messages.push_back("The Archive's seal is broken for good. (+25 reputation)");
    } else if (!story && (seed % 10) < 3) {
        g.eggs.push_back(Egg{});
        r.messages.push_back("An Egg was waiting in the vault!");
    }
    r.ok = true;
    r.messages.push_back("Expedition complete!");
    leaveRun(g, true, r);
    g.dungeonsCleared++;
    questEvent(g, QEvent::ExpeditionCleared, story ? 1 : 0, 1);
    questEvent(g, QEvent::DungeonCleared, story ? 100 : 101, 1);
    return r;
}

}  // namespace gf
