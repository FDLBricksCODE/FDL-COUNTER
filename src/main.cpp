#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/binding/CCMenuItemSpriteExtra.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/UILayer.hpp>
#include "WindowScan.hpp"
#include <fmt/format.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>

using namespace geode::prelude;
namespace {
enum class Mode { Idle, Record, Scan, Replay };
enum class Request { None, Record, Scan, Replay, Stop };
enum class Outcome { None, Success, Failure, Invalid };
constexpr fw::Tick kTimeoutPadding = 240 * 10;
constexpr std::size_t kMaxInputs = 10000;
constexpr int kWidth = 244, kHeight = 122;

bool enabled() { return Mod::get()->getSettingValue<bool>("enabled"); }
std::string fmtInput(fw::Input const& input) {
    return fmt::format("{} P{} @ {}", input.down ? "PRESS" : "RELEASE", input.player1 ? 1 : 2, input.tick);
}
}

class $modify(FWPlayLayer, PlayLayer) {
public:
    struct Fields {
        Fields& self() { return *this; }
        Mode mode{Mode::Idle};
        Request request{Request::None};
        Outcome outcome{Outcome::None};
        bool internalReset{};
        bool previousTest{};
        bool inCommand{};
        bool injecting{};
        bool completeTape{};
        fw::Tick tick{-1};
        fw::Tick endTick{};
        std::array<bool, 8> held{};
        std::vector<fw::Input> tape;
        std::vector<fw::Input> script;
        std::unique_ptr<fw::Scanner> scanner;
        std::vector<std::optional<fw::Window>> results;
        std::size_t cursor{};
        std::string status{"Pause > Record to begin"};
        std::string detail;
        bool dirty{true};
        CCLayerColor* hud{};
        CCLabelBMFont* heading{};
        CCLabelBMFont* statusLabel{};
        CCLabelBMFont* detailLabel{};
        std::array<CCLabelBMFont*, 20> numbers{};
        CCLabelBMFont* totals{};
    };

    static FWPlayLayer* current() {
        return static_cast<FWPlayLayer*>(PlayLayer::get());
    }
    bool active() { return m_fields->mode != Mode::Idle; }
    bool automated() { return m_fields->mode == Mode::Scan || m_fields->mode == Mode::Replay; }
    bool supported() {
        return !m_isPracticeMode && !m_isPlatformer && !m_useReplay
            && !m_clickBetweenSteps && !m_clickOnSteps;
    }
    void setStatus(std::string status, std::string detail = {}) {
        auto& f = m_fields->self();
        f.status = std::move(status);
        f.detail = std::move(detail);
        f.dirty = true;
    }

    void ensureHUD() {
        auto& f = m_fields->self();
        if (f.hud) return;
        auto panel = CCLayerColor::create({11, 20, 29, 222}, kWidth, kHeight);
        if (!panel) return;
        panel->setID("fdlbricks-frame-window-hud");
        panel->ignoreAnchorPointForPosition(false);
        panel->setAnchorPoint({0.f, 1.f});
        // UILayer remains in screen coordinates during camera movement.
        if (m_uiLayer) m_uiLayer->addChild(panel, 1000);
        else this->addChild(panel, 1000);
        f.hud = panel;
        auto addLabel = [panel](const char* value, float scale, CCPoint pos, ccColor3B color) {
            auto label = CCLabelBMFont::create(value, "chatFont.fnt");
            label->setScale(scale);
            label->setAnchorPoint({0.f, 0.5f});
            label->setPosition(pos);
            label->setColor(color);
            panel->addChild(label);
            return label;
        };
        f.heading = addLabel("FRAME WINDOWS / 240 TPS", 0.79f, {8.f, 110.f}, {90, 226, 213});
        f.statusLabel = addLabel("", 0.62f, {8.f, 94.f}, {237, 242, 250});
        auto line = CCLayerColor::create({90, 226, 213, 110}, kWidth - 16, 1.f);
        line->setPosition({8.f, 85.f});
        panel->addChild(line);
        for (int i = 0; i < 20; ++i) {
            int col = i % 5, row = i / 5;
            ccColor3B color = i < 3 ? ccColor3B{255, 139, 124}
                           : i < 10 ? ccColor3B{255, 214, 134} : ccColor3B{172, 193, 209};
            f.numbers[i] = addLabel("", 0.62f, {8.f + col * 47.f, 76.f - row * 13.f}, color);
        }
        f.totals = addLabel("", 0.58f, {8.f, 23.f}, {172, 193, 209});
        f.detailLabel = addLabel("", 0.57f, {8.f, 9.f}, {90, 226, 213});
    }

