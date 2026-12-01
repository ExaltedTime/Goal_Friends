// Immediate-mode UI for the desktop strip: world, panels and the battle screen.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "game.hpp"
#include "gfx.hpp"
#include "textedit.hpp"

namespace ui {

struct Input {
    float mx = -1, my = -1;  // logical coordinates, -1 when the mouse is outside the window
    bool down = false, pressed = false;
    float wheel = 0;
    std::wstring typed;
    std::wstring paste;
    bool backspace = false, enter = false, escape = false;
    // editing keys (one frame each) and the modifiers held when they were pressed
    bool left = false, right = false, home = false, endKey = false, del = false;
    bool selectAll = false, copy = false, cut = false, undo = false;
    bool ctrl = false, shift = false;
    // overworld controls: movement keys are held state, interact (E / Space) and journal (J) are one-frame presses
    bool kUp = false, kDown = false, kLeft = false, kRight = false;
    bool interact = false, journal = false;
    // Clears everything that happens once per frame; the mouse position and button state stay.
    void endFrame() {
        pressed = false; wheel = 0; typed.clear(); paste.clear();
        backspace = enter = escape = left = right = home = endKey = del = selectAll = copy = cut = undo = interact = journal = false;
    }
};

enum class Tab { None, Start, Tasks, Friends, Dex, Shop, Battle, Guide };

// A friend walking on the strip. Position is in ground cells (one cell = one sprite pixel) and moves in whole-cell steps
// locked to the frame, so the motion is perfectly even instead of jittering between 2 and 6 pixel jumps.
struct Walker {
    int friendId = 0;
    int cx = 60;            // horizontal centre, in cells
    int dir = 1;            // +1 right, -1 left
    bool fast = false;      // fast walkers step every frame, slow ones every other frame
    bool phase = false;
    bool init = false;
    float walkT = 3, pause = 0;
    float cps = 10;        // walking speed in cells per second (each friend has its own)
    float vel = 0;         // current walking speed in cells per second (eased)
    float stepAcc = 0;     // fractional cells carried between frames
    float animT = 0;       // this friend's own animation clock (never shared with the others)
    float animRate = 4;    // walk-cycle frames per second
    float idleT = 0, idleRate = 1.5f;
    float moveT = 0;       // how long since the last step (so a stopped friend settles into its idle pose)
    float hop = 0, hopV = 0;
    unsigned rng = 1;
};

class Ui {
public:
    explicit Ui(gf::GameState& g);

    // One frame: handle input, advance animation, draw. W/H are logical pixels.
    void frame(gfx::Gfx& gx, float W, float H, Input& in, double dt, long long nowMs, tu::Time now);

    float desiredHeight() const;
    bool panelOpen() const { return tab_ != Tab::None; }
    bool wantsKeyboard() const { return tab_ != Tab::None; }
    bool takeDirty() { const bool d = dirty_; dirty_ = false; return d; }
    std::vector<std::string> takeBalloons();
    void toast(const std::string& s);
    void balloon(const std::string& s) { balloons_.push_back(s); }
    void openTab(Tab t) { tab_ = t; }
    // Called by the host when new reminders fire so the strip can nag too.
    void reminderFired() { nagSeconds_ = 20; }
    // True while something on screen is moving (friends walking, toasts, battle effects); lets the host pick a frame rate.
    bool animating() const { return animating_; }
    // True during battle replays, floating numbers and toasts: things that need smoother frames than walking friends.
    bool effectsActive() const { return playing_ || !floats_.empty() || !toasts_.empty(); }
    // Keeps the clock current while the window is hidden.
    void backgroundTick(long long nowMs, tu::Time now);
    // The planner lives in its own window: the host draws it with framePlanner() and opens it when this returns true.
    void framePlanner(gfx::Gfx& gx, float W, float H, Input& in, double dt, long long nowMs, tu::Time now);
    bool takePlannerRequest() { const bool w = plannerWanted_; plannerWanted_ = false; return w; }
    bool plannerAnimating() const { return advAnimating_; }   // the adventure window wants steady frames (overworld view)
    bool takeWindowSizeRequest(float& w, float& h) { if (advNeedW_ <= 0) return false; w = advNeedW_; h = advNeedH_; advNeedW_ = advNeedH_ = 0; return true; }

    static constexpr float kStrip = 150.f;
    static constexpr float kPanelH = 520.f;

private:
    struct Toast { std::string text; float life; };
    struct Rect { float x, y, w, h; };

    // widgets
    bool hover(float x, float y, float w, float h) const;
    bool button(float x, float y, float w, float h, const std::string& label, gfx::Color col, bool enabled = true, float fs = 13, bool modal = false);
    bool textField(int id, float x, float y, float w, float h, std::string& s, const std::string& placeholder);
    bool checkbox(float x, float y, const std::string& label, bool value, bool& changed);
    void card(float x, float y, float w, float h, gfx::Color c = {0.13f, 0.16f, 0.23f, 1.f});
    void bar(float x, float y, float w, float h, double frac, gfx::Color c);

