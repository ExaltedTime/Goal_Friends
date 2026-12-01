// The overworld: hand-built tile maps (six regions and a room for every building), the things standing on them, and the state that has
// to persist (where you are, what you found, how the town is doing). Pure data and rules, no drawing, so it is unit tested.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "expedition.hpp"

namespace gf {

enum class Tile : uint8_t { Grass, Path, Tree, Water, Wall, Flower, Floor, Rock, Ford, Snow, Sand, Stone };
// Trees, water and walls always block. Rock (smashable) and Ford (swimmable) block unless a friend in your party has the field ability.
inline bool tileBlocks(Tile t) { return t == Tile::Tree || t == Tile::Water || t == Tile::Wall; }

enum class EntKind : uint8_t { Npc, Portal, Dungeon, Node, Creature, Chest, Trainer, Fish, Gate };
enum Building { BStore, BCentre, BTraining, BGuild, BHome, BSmith, BApothecary, BMarket, BLab, BArena, BFarm, BBank, kBuildingCount };
enum NpcRole { NpcElder, NpcRanger, NpcClerk, NpcTraveller };       // clerk: b = Building
enum GateKind { GateExpedition, GateEndless, GateStory };
enum Material { MatHerb, MatWood, MatOre, MatFish, kMaterialCount };
enum Condition { CondAny, CondNight, CondDay, CondRain };           // when a wild creature shows up
enum FieldAbility { FieldSmash = 1, FieldSwim = 2 };

constexpr int kOutdoorMaps = 6;                                      // Home Town, Whispering Woods, Golden Plains, Frostpeak, Azure Coast, Ancient Ruins
constexpr int kWorldMaps = kOutdoorMaps + kBuildingCount;            // building interiors follow the regions
constexpr int interiorMap(int building) { return kOutdoorMaps + building; }

// What a, b and c mean depends on the kind:
//   Npc: a = NpcRole, b = Building (clerks)   Portal: a = target map, b/c = arrival tile   Dungeon: a = dungeon id
//   Node: a = Material   Fish: fishing spot   Chest: a = coins, b = held item (or -1), c = Catch Charms
//   Creature: c = 1 for an alpha   Trainer: a = team size bonus   Gate: a = GateKind
struct Entity {
    int id = 0;   // unique across all maps (map * 100 + n); also the key in the saved state
    EntKind kind = EntKind::Npc;
    int x = 0, y = 0;
    int a = 0, b = 0, c = 0;
    std::string name;
    int minTier = 1;                 // town tier needed before this exists (buildings that are still being built)
    int cond = CondAny;              // creatures: time of day / weather
    int altX = -1, altY = -1;        // NPCs: where they stand in the evening and at night
    int reqFlag = 0;                 // a world flag that must be set (treasure maps)
    int reqAbility = 0;              // FieldAbility needed to reach it (documentation for tests and hints)
    int gate = 0;                    // portals: 1 = dungeons cleared >= gateVal, 2 = quest gateVal claimed, 3 = a region visited
    int gateVal = 0;
    std::string gateText;
};

struct TierRect { int x, y, w, h, minTier; };

struct MapDef {
    int id = 0;
    std::string name;
    int w = 0, h = 0;
    std::vector<Tile> tiles;       // w * h, row by row
    std::vector<Entity> ents;
    std::vector<TierRect> tierRects;   // areas that are only built once the town reaches a tier
    int habitat = 1;               // habitat mask used to pick wild creatures (see Species::habitats)
    int levelBonus = 0;            // wild creatures are about this much above your party's average level
    int nominalLevel = 10;         // decides which evolution stage a spawn point shows
    int spawnX = 1, spawnY = 1;    // where a new game (or a damaged position) puts you
    int building = -1;             // interiors: which building
    bool interior = false;
    Tile at(int x, int y) const { return (x < 0 || y < 0 || x >= w || y >= h) ? Tile::Tree : tiles[static_cast<size_t>(y * w + x)]; }
};

const MapDef& worldMap(int id);
const Entity* worldEntity(int id);  // by entity id, nullptr if none
const char* materialName(int m);
const char* buildingName(int b);
int buildingMinTier(int b);

constexpr int kCreatureRespawnMinutes = 20;
constexpr int kAlphaRespawnMinutes = 24 * 60;
constexpr int kNodeRespawnMinutes = 30;
constexpr int kFishRespawnMinutes = 10;
constexpr int kFarmGrowMinutes = 4 * 60;
constexpr int kFarmPlots = 3;

struct SpawnState { long long readyAt = 0; int count = 0; };   // a creature is present when now >= readyAt

struct WorldState {
    int map = 0, x = -1, y = -1;               // -1 = not placed yet (start at the map's spawn)
    std::set<int> visited;                     // maps seen so far
    std::set<int> chests;                      // opened chest entity ids
    std::map<int, long long> nodeReady;        // gathering node / fishing spot id -> absolute minute it can be used again
    std::map<int, SpawnState> spawns;          // creature spawn point id -> state
    std::set<int> flags;                       // treasure maps and story flags
    std::set<int> trainersBeaten;
    std::set<int> rocksBroken;                 // map * 10000 + y * 100 + x
    std::set<int> museumClaimed;               // collection milestones claimed
    int townFund = 0;                          // coins donated to the town
    int reputation = 0;
    int bestEndless = 0;
    long long farmReady[kFarmPlots] = {0, 0, 0};   // 0 = empty plot, otherwise the absolute minute the crop is ready
    int bank = 0, bankDay = 0;                 // deposited coins, and the day interest was last paid
    int expeditionCounter = 0;                 // makes every seeded expedition different, but reproducibly
    ExpeditionState expedition;
};

}  // namespace gf
