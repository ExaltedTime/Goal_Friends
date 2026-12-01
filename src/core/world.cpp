#include <algorithm>
#include <deque>

#include "game.hpp"

namespace gf {

namespace {

struct Builder {
    MapDef m;
    uint32_t rng = 1;
    int count = 0;
    Builder(int id, const char* name, int w, int h, Tile base = Tile::Grass) {
        m.id = id; m.name = name; m.w = w; m.h = h;
        m.tiles.assign(static_cast<size_t>(w * h), base);
    }
    uint32_t next() { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
    void set(int x, int y, Tile t) { if (x >= 0 && y >= 0 && x < m.w && y < m.h) m.tiles[static_cast<size_t>(y * m.w + x)] = t; }
    Tile get(int x, int y) const { return m.at(x, y); }
    void fill(int x, int y, int w, int h, Tile t) { for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) set(x + i, y + j, t); }
    void border(Tile t = Tile::Tree) {
        for (int x = 0; x < m.w; ++x) { set(x, 0, t); set(x, m.h - 1, t); }
        for (int y = 0; y < m.h; ++y) { set(0, y, t); set(m.w - 1, y, t); }
    }
    Entity& add(EntKind k, int x, int y, const char* name, int a = 0, int b = 0, int c = 0) {
        Entity e;
        e.id = m.id * 100 + count++;
        e.kind = k; e.x = x; e.y = y; e.a = a; e.b = b; e.c = c; e.name = name;
        m.ents.push_back(e);
        return m.ents.back();
    }
    void scatter(Tile t, int percent, Tile onto) {
        for (int y = 1; y < m.h - 1; ++y)
            for (int x = 1; x < m.w - 1; ++x)
                if (get(x, y) == onto && static_cast<int>(next() % 100) < percent) set(x, y, t);
    }
    void clearAround(int x, int y, Tile to) {
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i)
                if (get(x + i, y + j) == Tile::Tree) set(x + i, y + j, to);
    }
    // Opens a 3x3 patch around every entity, then re-lays the portals as path so they are always reachable.
    void finish(Tile open) {
        for (const Entity& e : m.ents) clearAround(e.x, e.y, open);
        for (const Entity& e : m.ents) if (e.kind == EntKind::Portal) set(e.x, e.y, Tile::Path);
    }
    void portal(int x, int y, const char* name, int toMap, int tx, int ty, int gate = 0, int gateVal = 0, const char* gateText = "") {
        Entity& e = add(EntKind::Portal, x, y, name, toMap, tx, ty);
        e.gate = gate; e.gateVal = gateVal; e.gateText = gateText;
        set(x, y, Tile::Path);
    }
    // A chest walled in by trees and one smashable rock, so it can only be reached by a friend with Smash.
    void secretChest(int x, int y, int rdx, int rdy, int coins, int item, int charms, const char* name, Tile open) {
        for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) set(x + i, y + j, Tile::Tree);
        set(x, y, open);
        set(x + rdx, y + rdy, Tile::Rock);
        set(x + 2 * rdx, y + 2 * rdy, open);
        Entity& e = add(EntKind::Chest, x, y, name, coins, item, charms);
        e.reqAbility = FieldSmash;
    }
    void creatures(const int (*pts)[2], int n, const int* conds = nullptr) {
        for (int i = 0; i < n; ++i) { Entity& e = add(EntKind::Creature, pts[i][0], pts[i][1], "Wild friend", 0); e.cond = conds ? conds[i] : CondAny; }
    }
    void nodes(const int (*pts)[2], int n, const char* name, int mat) { for (int i = 0; i < n; ++i) add(EntKind::Node, pts[i][0], pts[i][1], name, mat); }
};

// building footprints in the town: x, y (top-left of the 5x3 block), door tile, the tile you step out onto
struct Lot { int b, x, y, dx, dy, ox, oy; const char* name; };
const Lot kLots[kBuildingCount] = {
    {BStore, 3, 4, 5, 7, 5, 8, "General store"},        {BCentre, 10, 4, 12, 7, 12, 8, "Creature centre"},
    {BTraining, 30, 4, 32, 7, 32, 8, "Training hall"},
    {BGuild, 23, 4, 25, 7, 25, 8, "Guild"},             {BHome, 3, 16, 5, 15, 5, 14, "Your home"},
    {BSmith, 10, 16, 12, 15, 12, 14, "Blacksmith"},     {BApothecary, 23, 16, 25, 15, 25, 14, "Apothecary"},
    {BMarket, 30, 16, 32, 15, 32, 14, "Market"},        {BLab, 3, 21, 5, 20, 5, 19, "Laboratory"},
    {BArena, 10, 21, 12, 20, 12, 19, "Arena"},          {BFarm, 23, 21, 25, 20, 25, 19, "Farm"},
    {BBank, 30, 21, 32, 20, 32, 19, "Bank"}};

