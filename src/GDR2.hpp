#pragma once

#include "WindowScan.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace fw {

struct GDR2Macro {
    std::uint64_t levelId{};
    std::string levelName;
    std::string author;
    std::string botName;
    std::string inputTag;
    std::uint32_t gameVersion{};
    double framerate{};
    double durationSeconds{};
    Tick endTick{};
    bool platformer{};
    bool hasInputExtensions{};
    std::vector<Input> tape;
};

class GDR2Reader {
    std::span<std::uint8_t const> bytes_;
    std::size_t pos_{};

public:
    explicit GDR2Reader(std::span<std::uint8_t const> bytes) : bytes_(bytes) {}

    std::size_t remaining() const { return bytes_.size() - pos_; }
    bool empty() const { return pos_ == bytes_.size(); }

    bool readByte(std::uint8_t& value) {
        if (remaining() < 1) return false;
        value = bytes_[pos_++];
        return true;
    }

    bool readBytes(std::size_t count, std::span<std::uint8_t const>& out) {
        if (count > remaining()) return false;
        out = bytes_.subspan(pos_, count);
        pos_ += count;
        return true;
    }

    bool skip(std::size_t count) {
        if (count > remaining()) return false;
        pos_ += count;
        return true;
    }

    bool readVarint(std::uint64_t& value) {
        value = 0;
        for (unsigned i = 0; i < 10; ++i) {
            std::uint8_t byte{};
            if (!readByte(byte)) return false;
            if (i == 9 && (byte & 0xfeu) != 0) return false;
            value |= static_cast<std::uint64_t>(byte & 0x7fu) << (i * 7u);
            if ((byte & 0x80u) == 0) return true;
        }
        return false;
    }

    bool readString(std::string& value, std::size_t maxLength = 4096) {
        std::uint64_t length{};
        if (!readVarint(length) || length > maxLength || length > remaining()) return false;
        auto bytes = bytes_.subspan(pos_, static_cast<std::size_t>(length));
        value.assign(reinterpret_cast<char const*>(bytes.data()), bytes.size());
        pos_ += bytes.size();
        return true;
    }

    bool readBool(bool& value) {
        std::uint8_t byte{};
        if (!readByte(byte) || byte > 1) return false;
        value = byte != 0;
        return true;
    }

    template <typename T>
    bool readBigEndian(T& value) {
        static_assert(std::is_floating_point_v<T>);
        if (remaining() < sizeof(T)) return false;
        std::array<std::uint8_t, sizeof(T)> raw{};
        std::copy_n(bytes_.data() + pos_, sizeof(T), raw.data());
        pos_ += sizeof(T);
        if constexpr (std::endian::native == std::endian::little) {
            std::reverse(raw.begin(), raw.end());
        }
        std::memcpy(&value, raw.data(), sizeof(T));
        return true;
    }
};

