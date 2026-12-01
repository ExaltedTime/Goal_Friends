#include <algorithm>
#include <deque>

#include "game.hpp"

namespace gf {

namespace {

struct Builder {
    MapDef m;
    uint32_t rng = 1;
    Builder(int id, const char* name, int w, int h) {
        m.id = id;
        m.name = name;
        m.w = w;
        m.h = h;
        m.tiles.assign(static_cast<size_t>(w * h), Tile::Grass);
    }
    uint32_t next() { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
    void set(int x, int y, Tile t) { if (x >= 0 && y >= 0 && x < m.w && y < m.h) m.tiles[static_cast<size_t>(y * m.w + x)] = t; }
    Tile get(int x, int y) const { return m.at(x, y); }
    void fill(int x, int y, int w, int h, Tile t) { for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) set(x + i, y + j, t); }
    void border() {
        for (int x = 0; x < m.w; ++x) { set(x, 0, Tile::Tree); set(x, m.h - 1, Tile::Tree); }
        for (int y = 0; y < m.h; ++y) { set(0, y, Tile::Tree); set(m.w - 1, y, Tile::Tree); }
    }
    int count = 0;
    Entity& add(EntKind k, int x, int y, const char* name, int a = 0, int b = 0, int c = 0) {
        Entity e;
        e.id = m.id * 100 + count++;
        e.kind = k; e.x = x; e.y = y; e.a = a; e.b = b; e.c = c; e.name = name;
        m.ents.push_back(e);
        return m.ents.back();
    }
    // A building: a block of wall with its door on the side facing the road.
    void building(int x, int y, int w, int h, int doorX, int doorY, int which, const char* name) {
        fill(x, y, w, h, Tile::Wall);
        set(doorX, doorY, Tile::Path);
        add(EntKind::Door, doorX, doorY, name, which);
    }
    // Scatter trees (or flowers) at random on grass, keeping clear of anything that must stay walkable.
    void scatter(Tile t, int percent) {
        for (int y = 1; y < m.h - 1; ++y)
            for (int x = 1; x < m.w - 1; ++x)
                if (get(x, y) == Tile::Grass && static_cast<int>(next() % 100) < percent) set(x, y, t);
    }
    // Clears a 3x3 patch around a point so entities placed there are never walled in.
    void clearAround(int x, int y) {
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i)
                if (get(x + i, y + j) == Tile::Tree) set(x + i, y + j, Tile::Grass);
    }
};

std::vector<MapDef> buildMaps() {
    std::vector<MapDef> maps;

    // ---- 0: Home Town -----------------------------------------------------------
    {
        Builder b(0, "Home Town", 30, 20);
        b.rng = 11;
        b.m.habitat = 1; b.m.levelBonus = 0; b.m.nominalLevel = 5; b.m.spawnX = 15; b.m.spawnY = 9;
        b.scatter(Tile::Flower, 5);
        b.border();
        b.fill(1, 8, 28, 2, Tile::Path);       // the high street
        b.fill(14, 1, 2, 18, Tile::Path);      // the road north (to the woods)
        b.building(4, 3, 5, 3, 6, 6, BStore, "General store");
        b.set(6, 7, Tile::Path);
        b.building(18, 3, 5, 3, 20, 6, BCentre, "Creature centre");
        b.set(20, 7, Tile::Path);
        b.building(23, 11, 5, 3, 25, 10, BTraining, "Training hall");
        b.building(4, 12, 5, 3, 6, 11, BGuild, "Guild");
        b.set(6, 10, Tile::Path);
        b.building(18, 12, 4, 3, 19, 11, BHome, "Your home");
        b.add(EntKind::Npc, 13, 10, "Elder Moss", NpcElder);
        b.add(EntKind::Portal, 15, 0, "To Whispering Woods", 1, 15, 20);
        b.add(EntKind::Portal, 29, 9, "To Golden Plains", 2, 1, 9);
        b.add(EntKind::Portal, 29, 8, "To Golden Plains", 2, 1, 8);
        b.set(15, 0, Tile::Path); b.set(14, 0, Tile::Path); b.set(29, 9, Tile::Path); b.set(29, 8, Tile::Path);
        maps.push_back(std::move(b.m));
    }

    // ---- 1: Whispering Woods ----------------------------------------------------
    {
        Builder b(1, "Whispering Woods", 30, 22);
        b.rng = 23;
        b.m.habitat = 2 | 4; b.m.levelBonus = 0; b.m.nominalLevel = 12; b.m.spawnX = 15; b.m.spawnY = 20;
        b.scatter(Tile::Tree, 16);
        b.scatter(Tile::Flower, 4);
        b.border();
        b.fill(15, 6, 1, 15, Tile::Path);                      // trail from the town
        b.fill(8, 6, 15, 1, Tile::Path);                       // crossing trail
        b.fill(14, 21, 2, 1, Tile::Path);
        b.add(EntKind::Portal, 15, 21, "To Home Town", 0, 15, 1);
        b.add(EntKind::Portal, 14, 21, "To Home Town", 0, 14, 1);
        b.add(EntKind::Dungeon, 8, 5, "Mushroom Hollow", 1);
        b.add(EntKind::Dungeon, 22, 5, "Crystal Depths", 2);
        const int herbs[][2] = {{5, 12}, {24, 14}, {10, 16}, {20, 10}};
        const int woods[][2] = {{4, 18}, {26, 18}, {12, 10}};
        const int ores[][2] = {{27, 7}, {3, 7}};
        for (auto& p : herbs) b.add(EntKind::Node, p[0], p[1], "Moonherb", MatHerb);
        for (auto& p : woods) b.add(EntKind::Node, p[0], p[1], "Fallen timber", MatWood);
        for (auto& p : ores) b.add(EntKind::Node, p[0], p[1], "Iron vein", MatOre);
        b.add(EntKind::Chest, 28, 2, "Old chest", 45, -1, 1);
        b.add(EntKind::Chest, 2, 20, "Hollow log", 25, ItVitalBerry, 0);
        const int spawns[][2] = {{7, 10}, {12, 13}, {18, 14}, {22, 9}, {9, 17}, {23, 18}, {15, 3}};
        for (auto& p : spawns) b.add(EntKind::Creature, p[0], p[1], "Wild friend", 0);
        for (const Entity& e : b.m.ents) b.clearAround(e.x, e.y);
        for (const Entity& e : b.m.ents) if (e.kind == EntKind::Portal) b.set(e.x, e.y, Tile::Path);
        maps.push_back(std::move(b.m));
    }

    // ---- 2: Golden Plains -------------------------------------------------------
    {
        Builder b(2, "Golden Plains", 34, 20);
        b.rng = 37;
        b.m.habitat = 1 | 8; b.m.levelBonus = 1; b.m.nominalLevel = 9; b.m.spawnX = 1; b.m.spawnY = 9;
        b.scatter(Tile::Tree, 5);
        b.scatter(Tile::Flower, 9);
        b.fill(24, 12, 7, 5, Tile::Water);                     // a lake
        b.border();
        b.fill(1, 8, 32, 2, Tile::Path);                       // the road across the plains
        b.add(EntKind::Portal, 0, 9, "To Home Town", 0, 28, 9);
        b.add(EntKind::Portal, 0, 8, "To Home Town", 0, 28, 8);
        b.add(EntKind::Npc, 3, 7, "Ranger Wren", NpcRanger);
        b.add(EntKind::Dungeon, 10, 4, "Mossy Burrow", 0);
        b.add(EntKind::Dungeon, 27, 5, "Sunken Grotto", 3);
        b.add(EntKind::Dungeon, 16, 14, "Frostbound Spire", 4);
        b.add(EntKind::Dungeon, 31, 7, "Ember Vault", 5);
        const int herbs[][2] = {{6, 12}, {14, 6}, {20, 14}};
        const int woods[][2] = {{8, 15}, {22, 3}};
        const int ores[][2] = {{12, 17}, {32, 17}};
        for (auto& p : herbs) b.add(EntKind::Node, p[0], p[1], "Sunpetal", MatHerb);
        for (auto& p : woods) b.add(EntKind::Node, p[0], p[1], "Fallen timber", MatWood);
        for (auto& p : ores) b.add(EntKind::Node, p[0], p[1], "Iron vein", MatOre);
        b.add(EntKind::Chest, 32, 2, "Wayside chest", 60, ItGuardPlate, 1);
        b.add(EntKind::Chest, 2, 17, "Buried box", 30, -1, 2);
        const int spawns[][2] = {{6, 5}, {12, 12}, {18, 6}, {20, 11}, {26, 8}, {9, 14}, {28, 3}, {14, 16}};
        for (auto& p : spawns) b.add(EntKind::Creature, p[0], p[1], "Wild friend", 0);
        for (const Entity& e : b.m.ents) b.clearAround(e.x, e.y);
        for (const Entity& e : b.m.ents) if (e.kind == EntKind::Portal) b.set(e.x, e.y, Tile::Path);
        maps.push_back(std::move(b.m));
    }
    return maps;
}

const std::vector<MapDef>& maps() {
    static const std::vector<MapDef> m = buildMaps();
    return m;
}

bool blocksMovement(const Entity& e) { return e.kind != EntKind::Portal; }

}  // namespace