std::vector<MapDef> buildMaps() {
    std::vector<MapDef> maps(static_cast<size_t>(kWorldMaps));

    // ---- 0: Home Town (38x26) ----------------------------------------------------
    {
        Builder b(0, "Home Town", 38, 26);
        b.rng = 11;
        b.m.habitat = 1; b.m.levelBonus = 0; b.m.nominalLevel = 5; b.m.spawnX = 18; b.m.spawnY = 12;
        b.scatter(Tile::Flower, 4, Tile::Grass);
        b.border();
        b.fill(1, 12, 36, 2, Tile::Path);
        b.fill(18, 1, 2, 24, Tile::Path);
        b.fill(2, 19, 34, 1, Tile::Path);
        for (const Lot& l : kLots) {
            b.fill(l.x, l.y, 5, 3, Tile::Wall);
            b.set(l.dx, l.dy, Tile::Path);
            if (l.y == 4) b.fill(l.dx, 7, 1, 5, Tile::Path);          // top row: the door faces the street from the north
            else if (l.y == 16) b.fill(l.dx, 14, 1, 2, Tile::Path);   // middle row: doors on the north side
            else b.fill(l.dx, 19, 1, 2, Tile::Path);                  // bottom row: doors reach the lower lane
            b.m.tierRects.push_back({l.x, l.y, 5, 3, buildingMinTier(l.b)});
        }
        for (int bi = 0; bi < kBuildingCount; ++bi) {
            const Lot* l = nullptr;
            for (const Lot& q : kLots) if (q.b == bi) l = &q;
            Entity& e = b.add(EntKind::Portal, l->dx, l->dy, l->name, interiorMap(bi), 6, 7);
            e.minTier = buildingMinTier(bi);
        }
        Entity& elder = b.add(EntKind::Npc, 16, 11, "Elder Moss", NpcElder);
        elder.altX = 21; elder.altY = 11;
        Entity& trav = b.add(EntKind::Npc, 34, 14, "Traveller", NpcTraveller);
        trav.minTier = 2;
        b.portal(18, 0, "To Whispering Woods", 1, 15, 20);
        b.portal(19, 0, "To Whispering Woods", 1, 14, 20);
        b.portal(37, 12, "To Golden Plains", 2, 1, 9);
        b.portal(37, 13, "To Golden Plains", 2, 1, 8);
        maps[0] = std::move(b.m);
    }

    // ---- 1: Whispering Woods (30x22) ---------------------------------------------
    {
        Builder b(1, "Whispering Woods", 30, 22);
        b.rng = 23;
        b.m.habitat = 2 | 4; b.m.levelBonus = 0; b.m.nominalLevel = 12; b.m.spawnX = 15; b.m.spawnY = 20;
        b.scatter(Tile::Tree, 16, Tile::Grass);
        b.scatter(Tile::Flower, 4, Tile::Grass);
        b.border();
        b.fill(15, 6, 1, 15, Tile::Path);
        b.fill(8, 6, 15, 1, Tile::Path);
        b.fill(1, 10, 15, 1, Tile::Path);                       // trail west to the coast
        b.fill(14, 21, 2, 1, Tile::Path);
        b.portal(15, 21, "To Home Town", 0, 18, 1);
        b.portal(14, 21, "To Home Town", 0, 19, 1);
        b.portal(0, 10, "To Azure Coast", 4, 30, 10, 2, 2, "The way to the coast opens once Elder Moss has your report on the woods (finish the quest 'Missing in the woods').");
        b.portal(0, 11, "To Azure Coast", 4, 30, 11, 2, 2, "The way to the coast opens once Elder Moss has your report on the woods (finish the quest 'Missing in the woods').");
        b.add(EntKind::Dungeon, 8, 5, "Mushroom Hollow", 1);
        b.add(EntKind::Dungeon, 22, 5, "Crystal Depths", 2);
        const int herbs[][2] = {{5, 12}, {24, 14}, {10, 16}, {20, 10}};
        const int woods[][2] = {{4, 18}, {26, 18}, {12, 10}};
        const int ores[][2] = {{27, 7}, {3, 7}};
        b.nodes(herbs, 4, "Moonherb", MatHerb); b.nodes(woods, 3, "Fallen timber", MatWood); b.nodes(ores, 2, "Iron vein", MatOre);
        b.add(EntKind::Chest, 28, 2, "Old chest", 45, -1, 1);
        b.add(EntKind::Chest, 2, 20, "Hollow log", 25, ItVitalBerry, 0);
        Entity& dig = b.add(EntKind::Chest, 27, 14, "Buried treasure", 90, ItScopeLens, 0); dig.reqFlag = 101;
        const int spawns[][2] = {{7, 10}, {12, 13}, {18, 14}, {22, 9}, {9, 17}, {23, 18}, {15, 3}, {5, 15}};
        const int conds[8] = {CondAny, CondAny, CondAny, CondDay, CondAny, CondNight, CondNight, CondRain};
        b.creatures(spawns, 8, conds);
        Entity& alpha = b.add(EntKind::Creature, 26, 12, "Alpha creature", 0, 0, 1); (void)alpha;
        b.add(EntKind::Trainer, 12, 16, "Ranger Pip", 0);
        b.finish(Tile::Grass);
        b.secretChest(3, 3, 1, 0, 55, ItShieldSeed, 0, "Hidden hollow", Tile::Grass);
        maps[1] = std::move(b.m);
    }

    // ---- 2: Golden Plains (34x20) ---------------------------------------------------
    {
        Builder b(2, "Golden Plains", 34, 20);
        b.rng = 37;
        b.m.habitat = 1 | 8; b.m.levelBonus = 1; b.m.nominalLevel = 9; b.m.spawnX = 1; b.m.spawnY = 9;
        b.scatter(Tile::Tree, 5, Tile::Grass);
        b.scatter(Tile::Flower, 9, Tile::Grass);
        b.fill(24, 12, 7, 5, Tile::Water);
        b.border();
        b.fill(1, 8, 32, 2, Tile::Path);
        b.portal(0, 9, "To Home Town", 0, 36, 12);
        b.portal(0, 8, "To Home Town", 0, 36, 13);
        b.portal(33, 8, "To Frostpeak Mountains", 3, 1, 8, 1, 1, "Mountain trails are dangerous. Clear a dungeon first (Mossy Burrow, here on the plains, is a good start).");
        b.portal(33, 9, "To Frostpeak Mountains", 3, 1, 9, 1, 1, "Mountain trails are dangerous. Clear a dungeon first (Mossy Burrow, here on the plains, is a good start).");
        b.add(EntKind::Npc, 3, 7, "Ranger Wren", NpcRanger);
        b.add(EntKind::Dungeon, 10, 4, "Mossy Burrow", 0);
        b.add(EntKind::Gate, 14, 12, "Wayfarer's Gate", GateExpedition);
        const int herbs[][2] = {{6, 12}, {14, 6}, {20, 14}};
        const int woods[][2] = {{8, 15}, {22, 3}};
        const int ores[][2] = {{12, 17}, {30, 3}};
        b.nodes(herbs, 3, "Sunpetal", MatHerb); b.nodes(woods, 2, "Fallen timber", MatWood); b.nodes(ores, 2, "Iron vein", MatOre);
        b.add(EntKind::Chest, 32, 2, "Wayside chest", 60, ItGuardPlate, 1);
        b.add(EntKind::Chest, 2, 17, "Buried box", 30, -1, 2);
        Entity& dig = b.add(EntKind::Chest, 5, 5, "Buried treasure", 100, ItMindGem, 0); dig.reqFlag = 102;
        Entity& island = b.add(EntKind::Chest, 27, 14, "Island chest", 80, ItSwiftFeather, 1); island.reqAbility = FieldSwim;
        const int spawns[][2] = {{6, 14}, {12, 12}, {18, 6}, {20, 11}, {26, 8}, {9, 4}, {28, 5}, {14, 16}};
        const int conds[8] = {CondAny, CondAny, CondAny, CondDay, CondAny, CondNight, CondNight, CondRain};
        b.creatures(spawns, 8, conds);
        b.add(EntKind::Creature, 31, 18, "Alpha creature", 0, 0, 1);
        b.add(EntKind::Trainer, 22, 5, "Rancher Dale", 0);
        b.finish(Tile::Grass);
        b.set(27, 14, Tile::Sand);            // a sandbar in the lake, reached by a ford
        b.fill(24, 14, 3, 1, Tile::Ford);
        b.set(23, 14, Tile::Grass);
        maps[2] = std::move(b.m);
    }

    // ---- 3: Frostpeak Mountains (30x24) ----------------------------------------------
    {
        Builder b(3, "Frostpeak Mountains", 30, 24, Tile::Snow);
        b.rng = 41;
        b.m.habitat = 16 | 4; b.m.levelBonus = 3; b.m.nominalLevel = 18; b.m.spawnX = 1; b.m.spawnY = 8;
        b.scatter(Tile::Tree, 13, Tile::Snow);
        b.border();
        b.fill(1, 8, 28, 2, Tile::Path);
        b.fill(14, 1, 2, 14, Tile::Path);
        b.portal(0, 8, "To Golden Plains", 2, 32, 8);
        b.portal(0, 9, "To Golden Plains", 2, 32, 9);
        b.portal(14, 0, "To Ancient Ruins", 5, 14, 20, 1, 3, "The ruins are sealed. Prove yourself first: clear three dungeons.");
        b.portal(15, 0, "To Ancient Ruins", 5, 15, 20, 1, 3, "The ruins are sealed. Prove yourself first: clear three dungeons.");
        b.add(EntKind::Dungeon, 8, 6, "Frostbound Spire", 4);
        b.add(EntKind::Gate, 22, 6, "Endless Tower", GateEndless);
        const int herbs[][2] = {{6, 14}, {24, 18}};
        const int woods[][2] = {{4, 20}, {26, 12}};
        const int ores[][2] = {{9, 12}, {20, 16}, {25, 21}, {5, 17}, {18, 20}};
        b.nodes(herbs, 2, "Frostbloom", MatHerb); b.nodes(woods, 2, "Pine timber", MatWood); b.nodes(ores, 5, "Rich iron vein", MatOre);
        b.add(EntKind::Chest, 28, 2, "Frozen chest", 80, ItPowerBand, 1);
        b.add(EntKind::Chest, 2, 22, "Snowdrift cache", 50, -1, 2);
        Entity& dig = b.add(EntKind::Chest, 24, 14, "Buried treasure", 130, ItWardCharm, 0); dig.reqFlag = 103;
        const int spawns[][2] = {{6, 11}, {11, 14}, {20, 12}, {8, 19}, {24, 20}, {16, 17}, {26, 6}};
        const int conds[7] = {CondAny, CondAny, CondDay, CondAny, CondNight, CondNight, CondRain};
        b.creatures(spawns, 7, conds);
        b.add(EntKind::Creature, 21, 22, "Alpha creature", 0, 0, 1);
        b.add(EntKind::Trainer, 12, 12, "Climber Ilse", 0);
        b.finish(Tile::Snow);
        b.secretChest(27, 20, -1, 0, 110, ItLifeOrb, 0, "Rock-fall vault", Tile::Snow);
        maps[3] = std::move(b.m);
    }

    // ---- 4: Azure Coast (32x20) ------------------------------------------------------------
    {
        Builder b(4, "Azure Coast", 32, 20, Tile::Sand);
        b.rng = 53;
        b.m.habitat = 8 | 2; b.m.levelBonus = 2; b.m.nominalLevel = 15; b.m.spawnX = 30; b.m.spawnY = 10;
        b.scatter(Tile::Tree, 4, Tile::Sand);
        b.scatter(Tile::Flower, 3, Tile::Sand);
        b.fill(1, 13, 30, 6, Tile::Water);
        b.border();
        b.fill(1, 10, 30, 2, Tile::Path);
        b.portal(31, 10, "To Whispering Woods", 1, 1, 10);
        b.portal(31, 11, "To Whispering Woods", 1, 1, 11);
        b.add(EntKind::Dungeon, 8, 5, "Sunken Grotto", 3);
        const int herbs[][2] = {{4, 6}, {22, 5}};
        const int woods[][2] = {{12, 4}, {27, 7}};
        const int ores[][2] = {{16, 6}};
        b.nodes(herbs, 2, "Sea thrift", MatHerb); b.nodes(woods, 2, "Driftwood", MatWood); b.nodes(ores, 1, "Shoreline ore", MatOre);
        const int fish[][2] = {{6, 12}, {11, 12}, {24, 12}, {28, 12}};
        for (auto& p : fish) b.add(EntKind::Fish, p[0], p[1], "Fishing spot");
        b.add(EntKind::Chest, 2, 3, "Washed-up chest", 70, -1, 1);
        Entity& dig = b.add(EntKind::Chest, 28, 3, "Buried treasure", 120, ItSwiftFeather, 0); dig.reqFlag = 104;
        Entity& island = b.add(EntKind::Chest, 20, 15, "Sandbar chest", 95, ItChampionBadge, 0); island.reqAbility = FieldSwim;
        const int spawns[][2] = {{6, 8}, {13, 8}, {19, 8}, {25, 7}, {10, 4}, {22, 8}};
        const int conds[6] = {CondAny, CondAny, CondDay, CondRain, CondNight, CondRain};
        b.creatures(spawns, 6, conds);
        b.add(EntKind::Creature, 26, 4, "Alpha creature", 0, 0, 1);
        b.add(EntKind::Trainer, 15, 5, "Sailor Moe", 0);
        b.finish(Tile::Sand);
        b.set(20, 15, Tile::Sand);
        b.fill(17, 13, 1, 3, Tile::Ford);
        b.fill(18, 15, 2, 1, Tile::Ford);
        b.set(17, 12, Tile::Path);
        maps[4] = std::move(b.m);
    }

    // ---- 5: Ancient Ruins (28x22) ----------------------------------------------------------
    {
        Builder b(5, "Ancient Ruins", 28, 22, Tile::Stone);
        b.rng = 67;
        b.m.habitat = 32 | 4; b.m.levelBonus = 5; b.m.nominalLevel = 25; b.m.spawnX = 14; b.m.spawnY = 20;
        b.scatter(Tile::Tree, 9, Tile::Stone);
        b.border();
        b.fill(14, 4, 2, 17, Tile::Path);
        b.fill(5, 9, 18, 1, Tile::Path);
        b.portal(14, 21, "To Frostpeak Mountains", 3, 14, 1);
        b.portal(15, 21, "To Frostpeak Mountains", 3, 15, 1);
        b.add(EntKind::Gate, 14, 3, "Sunken Archive", GateStory);
        b.add(EntKind::Dungeon, 6, 8, "Ember Vault", 5);
        const int herbs[][2] = {{4, 16}, {22, 16}};
        const int woods[][2] = {{8, 14}};
        const int ores[][2] = {{20, 6}, {5, 5}, {23, 12}};
        b.nodes(herbs, 2, "Ruin moss", MatHerb); b.nodes(woods, 1, "Old beam", MatWood); b.nodes(ores, 3, "Ancient ore", MatOre);
        b.add(EntKind::Chest, 3, 19, "Forgotten chest", 110, ItFocusSash, 1);
        Entity& dig = b.add(EntKind::Chest, 12, 17, "Buried treasure", 160, ItLeftovers, 0); dig.reqFlag = 105;
        const int spawns[][2] = {{8, 12}, {19, 12}, {10, 6}, {22, 9}, {7, 18}, {20, 18}};
        const int conds[6] = {CondAny, CondAny, CondNight, CondNight, CondDay, CondRain};
        b.creatures(spawns, 6, conds);
        b.add(EntKind::Creature, 24, 4, "Alpha creature", 0, 0, 1);
        b.add(EntKind::Trainer, 11, 12, "Archivist Orla", 0);
        b.add(EntKind::Trainer, 18, 16, "Warden Brant", 0);
        b.finish(Tile::Stone);
        b.secretChest(24, 17, 0, -1, 140, ItChampionBadge, 2, "Sealed crypt", Tile::Stone);
        maps[5] = std::move(b.m);
    }

    // ---- interiors: one small room per building ------------------------------------------------
    for (int bi = 0; bi < kBuildingCount; ++bi) {
        const Lot* l = nullptr;
        for (const Lot& q : kLots) if (q.b == bi) l = &q;
        Builder b(interiorMap(bi), l->name, 12, 9, Tile::Floor);
        b.m.interior = true; b.m.building = bi; b.m.spawnX = 6; b.m.spawnY = 7;
        b.border(Tile::Wall);
        b.set(5, 4, Tile::Wall); b.set(7, 4, Tile::Wall);           // a counter with a gap in the middle
        b.set(2, 2, Tile::Wall); b.set(9, 2, Tile::Wall);
        b.add(EntKind::Npc, 6, 3, l->name, NpcClerk, bi);
        b.portal(6, 8, "Out to the street", 0, l->ox, l->oy);
        b.set(6, 8, Tile::Floor);
        b.m.nominalLevel = 5;
        maps[static_cast<size_t>(interiorMap(bi))] = std::move(b.m);
    }
    for (int i = 0; i < kWorldMaps; ++i) maps[static_cast<size_t>(i)].id = i;
    return maps;
}

