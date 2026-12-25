#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/FMODAudioEngine.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/binding/CCMenuItemSpriteExtra.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/UILayer.hpp>
#include "WindowScan.hpp"
#include "WindowFeedback.hpp"
#include "RouteStore.hpp"
#include "GDR2.hpp"
#include <fmt/format.h>
#include <array>
#include <cctype>
#include <cmath>
#include <utility>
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
constexpr float kRowHeight = 17.f;
constexpr std::array<double, 11> kSpeeds{{0.25, 0.5, 0.75, 1., 1.5, 2., 3., 4., 6., 8., 10.}};
Request g_armed = Request::None;
bool g_routeLoaded = false;
std::optional<fw::Route> g_route;

auto settingSpeed() {
    auto v = Mod::get()->getSettingValue<double>("speed");
    return std::isfinite(v) ? std::clamp(v, .25, 10.) : 1.;
}
std::uint64_t levelFingerprint(GJGameLevel* level) {
    if (!level) return 0;
    return fw::fingerprint(level->m_levelName.c_str(),
                           level->m_levelString.c_str(),
                           fmt::format("{}", level->m_levelID.value()));
}
std::string shortName(std::string s) {
    if (s.size() > 32) return s.substr(0, 29) + "...";
    return s;
}
std::filesystem::path routePath() { return Mod::get()->getSaveDir() / "last-route.fwc"; }
void loadSavedRoute() {
    if (g_routeLoaded) return;
    g_routeLoaded = true;
    std::error_code ec;
    auto size = std::filesystem::file_size(routePath(), ec);
    if (ec || size > 4 * 1024 * 1024) return;
    std::ifstream in(routePath());
    g_route = fw::readRoute(in);
}
void saveRoute(fw::Route route) {
    g_routeLoaded = true;
    g_route = std::move(route);
    std::error_code ec;
    std::filesystem::create_directories(Mod::get()->getSaveDir(), ec);
    std::ofstream out(routePath(), std::ios::trunc);
    if (!fw::writeRoute(out, *g_route)) log::warn("Could not save last-route.fwc");
    out.close();
    if (!out.good()) log::warn("Error closing last-route.fwc");
}
ccColor3B color3(std::uint32_t rgb) {
    return ccColor3B{static_cast<GLubyte>((rgb >> 16) & 255),
                     static_cast<GLubyte>((rgb >> 8) & 255),
                     static_cast<GLubyte>(rgb & 255)};
}
std::filesystem::path soundDir() {
    return Mod::get()->getSaveDir() / "sounds";
}
// Seed only missing files, never replace a user's custom sounds.
void ensureSounds() {
    std::error_code ec;
    auto dest = soundDir();
    std::filesystem::create_directories(dest, ec);
    for (auto const& group : fw::groups) {
        ec.clear();
        auto file = std::string(group.sound);
        if (!std::filesystem::exists(dest / file, ec)) {
            ec.clear();
            std::filesystem::copy_file(Mod::get()->getResourcesDir() / file, dest / file,
                std::filesystem::copy_options::skip_existing, ec);
        }
    }
}
void playDing(std::size_t groupIndex, bool preview = false) {
    if (groupIndex >= fw::groups.size()) return;
    if (!preview && !Mod::get()->getSettingValue<bool>("ding-enabled")) return;
    auto filename = std::string(fw::groups[groupIndex].sound);
    auto path = soundDir() / filename;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        path = Mod::get()->getResourcesDir() / filename;
        ec.clear();
        if (!std::filesystem::is_regular_file(path, ec)) return;
    }
    auto volume = std::clamp(Mod::get()->getSettingValue<double>("ding-volume"), 0., 1.);
    if (volume <= 0.) return;
    // The four-argument GD 2.2081 binding accepts an audio path, pitch, pan, volume.
    auto str = path.string();
    FMODAudioEngine::sharedEngine()->playEffect(str.c_str(), 1.f, 0.f, static_cast<float>(volume));
}
bool exportCSV(fw::Route const& route) {
    if (route.windows.empty() || route.windows.size() != route.tape.size()) return false;
    std::ofstream out(Mod::get()->getSaveDir() / "frame-windows.csv", std::ios::trunc);
    out << "event,tick,time_ms,player,action,earlier_frames,later_frames,window_frames,capped,group\n";
    for (std::size_t i = 0; i < route.tape.size(); ++i) {
        if (!route.windows[i]) continue;
        auto const& e = route.tape[i];
        auto const& w = *route.windows[i];
        auto group = fw::groupFor(w);
        out << i + 1 << ',' << e.tick << ',' << std::fixed << std::setprecision(3)
            << (static_cast<double>(e.tick) * 1000.0 / 240.0) << ','
            << (e.player1 ? 1 : 2) << ',' << (e.down ? "press" : "release") << ','
            << w.earlier << ',' << w.later << ',' << w.width() << ',' << (w.capped ? "true" : "false") << ',';
        if (group) out << fw::groups[*group].label;
        out << '\n';
    }
    out.close();
    return out.good();
}

