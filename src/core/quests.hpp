// Quests: data-driven objectives that listen to what happens in the game (tasks, battles, captures, dungeons, gathering, places).
#pragma once
#include <string>
#include <vector>

namespace gf {

enum class QEvent { TaskCompleted, BattleWon, CreatureCaught, DungeonCleared, ItemCollected, LocationDiscovered, ItemCrafted, Donated, TrainerBeaten, AlphaDefeated, ExpeditionCleared };

struct Objective {
    QEvent ev = QEvent::TaskCompleted;
    int key = -1;        // -1 matches any event of that type; otherwise it must match (map id, dungeon id, material ...)
    int count = 1;
    std::string text;
};

struct QuestDef {
    int id = 0;
    std::string name, giver, kind, story;
    std::vector<int> prereq;      // quests that must be claimed first
    std::vector<Objective> obj;
    int coins = 0, charms = 0, eggs = 0, item = -1;   // rewards
};

// Lifecycle: Locked (prerequisites missing) -> Available -> Accepted -> Complete (objectives done) -> Claimed.
enum class QStatus { Locked, Available, Accepted, Complete, Claimed };

struct QuestState {
    int id = 0;
    int status = 0;                 // 2 accepted, 3 complete, 4 claimed (QStatus as int); anything else is not stored
    std::vector<int> progress;      // per objective
};

const std::vector<QuestDef>& allQuests();
const QuestDef* questDef(int id);

}  // namespace gf