    void refreshHUD() {
        auto& f = m_fields->self();
        if (!enabled()) {
            if (f.hud) f.hud->setVisible(false);
            return;
        }
        // Do not clutter ordinary gameplay before the user has used the tool.
        if (!f.hud && f.mode == Mode::Idle && f.tape.empty() && f.status == "Pause > Record to begin") return;
        ensureHUD();
        if (!f.hud) return;
        f.hud->setVisible(true);
        auto sz = CCDirector::sharedDirector()->getWinSize();
        float scale = static_cast<float>(Mod::get()->getSettingValue<double>("hud-scale"));
        scale = std::min(scale, (sz.width - 12.f) / kWidth);
        f.hud->setScale(scale);
        bool right = Mod::get()->getSettingValue<bool>("right-side");
        f.hud->setPosition({right ? sz.width - 6.f - scale * kWidth : 6.f, sz.height - 18.f});
        if (!f.dirty) return;
        f.dirty = false;
        auto const& rows = f.scanner && f.mode == Mode::Scan ? f.scanner->results() : f.results;
        auto prefix = f.mode == Mode::Replay ? f.cursor : rows.size();
        auto hist = fw::summarize(rows, prefix);
        f.statusLabel->setString(f.status.c_str());
        f.detailLabel->setString(f.detail.c_str());
        for (std::size_t i = 0; i < f.numbers.size(); ++i) {
            auto text = fmt::format("{:02}: {}", i + 1, hist.exact[i]);
            f.numbers[i]->setString(text.c_str());
        }
        auto total = fmt::format("21+: {}    CAPPED: {}    TOTAL: {}", hist.over20, hist.capped, hist.counted);
        f.totals->setString(total.c_str());
    }

    void resetClock() {
        auto& f = m_fields->self();
        f.tick = -1;
        f.cursor = 0;
        f.inCommand = false;
        f.injecting = false;
        f.outcome = Outcome::None;
        f.held.fill(false);
    }
    void restartTest() {
        auto& f = m_fields->self();
        f.internalReset = true;
        m_isTestMode = true;
        // Call the hook implementation so resetting always clears our clock.
        this->resetLevel();
        m_isTestMode = true;
        f.internalReset = false;
    }
    void enter(Mode mode) {
        auto& f = m_fields->self();
        if (!active()) f.previousTest = m_isTestMode;
        f.mode = mode;
        m_isTestMode = true;
    }
    void leave(std::string status, std::string detail = {}, bool restart = true) {
        auto& f = m_fields->self();
        bool wasActive = active();
        if (wasActive && restart) restartTest();
        if (wasActive) m_isTestMode = f.previousTest;
        f.mode = Mode::Idle;
        f.request = Request::None;
        resetClock();
        f.scanner.reset();
        f.script.clear();
        setStatus(std::move(status), std::move(detail));
    }

    void resetLevel() {
        auto& f = m_fields->self();
        if (active() && !f.internalReset) {
            if (f.mode == Mode::Record) {
                f.tape.clear();
                f.completeTape = false;
                setStatus("RECORDING | try again", "Reach the end; presses & releases");
            } else {
                // A restart outside our own safe reset cancels automation.
                m_isTestMode = f.previousTest;
                f.mode = Mode::Idle;
                f.scanner.reset();
                f.script.clear();
                setStatus("Scan/replay interrupted", "Pause > Scan to start over");
            }
        }
        resetClock();
        PlayLayer::resetLevel();
        if (active()) m_isTestMode = true;
        f.dirty = true;
    }

