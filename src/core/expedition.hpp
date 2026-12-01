// Expeditions: a run through a graph of rooms (battle, puzzle, treasure, merchant, rest, boss). The procedural kind is built from a
// seed, so the same seed always gives the same layout; the story dungeon is a fixed, handcrafted graph. Pure data and rules.
#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace gf {

enum class RoomType : uint8_t { Entrance, Battle, Elite, Puzzle, Treasure, Merchant, Rest, Boss };
const char* roomTypeName(RoomType t);

struct Room {
    int id = 0;
    RoomType type = RoomType::Entrance;
    int layer = 0;
    std::vector<int> next;   // rooms you can move on to from here
};

struct ExpeditionState {
    bool active = false;
    bool story = false;                 // the handcrafted story dungeon instead of a seeded expedition
    uint32_t seed = 0;
    int current = 0;                    // room you are in
    std::set<int> visited;
    std::set<int> cleared;              // rooms whose challenge is done (fights won, puzzles answered, chests opened, ...)
    int coins = 0;                      // loot collected so far, paid out when the run ends
    std::vector<int> items;
    std::vector<int> hpPct;             // team health, per party slot (0 = fainted), carried between rooms
    bool rewardPaid = false;            // set before paying, so a reload can never pay twice
    bool bossDown = false;
};

struct Puzzle {
    std::string question;
    std::string answers[3];
    int correct = 0;
};

// The room graph for a seed. Always: one entrance, at least one route to the boss, and the boss is the last room.
std::vector<Room> buildExpeditionRooms(uint32_t seed, bool story);
Puzzle expeditionPuzzle(uint32_t seed, int roomId);

}  // namespace gf