const std::vector<MapDef>& maps() {
    static const std::vector<MapDef> m = buildMaps();
    return m;
}

bool blocksMovement(const Entity& e) { return e.kind != EntKind::Portal; }

}  // namespace

const char* buildingName(int b) {
    static const char* n[kBuildingCount] = {"General store", "Creature centre", "Training hall", "Guild", "Your home", "Blacksmith", "Apothecary", "Market", "Laboratory", "Arena", "Farm", "Bank"};
    return n[std::clamp(b, 0, kBuildingCount - 1)];
}
int buildingMinTier(int b) { return b <= BHome ? 1 : b <= BMarket ? 2 : 3; }

const MapDef& worldMap(int id) { return maps().at(static_cast<size_t>(std::clamp(id, 0, kWorldMaps - 1))); }

const Entity* worldEntity(int id) {
    for (const auto& m : maps())
        for (const auto& e : m.ents)
            if (e.id == id) return &e;
    return nullptr;
}

const char* materialName(int m) { return m == MatHerb ? "Herb" : m == MatWood ? "Timber" : m == MatOre ? "Iron ore" : "Fish"; }

// ---- time of day and weather -------------------------------------------------------------------

bool worldIsNight(int minuteOfDay) { return minuteOfDay >= 21 * 60 || minuteOfDay < 6 * 60; }
int worldWeather(int day) {   // 0 clear, 1 rain, 2 fog: the same all day, and the same for everyone on a given day
    uint32_t h = static_cast<uint32_t>(day) * 2654435761u + 977u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    const int v = static_cast<int>(h % 10);
    return v < 6 ? 0 : v < 9 ? 1 : 2;
}

