// The town and its economy: tiers, the general store, crafting, the market, the bank, the farm and the museum.
#include <algorithm>

#include "game.hpp"

namespace gf {

// ---- town tiers -------------------------------------------------------------------------------------

int townTier(const GameState& g) {
    int t = 1;
    if (g.world.townFund >= 150 && questStatus(g, 2) == QStatus::Claimed) t = 2;
    if (t == 2 && g.world.townFund >= 500 && g.dungeonsCleared >= 2) t = 3;
    return t;
}

std::string townTierGoal(const GameState& g) {
    const int t = townTier(g);
    if (t == 1) {
        std::string s = "Prosperous town: donate 150 coins to the town fund";
        s += " (" + std::to_string(g.world.townFund) + "/150)";
        s += questStatus(g, 2) == QStatus::Claimed ? "." : " and finish the quest 'Missing in the woods'.";
        return s;
    }
    if (t == 2) return "Regional hub: donate 500 coins in total (" + std::to_string(g.world.townFund) + "/500) and clear two dungeons (" + std::to_string(g.dungeonsCleared) + "/2).";
    return "";
}

Result townDonate(GameState& g, int coins) {
    Result r;
    if (coins <= 0 || g.coins < coins) { r.messages.push_back("Not enough coins."); return r; }
    const int before = townTier(g);
    g.coins -= coins;
    g.world.townFund += coins;
    g.world.reputation += coins / 10;
    r.ok = true;
    r.messages.push_back("Donated " + std::to_string(coins) + " coins to the town.");
    questEvent(g, QEvent::Donated, -1, coins);
    if (townTier(g) > before) r.messages.push_back("The town has grown! New buildings are open.");
    return r;
}

int reputationDiscountPct(const GameState& g) { return g.world.reputation >= 150 ? 10 : g.world.reputation >= 50 ? 5 : 0; }

// ---- general store ---------------------------------------------------------------------------------------

int itemBuyPrice(int id) { const int r = itemInfo(id).rarity; return r == 0 ? 120 : r == 1 ? 300 : 700; }
int itemSellPrice(int id) { return itemBuyPrice(id) / 3; }
int materialSellPrice(int m) { return m == MatOre ? 7 : m == MatFish ? 6 : 4; }

const std::vector<ShopOffer>& shopOffers() {
    static const std::vector<ShopOffer> o = {
        {0, 0, kCharmCost}, {1, 0, kEggCost},
        {2, ItVitalBerry, itemBuyPrice(ItVitalBerry)}, {2, ItGuardPlate, itemBuyPrice(ItGuardPlate)}, {2, ItSwiftFeather, itemBuyPrice(ItSwiftFeather)},
        {2, ItPowerBand, itemBuyPrice(ItPowerBand)}, {2, ItMindGem, itemBuyPrice(ItMindGem)}, {2, ItWardCharm, itemBuyPrice(ItWardCharm)}};
    return o;
}

std::string shopOfferName(const ShopOffer& o) { return o.kind == 0 ? "Catch Charm" : o.kind == 1 ? "Egg" : itemInfo(o.id).name; }
int shopPrice(const GameState& g, const ShopOffer& o) { return std::max(1, o.price * (100 - reputationDiscountPct(g)) / 100); }

static Result grant(GameState& g, const ShopOffer& o) {
    Result r;
    r.ok = true;
    if (o.kind == 0) { g.charms++; r.messages.push_back("Bought a Catch Charm."); }
    else if (o.kind == 1) { g.eggs.push_back(Egg{}); r.messages.push_back("Bought an Egg. It hatches after 5 completed tasks."); }
    else { g.bag[static_cast<size_t>(o.id)]++; r.messages.push_back(std::string("Bought ") + itemInfo(o.id).name + "."); }
    return r;
}

Result shopBuy(GameState& g, size_t idx) {
    Result r;
    const auto& offers = shopOffers();
    if (idx >= offers.size()) return r;
    const int price = shopPrice(g, offers[idx]);
    if (g.coins < price) { r.messages.push_back("Not enough coins."); return r; }
    g.coins -= price;
    return grant(g, offers[idx]);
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

// ---- crafting -----------------------------------------------------------------------------------------------------

const std::vector<Recipe>& recipes() {
    // Inputs are always worth more at the store than what the result sells for, so crafting is never a money machine.
    static const std::vector<Recipe> r = {
        {BSmith, ItPowerBand, 0, 3, 6, 0, 0},       {BSmith, ItGuardPlate, 0, 0, 6, 0, 0},      {BSmith, ItScopeLens, 6, 0, 12, 0, 0},
        {BSmith, ItShieldSeed, 0, 8, 10, 0, 0},     {BSmith, ItFocusSash, 0, 10, 20, 0, 150},   {BSmith, ItLifeOrb, 12, 0, 24, 0, 200},
        {BSmith, ItChampionBadge, 0, 14, 30, 6, 300},
        {BApothecary, -1, 4, 0, 0, 0, 0},           {BApothecary, ItVitalBerry, 11, 0, 0, 0, 0}, {BApothecary, ItWardCharm, 8, 0, 0, 3, 0},
        {BApothecary, ItMindGem, 7, 0, 3, 0, 0},    {BApothecary, ItSwiftFeather, 6, 3, 0, 2, 0}, {BApothecary, ItLeftovers, 14, 6, 0, 4, 0},
        {BApothecary, -2, 10, 0, 0, 3, 20}};
    return r;
}

std::string recipeName(const Recipe& r) { return r.output == -1 ? "Catch Charm" : r.output == -2 ? "Egg" : itemInfo(r.output).name; }

Result craft(GameState& g, size_t idx) {
    Result r;
    if (idx >= recipes().size()) return r;
    const Recipe& rc = recipes()[idx];
    const int need[kMaterialCount] = {rc.herb, rc.wood, rc.ore, rc.fish};
    for (int m = 0; m < kMaterialCount; ++m)
        if (g.materials[static_cast<size_t>(m)] < need[m]) { r.messages.push_back(std::string("Not enough ") + materialName(m) + "."); return r; }
    if (g.coins < rc.coins) { r.messages.push_back("Not enough coins."); return r; }
    for (int m = 0; m < kMaterialCount; ++m) g.materials[static_cast<size_t>(m)] -= need[m];
    g.coins -= rc.coins;
    if (rc.output == -1) g.charms++;
    else if (rc.output == -2) g.eggs.push_back(Egg{});
    else g.bag[static_cast<size_t>(rc.output)]++;
    r.ok = true;
    r.messages.push_back("Crafted " + recipeName(rc) + ".");
    questEvent(g, QEvent::ItemCrafted, rc.output, 1);
    return r;
}

// ---- market -------------------------------------------------------------------------------------------------------

static uint32_t dayHash(int day, uint32_t salt) {
    uint32_t h = static_cast<uint32_t>(day) * 2654435761u + salt * 40503u + 7u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
    return h;
}

std::vector<ShopOffer> marketStock(const GameState&, int day) {
    static const int pool[] = {ItPowerBand, ItMindGem, ItGuardPlate, ItWardCharm, ItSwiftFeather, ItVitalBerry, ItScopeLens, ItLeftovers, ItShieldSeed};
    std::vector<ShopOffer> out;
    std::vector<int> picked;
    for (uint32_t i = 0; out.size() < 4 && i < 40; ++i) {
        const int it = pool[dayHash(day, i) % (sizeof(pool) / sizeof(pool[0]))];
        if (std::find(picked.begin(), picked.end(), it) != picked.end()) continue;
        picked.push_back(it);
        out.push_back({2, it, itemBuyPrice(it) * 14 / 10});   // never cheaper than the general store
    }
    return out;
}

std::string marketRumour(int day) {
    static const char* r[] = {
        "A traveller swears alpha creatures hunt at the edges of every wild zone, and hit much harder than they look.",
        "They say a friend with a strong hitter can smash the loose rocks that hide small caches.",
        "Fishermen on Azure Coast report the best bites a little after rain.",
        "Some creatures only come out at night. Others only in the rain.",
        "A buried treasure map is worth the coins if you like digging.",
        "The farm out east grows herbs while you work. Funny how that happens.",
        "Not everyone makes it back from the Endless Tower, but those who do come home rich.",
        "The Elder always walks to the east side of the square in the evening."};
    return r[dayHash(day, 99) % (sizeof(r) / sizeof(r[0]))];
}

Result marketBuy(GameState& g, size_t idx, int day) {
    Result r;
    const auto stock = marketStock(g, day);
    if (idx >= stock.size()) return r;
    const int price = std::max(1, stock[idx].price * (100 - reputationDiscountPct(g)) / 100);
    if (g.coins < price) { r.messages.push_back("Not enough coins."); return r; }
    g.coins -= price;
    return grant(g, stock[idx]);
}

int treasureMapPrice() { return 80; }

Result buyTreasureMap(GameState& g, int mapId) {
    Result r;
    if (mapId < 1 || mapId >= kOutdoorMaps) return r;
    if (g.world.flags.count(100 + mapId)) { r.messages.push_back("You already have that map."); return r; }
    if (g.coins < treasureMapPrice()) { r.messages.push_back("Not enough coins."); return r; }
    g.coins -= treasureMapPrice();
    g.world.flags.insert(100 + mapId);
    r.ok = true;
    r.messages.push_back(std::string("Bought a treasure map for ") + worldMap(mapId).name + ". Something is buried there now marked on your journal.");
    return r;
}

// ---- bank ----------------------------------------------------------------------------------------------------------

void bankSettle(GameState& g, int day) {
    if (g.world.bank > 0 && g.world.bankDay > 0 && day > g.world.bankDay) {
        const int days = std::min(3, day - g.world.bankDay);
        g.world.bank += std::min(20 * days, g.world.bank * days / 100);
    }
    g.world.bankDay = day;
}

Result bankDeposit(GameState& g, int coins, int day) {
    Result r;
    if (coins <= 0 || g.coins < coins) { r.messages.push_back("Not enough coins."); return r; }
    bankSettle(g, day);
    g.coins -= coins;
    g.world.bank += coins;
    r.ok = true;
    r.messages.push_back("Deposited " + std::to_string(coins) + " coins.");
    return r;
}

Result bankWithdraw(GameState& g, int coins, int day) {
    Result r;
    bankSettle(g, day);
    if (coins <= 0 || g.world.bank < coins) { r.messages.push_back("You don't have that much in the bank."); return r; }
    g.world.bank -= coins;
    g.coins += coins;
    r.ok = true;
    r.messages.push_back("Withdrew " + std::to_string(coins) + " coins.");
    return r;
}

// ---- farm ----------------------------------------------------------------------------------------------------------

Result farmPlant(GameState& g, int plot, tu::Time now) {
    Result r;
    if (plot < 0 || plot >= kFarmPlots || g.world.farmReady[plot] != 0) { r.messages.push_back("That plot is busy."); return r; }
    if (g.materials[MatHerb] < 1) { r.messages.push_back("You need a herb to plant."); return r; }
    g.materials[MatHerb]--;
    g.world.farmReady[plot] = now.abs() + kFarmGrowMinutes;
    r.ok = true;
    r.messages.push_back("Planted. It will be ready in four hours; it grows while you work.");
    return r;
}

Result farmHarvest(GameState& g, int plot, tu::Time now) {
    Result r;
    if (plot < 0 || plot >= kFarmPlots || g.world.farmReady[plot] == 0) { r.messages.push_back("Nothing is planted there."); return r; }
    if (now.abs() < g.world.farmReady[plot]) { r.messages.push_back("It isn't ready yet."); return r; }
    g.world.farmReady[plot] = 0;
    g.materials[MatHerb] += 3;
    g.materials[MatWood] += 1;
    r.ok = true;
    r.messages.push_back("Harvested 3 Herb and 1 Timber.");
    questEvent(g, QEvent::ItemCollected, MatHerb, 3);
    questEvent(g, QEvent::ItemCollected, MatWood, 1);
    return r;
}

// ---- museum ---------------------------------------------------------------------------------------------------------

const std::vector<Milestone>& museumMilestones() {
    static const std::vector<Milestone> m = {
        {10, 30, 0, -1}, {25, 60, 0, ItVitalBerry}, {50, 120, 1, -1}, {75, 150, 0, ItScopeLens}, {100, 250, 1, ItFocusSash}, {125, 400, 0, ItLifeOrb}, {150, 1000, 2, ItChampionBadge}};
    return m;
}

Result museumClaim(GameState& g, size_t idx) {
    Result r;
    if (idx >= museumMilestones().size()) return r;
    const Milestone& m = museumMilestones()[idx];
    if (g.world.museumClaimed.count(static_cast<int>(idx))) { r.messages.push_back("Already claimed."); return r; }
    if (static_cast<int>(g.dexOwned.size()) < m.owned) { r.messages.push_back("Collect " + std::to_string(m.owned) + " friends first."); return r; }
    g.world.museumClaimed.insert(static_cast<int>(idx));   // recorded before paying
    g.coins += m.coins;
    for (int i = 0; i < m.eggs; ++i) g.eggs.push_back(Egg{});
    if (m.item >= 0) g.bag[static_cast<size_t>(m.item)]++;
    r.ok = true;
    r.messages.push_back("Collection reward for " + std::to_string(m.owned) + " friends claimed.");
    return r;
}

}  // namespace gf