const MapDef& worldMap(int id) { return maps().at(static_cast<size_t>(std::clamp(id, 0, kWorldMaps - 1))); }

const Entity* worldEntity(int id) {
    for (const auto& m : maps())
        for (const auto& e : m.ents)
            if (e.id == id) return &e;
    return nullptr;
}

const Entity* entityAt(int map, int x, int y) {
    for (const auto& e : worldMap(map).ents)
        if (e.x == x && e.y == y) return &e;
    return nullptr;
}

const char* materialName(int m) { return m == MatHerb ? "Herb" : m == MatWood ? "Timber" : "Iron ore"; }

// ---- movement -------------------------------------------------------------------------

static bool creaturePresent(const GameState& g, const Entity& e, long long nowAbs) {
    const auto it = g.world.spawns.find(e.id);
    return it == g.world.spawns.end() || nowAbs >= it->second.readyAt;
}

bool worldWalkable(const GameState& g, int map, int x, int y, long long nowAbs) {
    const MapDef& m = worldMap(map);
    if (x < 0 || y < 0 || x >= m.w || y >= m.h || tileBlocks(m.at(x, y))) return false;
    if (const Entity* e = entityAt(map, x, y)) {
        if (e->kind == EntKind::Creature) return !creaturePresent(g, *e, nowAbs);   // a creature that has gone no longer blocks
        return !blocksMovement(*e);
    }
    return true;
}