// ---- field abilities ----------------------------------------------------------------------------

bool partyCan(const GameState& g, int ability) {
    for (int id : g.party) {
        const Friend* f = findFriend(g, id);
        if (!f) continue;
        const Ab a = species(f->species).ability;
        if (ability == FieldSmash && (a == Ab::HeavyHitter || a == Ab::BrawnPower || a == Ab::Reckless || a == Ab::Guts)) return true;
        if (ability == FieldSwim && (a == Ab::Slippery || a == Ab::DewSkin || a == Ab::Regenerator || a == Ab::WoundHeal)) return true;
    }
    return false;
}

// ---- tiles and things, as they are right now -------------------------------------------------------

Tile worldTile(const GameState& g, int map, int x, int y) {
    const MapDef& m = worldMap(map);
    Tile t = m.at(x, y);
    for (const TierRect& r : m.tierRects)
        if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h && townTier(g) < r.minTier) return Tile::Grass;   // a building lot that is not built yet
    if (t == Tile::Rock && g.world.rocksBroken.count(map * 10000 + y * 100 + x)) return Tile::Path;
    return t;
}

bool worldEntityActive(const GameState& g, const Entity& e, long long nowAbs) {
    if (townTier(g) < e.minTier) return false;
    if (e.reqFlag && !g.world.flags.count(e.reqFlag)) return false;
    if (e.kind == EntKind::Creature || e.kind == EntKind::Trainer) {
        const int minute = static_cast<int>(((nowAbs % 1440) + 1440) % 1440), day = static_cast<int>(nowAbs / 1440);
        if (e.kind == EntKind::Trainer) return !g.world.trainersBeaten.count(e.id);
        const auto it = g.world.spawns.find(e.id);
        if (it != g.world.spawns.end() && nowAbs < it->second.readyAt) return false;
        if (e.cond == CondNight && !worldIsNight(minute)) return false;
        if (e.cond == CondDay && worldIsNight(minute)) return false;
        if (e.cond == CondRain && worldWeather(day) != 1) return false;
    }
    return true;
}