    // screens
    void drawWorld(float dt);
    void drawPanel();
    void drawStart(const Rect& b);
    void drawTasks(const Rect& b);
    void drawFriends(const Rect& b);
    void drawDex(const Rect& b);
    void drawShop(const Rect& b);
    void drawTabIcon(Tab t, float x, float y, float cell, gfx::Color body, gfx::Color accent);
    void drawBattle(const Rect& b);
    void drawDungeonSelect(const Rect& b, float lw);
    void beginDungeon();
    void initBattleUi();
    void drawGuide(const Rect& b);
    void drawPlanner(const Rect& b);
    // overworld (second view of the adventure window)
    void drawOverworld(const Rect& b);
    void drawWorldDialog(const Rect& b);
    void drawQuestRows(const Rect& b, const char* giver, bool journal = false);
    int idleFrameFor(int k) const { return (static_cast<int>(animT_ * 0.8f + static_cast<float>(k) * 1.7f) % 7 == 6) ? 1 : 0; }
    void worldInteract(int entId);
    void worldFight(int entId);
    void worldStartTraining();
    void worldEnterDungeon(int dungeonId);
    void worldStartSpecial(int kind);
    void worldExpeditionFight();
    void drawExpedition(const Rect& dlg);
    struct PlSize { float w, h; };
    struct PlRect { float x, y, w, h, zoneY; };
    PlSize plSize(int id);
    float plChip(const std::string& tag, float x, float y, bool active, bool* clicked, bool withX = false);
    void plColorPopup(const Rect& canvas);
    void plTagPopup(const Rect& canvas);
    bool plSubtreeMatches(int id) const;
    void plPlace(int id, float ax, float ay);
    void plDraw(int id, const Rect& canvas);
    void drawGround(float gy, float gh);
    void paintGround(float gy, float gh);
    void refreshDue();

    // task helpers
    void submitTaskForm();
    void completeNow(int taskId);
    std::string scheduleText(const gf::Task& t) const;
    std::string timeText(const gf::Task& t) const;

    // battle helpers
    void beginBattle(gf::BattleMode m);
    void battleAdvance();
    void battleResolve();
    void battleFinish(bool ran);
    void fighterCard(float x, float y, float w, float h, int side, int slot, bool highlight, bool targetable, bool* clicked);
    void battleAfterTurn();
    void stepPlayback();
    void spawnEffects(const gf::Snapshot& before, const gf::Snapshot& after, gf::Ref actor);
    const gf::Fighter* shownFighter(int side, int slot, int* teamIdx) const;
    int shownBench(int side) const;
    Rect cardRect(int side, int slot) const;
    void showResultLines(const std::vector<std::string>& lines);

    gf::GameState& g_;
    gfx::Gfx* gx_ = nullptr;
    Input* in_ = nullptr;
    float W_ = 0, H_ = 0;
    long long nowMs_ = 0;
    tu::Time now_{};
    bool consumed_ = false;
    bool blocked_ = false;
    bool dirty_ = false;
    int focusField_ = -1;
    bool fieldClicked_ = false;

    Tab tab_ = Tab::None;
    Rect panel_{};
    std::vector<Toast> toasts_;
    std::vector<std::string> balloons_;
    std::vector<Walker> walkers_;
    float animT_ = 0;
    float dt_ = 0;
    bool animating_ = false;
    int dueTab_ = 0, dueNow_ = 0;   // cached once a second: tasks still to do today / already due
    float dueTimer_ = 0;
    float nagSeconds_ = 0;

    // tasks tab
    int taskView_ = 0;  // 0 today, 1 all
    float scrollToday_ = 0, scrollAll_ = 0;
    int confirmTask_ = -1;
    std::string formTitle_;
    int formEffort_ = 1, formRepeat_ = 0, formWindow_ = 0, formHour_ = 9, formMin_ = 0, formN_ = 2;
    int formDays_ = 0b0111110;
    bool formRemind_ = true;

    // friends / dex
    int selFriend_ = -1, selDex_ = -1;
    float scrollFriends_ = 0, scrollDex_ = 0;
    float taskContent_[2] = {0, 0};   // content heights from the previous frame, so scrolling is clamped before drawing
    float guideContent_ = 0;

    // guide
    int guideSection_ = 0;
    float scrollGuide_ = 0;