// Shortest route over walkable tiles. If the goal itself is blocked by something you can interact with, the route ends next to it.
std::vector<std::pair<int, int>> worldPath(const GameState& g, int map, int sx, int sy, int tx, int ty, long long nowAbs) {
    const MapDef& m = worldMap(map);
    std::vector<std::pair<int, int>> out;
    if (tx < 0 || ty < 0 || tx >= m.w || ty >= m.h) return out;
    const bool goalFree = worldWalkable(g, map, tx, ty, nowAbs);
    std::vector<int> prev(static_cast<size_t>(m.w * m.h), -2);
    std::deque<std::pair<int, int>> q;
    q.push_back({sx, sy});
    prev[static_cast<size_t>(sy * m.w + sx)] = -1;
    const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    std::pair<int, int> found{-1, -1};
    while (!q.empty()) {
        const auto [cx, cy] = q.front();
        q.pop_front();
        const bool adjacentToGoal = std::abs(cx - tx) + std::abs(cy - ty) == 1;
        if ((goalFree && cx == tx && cy == ty) || (!goalFree && adjacentToGoal)) { found = {cx, cy}; break; }
        for (int d = 0; d < 4; ++d) {
            const int nx = cx + dx[d], ny = cy + dy[d];
            if (nx < 0 || ny < 0 || nx >= m.w || ny >= m.h || prev[static_cast<size_t>(ny * m.w + nx)] != -2) continue;
            if (!worldWalkable(g, map, nx, ny, nowAbs)) continue;
            prev[static_cast<size_t>(ny * m.w + nx)] = cy * m.w + cx;
            q.push_back({nx, ny});
        }
    }
    if (found.first < 0) return out;
    for (int cur = found.second * m.w + found.first; cur != -1; cur = prev[static_cast<size_t>(cur)]) out.push_back({cur % m.w, cur / m.w});
    std::reverse(out.begin(), out.end());
    if (!out.empty()) out.erase(out.begin());   // drop the tile you are standing on
    return out;
}