void worldEntityPos(const Entity& e, int minuteOfDay, int& x, int& y) {
    x = e.x; y = e.y;
    if (e.altX >= 0 && (minuteOfDay >= 19 * 60 || minuteOfDay < 7 * 60)) { x = e.altX; y = e.altY; }   // evening and night spot
}

const Entity* worldEntityAt(const GameState& g, int map, int x, int y, long long nowAbs) {
    const int minute = static_cast<int>(((nowAbs % 1440) + 1440) % 1440);
    for (const auto& e : worldMap(map).ents) {
        int ex, ey;
        worldEntityPos(e, minute, ex, ey);
        if (ex == x && ey == y && worldEntityActive(g, e, nowAbs)) return &e;
    }
    return nullptr;
}

bool worldWalkable(const GameState& g, int map, int x, int y, long long nowAbs) {
    const MapDef& m = worldMap(map);
    if (x < 0 || y < 0 || x >= m.w || y >= m.h) return false;
    const Tile t = worldTile(g, map, x, y);
    if (tileBlocks(t)) return false;
    if (t == Tile::Rock) return false;                       // it has to be smashed first
    if (t == Tile::Ford && !partyCan(g, FieldSwim)) return false;
    if (const Entity* e = worldEntityAt(g, map, x, y, nowAbs)) return !blocksMovement(*e);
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
    if (!out.empty()) out.erase(out.begin());
    return out;
}