bool enabled() { return Mod::get()->getSettingValue<bool>("enabled"); }
std::string fmtInput(fw::Input const& input) {
    return fmt::format("{} P{} @ {}", input.down ? "PRESS" : "RELEASE", input.player1 ? 1 : 2, input.tick);
}
std::string lowerAscii(std::string value) {
    for (auto& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}
bool importedRouteMatchesLevel(fw::Route const& route, GJGameLevel* level) {
    if (!level) return false;
    auto currentId = static_cast<std::uint64_t>(level->m_levelID.value());
    if (route.sourceLevelId != 0) return currentId == route.sourceLevelId;
    if (!route.sourceLevelName.empty())
        return lowerAscii(route.sourceLevelName) == lowerAscii(level->m_levelName.c_str());
    return false;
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
        bool initialized{};
        bool importedGdr2{};
        std::uint64_t sourceLevelId{};
        std::string sourceLevelName;
        float replayEndHold{-1.f};
        float speedDebt{};
        std::uint64_t key{};
        std::string levelName;
        fw::Tick tick{-1};
        fw::Tick endTick{};
        std::array<bool, 8> held{};
        std::vector<fw::Input> tape;
        std::vector<fw::Input> script;
        std::unique_ptr<fw::Scanner> scanner;
        std::vector<std::optional<fw::Window>> results;
        std::size_t cursor{};
        std::string status{"Pause > FW > Record"};
        std::string detail;
        bool dirty{true};
        CCNode* hud{};
        CCLabelBMFont* statusLabel{};
        CCLabelBMFont* detailLabel{};
        CCLabelBMFont* watermark{};
        std::string watermarkText;
        std::array<CCLabelBMFont*, fw::groups.size()> numbers{};
    };

    static FWPlayLayer* current() {
        return static_cast<FWPlayLayer*>(PlayLayer::get());
    }
    bool active() { return m_fields->mode != Mode::Idle; }
    bool automated() { return m_fields->mode == Mode::Scan || m_fields->mode == Mode::Replay; }
    bool supported() {
        // Practice mode is supported: recording/scanning/replay start from the
        // currently saved practice checkpoint. Editor test runs remain blocked
        // separately in handleRequest().
        return !m_isPlatformer && !m_useReplay
            && !m_clickBetweenSteps && !m_clickOnSteps;
    }
    void setStatus(std::string status, std::string detail = {}) {
        auto& f = m_fields->self();
        f.status = std::move(status);
        f.detail = std::move(detail);
        f.dirty = true;
    }

    void initializeSession() {
        auto& f = m_fields->self();
        if (f.initialized || !m_level) return;
        f.initialized = true;
        f.key = levelFingerprint(m_level);
        f.levelName = m_level->m_levelName.c_str();
        loadSavedRoute();
        if (g_route && g_route->importedGdr2 && g_route->fingerprint == 0) {
            if (importedRouteMatchesLevel(*g_route, m_level)) {
                auto bound = *g_route;
                bound.fingerprint = f.key;
                bound.name = f.levelName;
                bound.practiceMode = m_isPracticeMode;
                saveRoute(std::move(bound));
            } else {
                setStatus("GDR2 macro level mismatch",
                          "Open the level named in the macro, then import it again if needed");
            }
        }
        if (g_route && g_route->fingerprint == f.key) {
            if (g_route->practiceMode == m_isPracticeMode) {
                f.completeTape = true;
                f.tape = g_route->tape;
                f.endTick = g_route->endTick;
                f.results = g_route->windows;
                f.importedGdr2 = g_route->importedGdr2;
                f.sourceLevelId = g_route->sourceLevelId;
                f.sourceLevelName = g_route->sourceLevelName;
                setStatus(f.results.empty() ? "Recording ready" : "Scan ready",
                          f.results.empty() ? "Pause > FW > Scan" : "Pause > FW > Replay");
            } else {
                setStatus(g_route->practiceMode ? "Saved route needs Practice Mode"
                                                : "Saved route needs Normal Mode",
                          "A route must replay from the same start mode/checkpoint");
            }
        }
        if (g_armed != Request::None) {
            auto armed = std::exchange(g_armed, Request::None);
            if (armed == Request::Record || f.completeTape) f.request = armed;
            else setStatus("Armed action cancelled", "Open the level used for recording");
        }
    }
    fw::Route currentRoute() {
        auto& f = m_fields->self();
        return {f.key, f.levelName, f.endTick, f.tape, f.results, m_isPracticeMode,
                f.importedGdr2, f.sourceLevelId, f.sourceLevelName};
    }
    void adoptImportedRoute(fw::Route const& route) {
        auto& f = m_fields->self();
        f.key = route.fingerprint;
        f.levelName = route.name;
        f.endTick = route.endTick;
        f.tape = route.tape;
        f.results = route.windows;
        f.completeTape = true;
        f.importedGdr2 = route.importedGdr2;
        f.sourceLevelId = route.sourceLevelId;
        f.sourceLevelName = route.sourceLevelName;
        f.scanner.reset();
        f.script.clear();
        setStatus("GDR2 imported | ready to scan", "Pause > FW > Scan or Replay");
    }
    void ensureHUD() {
        auto& f = m_fields->self();
        if (f.hud) return;
        auto panel = CCNode::create();
        panel->setID("fdlbricks-frame-window-hud");
        // Root-level HUD: independent of the level camera.
        this->addChild(panel, 1000);
        f.hud = panel;
        for (std::size_t i = 0; i < fw::groups.size(); ++i) {
            auto label = CCLabelBMFont::create(
                fmt::format("{}: 0", fw::groups[i].label).c_str(), "bigFont.fnt");
            label->setScale(.64f);
            label->setAnchorPoint({0.f, 1.f});
            label->setPosition({0.f, -kRowHeight * static_cast<float>(i)});
            label->setColor(color3(fw::groups[i].rgb));
            panel->addChild(label);
            f.numbers[i] = label;
        }
        auto addStatus = [panel](float y, ccColor3B color) {
            auto label = CCLabelBMFont::create("", "chatFont.fnt");
            label->setScale(.66f);
            label->setAnchorPoint({0.f, 1.f});
            label->setPosition({0.f, y});
            label->setColor(color);
            panel->addChild(label);
            return label;
        };
        f.statusLabel = addStatus(-kRowHeight * 7.f - 4.f, {237, 242, 250});
        f.detailLabel = addStatus(-kRowHeight * 7.f - 17.f, {172, 193, 209});
    }
    void refreshWatermark() {
        auto& f = m_fields->self();
        auto text = Mod::get()->getSettingValue<std::string>("watermark-text");
        bool want = enabled() && Mod::get()->getSettingValue<bool>("watermark-enabled") &&
                    !m_isPlatformer && m_percentageLabel && m_percentageLabel->isVisible() && !text.empty();
        if (!want) {
            if (f.watermark) f.watermark->setVisible(false);
            return;
        }
        if (!f.watermark) {
            f.watermark = CCLabelBMFont::create("", "chatFont.fnt");
            f.watermark->setAnchorPoint({.5f, .5f});
            f.watermark->setScale(.43f);
            f.watermark->setColor({235, 242, 250});
            f.watermark->setOpacity(205);
            this->addChild(f.watermark, 1002);
        }
        if (f.watermarkText != text) {
            f.watermark->setString(text.c_str());
            f.watermarkText = std::move(text);
        }
        auto size = m_percentageLabel->getContentSize();
        auto world = m_percentageLabel->convertToWorldSpace({size.width * .5f, 0.f});
        auto local = this->convertToNodeSpace(world);
        local.y -= 11.f;
        f.watermark->setPosition(local);
        f.watermark->setVisible(true);
    }
    void refreshHUD() {
        refreshWatermark();
        auto& f = m_fields->self();
        if (!enabled() || !Mod::get()->getSettingValue<bool>("show-hud")) {
            if (f.hud) f.hud->setVisible(false);
            return;
        }
        ensureHUD();
        if (!f.hud) return;
        f.hud->setVisible(true);
        auto sz = CCDirector::sharedDirector()->getWinSize();
        float scale = static_cast<float>(Mod::get()->getSettingValue<double>("hud-scale"));
        f.hud->setScale(std::clamp(scale, .4f, 1.3f));
        f.hud->setPosition({6.f, sz.height - 6.f});
        if (!f.dirty) return;
        f.dirty = false;
        auto const& rows = f.scanner && f.mode == Mode::Scan ? f.scanner->results() : f.results;
        auto prefix = f.mode == Mode::Replay ? f.cursor : rows.size();
        auto counts = fw::groupedCounts(rows, prefix);
        for (std::size_t i = 0; i < counts.size(); ++i)
            f.numbers[i]->setString(fmt::format("{}: {}", fw::groups[i].label, counts[i]).c_str());
        // Replay footage shows exactly the seven requested rows, without diagnostic text.
        bool showStatus = f.mode != Mode::Replay && f.status != "Pause > FW > Record";
        f.statusLabel->setVisible(showStatus);
        f.detailLabel->setVisible(showStatus);
        f.statusLabel->setString(f.status.c_str());
        f.detailLabel->setString(f.detail.c_str());
    }
    void clearMarkers() {
        if (m_objectLayer) {
            if (auto layer = m_objectLayer->getChildByID("fdlbricks-fw-markers"))
                layer->removeFromParentAndCleanup(true);
        }
    }
    void windowFeedback(fw::Input const& e, fw::Window const& w) {
        auto group = fw::groupFor(w);
        // Values outside 1-12 or capped are deliberately not classified.
        if (!group) return;
        playDing(*group);
        if (!Mod::get()->getSettingValue<bool>("show-markers") || !m_objectLayer) return;
        auto player = e.player1 ? m_player1 : m_player2;
        if (!player || !player->getParent()) return;
        auto root = m_objectLayer->getChildByID("fdlbricks-fw-markers");
        if (!root) {
            root = CCNode::create();
            root->setID("fdlbricks-fw-markers");
            m_objectLayer->addChild(root, 10000);
        }
        auto mark = CCNode::create();
        auto world = player->getParent()->convertToWorldSpace(player->getPosition());
        mark->setPosition(root->convertToNodeSpace(world));
        root->addChild(mark);
        auto const rgb = fw::groups[*group].rgb;
        // Use the 120x120 monochrome circle sprite instead of drawing a ring
        // segment-by-segment. Its white pixels are tinted; its black center
        // remains black, giving every window a consistent crisp outline.
        auto circlePath = (Mod::get()->getResourcesDir() / "circle.png").string();
        auto circle = CCSprite::create(circlePath.c_str());
        if (!circle) {
            mark->removeFromParentAndCleanup(true);
            log::warn("Could not load resources/circle.png");
            return;
        }
        circle->setColor(color3(rgb));
        circle->setOpacity(245);
        circle->setScale(44.f / 120.f);
        mark->addChild(circle);
        auto label = CCLabelBMFont::create(fmt::format("{}", w.width()).c_str(), "bigFont.fnt");
        label->setAnchorPoint({1.f, .5f});
        label->setScale(.7f);
        label->setColor(color3(rgb));
        label->setPosition({-29.f, 0.f});
        mark->addChild(label);
        circle->setScale(0.65f * (44.f / 120.f));
        circle->runAction(CCSequence::create(CCScaleTo::create(.09f, 1.13f * (44.f / 120.f)),
            CCScaleTo::create(.13f, 44.f / 120.f), nullptr));
        mark->runAction(CCSequence::create(CCDelayTime::create(.55f),
            CCRemoveSelf::create(true), nullptr));
        label->runAction(CCSequence::create(CCDelayTime::create(.32f), CCFadeOut::create(.23f), nullptr));
    }

    void resetClock() {
        auto& f = m_fields->self();
        f.tick = -1;
        f.cursor = 0;
        f.replayEndHold = -1.f;
        f.speedDebt = 0.f;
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
        bool restoreTestAfter = false;
        if (active() && !f.internalReset) {
            if (f.mode == Mode::Record) {
                // A death/restart begins a fresh take. In practice mode the
                // vanilla reset restores the user's last checkpoint, so the
                // next take starts there rather than forcing a full-level run.
                f.tape.clear();
                f.completeTape = false;
                f.importedGdr2 = false;
                f.sourceLevelId = 0;
                f.sourceLevelName.clear();
                setStatus(m_isPracticeMode ? "PRACTICE REC | retry checkpoint"
                                           : "RECORDING | try again",
                          m_isPracticeMode ? "Take restarted at your last checkpoint"
                                           : "Reach the end; presses & releases");
            } else {
                // A restart outside our own safe reset cancels automation.
                restoreTestAfter = true;
                m_isTestMode = true;
                f.mode = Mode::Idle;
                f.scanner.reset();
                f.script.clear();
                setStatus("Scan/replay interrupted", "Pause > FW > Scan to start over");
            }
        }
        clearMarkers();
        resetClock();
        PlayLayer::resetLevel();
        if (active()) m_isTestMode = true;
        else if (restoreTestAfter) m_isTestMode = f.previousTest;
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
            if (active()) leave("STOPPED", f.completeTape ? "Recording kept; pause to scan" : "Pause > FW > Record");
            return;
        }
        if (active()) {
            setStatus("Stop current operation first", "Pause > FW > Stop");
            return;
        }
        if (!enabled() || !supported() || (m_isTestMode && !m_isPracticeMode)) {
            setStatus("Use a classic level", "Disable CBF/TPS/editor test mode; Practice is supported");
            return;
        }
        if (request == Request::Record) {
            f.completeTape = false;
            f.importedGdr2 = false;
            f.sourceLevelId = 0;
            f.sourceLevelName.clear();
            f.tape.clear();
            f.results.clear();
            ensureSounds();
            enter(Mode::Record);
            restartTest();
            setStatus(m_isPracticeMode ? "PRACTICE REC | 240-step route"
                                       : "RECORDING | 240-step route",
                      m_isPracticeMode ? "Recording from last checkpoint; finish the level"
                                       : "Reach the end; presses & releases");
        } else if (!f.completeTape || f.tape.empty()) {
            setStatus("No completed recording", "Pause > FW > Record, then finish the level");
        } else if (request == Request::Scan) {
            f.results.clear();
            auto radius = static_cast<int>(Mod::get()->getSettingValue<int64_t>("scan-radius"));
            auto releases = Mod::get()->getSettingValue<bool>("measure-releases");
            f.scanner = std::make_unique<fw::Scanner>(f.tape, radius, releases);
            enter(Mode::Scan);
            startTrial();
        } else if (request == Request::Replay) {
            if (f.results.empty()) {
                setStatus("Scan the recording first", "Pause > FW > Scan");
                return;
            }
            ensureSounds();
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
                saveRoute(currentRoute());
                auto n = f.tape.size();
                leave(fmt::format("RECORDED | {} input edges", n), "Pause > FW > Scan (full-route tests)");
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
                saveRoute(currentRoute());
                leave(fmt::format("SCAN COMPLETE | {} inputs", measured),
                      fmt::format("{} trials | Pause > FW > Replay / CSV", tested));
                writeCSV(true);
            } else {
                startTrial();
            }
        } else if (f.mode == Mode::Replay) {
            leave(success && f.cursor == f.script.size() ? "REPLAY COMPLETE" : "Replay desync / interrupted",
                  "Pause > FW > Replay or CSV");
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
        // Leave the test flag set during vanilla quit: the PlayLayer is being destroyed.
        if (active()) {
            m_isTestMode = true;
            m_fields->mode = Mode::Idle;
        }
        PlayLayer::onQuit();
    }

    void writeCSV(bool quiet = false) {
        auto& f = m_fields->self();
        bool ok = !f.results.empty() && exportCSV(currentRoute());
        if (!quiet) {
            FLAlertLayer::create("Frame Windows", ok
                ? "Saved frame-windows.csv in the mod save directory."
                : "Complete a scan first, or check disk permissions.", "OK")->show();
        } else if (!ok) log::warn("Failed to write frame-windows.csv");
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
            play->initializeSession();
            if (play->active() && !enabled()) play->queue(Request::Stop);
            play->handleRequest();
        }
        // Hold a completed replay briefly so final circles have time to be shown.
        // Cocos actions and effects remain on the regular render scheduler.
        if (play && play->m_fields->mode == Mode::Replay && play->m_fields->outcome == Outcome::Success) {
            auto& f = play->m_fields->self();
            if (f.replayEndHold < 0.f) f.replayEndHold = .56f;
            f.replayEndHold -= std::max(dt, 0.f);
            if (f.replayEndHold <= 0.f) play->finishOutcome();
            play->refreshHUD();
            return;
        }
        // Only accelerate explicit test/analysis modes. The menu and ordinary runs
        // are always vanilla speed. Split the budget into normal-sized updates.
        // This avoids one oversized dt and allows a trial to end promptly.
        if (play && play->active() && dt > 0.f &&
            (std::abs(settingSpeed() - 1.) > .00001 || play->m_fields->speedDebt > .000001f)) {
            auto& f = play->m_fields->self();
            float remaining = dt * static_cast<float>(settingSpeed()) + f.speedDebt;
            f.speedDebt = 0.f;
            // Keep each engine update small, but carry any backlog instead of
            // silently dropping simulation time on a slow render frame.
            for (int i = 0; i < 256 && remaining > 0.000001f; ++i) {
                auto chunk = std::min(.05f, remaining);
                GJBaseGameLayer::update(chunk);
                remaining -= chunk;
                if (session() != play || play->m_fields->outcome != Outcome::None ||
                    !play->active() || play->m_playerDied) {
                    remaining = 0.f;
                    break;
                }
            }
            if (session() == play && play->active() && play->m_fields->outcome == Outcome::None)
                play->m_fields->speedDebt = remaining;
        } else GJBaseGameLayer::update(dt);
        if ((play = session())) {
            auto& f = play->m_fields->self();
            if (play->automated() && f.tick > f.endTick + kTimeoutPadding && f.outcome == Outcome::None)
                f.outcome = Outcome::Failure;
            if (!(f.mode == Mode::Replay && f.outcome == Outcome::Success)) play->finishOutcome();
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
            while (f.outcome == Outcome::None && f.cursor < f.script.size() && f.script[f.cursor].tick == f.tick) {
                auto const e = f.script[f.cursor];
                this->handleButton(e.down, e.button, e.player1);
                if (f.mode == Mode::Replay && f.cursor < f.results.size() && f.results[f.cursor]) {
                    auto const& w = *f.results[f.cursor];
                    play->windowFeedback(e, w);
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


bool importGDR2File(std::filesystem::path const& path, bool bindToCurrent,
                    std::string& error, std::string& summary) {
    std::error_code ec;
    auto size = std::filesystem::file_size(path, ec);
    if (ec || size < 3 || size > 32u * 1024u * 1024u) {
        error = "Could not read the GDR2 file, or the file is too large";
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "Could not open the selected GDR2 file"; return false; }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!in) { error = "The selected GDR2 file could not be read completely"; return false; }

    auto macro = fw::parseGDR2(bytes, error);
    if (!macro) return false;

    fw::Route route;
    route.name = macro->levelName.empty() ? "Imported GDR2" : macro->levelName;
    route.endTick = macro->endTick;
    route.tape = std::move(macro->tape);
    route.importedGdr2 = true;
    route.sourceLevelId = macro->levelId;
    route.sourceLevelName = macro->levelName;

    FWPlayLayer* play = FWPlayLayer::current();
    if (bindToCurrent) {
        if (!play || !play->m_level) {
            error = "Open a level before importing from the pause menu";
            return false;
        }
        if (play->active()) {
            error = "Stop the current recording, scan or replay before importing";
            return false;
        }
        if (macro->levelId != 0) {
            auto currentId = static_cast<std::uint64_t>(play->m_level->m_levelID.value());
            if (currentId != macro->levelId) {
                error = fmt::format("This macro is for level ID {}, not {}", macro->levelId, currentId);
                return false;
            }
        } else if (!macro->levelName.empty() &&
                   lowerAscii(macro->levelName) != lowerAscii(play->m_level->m_levelName.c_str())) {
            error = fmt::format("This macro is for '{}', not '{}'", macro->levelName,
                                play->m_level->m_levelName.c_str());
            return false;
        }
        route.fingerprint = levelFingerprint(play->m_level);
        route.name = play->m_level->m_levelName.c_str();
        route.practiceMode = play->m_isPracticeMode;
    } else if (macro->levelId == 0 && macro->levelName.empty()) {
        error = "This GDR2 has no level ID or level name; import it from that level's pause menu instead";
        return false;
    }

    saveRoute(route);
    g_armed = Request::None;
    if (bindToCurrent && play) play->adoptImportedRoute(route);
    auto gameVersionLabel = macro->gameVersion == 0
        ? std::string("GD version unspecified")
        : fmt::format("GD {}", macro->gameVersion);
    summary = fmt::format("{} inputs | {} | {} | {} TPS | {}{}", route.tape.size(), route.name,
                          macro->botName.empty() ? "GDR2" : macro->botName, macro->framerate,
                          gameVersionLabel,
                          macro->hasInputExtensions ? " | custom input extensions skipped" : "");
    error.clear();
    return true;
}

// The same custom control panel is available from the title screen and pause menu.
namespace {
CCMenuItemSpriteExtra* textButton(const char* text, float width, float height,
        CCObject* target, SEL_MenuHandler callback, CCLabelBMFont** labelOut = nullptr,
        ccColor3B accent = {237,242,250}) {
    auto face = CCLayerColor::create({24, 39, 57, 255}, width, height);
    face->ignoreAnchorPointForPosition(false);
    auto border = CCLayerColor::create({76, 104, 135, 255}, width, 1.1f);
    face->addChild(border);
    border->setPosition({0.f, 0.f});
    auto label = CCLabelBMFont::create(text, "bigFont.fnt");
    float textWidth = label->getContentSize().width;
    label->setScale(textWidth > 0.f ? std::min(.43f, (width - 8.f) / textWidth) : .43f);
    label->setPosition({width * .5f, height * .5f + 1.f});
    label->setColor(accent);
    face->addChild(label);
    if (labelOut) *labelOut = label;
    return CCMenuItemSpriteExtra::create(face, target, callback);
}

class SoundsPopup : public Popup {
    static constexpr float W = 312.f, H = 164.f;
    CCLabelBMFont* m_volume{};
    void refreshVolume() {
        m_volume->setString(fmt::format("{:.0f}%", Mod::get()->getSettingValue<double>("ding-volume") * 100.).c_str());
    }
    void add(CCMenuItemSpriteExtra* item, float x, float y) {
        item->setPosition(m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace({x, y})));
        m_buttonMenu->addChild(item);
    }
    bool init() {
        if (!Popup::init(W, H)) return false;
        setTitle("Custom MP3 dings");
        ensureSounds();
        auto instruction = CCLabelBMFont::create("Tap a window group to preview its sound.", "chatFont.fnt");
        instruction->setScale(.72f);
        instruction->setPosition({W / 2.f, 132.f});
        m_mainLayer->addChild(instruction);
        for (std::size_t i = 0; i < fw::groups.size(); ++i) {
            auto const& g = fw::groups[i];
            auto item = textButton(std::string(g.label).c_str(), 65.f, 25.f, this,
                menu_selector(SoundsPopup::onPreview), nullptr, color3(g.rgb));
            item->setTag(static_cast<int>(i));
            float x = i < 4 ? 48.f + (i * 72.f) : 84.f + ((i - 4) * 72.f);
            add(item, x, i < 4 ? 106.f : 76.f);
        }
        auto label = CCLabelBMFont::create("Ding volume", "chatFont.fnt");
        label->setScale(.78f);
        label->setPosition({62.f, 47.f});
        m_mainLayer->addChild(label);
        add(textButton("-", 30.f, 21.f, this, menu_selector(SoundsPopup::onVolumeDown)), 142.f, 47.f);
        m_volume = CCLabelBMFont::create("", "bigFont.fnt");
        m_volume->setScale(.43f);
        m_volume->setPosition({190.f, 47.f});
        m_mainLayer->addChild(m_volume);
        add(textButton("+", 30.f, 21.f, this, menu_selector(SoundsPopup::onVolumeUp)), 240.f, 47.f);
        add(textButton("Open MP3 folder", 170.f, 23.f, this, menu_selector(SoundsPopup::onFolder)),
            W / 2.f, 18.f);
        refreshVolume();
        return true;
    }
    void onPreview(CCObject* sender) {
        auto index = static_cast<CCNode*>(sender)->getTag();
        if (index >= 0 && index < static_cast<int>(fw::groups.size()))
            playDing(static_cast<std::size_t>(index), true);
    }
    void volume(double delta) {
        auto value = Mod::get()->getSettingValue<double>("ding-volume");
        Mod::get()->setSettingValue<double>("ding-volume", std::clamp(value + delta, 0., 1.));
        refreshVolume();
    }
    void onVolumeDown(CCObject*) { volume(-.1); }
    void onVolumeUp(CCObject*) { volume(.1); }
    void onFolder(CCObject*) {
        ensureSounds();
#ifdef GEODE_IS_DESKTOP
        geode::utils::file::openFolder(soundDir());
#else
        auto text = fmt::format("Replace the matching MP3 files in:\n{}\nRestart GD after changing sounds.",
                                soundDir().string());
        FLAlertLayer::create("MP3 sound folder", text.c_str(), "OK")->show();
#endif
    }
public:
    static SoundsPopup* create() {
        auto p = new SoundsPopup;
        if (p->init()) { p->autorelease(); return p; }
        delete p;
        return nullptr;
    }
};

class WatermarkPopup : public Popup {
    static constexpr float W = 300.f, H = 142.f;
    TextInput* m_input{};
    bool init() {
        if (!Popup::init(W, H)) return false;
        setTitle("Watermark text");
        auto hint = CCLabelBMFont::create("Shown directly under the in-game percentage.", "chatFont.fnt");
        hint->setScale(.68f);
        hint->setColor({187, 222, 238});
        hint->setPosition({W * .5f, 103.f});
        m_mainLayer->addChild(hint);

        m_input = TextInput::create(250.f, "Watermark text", "chatFont.fnt");
        m_input->setMaxCharCount(48);
        m_input->setCommonFilter(CommonFilter::Any);
        m_input->setScale(.86f);
        m_input->setString(Mod::get()->getSettingValue<std::string>("watermark-text"), false);
        m_input->setCallback([](std::string const& value) {
            Mod::get()->setSettingValue<std::string>("watermark-text", value.substr(0, 48));
        });
        m_input->setPosition({W * .5f, 68.f});
        m_mainLayer->addChild(m_input);

        auto reset = textButton("Reset to FDL Counter", 174.f, 24.f, this,
            menu_selector(WatermarkPopup::onReset));
        reset->setPosition(m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace({W * .5f, 27.f})));
        m_buttonMenu->addChild(reset);
        return true;
    }
    void onReset(CCObject*) {
        Mod::get()->setSettingValue<std::string>("watermark-text", "FDL Counter");
        if (m_input) m_input->setString("FDL Counter", false);
    }
public:
    static WatermarkPopup* create() {
        auto p = new WatermarkPopup;
        if (p->init()) { p->autorelease(); return p; }
        delete p;
        return nullptr;
    }
};

class FWControlsPopup : public Popup {
    static constexpr float W = 350.f, H = 300.f;
    bool m_fromPause{};
    CCLabelBMFont* m_routeInfo{};
    CCLabelBMFont* m_message{};
    CCLabelBMFont* m_speedValue{};
    CCLabelBMFont* m_radiusValue{};
    CCLabelBMFont* m_releaseLabel{};
    CCLabelBMFont* m_markerLabel{};
    CCLabelBMFont* m_dingLabel{};
    CCLabelBMFont* m_hudLabel{};
    CCLabelBMFont* m_watermarkLabel{};
    CCLabelBMFont* m_scaleValue{};
    void add(CCMenuItemSpriteExtra* item, float x, float y) {
        item->setPosition(m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace({x, y})));
        m_buttonMenu->addChild(item);
    }
    CCLabelBMFont* label(const char* text, float x, float y, float scale,
                        ccColor3B color = {237,242,250}, bool left = false) {
        auto l = CCLabelBMFont::create(text, "chatFont.fnt");
        l->setScale(scale);
        l->setColor(color);
        l->setPosition({x,y});
        if (left) l->setAnchorPoint({0.f,.5f});
        m_mainLayer->addChild(l);
        return l;
    }
    void button(const char* text, float x, float y, float width, SEL_MenuHandler cb,
                CCLabelBMFont** out = nullptr, ccColor3B accent = {237,242,250}) {
        add(textButton(text, width, 23.f, this, cb, out, accent), x,y);
    }
    void updateRouteLabel() {
        loadSavedRoute();
        std::string info = "No saved recording";
        if (g_route) {
            info = (g_route->windows.empty() ? "Recorded: " : "Scanned: ") + shortName(g_route->name)
                + fmt::format(" ({} edges)", g_route->tape.size());
        }
        m_routeInfo->setString(info.c_str());
    }
    void updateSettings() {
        auto mod = Mod::get();
        m_speedValue->setString(fmt::format("{:.2g}x", settingSpeed()).c_str());
        m_radiusValue->setString(fmt::format("{}", mod->getSettingValue<int64_t>("scan-radius")).c_str());
        m_releaseLabel->setString(mod->getSettingValue<bool>("measure-releases") ? "Releases ON" : "Releases OFF");
        m_markerLabel->setString(mod->getSettingValue<bool>("show-markers") ? "Markers ON" : "Markers OFF");
        m_dingLabel->setString(mod->getSettingValue<bool>("ding-enabled") ? "Dings ON" : "Dings OFF");
        m_hudLabel->setString(mod->getSettingValue<bool>("show-hud") ? "HUD ON" : "HUD OFF");
        m_watermarkLabel->setString(mod->getSettingValue<bool>("watermark-enabled") ? "Watermark ON" : "Watermark OFF");
        m_scaleValue->setString(fmt::format("{:.2f}", mod->getSettingValue<double>("hud-scale")).c_str());
    }
    bool init(bool pause) {
        if (!Popup::init(W,H)) return false;
        m_fromPause = pause;
        setTitle("Frame Window Counter");
        ensureSounds();
        m_routeInfo = label("", W/2.f, 268.f, .75f, {187,222,238});
        m_message = label(pause ? "Select an action, then close and Resume."
                                : "Choose an action, then enter the level.",
                          W/2.f, 22.f, .70f, {255,245,126});
        if (!pause && g_armed != Request::None)
            m_message->setString("An action is armed. Stop cancels it.");
        button("Record", 68.f, 238.f, 97.f, menu_selector(FWControlsPopup::onRecord));
        button("Scan", 175.f, 238.f, 97.f, menu_selector(FWControlsPopup::onScan));
        button("Replay", 282.f, 238.f, 97.f, menu_selector(FWControlsPopup::onReplay), nullptr, {135,237,142});
        button("Import GDR2", 68.f, 208.f, 114.f, menu_selector(FWControlsPopup::onImport));
        button("Stop", 175.f, 208.f, 80.f, menu_selector(FWControlsPopup::onStop), nullptr, {254,97,81});
        button("Export CSV", 282.f, 208.f, 97.f, menu_selector(FWControlsPopup::onCSV));

        label("Analysis speed", 15.f, 177.f, .82f, {237,242,250}, true);
        button("-", 155.f, 177.f, 30.f, menu_selector(FWControlsPopup::onSpeedDown));
        m_speedValue = label("", 201.f, 177.f, .9f);
        button("+", 245.f, 177.f, 30.f, menu_selector(FWControlsPopup::onSpeedUp));
        button("1x", 302.f, 177.f, 64.f, menu_selector(FWControlsPopup::onSpeedReset));

        label("Scan range (+/-)", 15.f, 150.f, .82f, {237,242,250}, true);
        button("-", 155.f, 150.f, 30.f, menu_selector(FWControlsPopup::onRadiusDown));
        m_radiusValue = label("", 201.f, 150.f, .9f);
        button("+", 245.f, 150.f, 30.f, menu_selector(FWControlsPopup::onRadiusUp));
        label("frames", 302.f, 150.f, .74f, {187,222,238});

        button("Releases ON", 68.f, 121.f, 105.f, menu_selector(FWControlsPopup::onReleases), &m_releaseLabel);
        button("Markers ON", 175.f, 121.f, 105.f, menu_selector(FWControlsPopup::onMarkers), &m_markerLabel);
        button("Dings ON", 282.f, 121.f, 105.f, menu_selector(FWControlsPopup::onDings), &m_dingLabel);
        button("HUD ON", 49.f, 93.f, 67.f, menu_selector(FWControlsPopup::onHUD), &m_hudLabel);
        button("-", 105.f, 93.f, 26.f, menu_selector(FWControlsPopup::onScaleDown));
        m_scaleValue = label("", 142.f, 93.f, .75f);
        button("+", 179.f, 93.f, 26.f, menu_selector(FWControlsPopup::onScaleUp));
        button("Sounds...", 269.f, 93.f, 133.f, menu_selector(FWControlsPopup::onSounds));
        button("Watermark ON", 82.f, 64.f, 124.f, menu_selector(FWControlsPopup::onWatermark), &m_watermarkLabel);
        button("Edit text...", 250.f, 64.f, 132.f, menu_selector(FWControlsPopup::onWatermarkText));
        label("240 TPS analysis only - normal gameplay unchanged", W / 2.f, 10.f, .58f, {187,222,238});
        updateRouteLabel();
        updateSettings();
        return true;
    }
    void dispatch(Request request) {
        if (m_fromPause) {
            auto* play = FWPlayLayer::current();
            if (!play) { m_message->setString("No active level."); return; }
            play->queue(request);
            m_message->setString("Queued. Close the popup and Resume.");
            return;
        }
        if (request == Request::Stop) {
            g_armed = Request::None;
            m_message->setString("Queued action cancelled.");
        } else if ((request == Request::Scan || request == Request::Replay) && !g_route) {
            m_message->setString("Record a level first.");
        } else if (request == Request::Replay && g_route->windows.empty()) {
            m_message->setString("Scan the recording first.");
        } else {
            g_armed = request;
            if (request == Request::Record)
                m_message->setString("Record armed. Enter a classic level.");
            else m_message->setString(fmt::format("{} armed. Enter the saved level.",
                request == Request::Scan ? "Scan" : "Replay").c_str());
        }
    }
    void onRecord(CCObject*) { dispatch(Request::Record); }
    void onImport(CCObject*) {
        std::error_code ec;
        std::filesystem::create_directories(Mod::get()->getSaveDir(), ec);
        geode::utils::file::FilePickOptions options;
        options.defaultPath = Mod::get()->getSaveDir();
        options.filters.push_back({"GDR2 macro", {".gdr2"}});
        bool bindToCurrent = m_fromPause;
        async::spawn(geode::utils::file::pick(geode::utils::file::PickMode::OpenFile, std::move(options)),
            [bindToCurrent](geode::utils::file::PickResult result) {
                if (result.isErr()) {
                    FLAlertLayer::create("GDR2 import", result.unwrapErr().c_str(), "OK")->show();
                    return;
                }
                auto selected = result.unwrap();
                if (!selected) return;
                std::string error, summary;
                if (!importGDR2File(*selected, bindToCurrent, error, summary)) {
                    FLAlertLayer::create("GDR2 import failed", error.c_str(), "OK")->show();
                    return;
                }
                auto note = summary + (bindToCurrent
                    ? "\nBound to the currently open level and mode."
                    : "\nEnter the matching level, then choose Scan or Replay.");
                FLAlertLayer::create("GDR2 imported", note.c_str(), "OK")->show();
            });
    }
    void onScan(CCObject*) { dispatch(Request::Scan); }
    void onReplay(CCObject*) { dispatch(Request::Replay); }
    void onStop(CCObject*) { dispatch(Request::Stop); }
    void onCSV(CCObject*) {
        if (m_fromPause) {
            if (auto* play = FWPlayLayer::current()) { play->writeCSV(); return; }
        }
        loadSavedRoute();
        bool ok = g_route && exportCSV(*g_route);
        m_message->setString(ok ? "CSV saved in mod save directory." : "No scanned route, or export failed.");
    }
    void stepSpeed(int dir) {
        auto current = settingSpeed();
        double next = dir>0 ? kSpeeds.back() : kSpeeds.front();
        if (dir > 0) {
            for (double speed : kSpeeds) if (speed > current + .001) { next = speed; break; }
        } else {
            for (auto i=kSpeeds.rbegin();i!=kSpeeds.rend();++i)
                if (*i < current - .001) { next=*i; break; }
        }
        Mod::get()->setSettingValue<double>("speed", next);
        updateSettings();
    }
    void onSpeedDown(CCObject*) { stepSpeed(-1); }
    void onSpeedUp(CCObject*) { stepSpeed(1); }
    void onSpeedReset(CCObject*) { Mod::get()->setSettingValue<double>("speed", 1.); updateSettings(); }
    void radius(int delta) {
        auto n = Mod::get()->getSettingValue<int64_t>("scan-radius");
        Mod::get()->setSettingValue<int64_t>("scan-radius", std::clamp<int64_t>(n + delta, 1, 60));
        updateSettings();
    }
    void onRadiusDown(CCObject*) { radius(-1); }
    void onRadiusUp(CCObject*) { radius(1); }
    void toggle(char const* key) {
        Mod::get()->setSettingValue<bool>(key, !Mod::get()->getSettingValue<bool>(key));
        updateSettings();
    }
    void onReleases(CCObject*) { toggle("measure-releases"); }
    void onMarkers(CCObject*) { toggle("show-markers"); }
    void onDings(CCObject*) { toggle("ding-enabled"); }
    void onHUD(CCObject*) { toggle("show-hud"); }
    void onWatermark(CCObject*) { toggle("watermark-enabled"); }
    void onWatermarkText(CCObject*) { if (auto popup = WatermarkPopup::create()) popup->show(); }
    void scale(double amount) {
        double n = Mod::get()->getSettingValue<double>("hud-scale");
        Mod::get()->setSettingValue<double>("hud-scale", std::clamp(n + amount, .4, 1.3));
        updateSettings();
    }
    void onScaleDown(CCObject*) { scale(-.05); }
    void onScaleUp(CCObject*) { scale(.05); }
    void onSounds(CCObject*) { if (auto popup = SoundsPopup::create()) popup->show(); }
public:
    static FWControlsPopup* create(bool pause) {
        auto p = new FWControlsPopup;
        if (p->init(pause)) { p->autorelease(); return p; }
        delete p;
        return nullptr;
    }
};