    void queue(Request r) { m_fields->request = r; }
    void startTrial() {
        auto& f = m_fields->self();
        auto trial = f.scanner->trial();
        if (!trial) return;
        f.script = fw::shiftedTape(f.tape, *trial);
        if (!trial->event) {
            setStatus("SCAN | validating baseline", "Original route must complete first");
        } else {
            auto idx = *trial->event;
            setStatus(fmt::format("SCAN | {}/{} measured", f.scanner->measured(), f.scanner->total()),
                      fmt::format("#{} {} {:+}f | trial {}", idx + 1, f.tape[idx].down ? "down" : "up", trial->offset, f.scanner->tested() + 1));
        }
        restartTest();
    }
    void handleRequest() {
        auto& f = m_fields->self();
        auto request = f.request;
        f.request = Request::None;
        if (request == Request::None) return;
        if (request == Request::Stop) {
            if (active()) leave("STOPPED", f.completeTape ? "Recording kept; pause to scan" : "Pause > Record");
            return;
        }
        if (active()) {
            setStatus("Stop current operation first", "Pause > Stop");
            return;
        }
        if (!enabled() || !supported() || m_isTestMode) {
            setStatus("Use a normal classic level", "Disable CBF, practice & test mode");
            return;
        }
        if (request == Request::Record) {
            f.completeTape = false;
            f.tape.clear();
            f.results.clear();
            enter(Mode::Record);
            restartTest();
            setStatus("RECORDING | 240-step route", "Reach the end; presses & releases");
        } else if (!f.completeTape || f.tape.empty()) {
            setStatus("No completed recording", "Pause > Record, then finish the level");
        } else if (request == Request::Scan) {
            f.results.clear();
            auto radius = static_cast<int>(Mod::get()->getSettingValue<int64_t>("scan-radius"));
            auto releases = Mod::get()->getSettingValue<bool>("count-releases");
            f.scanner = std::make_unique<fw::Scanner>(f.tape, radius, releases);
            enter(Mode::Scan);
            startTrial();
        } else if (request == Request::Replay) {
            if (f.results.empty()) {
                setStatus("Scan the recording first", "Pause > Scan");
                return;
            }
            f.script = f.tape;
            enter(Mode::Replay);
            restartTest();
            setStatus("REPLAY | measured windows", "The totals grow at each input");
        }
    }

    void finishOutcome() {
        auto& f = m_fields->self();
        auto outcome = f.outcome;
        if (outcome == Outcome::None) return;
        f.outcome = Outcome::None;
        if (outcome == Outcome::Invalid) {
            if (f.mode == Mode::Record) {
                f.completeTape = false;
                f.tape.clear();
            }
            f.results.clear();
            leave("Unsupported input timing", "Disable CBF/TPS/macro mods; record again");
            return;
        }
        bool success = outcome == Outcome::Success;
        if (f.mode == Mode::Record) {
            if (success && !f.tape.empty()) {
                f.completeTape = true;
                f.endTick = f.tick;
                auto n = f.tape.size();
                leave(fmt::format("RECORDED | {} input edges", n), "Pause > Scan (full-route tests)");
            } else if (success) {
                leave("No inputs recorded", "Try another level");
            }
        } else if (f.mode == Mode::Scan) {
            f.scanner->submit(success && f.cursor == f.script.size());
            if (f.scanner->baselineFailed()) {
                f.results.clear();
                leave("Baseline did not reproduce", "Re-record with conflicting mods off");
            } else if (f.scanner->done()) {
                auto measured = f.scanner->measured();
                auto tested = f.scanner->tested();
                f.results = f.scanner->results();
                leave(fmt::format("SCAN COMPLETE | {} inputs", measured),
                      fmt::format("{} trials | Pause > Replay / CSV", tested));
                writeCSV(true);
            } else {
                startTrial();
            }
        } else if (f.mode == Mode::Replay) {
            leave(success && f.cursor == f.script.size() ? "REPLAY COMPLETE" : "Replay desync / interrupted",
                  "Pause > Replay or CSV");
        }
    }

