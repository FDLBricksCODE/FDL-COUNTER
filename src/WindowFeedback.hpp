#pragma once
#include "WindowScan.hpp"
#include <array>
#include <cstdint>
#include <string_view>
namespace fw {
struct Group {
    int min, max;
    std::string_view label;
    std::string_view sound;
    std::uint32_t rgb;
};
inline constexpr std::array<Group, 7> groups{{
    {1,1,"1","d1.mp3",0xfe6151},
    {2,2,"2","d2.mp3",0xfdb551},
    {3,3,"3","d3.mp3",0xfff57e},
    {4,4,"4","d4.mp3",0xffffff},
    {5,6,"5-6","d56.mp3",0x87ed8e},
    {7,8,"7-8","d78.mp3",0x70c2fc},
    {9,12,"9-12","d912.mp3",0x767ef6}
}};
inline std::optional<std::size_t> groupFor(Window w) {
    if (w.capped) return std::nullopt; // never present a lower bound as an exact result
    for (std::size_t i = 0; i < groups.size(); ++i)
        if (w.width() >= groups[i].min && w.width() <= groups[i].max) return i;
    return std::nullopt;
}
using GroupCounts = std::array<unsigned, groups.size()>;
inline GroupCounts groupedCounts(std::vector<std::optional<Window>> const& windows, std::size_t prefix) {
    GroupCounts counts{};
    for (std::size_t i = 0; i < std::min(prefix, windows.size()); ++i)
        if (windows[i])
            if (auto group = groupFor(*windows[i])) ++counts[*group];
    return counts;
}
} // namespace fw