void addOpener(CCLayer* layer, CCObject* target, SEL_MenuHandler cb, bool pause) {
    auto size = CCDirector::sharedDirector()->getWinSize();
    auto menu = CCMenu::create();
    menu->setID("fdlbricks-frame-window-controls");
    menu->setPosition(pause ? CCPoint{36.f, 43.f} : CCPoint{size.width - 36.f, 73.f});
    auto button = textButton("FW", 48.f, 27.f, target, cb, nullptr, {135,237,142});
    button->setID("fdlbricks-frame-window-popup-button");
    menu->addChild(button);
    layer->addChild(menu, 100);
}
} // namespace

class $modify(FWMenuLayer, MenuLayer) {
public:
    bool init() {
        if (!MenuLayer::init()) return false;
        if (enabled()) addOpener(this, this, menu_selector(FWMenuLayer::onFWOpen), false);
        return true;
    }
    void onFWOpen(CCObject*) { if (auto popup = FWControlsPopup::create(false)) popup->show(); }
};

class $modify(FWPauseLayer, PauseLayer) {
public:
    void customSetup() {
        PauseLayer::customSetup();
        if (enabled() && FWPlayLayer::current())
            addOpener(this, this, menu_selector(FWPauseLayer::onFWOpen), true);
    }
    void onFWOpen(CCObject*) { if (auto popup = FWControlsPopup::create(true)) popup->show(); }
};