// ---- moving between maps ----------------------------------------------------------------------------

std::string portalBlockedReason(const GameState& g, const Entity& e) {
    if (e.kind != EntKind::Portal || e.gate == 0) return "";
    if (e.gate == 1 && g.dungeonsCleared < e.gateVal) return e.gateText;
    if (e.gate == 2 && questStatus(g, e.gateVal) != QStatus::Claimed) return e.gateText;
    return "";
}

void worldPlace(GameState& g, int map, int x, int y, tu::Time now) {
    map = std::clamp(map, 0, kWorldMaps - 1);
    const MapDef& m = worldMap(map);
    if (!worldWalkable(g, map, x, y, now.abs())) { x = m.spawnX; y = m.spawnY; }
    const bool firstVisit = g.world.visited.insert(map).second;
    g.world.map = map;
    g.world.x = x;
    g.world.y = y;
    if (firstVisit && map < kOutdoorMaps) questEvent(g, QEvent::LocationDiscovered, map, 1);
}

bool worldBreakRock(GameState& g, int map, int x, int y) {
    if (worldMap(map).at(x, y) != Tile::Rock || g.world.rocksBroken.count(map * 10000 + y * 100 + x)) return false;
    if (!partyCan(g, FieldSmash)) return false;
    g.world.rocksBroken.insert(map * 10000 + y * 100 + x);
    return true;
}