    void stepStart(float dt, bool halfTick) {
        auto& f = m_fields->self();
        if (!active() || f.outcome != Outcome::None || dt <= 0.f) return;
        if (halfTick || !supported()) {
            f.outcome = Outcome::Invalid;
            return;
        }
        ++f.tick;
        f.inCommand = true;
    }
    void stepEnd() {
        m_fields->inCommand = false;
    }
    void recordInput(bool down, int button, bool player1) {
        auto& f = m_fields->self();
        if (f.mode != Mode::Record || f.internalReset || f.outcome != Outcome::None) return;
        if (button != 1) return; // Classic jump only; platformer explicitly rejected.
        auto key = static_cast<std::size_t>((player1 ? 0 : 4) + button);
        if (f.held[key] == down) return; // only state transitions
        if (!f.inCommand || f.tick < 0 || f.tape.size() >= kMaxInputs) {
            f.outcome = Outcome::Invalid;
            return;
        }
        f.held[key] = down;
        f.tape.push_back({f.tick, button, player1, down});
        setStatus(fmt::format("RECORDING | {} edges", f.tape.size()), fmtInput(f.tape.back()));
    }
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        if (automated() && m_fields->outcome == Outcome::None && m_playerDied)
            m_fields->outcome = Outcome::Failure;
    }
    void playEndAnimationToPos(CCPoint position) {
        if (active()) {
            if (m_fields->outcome == Outcome::None) m_fields->outcome = Outcome::Success;
            return; // Do not enter the real completion flow during analysis.
        }
        PlayLayer::playEndAnimationToPos(position);
    }
    void levelComplete() {
        if (active()) {
            if (m_fields->outcome == Outcome::None) m_fields->outcome = Outcome::Success;
            return;
        }
        PlayLayer::levelComplete();
    }
    void onQuit() {
        if (active()) {
            m_isTestMode = m_fields->previousTest;
            m_fields->mode = Mode::Idle;
        }
        PlayLayer::onQuit();
    }

    void writeCSV(bool quiet = false) {
        auto& f = m_fields->self();
        if (f.results.empty()) {
            if (!quiet) FLAlertLayer::create("Frame Windows", "Complete a scan first.", "OK")->show();
            return;
        }
        auto path = Mod::get()->getSaveDir() / "frame-windows.csv";
        std::ofstream out(path, std::ios::trunc);
        out << "event,tick,time_ms,player,action,earlier_frames,later_frames,window_frames,capped\n";
        for (std::size_t i = 0; i < f.tape.size(); ++i) {
            if (!f.results[i]) continue;
            auto const& w = *f.results[i];
            auto const& e = f.tape[i];
            out << i + 1 << ',' << e.tick << ',' << std::fixed << std::setprecision(3)
                << (static_cast<double>(e.tick) * 1000.0 / 240.0) << ','
                << (e.player1 ? 1 : 2) << ',' << (e.down ? "press" : "release") << ','
                << w.earlier << ',' << w.later << ',' << w.width() << ',' << (w.capped ? "true" : "false") << '\n';
        }
        out.close();
        if (!quiet) {
            FLAlertLayer::create("Frame Windows", out.good()
                ? "Saved frame-windows.csv in the mod's save directory."
                : "Could not write CSV. Check disk permissions.", "OK")->show();
        } else if (!out.good()) log::warn("Failed to write frame-windows.csv");
    }
};

