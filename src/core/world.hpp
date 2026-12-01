// The overworld: small hand-built tile maps (a town and two wild zones), the things standing on them (doors, signs, NPCs,
// dungeon entrances, gathering nodes, chests, wild creatures, portals) and the state that has to persist (where you are,
// what you found). Pure data and rules, no drawing, so it is unit tested.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gf {

enum class Tile : uint8_t { Grass, Path, Tree, Water, Wall, Flower };
inline bool tileBlocks(Tile t) { return t == Tile::Tree || t == Tile::Water || t == Tile::Wall; }

enum class EntKind : uint8_t { Npc, Door, Portal, Dungeon, Node, Creature, Chest };
enum Building { BStore, BCentre, BTraining, BGuild, BHome };
enum NpcRole { NpcElder, NpcRanger };
enum Material { MatHerb, MatWood, MatOre, kMaterialCount };

// What a, b and c mean depends on the kind:
//   Npc: a = NpcRole      Door: a = Building      Portal: a = target map, b/c = arrival tile
//   Dungeon: a = dungeon id   Node: a = Material   Chest: a = coins, b = held item (or -1), c = Catch Charms
//   Creature: a spawn point (the species is picked from the zone's pool, see worldCreatureSpecies)
struct Entity {
    int id = 0;   // unique across all maps (map * 100 + n); also the key in the saved state
    EntKind kind = EntKind::Npc;
    int x = 0, y = 0;
    int a = 0, b = 0, c = 0;
    std::string name;
};

struct MapDef {
    int id = 0;
    std::string name;
    int w = 0, h = 0;
    std::vector<Tile> tiles;       // w * h, row by row
    std::vector<Entity> ents;
    int habitat = 1;               // habitat mask used to pick wild creatures (see Species::habitats)
    int levelBonus = 0;            // wild creatures are about this much above your party's average level
    int nominalLevel = 10;         // decides which evolution stage a spawn point shows
    int spawnX = 1, spawnY = 1;    // where a new game (or a damaged position) puts you
    Tile at(int x, int y) const { return (x < 0 || y < 0 || x >= w || y >= h) ? Tile::Tree : tiles[static_cast<size_t>(y * w + x)]; }
};

constexpr int kWorldMaps = 3;       // Home Town, Whispering Woods, Golden Plains
const MapDef& worldMap(int id);
const Entity* worldEntity(int id);  // by entity id, nullptr if none
const Entity* entityAt(int map, int x, int y);
const char* materialName(int m);

constexpr int kCreatureRespawnMinutes = 20;
constexpr int kNodeRespawnMinutes = 30;

struct SpawnState { long long readyAt = 0; int count = 0; };   // a creature is present when now >= readyAt

struct WorldState {
    int map = 0, x = -1, y = -1;               // -1 = not placed yet (start at the map's spawn)
    std::set<int> visited;                     // maps seen so far
    std::set<int> chests;                      // opened chest entity ids
    std::map<int, long long> nodeReady;        // gathering node id -> absolute minute it can be gathered again
    std::map<int, SpawnState> spawns;          // creature spawn point id -> state
};

}  // namespace gf