inline std::optional<GDR2Macro> parseGDR2(std::span<std::uint8_t const> bytes, std::string& error) {
    constexpr std::size_t kMaxFileBytes = 32u * 1024u * 1024u;
    constexpr std::uint64_t kMaxInputs = 10000;
    constexpr std::uint64_t kMaxDeaths = 100000;
    constexpr std::uint64_t kMaxTick = 100000000;
    auto fail = [&](char const* message) -> std::optional<GDR2Macro> {
        error = message;
        return std::nullopt;
    };

    if (bytes.size() < 3 || bytes.size() > kMaxFileBytes) return fail("Invalid GDR2 file size");
    if (bytes[0] != 'G' || bytes[1] != 'D' || bytes[2] != 'R') return fail("Not a GDR2/GDR replay file");

    GDR2Reader reader(bytes.subspan(3));
    GDR2Macro macro;
    std::uint64_t formatVersion{}, gameVersion{}, seed{}, coins{}, botVersion{}, levelId{};
    std::uint64_t extensionSize{}, deathCount{}, inputCount{}, p1InputCount{};
    float duration{};
    std::string description;
    bool ldm{};

    // Wire layout follows maxnut/GDReplayFormat's v2 writer: strings and
    // integral values are LEB128 length/value encoded; duration is float32,
    // framerate is float64, and bools are one raw byte (all fixed-width values
    // are big-endian).
    if (!reader.readVarint(formatVersion) || formatVersion != 2)
        return fail("Unsupported GDR format version (expected v2)");
    if (!reader.readString(macro.inputTag) || !reader.readString(macro.author) ||
        !reader.readString(description) || !reader.readBigEndian(duration) ||
        !reader.readVarint(gameVersion) || !reader.readBigEndian(macro.framerate) ||
        !reader.readVarint(seed) || !reader.readVarint(coins) ||
        !reader.readBool(ldm) || !reader.readBool(macro.platformer) ||
        !reader.readString(macro.botName) || !reader.readVarint(botVersion) ||
        !reader.readVarint(levelId) || !reader.readString(macro.levelName, 1024)) {
        return fail("Truncated or malformed GDR2 metadata");
    }

    if (gameVersion > std::numeric_limits<std::uint32_t>::max() ||
        levelId > std::numeric_limits<std::uint32_t>::max())
        return fail("GDR2 metadata value is out of range");
    (void)seed;
    (void)coins;
    (void)botVersion;
    (void)ldm;
    (void)description;
    macro.gameVersion = static_cast<std::uint32_t>(gameVersion);
    macro.levelId = levelId;
    macro.durationSeconds = duration;

    if (macro.gameVersion != 0 && macro.gameVersion != 22081)
        return fail("This macro was not recorded on Geometry Dash 2.2081");
    if (!std::isfinite(macro.framerate) || std::abs(macro.framerate - 240.0) > 0.001)
        return fail("Only 240 TPS GDR2 macros are supported by the frame scanner");
    if (macro.platformer)
        return fail("Platformer GDR2 macros are not supported; use a classic level macro");
    if (!std::isfinite(macro.durationSeconds) || macro.durationSeconds < 0.0)
        return fail("Invalid GDR2 duration");

    if (!reader.readVarint(extensionSize) || extensionSize > reader.remaining() ||
        !reader.skip(static_cast<std::size_t>(extensionSize)))
        return fail("Invalid GDR2 replay extension block");

    if (!reader.readVarint(deathCount) || deathCount > kMaxDeaths)
        return fail("Invalid GDR2 death-frame count");
    std::uint64_t deathFrame = 0;
    for (std::uint64_t i = 0; i < deathCount; ++i) {
        std::uint64_t delta{};
        if (!reader.readVarint(delta) || delta > kMaxTick - deathFrame)
            return fail("Malformed GDR2 death-frame data");
        deathFrame += delta;
    }
    if (deathCount != 0)
        return fail("This GDR2 contains death markers; import a single completed route instead");

    if (!reader.readVarint(inputCount) || !reader.readVarint(p1InputCount) ||
        inputCount == 0 || inputCount > kMaxInputs || p1InputCount > inputCount)
        return fail("Invalid GDR2 input count");

    macro.hasInputExtensions = !macro.inputTag.empty();
    macro.tape.reserve(static_cast<std::size_t>(inputCount));
    std::array<std::uint64_t, 2> previousFrame{};

    for (std::uint64_t i = 0; i < inputCount; ++i) {
        std::uint64_t packed{};
        if (!reader.readVarint(packed)) return fail("Truncated GDR2 input stream");

        bool player2 = i >= p1InputCount;
        auto playerIndex = player2 ? 1u : 0u;
        bool down = (packed & 1u) != 0;
        std::uint64_t delta = packed >> 1u;
        if (delta > kMaxTick - previousFrame[playerIndex])
            return fail("GDR2 input frame is out of range");
        auto frame = previousFrame[playerIndex] + delta;
        previousFrame[playerIndex] = frame;

        if (macro.hasInputExtensions) {
            std::uint64_t inputExtensionSize{};
            if (!reader.readVarint(inputExtensionSize) || inputExtensionSize > reader.remaining() ||
                !reader.skip(static_cast<std::size_t>(inputExtensionSize)))
                return fail("Invalid GDR2 input extension block");
        }

        macro.tape.push_back({static_cast<Tick>(frame), 1, !player2, down});
    }

    if (!reader.empty()) return fail("Unexpected trailing data in GDR2 file");
    std::stable_sort(macro.tape.begin(), macro.tape.end(),
        [](Input const& a, Input const& b) { return a.tick < b.tick; });

    std::array<bool, 2> held{};
    for (auto const& input : macro.tape) {
        auto player = input.player1 ? 0u : 1u;
        if (held[player] == input.down)
            return fail("GDR2 contains duplicate or out-of-order press/release states");
        held[player] = input.down;
    }

    auto lastTick = static_cast<std::uint64_t>(macro.tape.back().tick);
    auto durationTicks = static_cast<long double>(macro.durationSeconds) * macro.framerate;
    if (durationTicks > static_cast<long double>(kMaxTick))
        return fail("GDR2 duration is too long for the scanner");
    auto durationEnd = durationTicks > 0.0L
        ? static_cast<std::uint64_t>(std::llround(durationTicks)) : 0u;
    macro.endTick = static_cast<Tick>(std::max(lastTick, durationEnd));
    if (macro.endTick < 0 || static_cast<std::uint64_t>(macro.endTick) > kMaxTick)
        return fail("GDR2 replay duration is out of range");

    error.clear();
    return macro;
}
} // namespace fw