class $modify(FWBaseLayer, GJBaseGameLayer) {
public:
    FWPlayLayer* session() {
        auto* play = FWPlayLayer::current();
        return play && static_cast<GJBaseGameLayer*>(play) == this ? play : nullptr;
    }
    void update(float dt) {
        auto* play = session();
        if (play) {
            if (play->active() && !enabled()) play->queue(Request::Stop);
            play->handleRequest();
        }
        GJBaseGameLayer::update(dt);
        if ((play = session())) {
            auto& f = play->m_fields->self();
            if (play->automated() && f.tick > f.endTick + kTimeoutPadding && f.outcome == Outcome::None)
                f.outcome = Outcome::Failure;
            // Resets happen outside the physics/command processing call.
            play->finishOutcome();
            play->refreshHUD();
        }
    }
    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        auto* play = session();
        if (play) play->stepStart(dt, isHalfTick);
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
        if (!play) return;
        auto& f = play->m_fields->self();
        if (play->automated() && f.inCommand && f.outcome == Outcome::None) {
            f.injecting = true;
            while (f.cursor < f.script.size() && f.script[f.cursor].tick == f.tick) {
                auto const e = f.script[f.cursor];
                this->handleButton(e.down, e.button, e.player1);
                if (f.mode == Mode::Replay && f.cursor < f.results.size() && f.results[f.cursor]) {
                    auto const& w = *f.results[f.cursor];
                    play->setStatus("REPLAY | measured windows",
                        fmt::format("{} | {}{}f", e.down ? "PRESS" : "RELEASE", w.capped ? ">=" : "", w.width()));
                }
                ++f.cursor;
                f.dirty = true;
            }
            f.injecting = false;
            if (f.cursor < f.script.size() && f.script[f.cursor].tick < f.tick)
                f.outcome = Outcome::Invalid;
        }
        play->stepEnd();
    }
    void handleButton(bool down, int button, bool player1) {
        auto* play = session();
        if (play && play->active()) {
            auto& f = play->m_fields->self();
            if (play->automated() && !f.injecting && !f.internalReset) return;
            if (!f.injecting) play->recordInput(down, button, player1);
        }
        GJBaseGameLayer::handleButton(down, button, player1);
    }
};

class $modify(FWPauseLayer, PauseLayer) {
public:
    void customSetup() {
        PauseLayer::customSetup();
        if (!enabled() || !FWPlayLayer::current()) return;
        auto sz = CCDirector::sharedDirector()->getWinSize();
        auto menu = CCMenu::create();
        menu->setID("fdlbricks-frame-window-controls");
        menu->setPosition({sz.width / 2.f, 42.f});
        this->addChild(menu, 100);
        auto add = [&](const char* text, SEL_MenuHandler callback, float x) {
            auto label = CCLabelBMFont::create(text, "bigFont.fnt");
            label->setScale(0.39f);
            auto button = CCMenuItemSpriteExtra::create(label, this, callback);
            button->setPosition({x, 0.f});
            menu->addChild(button);
        };
        add("Record", menu_selector(FWPauseLayer::onFWRecord), -130.f);
        add("Scan", menu_selector(FWPauseLayer::onFWScan), -65.f);
        add("Replay", menu_selector(FWPauseLayer::onFWReplay), 0.f);
        add("Stop", menu_selector(FWPauseLayer::onFWStop), 65.f);
        add("CSV", menu_selector(FWPauseLayer::onFWCSV), 130.f);
        auto title = CCLabelBMFont::create("FRAME WINDOW COUNTER", "chatFont.fnt");
        title->setScale(0.54f);
        title->setColor({90, 226, 213});
        title->setPosition({0.f, 16.f});
        menu->addChild(title);
    }
    void request(Request r, CCObject* sender) {
        if (auto* play = FWPlayLayer::current()) play->queue(r);
        PauseLayer::onResume(sender);
    }
    void onFWRecord(CCObject* sender) { request(Request::Record, sender); }
    void onFWScan(CCObject* sender) { request(Request::Scan, sender); }
    void onFWReplay(CCObject* sender) { request(Request::Replay, sender); }
    void onFWStop(CCObject* sender) { request(Request::Stop, sender); }
    void onFWCSV(CCObject*) {
        if (auto* play = FWPlayLayer::current()) play->writeCSV();
    }
};
