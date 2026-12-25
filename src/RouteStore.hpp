#pragma once
#include "WindowScan.hpp"
#include <istream>
#include <ostream>
#include <iomanip>
#include <string>
#include <string_view>
namespace fw {
struct Route {
    std::uint64_t fingerprint{};
    std::string name;
    Tick endTick{};
    std::vector<Input> tape;
    // An empty vector means recorded but not scanned.
    std::vector<std::optional<Window>> windows;
    // Practice recordings begin at the saved checkpoint and must be replayed
    // from the same mode/checkpoint context.
    bool practiceMode{};
    // Imported GDR2 routes can be queued from the main menu before a level
    // fingerprint is available. The metadata is used to bind them on entry.
    bool importedGdr2{};
    std::uint64_t sourceLevelId{};
    std::string sourceLevelName;
};
inline std::uint64_t fingerprint(std::string_view name, std::string_view data, std::string_view id) {
    std::uint64_t h = 14695981039346656037ull;
    for (auto s : {name, data, id}) {
        for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
        h ^= 0xff; h *= 1099511628211ull;
    }
    return h;
}
inline bool writeRoute(std::ostream& out, Route const& r) {
    if (r.tape.empty() || r.tape.size() > 10000 ||
        (!r.windows.empty() && r.windows.size() != r.tape.size())) return false;
    out << "FWC4-2.2081 " << r.fingerprint << ' ' << std::quoted(r.name) << ' '
        << r.endTick << ' ' << r.tape.size() << ' ' << (!r.windows.empty() ? 1 : 0)
        << ' ' << (r.practiceMode ? 1 : 0) << ' ' << (r.importedGdr2 ? 1 : 0)
        << ' ' << r.sourceLevelId << ' ' << std::quoted(r.sourceLevelName) << '\n';
    for (std::size_t i=0;i<r.tape.size();++i) {
        auto e=r.tape[i];
        out << e.tick << ' ' << e.button << ' ' << e.player1 << ' ' << e.down;
        if (!r.windows.empty() && r.windows[i]) {
            auto w=*r.windows[i];
            out << " 1 " << w.earlier << ' ' << w.later << ' ' << w.capped;
        } else out << " 0";
        out << '\n';
    }
    return static_cast<bool>(out);
}
inline std::optional<Route> readRoute(std::istream& in) {
    Route r;
    std::string magic;
    std::size_t n{};
    int scanned{};
    if (!(in >> magic >> r.fingerprint >> std::quoted(r.name) >> r.endTick >> n >> scanned)
        || (magic != "FWC2-2.2081" && magic != "FWC3-2.2081" && magic != "FWC4-2.2081")
        || r.name.size() > 1024 || r.endTick < 0
        || r.endTick > 100000000 || n == 0 || n > 10000 || (scanned != 0 && scanned != 1)) return {};
    if (magic == "FWC3-2.2081" || magic == "FWC4-2.2081") {
        int practice{};
        if (!(in >> practice) || (practice != 0 && practice != 1)) return {};
        r.practiceMode = practice != 0;
    }
    if (magic == "FWC4-2.2081") {
        int imported{};
        if (!(in >> imported >> r.sourceLevelId >> std::quoted(r.sourceLevelName)) ||
            (imported != 0 && imported != 1) || r.sourceLevelId > 0xffffffffull ||
            r.sourceLevelName.size() > 1024) return {};
        r.importedGdr2 = imported != 0;
    }
    r.tape.reserve(n);
    if (scanned) r.windows.resize(n);
    Tick prev=-1;
    std::array<bool,2> held{};
    for (std::size_t i=0;i<n;++i) {
        Input e;
        int p{}, d{}, has{};
        if (!(in >> e.tick >> e.button >> p >> d >> has) || e.tick < prev || e.tick < 0
            || e.tick > r.endTick || e.button != 1 || (p!=0 && p!=1) || (d!=0 && d!=1)
            || (has!=0 && has!=1) || (!scanned && has)) return {};
        e.player1=p!=0; e.down=d!=0;
        if (!r.importedGdr2) {
            if (held[p] == e.down) return {};
            held[p]=e.down;
        }
        prev=e.tick;
        r.tape.push_back(e);
        if (has) {
            Window w;
            int capped{};
            if (!(in >> w.earlier >> w.later >> capped) || w.earlier < 0 || w.earlier > 60
                || w.later < 0 || w.later > 60 || (capped!=0 && capped!=1)) return {};
            w.capped=capped!=0;
            r.windows[i]=w;
        }
    }
    std::string trailing;
    if (in >> trailing) return {};
    return r;
}
} // namespace fw
