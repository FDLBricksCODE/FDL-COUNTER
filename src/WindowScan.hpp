#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>
#include <utility>

namespace fw {
using Tick = std::int64_t;
struct Input {
    Tick tick{};
    int button{1};
    bool player1{true};
    bool down{};
    friend bool operator==(Input const&, Input const&) = default;
};
struct Window {
    int earlier{};
    int later{};
    bool capped{};
    // Inclusive count of surviving 240-TPS input positions around the original tick.
    int width() const { return 1 + earlier + later; }
};
struct Trial {
    std::optional<std::size_t> event; // null = unaltered baseline
    int offset{};
};
inline bool sameKey(Input const& a, Input const& b) {
    return a.button == b.button && a.player1 == b.player1;
}
// Maintain press/release order for the same logical key. Other keys may cross.
inline bool validShift(std::vector<Input> const& tape, std::size_t i, int shift) {
    if (i >= tape.size()) return false;
    auto const& event = tape[i];
    auto tick = event.tick + shift;
    if (tick < 0) return false;
    for (std::size_t j = i; j > 0;) {
        --j;
        if (sameKey(tape[j], event)) {
            if (tick < tape[j].tick) return false;
            break;
        }
    }
    for (std::size_t j = i + 1; j < tape.size(); ++j) {
        if (sameKey(tape[j], event)) {
            if (tick > tape[j].tick) return false;
            break;
        }
    }
    return true;
}
inline std::vector<Input> shiftedTape(std::vector<Input> const& tape, Trial t) {
    auto out = tape;
    if (t.event) {
        if (!validShift(tape, *t.event, t.offset)) throw std::invalid_argument("Invalid input shift");
        out[*t.event].tick += t.offset;
        std::stable_sort(out.begin(), out.end(), [](Input const& a, Input const& b) { return a.tick < b.tick; });
    }
    return out;
}

// One trial is run at a time by the game adapter. The original recording must
// complete unchanged before ANY timing measurement can be published.
class Scanner {
    std::vector<Input> tape_;
    std::vector<std::size_t> targets_;
    std::vector<std::optional<Window>> results_;
    std::size_t target_{};
    int radius_{};
    int direction_{-1};
    int distance_{1};
    Window window_{};
    bool baseline_{true};
    bool failed_{};
    bool done_{};
    std::optional<Trial> trial_;
    std::size_t tested_{};
    void endSide() {
        if (direction_ < 0) {
            direction_ = 1;
            distance_ = 1;
        } else {
            results_[targets_[target_]] = window_;
            ++target_;
            direction_ = -1;
            distance_ = 1;
            window_ = {};
        }
    }
    void prepareNext() {
        trial_.reset();
        while (target_ < targets_.size()) {
            auto index = targets_[target_];
            if (distance_ > radius_) {
                // Only censor the side if a further shift would be legal.
                if (validShift(tape_, index, direction_ * distance_)) window_.capped = true;
                endSide();
                continue;
            }
            if (!validShift(tape_, index, direction_ * distance_)) {
                endSide();
                continue;
            }
            trial_ = Trial{index, direction_ * distance_};
            return;
        }
        done_ = true;
    }
public:
    // Releases are replayed regardless; `releases` only controls whether their
    // timing windows are measured alongside press windows.
    Scanner(std::vector<Input> tape, int radius, bool releases)
        : tape_(std::move(tape)), results_(tape_.size()), radius_(std::clamp(radius, 1, 60)) {
        for (std::size_t i = 0; i < tape_.size(); ++i)
            if (tape_[i].down || releases) targets_.push_back(i);
        trial_ = Trial{};
    }
    std::optional<Trial> trial() const { return trial_; }
    bool done() const { return done_; }
    bool baselineFailed() const { return failed_; }
    bool baseline() const { return baseline_; }
    std::size_t tested() const { return tested_; }
    std::size_t measured() const { return target_; }
    std::size_t total() const { return targets_.size(); }
    auto const& results() const { return results_; }
    auto const& tape() const { return tape_; }
    // Finish this exact trial, not the number of render frames or click intervals.
    void submit(bool success) {
        if (!trial_ || done_) throw std::logic_error("No active trial");
        ++tested_;
        if (baseline_) {
            baseline_ = false;
            if (!success) {
                failed_ = true;
                done_ = true;
                trial_.reset();
                return;
            }
        } else if (success) {
            if (direction_ < 0) window_.earlier = distance_;
            else window_.later = distance_;
            ++distance_;
        } else {
            endSide();
        }
        prepareNext();
    }
};
struct Histogram {
    std::array<unsigned, 20> exact{};
    unsigned over20{};
    unsigned capped{};
    unsigned counted{};
    void add(Window w) {
        ++counted;
        if (w.capped) ++capped;
        else if (w.width() > 20) ++over20;
        else ++exact[static_cast<std::size_t>(w.width() - 1)];
    }
};
inline Histogram summarize(std::vector<std::optional<Window>> const& items, std::size_t prefix) {
    Histogram hist;
    for (std::size_t i = 0; i < std::min(prefix, items.size()); ++i)
        if (items[i]) hist.add(*items[i]);
    return hist;
}
} // namespace fw