    // battle
    std::unique_ptr<gf::Battle> battle_;
    gf::BattleMode mode_ = gf::BattleMode::Wild;
    int battleTab_ = 0;  // 0 = areas, 1 = dungeons
    gf::DungeonRun dungeon_;
    std::unique_ptr<gf::Battle> dungeonNext_;
    // text boxes: caret, selection and undo of whichever field has the focus
    gf::TextEdit tf_;
    int tfId_ = -1;
    float tfScroll_ = 0;
    bool tfDrag_ = false;
    long long lastClickMs_ = 0;
    int lastClickId_ = -1;
    float lastClickX_ = 0;
    bool itemPicker_ = false;
    // planner
    bool plannerWanted_ = false;
    int advView_ = 0;                                    // 0 planner (the default), 1 overworld
    bool advAnimating_ = false;
    float advNeedW_ = 0, advNeedH_ = 0;                  // the window must be at least this big (set while a battle is shown)
    // overworld state (what persists lives in GameState::world; this is only presentation)
    bool wInit_ = false, wMoving_ = false, wReturnToExp_ = false;
    float wMoveT_ = 0, wBannerT_ = 0, wScroll_ = 0, wHintT_ = 0;
    int wFromX_ = 0, wFromY_ = 0, wToX_ = 0, wToY_ = 0, wDirX_ = 0, wDirY_ = 1, wFace_ = 1, wPendingEnt_ = -1, wPendX_ = -1, wPendY_ = -1;
    int wDlgEnt_ = -1, wDlgBuilding_ = 0, wShopTab_ = 0, wLastMap_ = -1;
    std::vector<std::pair<int, int>> wPath_, wTrail_;
    enum class WDlg { None, Building, Dungeon, Talk, Journal, Expedition, Gate } wDlg_ = WDlg::None;
    int worldFightEnt_ = -1;                             // -1: a dungeon or other run, -2: practice battle, -3: expedition fight, otherwise the creature or trainer's entity id
    bool worldBattle_ = false, inAdv_ = false;           // a battle shown in the adventure window instead of the strip panel
    int plColorFor_ = -1, plBarDrag_ = 0;                 // colour popup: block id (or -1) and which bar is being dragged
    float plHue_ = 0, plSat_ = 0.7f, plVal_ = 0.9f;
    std::string plHex_;
    int plTagBlock_ = -1, plTagItem_ = -1;               // tag popup target: a block, or a task (item) inside it
    std::string plTagBuf_, plTagFilter_;
    int plAddOpen_ = -1;                                 // block whose add-item box is open
    Rect plPop_{0, 0, 0, 0};                             // the open popup's rectangle, to tell clicks inside from outside
    float plPopX_ = 0, plPopY_ = 0;                      // where the open popup is anchored (follows its block)
    std::string taskTagFilter_;                          // Tasks tab: show only tasks with this tag
    long long toastMs_ = 0;
    float plPanX_ = 0, plPanY_ = 0, plPrevX_ = 0, plPrevY_ = 0;
    bool plPanning_ = false, plLink_ = false, plMoved_ = false, plOnTitle_ = false;
    int plDrag_ = -1, plResize_ = -1, plEdit_ = -1, plLinkFrom_ = -1, plSelLink_ = -1, plTarget_ = -1, plRaise_ = -1;
    float plGrabX_ = 0, plGrabY_ = 0, plPressX_ = 0, plPressY_ = 0;
    std::map<int, std::string> plAdd_;
    std::map<int, PlSize> plSizes_;
    std::map<int, PlRect> plRects_;
    float panelX_ = -1, panelLift_ = 0;   // dragged panel position (x in the window, lift above its default spot)
    bool panelDrag_ = false;
    float dragGrabX_ = 0, dragGrabY_ = 0;
    enum class Phase { Choose, Target, CharmTarget, SwitchPick, Replace, Done } phase_ = Phase::Choose;
    std::array<gf::Action, 3> acts_{};
    std::array<bool, 3> chosen_{{false, false, false}};
    int curSlot_ = 0;
    int pendingMove_ = -1;
    size_t logShown_ = 0;
    std::vector<std::string> resultLines_;
    std::string battleNote_;

    // turn playback: the engine resolves a whole turn at once, the UI replays its events one at a time
    struct FloatText { float x, y; std::string text; gfx::Color col; float life; };
    std::vector<FloatText> floats_;
    bool playing_ = false;
    bool fastPlay_ = false;
    size_t playStart_ = 0, playEnd_ = 0;
    int viewRel_ = -1;       // -1 = the state before the turn, else index into this turn's events
    float playTimer_ = 0;
    gf::Snapshot prevSnap_;
    float hpAnim_[2][6] = {{-1, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1}};
    float flash_[2][3] = {{0, 0, 0}, {0, 0, 0}};
    float glow_[2][3] = {{0, 0, 0}, {0, 0, 0}};
    float flashGood_[2][3] = {{0, 0, 0}, {0, 0, 0}};
    Rect battleBody_{};
};

}  // namespace ui
