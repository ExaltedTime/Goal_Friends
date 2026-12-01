// Game state and rules: tasks, recurrence, rewards, streaks, reminders, eggs, shop, battles setup, saving.
// Pure logic with an injected clock, so everything here is unit-testable on any OS.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "battle.hpp"
#include "data.hpp"
#include "items.hpp"
#include "json.hpp"
#include "planner.hpp"
#include "quests.hpp"
#include "world.hpp"
#include "timeutil.hpp"

namespace gf {

enum class Effort { S, M, L, XL };
int baseXp(Effort e);
int energyFor(Effort e);
int coinsFor(Effort e);
const char* effortName(Effort e);

enum class RecType { Once, Daily, Weekdays, EveryN, Weekly, Monthly };
enum class Window { Any, Morning, Afternoon, Evening };

struct Recurrence {
    RecType type = RecType::Once;
    int weekdayMask = 0;  // bit 0 = Sunday ... bit 6 = Saturday (Weekdays)
    int n = 1;            // EveryN
    int weekday = 1;      // Weekly (0 = Sunday)
    int monthday = 1;     // Monthly (0 = last day of month)
    int anchorDay = 0;    // EveryN counts from here
};

struct Task {
    int id = 0;
    std::string title;
    Effort effort = Effort::M;
    Recurrence rec;
    std::string category;
    int assignedTo = -1;   // friend id, or -1 for the party lead
    int targetMinute = -1; // minute of day, or -1
    Window window = Window::Any;
    bool remind = true;
    bool paused = false;
    bool archived = false; // finished one-off or deleted
    int streak = 0;
    int createdDay = 0;
    int dueDay = 0;        // Once
    std::vector<std::string> tags;   // free-form labels (lowercase, no duplicates); see normalizeTag
};

struct DueWindow { int start, end, graceEnd; };  // minute of day
DueWindow dueWindow(const Task& t);
bool occursOn(const Task& t, int day);

struct Completion { int taskId = 0; int day = 0; int minute = 0; bool late = false; };

struct Friend { int id = 0; int species = 0; int level = 1; int xp = 0; int item = -1; };
struct Egg { int progress = 0; int needed = 5; };

struct ReminderState { int taskId = 0; int day = 0; int stage = 0; long long snoozeUntil = 0; bool dismissed = false; };

struct Settings {
    bool confirmDone = true;
    bool calmWorld = false;       // overworld: no weather particles, bobbing or shimmer
    bool largeWorld = false;      // overworld: bigger tiles (3x sprites)
    bool notifications = false;   // reminder notifications (Windows balloons, in-app toasts and the nag bubble); off by default
    int quietStart = 22 * 60;
    int quietEnd = 8 * 60;
};

struct GameState {
    int version = 1;
    std::vector<Task> tasks;
    std::vector<Completion> completions;
    std::vector<Friend> friends;
    std::vector<int> party;  // friend ids, max 6; party[0] is the lead
    std::vector<Egg> eggs;
    int energy = 0, coins = 0, charms = 0;
    int globalStreak = 0, lastActiveDay = -1000000;
    bool everActive = false;
    int nextTaskId = 1, nextFriendId = 1;
    std::set<int> dexOwned, dexSeen;
    bool started = false;  // starter chosen
    int lastSweepDay = -1000000;
    int totalTasksDone = 0;
    int bossesWon = 0, battlesWon = 0, battlesPlayed = 0;
    int lastArea = 0;
    int lastDungeon = 0;
    WorldState world;
    std::vector<QuestState> quests;
    std::array<int, kMaterialCount> materials{};   // gathered herbs, timber and ore
    Planner planner;
    int dungeonsCleared = 0;
    std::array<int, ItCount> bag{};  // owned, unequipped items by id
    std::vector<ReminderState> reminders;
    Settings settings;
    uint32_t rngSeed = 12345;
};

// Occurrence of a task on a given day.
struct Occurrence {
    int taskId = 0;
    int day = 0;
    bool done = false;
    bool late = false;
    bool missed = false;  // finished window and grace without being done (recurring only)
    bool overdue = false; // one-off whose due day has passed
    DueWindow win{0, 1439, 1439};
};

std::vector<Occurrence> occurrencesOn(const GameState& g, int day, int nowMinute);
const Task* findTask(const GameState& g, int id);
Task* findTask(GameState& g, int id);
Friend* findFriend(GameState& g, int id);
const Friend* findFriend(const GameState& g, int id);

// ---- Actions ----
struct Result {
    bool ok = false;
    std::vector<std::string> messages;
};

Result chooseStarter(GameState& g, int speciesId, tu::Time now);
int addTask(GameState& g, Task t, tu::Time now);
void removeTask(GameState& g, int taskId);
Result completeTask(GameState& g, int taskId, tu::Time now);
// Run once at launch and whenever the day rolls over: ends streaks of missed recurring tasks, updates sleepy.
void sweep(GameState& g, tu::Time now);
bool isSleepy(const GameState& g, int today);
Result addXp(GameState& g, int friendId, int xp);
int streakBonusPct(const Task& t, const GameState& g);

// ---- Shop and eggs ----
constexpr int kEggCost = 40;
constexpr int kCharmCost = 20;
Result buyEgg(GameState& g);
Result buyCharm(GameState& g);
Result addFriend(GameState& g, int speciesId, int level);  // duplicates become coins
Result setPartyMember(GameState& g, int friendId, bool inParty);
int leadFriendId(const GameState& g);

// ---- Reminders ----
struct ReminderMsg { int taskId; std::string text; };
std::vector<ReminderMsg> pollReminders(GameState& g, tu::Time now);
void snoozeReminder(GameState& g, int taskId, int day, tu::Time now, int minutes);
void dismissReminder(GameState& g, int taskId, int day);
bool inQuietHours(const Settings& s, int minute);

// ---- Battles ----
enum class BattleMode { Wild, Duel, Boss };
int energyCost(BattleMode m);
bool bossUnlocked(const GameState& g);
bool areaUnlocked(const GameState& g, int areaId);
// Returns false (with a message) if the player can't afford it or has no friends. Spends the Energy.
bool startBattle(GameState& g, BattleMode mode, int areaId, tu::Time now, std::unique_ptr<Battle>& out, std::string& why);
// Apply rewards after a finished battle. Caught friends in `b.caught` are added too.
Result finishBattle(GameState& g, const Battle& b, BattleMode mode);
bool useCharm(GameState& g, Battle& b, int foeSlot);
double catchChance(const Fighter& foe);

// ---- Items ----
// Equip an item from the bag onto a friend (itemId -1 = take it off). The previous item goes back into the bag.
Result equipItem(GameState& g, int friendId, int itemId);

// ---- Dungeons ----
// A dungeon is a run of floors fought back to back with the same party; HP carries over (with a little recovery between
// floors), and every floor can drop loot. The last floor is a guardian.
struct DungeonDef {
    int id;
    const char* name;
    const char* desc;
    int area;        // habitat of the foes
    int floors;
    int levelBonus;
    int unlockWins;  // battles won needed
    int energy;
};
constexpr int kDungeonCount = 6;
const DungeonDef& dungeon(int id);
bool dungeonUnlocked(const GameState& g, int id);

struct DungeonRun {
    bool active = false;
    int kind = 0;                // 0 a dungeon, 1 the Endless Tower, 2 an arena tournament
    int dungeon = 0;
    int floor = 1;               // current floor, 1-based
    int coins = 0;               // loot collected so far (paid out when the run ends)
    std::vector<int> items;
    int eggs = 0;
    std::vector<Fighter> team;   // carried between floors
};

bool startDungeon(GameState& g, int id, tu::Time now, DungeonRun& run, std::unique_ptr<Battle>& out, std::string& why);
// The Endless Tower (kind 1) and the arena tournament (kind 2) reuse the same floor-by-floor run: HP carries over, loot is paid when it ends.
bool startSpecialRun(GameState& g, int kind, tu::Time now, DungeonRun& run, std::unique_ptr<Battle>& out, std::string& why);
std::string runName(const DungeonRun& run);
int runFloors(const DungeonRun& run);   // 0 = endless
// Call when a floor battle is over. Won: rolls loot into the run, and either builds the next floor (returned in `next`)
// or ends the run. Lost: ends the run. Messages describe what happened. `run.active` tells whether the run goes on.
Result dungeonFloorOver(GameState& g, DungeonRun& run, const Battle& b, std::unique_ptr<Battle>& next);
// Pay out collected loot (called by dungeonFloorOver when the run ends; exposed for leaving early).
Result dungeonCollect(GameState& g, DungeonRun& run, bool cleared);

// ---- Tags ----
// Tags are short free-form labels on tasks and planner blocks. They are stored lowercase without the leading '#'.
std::string normalizeTag(const std::string& raw);                 // "" if nothing usable is left
bool addTag(std::vector<std::string>& tags, const std::string& raw);   // false if empty, duplicate or the list is full (8)
void removeTag(std::vector<std::string>& tags, const std::string& tag);
// Pulls "#word" tokens out of a title ("Buy milk #errands") and returns them; the title is left without them.
std::vector<std::string> extractTags(std::string& title);
std::vector<std::string> allTags(const GameState& g);             // every tag in use on tasks and blocks, sorted

// ---- Planner ----
// Items are real tasks: adding one creates a task, ticking one completes it (completeTask), so it pays the usual rewards.
enum class ItemState { Open, Done, Gone };
Block* findBlock(GameState& g, int id);
const Block* findBlock(const GameState& g, int id);
int plannerAddBlock(GameState& g, BlockKind kind, float x, float y, int parent = -1);   // kind is kept only for old saves; the UI no longer shows it
bool plannerRemoveBlock(GameState& g, int id);   // also removes nested blocks and their arrows; the tasks stay in the task list
bool plannerIsDescendant(const GameState& g, int id, int ancestor);   // true when id is ancestor itself or inside it
bool plannerSetParent(GameState& g, int id, int newParent, float x, float y);   // newParent -1 = top level; refuses cycles
void plannerRaise(GameState& g, int id);
int plannerAddItem(GameState& g, int blockId, const std::string& title, Effort effort, tu::Time now);   // returns the task id, or -1; "#tag" words in the title become tags
void plannerRemoveItem(GameState& g, int blockId, int taskId, int day);
ItemState plannerItemState(const GameState& g, int taskId, int day);
bool plannerAddLink(GameState& g, int from, int to);
void plannerRemoveLink(GameState& g, int from, int to);
void plannerPrune(GameState& g, int day);   // drops items whose task no longer exists

// ---- Overworld ----
std::vector<int> creaturePool(int level, bool rares, bool finalsOnly, int habitatMask);   // species a wild zone can show at a level
bool worldIsNight(int minuteOfDay);
int worldWeather(int day);                                            // 0 clear, 1 rain, 2 fog
bool partyCan(const GameState& g, int fieldAbility);                  // a friend in the party has the Smash / Swim field ability
Tile worldTile(const GameState& g, int map, int x, int y);            // the tile as it is now (unbuilt lots, smashed rocks)
bool worldEntityActive(const GameState& g, const Entity& e, long long nowAbs);
void worldEntityPos(const Entity& e, int minuteOfDay, int& x, int& y);
const Entity* worldEntityAt(const GameState& g, int map, int x, int y, long long nowAbs);
bool worldWalkable(const GameState& g, int map, int x, int y, long long nowAbs);
std::vector<std::pair<int, int>> worldPath(const GameState& g, int map, int sx, int sy, int tx, int ty, long long nowAbs);
std::string portalBlockedReason(const GameState& g, const Entity& e);   // "" when the way is open, otherwise a clear explanation
void worldPlace(GameState& g, int map, int x, int y, tu::Time now);   // moves you; a bad position falls back to the spawn point
bool worldBreakRock(GameState& g, int map, int x, int y);
int worldMapOfEntity(int entId);
int worldCreatureSpecies(const GameState& g, int entId);              // -1 if not a creature spawn point
bool worldCreatureHere(const GameState& g, int entId, long long nowAbs);
bool worldNodeReady(const GameState& g, int entId, long long nowAbs);
Result worldGather(GameState& g, int entId, tu::Time now);            // nodes and fishing spots
Result worldOpenChest(GameState& g, int entId);
// Fights in the world cost no Energy and pay a few coins (no battle-win credit, so dungeons stay gated by real progress).
bool startWorldEncounter(GameState& g, int entId, tu::Time now, std::unique_ptr<Battle>& out, std::string& why);   // wild creature or alpha
bool startTrainerBattle(GameState& g, int entId, tu::Time now, std::unique_ptr<Battle>& out, std::string& why);
Result finishWorldEncounter(GameState& g, const Battle& b, int entId, tu::Time now);
bool startTrainingBattle(GameState& g, tu::Time now, std::unique_ptr<Battle>& out, std::string& why);   // free, no rewards

// ---- Town: tiers, shops, crafting, bank, farm, museum, market ----
int townTier(const GameState& g);                                     // 1 settlement, 2 prosperous town, 3 regional hub
std::string townTierGoal(const GameState& g);                         // what is still needed for the next tier, or ""
Result townDonate(GameState& g, int coins);
int reputationDiscountPct(const GameState& g);                        // 0, 5 or 10
struct ShopOffer { int kind; int id; int price; };                    // kind: 0 Catch Charm, 1 Egg, 2 held item
const std::vector<ShopOffer>& shopOffers();
std::string shopOfferName(const ShopOffer& o);
int shopPrice(const GameState& g, const ShopOffer& o);                // includes the reputation discount
int itemBuyPrice(int itemId);
int itemSellPrice(int itemId);
int materialSellPrice(int material);
Result shopBuy(GameState& g, size_t offerIndex);
Result shopSellItem(GameState& g, int itemId);
Result shopSellMaterial(GameState& g, int material);                 // sells everything you have of it
struct Recipe { int building; int output; /* item id, or -1 charm, -2 egg */ int herb, wood, ore, fish, coins; };
const std::vector<Recipe>& recipes();
std::string recipeName(const Recipe& r);
Result craft(GameState& g, size_t recipeIndex);
std::vector<ShopOffer> marketStock(const GameState& g, int day);      // rotates daily, the same for everyone and stable across reloads
std::string marketRumour(int day);
Result marketBuy(GameState& g, size_t index, int day);
int treasureMapPrice();
Result buyTreasureMap(GameState& g, int mapId);                       // reveals that region's buried treasure
Result bankDeposit(GameState& g, int coins, int day);
Result bankWithdraw(GameState& g, int coins, int day);
void bankSettle(GameState& g, int day);                               // pays 1% a day (at most 20 a day, for at most 3 days)
Result farmPlant(GameState& g, int plot, tu::Time now);
Result farmHarvest(GameState& g, int plot, tu::Time now);
struct Milestone { int owned; int coins; int eggs; int item; };
const std::vector<Milestone>& museumMilestones();
Result museumClaim(GameState& g, size_t index);

// ---- Expeditions and the other runs ----
Result expeditionStart(GameState& g, bool story, tu::Time now);       // spends Energy, builds the room graph
const std::vector<Room>& expeditionRooms(const GameState& g);         // the current run's rooms
bool expeditionCanMove(const GameState& g, int room);
Result expeditionMove(GameState& g, int room);
bool expeditionNeedsFight(const GameState& g);                        // the current room has a fight that is not done yet
bool expeditionStartFight(GameState& g, tu::Time now, std::unique_ptr<Battle>& out, std::string& why);
Result expeditionFightOver(GameState& g, const Battle& b);            // call when the fight is over (win, defeat or flee)
Puzzle expeditionCurrentPuzzle(const GameState& g);
Result expeditionAnswer(GameState& g, int answer);
Result expeditionTreasure(GameState& g);
std::vector<ShopOffer> expeditionMerchant(const GameState& g);
Result expeditionBuy(GameState& g, size_t index);
Result expeditionRest(GameState& g);
Result expeditionLeave(GameState& g);                                 // voluntary exit: keep items, half the coins, no completion reward
Result expeditionFinish(GameState& g);                                // after the boss: pays everything once

// ---- Quests ----
QStatus questStatus(const GameState& g, int id);
int questProgress(const GameState& g, int id, size_t objective);
Result acceptQuest(GameState& g, int id);
Result claimQuest(GameState& g, int id);
void questEvent(GameState& g, QEvent ev, int key, int amount = 1);

// ---- Save / load ----
json::Value toJson(const GameState& g);
bool fromJson(const json::Value& v, GameState& g);
bool saveToFile(const GameState& g, const std::string& path);
bool loadFromFile(const std::string& path, GameState& g);

}  // namespace gf