// ---- state ----------------------------------------------------------------------------------

void worldPlace(GameState& g, int map, int x, int y, tu::Time now) {
    map = std::clamp(map, 0, kWorldMaps - 1);
    const MapDef& m = worldMap(map);
    if (!worldWalkable(g, map, x, y, now.abs())) { x = m.spawnX; y = m.spawnY; }   // a damaged or stale position falls back to the spawn point
    const bool firstVisit = g.world.visited.insert(map).second;
    g.world.map = map;
    g.world.x = x;
    g.world.y = y;
    if (firstVisit) questEvent(g, QEvent::LocationDiscovered, map, 1);
}

int worldCreatureSpecies(const GameState& g, int entId) {
    const Entity* e = worldEntity(entId);
    if (!e || e->kind != EntKind::Creature) return -1;
    const MapDef* md = nullptr;
    for (const auto& m : maps()) for (const auto& x : m.ents) if (x.id == entId) md = &m;
    if (!md) return -1;
    std::vector<int> pool = creaturePool(md->nominalLevel, false, false, md->habitat);
    if (pool.empty()) return -1;
    const auto it = g.world.spawns.find(entId);
    const int count = it == g.world.spawns.end() ? 0 : it->second.count;
    uint32_t h = static_cast<uint32_t>(entId) * 2654435761u + static_cast<uint32_t>(count) * 40503u + 12345u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return pool[h % pool.size()];
}

bool worldCreatureHere(const GameState& g, int entId, long long nowAbs) {
    const Entity* e = worldEntity(entId);
    return e && e->kind == EntKind::Creature && creaturePresent(g, *e, nowAbs);
}

bool worldNodeReady(const GameState& g, int entId, long long nowAbs) {
    const auto it = g.world.nodeReady.find(entId);
    return it == g.world.nodeReady.end() || nowAbs >= it->second;
}

Result worldGather(GameState& g, int entId, tu::Time now) {
    Result r;
    const Entity* e = worldEntity(entId);
    if (!e || e->kind != EntKind::Node) return r;
    if (!worldNodeReady(g, entId, now.abs())) { r.messages.push_back("Nothing left here for now. It will grow back."); return r; }
    const int amount = 1 + static_cast<int>((static_cast<uint32_t>(entId) * 2654435761u + static_cast<uint32_t>(now.abs())) % 2);
    const int mat = std::clamp(e->a, 0, kMaterialCount - 1);
    g.materials[static_cast<size_t>(mat)] += amount;
    g.world.nodeReady[entId] = now.abs() + kNodeRespawnMinutes;
    r.ok = true;
    r.messages.push_back(std::string("Gathered ") + std::to_string(amount) + " " + materialName(mat) + ".");
    questEvent(g, QEvent::ItemCollected, mat, amount);
    return r;
}

Result worldOpenChest(GameState& g, int entId) {
    Result r;
    const Entity* e = worldEntity(entId);
    if (!e || e->kind != EntKind::Chest) return r;
    if (g.world.chests.count(entId)) { r.messages.push_back("It is empty."); return r; }
    g.world.chests.insert(entId);   // recorded first, so a reload can never pay it twice
    g.coins += e->a;
    std::string text = "Found " + std::to_string(e->a) + " coins";
    if (e->c > 0) { g.charms += e->c; text += ", " + std::to_string(e->c) + " Catch Charm" + (e->c > 1 ? "s" : ""); }
    if (e->b >= 0 && e->b < ItCount) { g.bag[static_cast<size_t>(e->b)]++; text += std::string(", ") + itemInfo(e->b).name; questEvent(g, QEvent::ItemCollected, 100 + e->b, 1); }
    r.ok = true;
    r.messages.push_back(text + "!");
    return r;
}

