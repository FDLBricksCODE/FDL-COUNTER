#include "../src/GDR2.hpp"
#include <array>
#include <cassert>
#include <bit>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

using namespace fw;

static void varint(std::vector<std::uint8_t>& out, std::uint64_t value) {
    while (value >= 0x80) {
        out.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<std::uint8_t>(value));
}
static void string(std::vector<std::uint8_t>& out, std::string const& value) {
    varint(out, value.size());
    out.insert(out.end(), value.begin(), value.end());
}
template <typename T>
static void bigEndian(std::vector<std::uint8_t>& out, T value) {
    std::array<std::uint8_t, sizeof(T)> bytes{};
    std::memcpy(bytes.data(), &value, sizeof(T));
    if constexpr (std::endian::native == std::endian::little)
        std::reverse(bytes.begin(), bytes.end());
    out.insert(out.end(), bytes.begin(), bytes.end());
}
static std::vector<std::uint8_t> makeMacro(double fps = 240.0, bool platformer = false,
                                            bool extensions = true, std::uint32_t gameVersion = 22081) {
    std::vector<std::uint8_t> out{'G','D','R'};
    varint(out, 2); // GDR format version
    string(out, extensions ? "test-input-ext" : "");
    string(out, "FDLBricks");
    string(out, "test replay");
    bigEndian(out, 1.0f); // duration seconds
    varint(out, gameVersion);
    bigEndian(out, fps);
    varint(out, 0); // seed
    varint(out, 0); // coins
    out.push_back(0); // LDM
    out.push_back(platformer ? 1 : 0);
    string(out, "TestBot");
    varint(out, 1); // bot version
    varint(out, 42); // level ID
    string(out, "Test Level");
    varint(out, 2); // replay extension bytes
    out.push_back(0xaa); out.push_back(0xbb);
    varint(out, 0); // deaths
    varint(out, 4); // total input count
    varint(out, 3); // player 1 input count
    // P1: press at 2, release at 5, press at 9.
    for (auto packed : {std::uint64_t{5}, std::uint64_t{6}, std::uint64_t{9}}) {
        varint(out, packed);
        if (extensions) { varint(out, 1); out.push_back(0x55); }
    }
    // P2: press at frame 4 (its own delta stream starts from zero).
    varint(out, 9);
    if (extensions) { varint(out, 0); }
    return out;
}

static std::vector<std::uint8_t> eclipseFrameWindowTest2() {
    // Exact bytes from the user-supplied FRAMEWINDOWTEST2.gdr2 (EclipseBot).
    return {
        0x47,0x44,0x52,0x02,0x00,0x0a,0x66,0x64,0x6c,0x62,0x72,0x69,0x63,0x6b,0x73,0x32,
        0x00,0x40,0x3e,0x22,0x22,0x00,0x40,0x6e,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x0a,0x45,0x63,0x6c,0x69,0x70,0x73,0x65,0x42,0x6f,0x74,0x01,0x00,0x13,
        0x66,0x72,0x61,0x6d,0x65,0x20,0x77,0x69,0x6e,0x64,0x6f,0x77,0x20,0x74,0x65,0x73,
        0x74,0x20,0x32,0x00,0x00,0x10,0x10,0x02,0xa1,0x01,0x54,0x46,0x89,0x01,0x68,0x6c,
        0x55,0x6e,0x4f,0x40,0x1d,0x24,0x66,0x75,0x90,0x01
    };
}

int main() {
    std::string error;
    auto eclipseBytes = eclipseFrameWindowTest2();
    auto eclipse = parseGDR2(eclipseBytes, error);
    assert(eclipse && error.empty());
    assert(eclipse->author == "fdlbricks2" && eclipse->botName == "EclipseBot");
    assert(eclipse->levelName == "frame window test 2" && eclipse->levelId == 0);
    assert(eclipse->gameVersion == 0 && eclipse->framerate == 240.0);
    assert(eclipse->tape.size() == 16 && eclipse->endTick == 713);
    constexpr std::array<Tick, 16> eclipseTicks{
        1,81,123,158,226,278,332,374,429,468,500,514,532,583,641,713
    };
    constexpr std::array<bool, 16> eclipseDown{
        false,true,false,false,true,false,false,true,false,true,false,true,false,false,true,false
    };
    for (std::size_t i = 0; i < eclipse->tape.size(); ++i) {
        assert(eclipse->tape[i].tick == eclipseTicks[i]);
        assert(eclipse->tape[i].down == eclipseDown[i]);
        assert(eclipse->tape[i].player1 && eclipse->tape[i].button == 1);
    }
    Scanner eclipsePresses(eclipse->tape, 20, false);
    Scanner eclipseAllEdges(eclipse->tape, 20, true);
    assert(eclipsePresses.total() == 6); // Only press events are counted by default.
    assert(eclipseAllEdges.total() == 16); // Releases remain available as an opt-in.
    auto bytes = makeMacro();
    auto parsed = parseGDR2(bytes, error);
    assert(parsed && error.empty());
    assert(parsed->gameVersion == 22081 && parsed->framerate == 240.0);
    assert(parsed->levelId == 42 && parsed->levelName == "Test Level");
    assert(parsed->author == "FDLBricks" && parsed->botName == "TestBot");
    assert(parsed->hasInputExtensions && parsed->endTick == 240);
    assert(parsed->tape.size() == 4);
    assert((parsed->tape[0] == Input{2, 1, true, true}));
    assert((parsed->tape[1] == Input{4, 1, false, true}));
    assert((parsed->tape[2] == Input{5, 1, true, false}));
    assert((parsed->tape[3] == Input{9, 1, true, true}));

    auto noExtensions = parseGDR2(makeMacro(240.0, false, false), error);
    assert(noExtensions && !noExtensions->hasInputExtensions && noExtensions->tape.size() == 4);

    auto wrongFPS = parseGDR2(makeMacro(120.0), error);
    assert(!wrongFPS && error.find("240 TPS") != std::string::npos);
    auto platformer = parseGDR2(makeMacro(240.0, true), error);
    assert(!platformer && error.find("Platformer") != std::string::npos);
    auto wrongGame = parseGDR2(makeMacro(240.0, false, true, 22074), error);
    assert(!wrongGame && error.find("2.2081") != std::string::npos);
    bytes.pop_back();
    assert(!parseGDR2(bytes, error));

    std::cout << "All GDR2 binary import tests passed.\n";
}