// ---- wild creatures ----------------------------------------------------------------------------------------

static const MapDef* mapOfEntity(int entId) {
    for (const auto& m : maps()) for (const auto& x : m.ents) if (x.id == entId) return &m;
    return nullptr;
}
int worldMapOfEntity(int entId) { return entId / 100; }

int worldCreatureSpecies(const GameState& g, int entId) {
    const Entity* e = worldEntity(entId);
    const MapDef* md = mapOfEntity(entId);
    if (!e || e->kind != EntKind::Creature || !md) return -1;
    const bool alpha = e->c == 1;
    std::vector<int> pool = creaturePool(md->nominalLevel + (alpha ? 10 : 0), alpha, alpha, md->habitat);
    if (pool.empty()) pool = creaturePool(md->nominalLevel, false, false, md->habitat);
    if (pool.empty()) return -1;
    const auto it = g.world.spawns.find(entId);
    const int count = it == g.world.spawns.end() ? 0 : it->second.count;
    uint32_t h = static_cast<uint32_t>(entId) * 2654435761u + static_cast<uint32_t>(count) * 40503u + 12345u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return pool[h % pool.size()];
}

bool worldCreatureHere(const GameState& g, int entId, long long nowAbs) {
    const Entity* e = worldEntity(entId);
    return e && e->kind == EntKind::Creature && worldEntityActive(g, *e, nowAbs);
}

bool worldNodeReady(const GameState& g, int entId, long long nowAbs) {
    const auto it = g.world.nodeReady.find(entId);
    return it == g.world.nodeReady.end() || nowAbs >= it->second;
}

