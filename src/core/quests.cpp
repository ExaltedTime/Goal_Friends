#include <algorithm>

#include "game.hpp"

namespace gf {

const std::vector<QuestDef>& allQuests() {
    static const std::vector<QuestDef> q = [] {
        std::vector<QuestDef> v;
        auto add = [&](int id, const char* name, const char* giver, const char* kind, const char* story, std::vector<int> pre, std::vector<Objective> obj,
                       int coins, int charms, int eggs, int item) {
            QuestDef d;
            d.id = id; d.name = name; d.giver = giver; d.kind = kind; d.story = story; d.prereq = std::move(pre); d.obj = std::move(obj);
            d.coins = coins; d.charms = charms; d.eggs = eggs; d.item = item;
            v.push_back(std::move(d));
        };
        add(1, "First steps", "Elder Moss", "Story", "Welcome to town! Friends have been going quiet in Whispering Woods, north of here. Take a look around, and mind the trees.", {},
            {{QEvent::LocationDiscovered, 1, 1, "Walk into Whispering Woods"}}, 30, 0, 0, -1);
        add(2, "Missing in the woods", "Elder Moss", "Story", "Something is unsettling the wild friends in the woods. Show them your team is nothing to fear.", {1},
            {{QEvent::BattleWon, 1, 3, "Win battles in Whispering Woods"}}, 40, 2, 0, -1);
        add(3, "Herbs for the Apothecary", "Guild clerk", "Side quest", "The apothecary is out of herbs. Moonherb and Sunpetal both do.", {},
            {{QEvent::ItemCollected, MatHerb, 5, "Gather herbs"}}, 45, 0, 0, -1);
        add(4, "Timber order", "Guild clerk", "Side quest", "The builders need fallen timber for the new fence.", {},
            {{QEvent::ItemCollected, MatWood, 4, "Gather timber"}}, 35, 0, 0, -1);
        add(5, "Into the Burrow", "Elder Moss", "Story", "The trouble seems to come from Mossy Burrow on the Golden Plains. Clear it out.", {2},
            {{QEvent::DungeonCleared, 0, 1, "Clear Mossy Burrow"}}, 60, 0, 0, ItPowerBand);
        add(6, "Plains patrol", "Guild clerk", "Guild contract", "Travellers on the plains want an escort. Keep the wild friends there in check.", {},
            {{QEvent::BattleWon, 2, 5, "Win battles on the Golden Plains"}}, 70, 0, 0, -1);
        add(7, "Make a friend", "Elder Moss", "Side quest", "A team grows by befriending wild ones. Use a Catch Charm in a wild battle.", {2},
            {{QEvent::CreatureCaught, -1, 1, "Befriend a wild friend"}}, 25, 1, 0, -1);
        add(8, "Steady hands", "Guild clerk", "Productivity", "Real work first, adventures after. Finish a few of your own tasks from the day. They count from the moment you accept.", {},
            {{QEvent::TaskCompleted, -1, 3, "Complete tasks"}}, 50, 0, 1, -1);
        add(9, "The Apprentice's Trial", "Guild clerk", "Hybrid", "A blacksmith wants ore, proof you can fight, and proof you can finish your own work. An optional challenge.", {3, 4},
            {{QEvent::ItemCollected, MatOre, 3, "Gather iron ore"}, {QEvent::BattleWon, 2, 2, "Win battles on the Golden Plains"}, {QEvent::TaskCompleted, -1, 2, "Complete tasks"}},
            90, 0, 0, ItLeftovers);
        add(10, "Fresh catch", "Guild clerk", "Side quest", "The market wants fish. Azure Coast is full of them.", {},
            {{QEvent::ItemCollected, MatFish, 4, "Catch fish"}}, 40, 0, 0, -1);
        add(11, "The smith's request", "Guild clerk", "Side quest", "The blacksmith wants to see your handiwork. Craft anything at the blacksmith or the apothecary.", {},
            {{QEvent::ItemCrafted, -1, 1, "Craft something"}}, 50, 0, 0, -1);
        add(12, "Over the mountain pass", "Elder Moss", "Story", "Beyond the plains lie the Frostpeak Mountains. Few have come back with stories. Go and see.", {5},
            {{QEvent::LocationDiscovered, 3, 1, "Reach Frostpeak Mountains"}}, 80, 1, 0, -1);
        add(13, "Alpha hunt", "Guild clerk", "Guild contract", "An alpha creature has been spooking travellers. They look just like the others, only much stronger. Beat one.", {},
            {{QEvent::AlphaDefeated, -1, 1, "Defeat an alpha creature"}}, 120, 0, 0, ItScopeLens);
        add(14, "Trainer trials", "Guild clerk", "Guild contract", "Prove your team against the trainers out in the wild.", {},
            {{QEvent::TrainerBeaten, -1, 2, "Beat trainers"}}, 90, 0, 1, -1);
        add(15, "Town builder", "Elder Moss", "Side quest", "A town grows when its people give to it. Donate to the town fund at the Guild.", {},
            {{QEvent::Donated, -1, 150, "Donate coins to the town"}}, 60, 0, 0, ItVitalBerry);
        add(16, "The ruins awaken", "Elder Moss", "Story", "The Sunken Archive under the Ancient Ruins holds what the old folk left behind. Clear it.", {12},
            {{QEvent::DungeonCleared, 100, 1, "Clear the Sunken Archive"}}, 200, 0, 0, ItChampionBadge);
        add(17, "Tournament day", "Guild clerk", "Guild contract", "The arena is open. Win a whole tournament.", {},
            {{QEvent::DungeonCleared, 200, 1, "Win an arena tournament"}}, 150, 0, 0, -1);
        add(18, "Expedition ready", "Guild clerk", "Guild contract", "Take the Wayfarer's Gate on the plains and bring back a finished expedition.", {},
            {{QEvent::ExpeditionCleared, 0, 1, "Finish an expedition"}}, 100, 0, 1, -1);
        return v;
    }();
    return q;
}

const QuestDef* questDef(int id) {
    for (const auto& q : allQuests()) if (q.id == id) return &q;
    return nullptr;
}

static QuestState* stateOf(GameState& g, int id) {
    for (auto& s : g.quests) if (s.id == id) return &s;
    return nullptr;
}
static const QuestState* stateOf(const GameState& g, int id) {
    for (const auto& s : g.quests) if (s.id == id) return &s;
    return nullptr;
}

QStatus questStatus(const GameState& g, int id) {
    const QuestDef* d = questDef(id);
    if (!d) return QStatus::Locked;
    if (const QuestState* s = stateOf(g, id)) {
        if (s->status == 4) return QStatus::Claimed;
        if (s->status == 3) return QStatus::Complete;
        if (s->status == 2) return QStatus::Accepted;
    }
    for (int p : d->prereq) if (questStatus(g, p) != QStatus::Claimed) return QStatus::Locked;
    return QStatus::Available;
}

int questProgress(const GameState& g, int id, size_t objective) {
    const QuestState* s = stateOf(g, id);
    return (s && objective < s->progress.size()) ? s->progress[objective] : 0;
}

Result acceptQuest(GameState& g, int id) {
    Result r;
    const QuestDef* d = questDef(id);
    if (!d || questStatus(g, id) != QStatus::Available) { r.messages.push_back("That quest isn't available."); return r; }
    QuestState s;
    s.id = id;
    s.status = 2;
    s.progress.assign(d->obj.size(), 0);
    g.quests.push_back(std::move(s));
    r.ok = true;
    r.messages.push_back("Quest accepted: " + d->name);
    return r;
}

Result claimQuest(GameState& g, int id) {
    Result r;
    const QuestDef* d = questDef(id);
    QuestState* s = stateOf(g, id);
    if (!d || !s || s->status != 3) { r.messages.push_back("Nothing to claim."); return r; }
    s->status = 4;   // marked first: a reward can only ever be paid once
    g.coins += d->coins;
    g.charms += d->charms;
    for (int i = 0; i < d->eggs; ++i) g.eggs.push_back(Egg{});
    if (d->item >= 0 && d->item < ItCount) g.bag[static_cast<size_t>(d->item)]++;
    std::string text = "Quest complete: " + d->name + ". +" + std::to_string(d->coins) + " coins";
    if (d->charms) text += ", " + std::to_string(d->charms) + " Catch Charm" + (d->charms > 1 ? "s" : "");
    if (d->eggs) text += ", an Egg";
    if (d->item >= 0) text += std::string(", ") + itemInfo(d->item).name;
    r.ok = true;
    r.messages.push_back(text + ".");
    return r;
}

void questEvent(GameState& g, QEvent ev, int key, int amount) {
    for (auto& s : g.quests) {
        if (s.status != 2) continue;
        const QuestDef* d = questDef(s.id);
        if (!d) continue;
        if (s.progress.size() < d->obj.size()) s.progress.resize(d->obj.size(), 0);
        bool all = true;
        for (size_t i = 0; i < d->obj.size(); ++i) {
            const Objective& o = d->obj[i];
            if (o.ev == ev && (o.key < 0 || o.key == key)) s.progress[i] = std::min(o.count, s.progress[i] + std::max(0, amount));
            if (s.progress[i] < o.count) all = false;
        }
        if (all) s.status = 3;
    }
}

}  // namespace gf