// ---- encounters ---------------------------------------------------------------------------------

static std::vector<Fighter> partyFighters(GameState& g, tu::Time now, int& avgLevel) {
    std::vector<Fighter> mine;
    int sum = 0;
    const bool sleepy = isSleepy(g, now.day);
    for (int id : g.party) {
        const Friend* f = findFriend(g, id);
        if (!f) continue;
        mine.push_back(makeFighter(f->species, f->level, sleepy, f->id, f->item));
        sum += f->level;
    }
    avgLevel = mine.empty() ? 1 : std::max(1, sum / static_cast<int>(mine.size()));
    return mine;
}

bool startWorldEncounter(GameState& g, int entId, tu::Time now, std::unique_ptr<Battle>& out, std::string& why) {
    const Entity* e = worldEntity(entId);
    if (!e || e->kind != EntKind::Creature || !worldCreatureHere(g, entId, now.abs())) { why = "There is nothing to fight here."; return false; }
    int avg = 1;
    std::vector<Fighter> mine = partyFighters(g, now, avg);
    if (mine.empty()) { why = "You need at least one friend first."; return false; }
    const MapDef* md = nullptr;
    for (const auto& m : maps()) for (const auto& x : m.ents) if (x.id == entId) md = &m;
    const int sp = worldCreatureSpecies(g, entId);
    if (sp < 0 || !md) { why = "Nothing is there."; return false; }
    auto rng = std::mt19937(static_cast<uint32_t>(g.rngSeed ^ static_cast<uint32_t>(entId * 7919)));
    g.rngSeed = rng();
    const int level = std::clamp(avg + md->levelBonus - 1 + static_cast<int>(rng() % 3), 1, kMaxLevel);
    std::vector<Fighter> foes;
    foes.push_back(makeFighter(sp, level));
    g.dexSeen.insert(sp);
    if (mine.size() >= 3) {   // bigger teams meet a second creature that was nearby
        std::vector<int> pool = creaturePool(md->nominalLevel, false, false, md->habitat);
        if (!pool.empty()) { const int s2 = pool[rng() % pool.size()]; foes.push_back(makeFighter(s2, std::max(1, level - 1))); g.dexSeen.insert(s2); }
    }
    out = std::make_unique<Battle>(std::move(mine), std::move(foes), static_cast<uint32_t>(rng()), true, false);
    out->autoReplacePlayer = false;
    out->areaId = std::clamp(md->id == 1 ? 1 : 0, 0, kAreaCount - 1);
    return true;
}

bool startTrainingBattle(GameState& g, tu::Time now, std::unique_ptr<Battle>& out, std::string& why) {
    int avg = 1;
    std::vector<Fighter> mine = partyFighters(g, now, avg);
    if (mine.empty()) { why = "You need at least one friend first."; return false; }
    auto rng = std::mt19937(g.rngSeed);
    g.rngSeed = rng();
    std::vector<int> pool = creaturePool(std::max(5, avg), true, false, 63);
    if (pool.empty()) { why = "Nobody wants to train right now."; return false; }
    std::vector<Fighter> foes;
    const size_t n = std::min<size_t>(3, mine.size() + 1);
    for (size_t i = 0; i < n; ++i) foes.push_back(makeFighter(pool[rng() % pool.size()], std::max(1, avg)));
    out = std::make_unique<Battle>(std::move(mine), std::move(foes), static_cast<uint32_t>(rng()), false, false);
    out->autoReplacePlayer = false;
    return true;
}