Result worldGather(GameState& g, int entId, tu::Time now) {
    Result r;
    const Entity* e = worldEntity(entId);
    if (!e || (e->kind != EntKind::Node && e->kind != EntKind::Fish)) return r;
    if (!worldNodeReady(g, entId, now.abs())) { r.messages.push_back(e->kind == EntKind::Fish ? "The fish are not biting yet. Try again in a few minutes." : "Nothing left here for now. It will grow back."); return r; }
    const int amount = 1 + static_cast<int>((static_cast<uint32_t>(entId) * 2654435761u + static_cast<uint32_t>(now.abs())) % 2);
    const int mat = e->kind == EntKind::Fish ? static_cast<int>(MatFish) : std::clamp(e->a, 0, kMaterialCount - 1);
    g.materials[static_cast<size_t>(mat)] += amount;
    g.world.nodeReady[entId] = now.abs() + (e->kind == EntKind::Fish ? kFishRespawnMinutes : kNodeRespawnMinutes);
    r.ok = true;
    r.messages.push_back(std::string(e->kind == EntKind::Fish ? "Caught " : "Gathered ") + std::to_string(amount) + " " + materialName(mat) + ".");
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

// ---- encounters -------------------------------------------------------------------------------------------------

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

static std::mt19937 entityRng(GameState& g, int entId) {
    std::mt19937 rng(static_cast<uint32_t>(g.rngSeed ^ static_cast<uint32_t>(entId * 7919)));
    g.rngSeed = rng();
    return rng;
}

bool startWorldEncounter(GameState& g, int entId, tu::Time now, std::unique_ptr<Battle>& out, std::string& why) {
    const Entity* e = worldEntity(entId);
    if (!e || e->kind != EntKind::Creature || !worldCreatureHere(g, entId, now.abs())) { why = "There is nothing to fight here."; return false; }
    int avg = 1;
    std::vector<Fighter> mine = partyFighters(g, now, avg);
    if (mine.empty()) { why = "You need at least one friend first."; return false; }
    const MapDef* md = mapOfEntity(entId);
    const int sp = worldCreatureSpecies(g, entId);
    if (sp < 0 || !md) { why = "Nothing is there."; return false; }
    auto rng = entityRng(g, entId);
    const bool alpha = e->c == 1;
    const int level = std::clamp(avg + md->levelBonus + (alpha ? 4 : -1) + static_cast<int>(rng() % 3), 1, kMaxLevel);
    std::vector<Fighter> foes;
    foes.push_back(makeFighter(sp, level));
    g.dexSeen.insert(sp);
    if (!alpha && mine.size() >= 3) {   // bigger teams meet a second creature that was nearby
        std::vector<int> pool = creaturePool(md->nominalLevel, false, false, md->habitat);
        if (!pool.empty()) { const int s2 = pool[rng() % pool.size()]; foes.push_back(makeFighter(s2, std::max(1, level - 1))); g.dexSeen.insert(s2); }
    }
    out = std::make_unique<Battle>(std::move(mine), std::move(foes), static_cast<uint32_t>(rng()), !alpha, alpha);   // an alpha cannot be charmed and fights smart
    out->autoReplacePlayer = false;
    out->areaId = std::clamp(md->id == 1 ? 1 : 0, 0, kAreaCount - 1);
    return true;
}

bool startTrainerBattle(GameState& g, int entId, tu::Time now, std::unique_ptr<Battle>& out, std::string& why) {
    const Entity* e = worldEntity(entId);
    if (!e || e->kind != EntKind::Trainer || !worldEntityActive(g, *e, now.abs())) { why = "They have nothing more to prove."; return false; }
    int avg = 1;
    std::vector<Fighter> mine = partyFighters(g, now, avg);
    if (mine.empty()) { why = "You need at least one friend first."; return false; }
    const MapDef* md = mapOfEntity(entId);
    auto rng = entityRng(g, entId);
    std::vector<int> pool = creaturePool(md->nominalLevel, false, false, md->habitat);
    if (pool.empty()) { why = "Nobody wants to battle right now."; return false; }
    std::vector<Fighter> foes;
    const size_t n = std::clamp<size_t>(mine.size(), 2, 4);
    for (size_t i = 0; i < n; ++i) foes.push_back(makeFighter(pool[rng() % pool.size()], std::clamp(avg + md->levelBonus, 1, kMaxLevel)));
    for (const auto& f : foes) g.dexSeen.insert(f.speciesId);
    out = std::make_unique<Battle>(std::move(mine), std::move(foes), static_cast<uint32_t>(rng()), false, false);
    out->autoReplacePlayer = false;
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
    const Entity* e = worldEntity(entId);
    const bool isTrainer = e && e->kind == EntKind::Trainer, alpha = e && e->kind == EntKind::Creature && e->c == 1;
    for (const auto& c : b.caught) {
        const Result cr = addFriend(g, c.species, c.level);
        r.messages.insert(r.messages.end(), cr.messages.begin(), cr.messages.end());
        questEvent(g, QEvent::CreatureCaught, -1, 1);
    }
    if (!b.over() && b.caught.empty()) return r;   // fled: nothing changes
    g.battlesPlayed++;
    const bool caught = !b.caught.empty();
    if (b.over() && b.winner != 0) { r.messages.push_back("You were beaten, but your friends are fine."); return r; }
    if (!(b.over() || caught)) return r;
    int lvl = 0, n = 0;
    for (const auto& f : b.sides[1].team) { lvl += f.level; ++n; }
    int coins = std::max(1, (2 * n + (n ? lvl / n : 1) / 2));   // small on purpose: free exploration must not out-earn real tasks
    if (isTrainer) coins = 25 + (n ? lvl / n : 1);
    if (alpha) coins *= 4;
    g.coins += coins;
    r.messages.push_back("Victory! +" + std::to_string(coins) + " coins.");
    if (e && e->kind == EntKind::Creature) {
        SpawnState& s = g.world.spawns[entId];
        s.readyAt = now.abs() + (alpha ? kAlphaRespawnMinutes : kCreatureRespawnMinutes);
        s.count++;
        if (alpha) {
            const int item = ItScopeLens + static_cast<int>(static_cast<uint32_t>(entId + s.count) % 3);   // a rare item
            g.bag[static_cast<size_t>(item)]++;
            g.world.reputation += 5;
            r.messages.push_back(std::string("The alpha dropped a ") + itemInfo(item).name + ".");
            questEvent(g, QEvent::AlphaDefeated, worldMapOfEntity(entId), 1);
        }
    }
    if (isTrainer) {
        g.world.trainersBeaten.insert(entId);
        g.world.reputation += 8;
        r.messages.push_back(e->name + " is impressed. (+8 reputation)");
        questEvent(g, QEvent::TrainerBeaten, worldMapOfEntity(entId), 1);
    }
    questEvent(g, QEvent::BattleWon, e ? worldMapOfEntity(entId) : -1, 1);
    return r;
}

}  // namespace gf