Result finishWorldEncounter(GameState& g, const Battle& b, int entId, tu::Time now) {
    Result r;
    r.ok = true;
    for (const auto& c : b.caught) {
        const Result cr = addFriend(g, c.species, c.level);
        r.messages.insert(r.messages.end(), cr.messages.begin(), cr.messages.end());
        questEvent(g, QEvent::CreatureCaught, -1, 1);
    }
    if (!b.over() && b.caught.empty()) return r;   // fled: the creature stays where it is
    g.battlesPlayed++;
    const Entity* e = worldEntity(entId);
    const bool caught = !b.caught.empty();
    if (b.over() && b.winner != 0) { r.messages.push_back("You were beaten, but your friends are fine. The creature is still there."); return r; }
    if (b.over() || caught) {
        int lvl = 0, n = 0;
        for (const auto& f : b.sides[1].team) { lvl += f.level; ++n; }
        const int coins = std::max(1, (2 * n + (n ? lvl / n : 1) / 2));   // small on purpose: free exploration must not out-earn real tasks
        g.coins += coins;
        r.messages.push_back("Victory! +" + std::to_string(coins) + " coins.");
        if (e) {
            SpawnState& s = g.world.spawns[entId];
            s.readyAt = now.abs() + kCreatureRespawnMinutes;
            s.count++;
        }
        questEvent(g, QEvent::BattleWon, e ? worldMapOfEntity(entId) : -1, 1);
    }
    return r;
}

int worldMapOfEntity(int entId) { return entId / 100; }

}  // namespace gf

namespace gf {

// ---- the general store -------------------------------------------------------------------------

int itemBuyPrice(int id) { const int r = itemInfo(id).rarity; return r == 0 ? 120 : r == 1 ? 300 : 700; }
int itemSellPrice(int id) { return itemBuyPrice(id) / 3; }
int materialSellPrice(int m) { return m == MatOre ? 7 : 4; }

const std::vector<ShopOffer>& shopOffers() {
    static const std::vector<ShopOffer> o = {
        {0, 0, kCharmCost}, {1, 0, kEggCost},
        {2, ItVitalBerry, itemBuyPrice(ItVitalBerry)}, {2, ItGuardPlate, itemBuyPrice(ItGuardPlate)}, {2, ItSwiftFeather, itemBuyPrice(ItSwiftFeather)},
        {2, ItPowerBand, itemBuyPrice(ItPowerBand)}, {2, ItMindGem, itemBuyPrice(ItMindGem)}, {2, ItWardCharm, itemBuyPrice(ItWardCharm)}};
    return o;
}

std::string shopOfferName(const ShopOffer& o) { return o.kind == 0 ? "Catch Charm" : o.kind == 1 ? "Egg" : itemInfo(o.id).name; }

Result shopBuy(GameState& g, size_t idx) {
    Result r;
    const auto& offers = shopOffers();
    if (idx >= offers.size()) return r;
    const ShopOffer& o = offers[idx];
    if (g.coins < o.price) { r.messages.push_back("Not enough coins."); return r; }
    if (o.kind == 0) return buyCharm(g);
    if (o.kind == 1) return buyEgg(g);
    g.coins -= o.price;
    g.bag[static_cast<size_t>(o.id)]++;
    r.ok = true;
    r.messages.push_back(std::string("Bought ") + itemInfo(o.id).name + ".");
    return r;
}

Result shopSellItem(GameState& g, int itemId) {
    Result r;
    if (itemId < 0 || itemId >= ItCount || g.bag[static_cast<size_t>(itemId)] <= 0) { r.messages.push_back("You don't have that."); return r; }
    g.bag[static_cast<size_t>(itemId)]--;
    g.coins += itemSellPrice(itemId);
    r.ok = true;
    r.messages.push_back(std::string("Sold ") + itemInfo(itemId).name + " for " + std::to_string(itemSellPrice(itemId)) + " coins.");
    return r;
}

Result shopSellMaterial(GameState& g, int m) {
    Result r;
    if (m < 0 || m >= kMaterialCount || g.materials[static_cast<size_t>(m)] <= 0) { r.messages.push_back("Nothing to sell."); return r; }
    const int n = g.materials[static_cast<size_t>(m)];
    g.materials[static_cast<size_t>(m)] = 0;
    g.coins += n * materialSellPrice(m);
    r.ok = true;
    r.messages.push_back("Sold " + std::to_string(n) + " " + materialName(m) + " for " + std::to_string(n * materialSellPrice(m)) + " coins.");
    return r;
}

}  // namespace gf
