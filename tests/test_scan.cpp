#include "../src/WindowScan.hpp"
#include "../src/WindowFeedback.hpp"
#include "../src/RouteStore.hpp"
#include <sstream>
#include <cassert>
#include <iostream>
using namespace fw;

int main() {
    std::vector<Input> tape{{10,1,true,true},{20,1,true,false},{30,1,true,true},{40,1,true,false}};
    Scanner scan(tape, 5, true);
    assert(scan.trial() && !scan.trial()->event);
    scan.submit(true);
    while (!scan.done()) {
        auto t = *scan.trial();
        // Synthetic deterministic acceptance: [-2,+3] inclusive for every event.
        auto shifted = shiftedTape(tape,t);
        assert(shifted.size()==tape.size());
        scan.submit(t.offset>=-2 && t.offset<=3);
    }
    assert(scan.measured()==4 && !scan.baselineFailed());
    for (auto const& w:scan.results()) assert(w && w->width()==6 && !w->capped);
    auto hist=summarize(scan.results(), 2);
    assert(hist.exact[5]==2 && hist.counted==2);
    Scanner failed(tape,5,true); failed.submit(false);
    assert(failed.done() && failed.baselineFailed() && !failed.results()[0]);
    Scanner capped(tape,2,false); capped.submit(true);
    while(!capped.done()) capped.submit(true);
    assert(capped.total()==2 && capped.results()[0]->capped && capped.results()[0]->width()==5);
    assert(!capped.results()[1]);
    assert(summarize(capped.results(),4).capped==2);
    assert(!validShift(tape,0,-11));
    assert(!validShift(tape,0,11));
    assert(validShift(tape,0,10));
    std::vector<Input> bounds{{0,1,true,true},{1,1,true,false}};
    Scanner bounded(bounds,2,true); bounded.submit(true);
    while(!bounded.done()) bounded.submit(true);
    assert(bounded.results()[0]->width()==2 && !bounded.results()[0]->capped);
    std::vector<Input> cross{{5,1,true,true},{6,1,false,true}};
    auto moved=shiftedTape(cross,Trial{0,2});
    assert(moved[0].player1==false && moved[1].tick==7);
    Histogram large; large.add(Window{10,11,false}); assert(large.over20==1);
    // Exact width-to-bucket and sound mapping; wider and capped values excluded.
    constexpr std::array<int, 12> expected{0,1,2,3,4,4,5,5,6,6,6,6};
    std::vector<std::optional<Window>> windows;
    for (int width=1; width<=12; ++width) {
        Window w{width-1,0,false};
        assert(groupFor(w) && *groupFor(w) == static_cast<std::size_t>(expected[width-1]));
        windows.push_back(w);
    }
    windows.push_back(Window{12,0,false});
    windows.push_back(Window{1,1,true});
    windows.push_back(std::nullopt);
    GroupCounts expectedCounts{1,1,1,1,2,2,4};
    assert(groupedCounts(windows,windows.size())==expectedCounts);
    GroupCounts prefixCounts{1,1,1,1,1,0,0};
    assert(groupedCounts(windows,5)==prefixCounts);
    assert(!groupFor(Window{12,0,false}) && !groupFor(Window{1,1,true}));
    assert(groups[0].rgb==0xfe6151 && groups[1].rgb==0xfdb551 && groups[2].rgb==0xfff57e);
    assert(groups[3].rgb==0xffffff && groups[4].rgb==0x87ed8e && groups[5].rgb==0x70c2fc && groups[6].rgb==0x767ef6);
    assert(groups[0].sound=="d1.mp3" && groups[1].sound=="d2.mp3" && groups[2].sound=="d3.mp3" &&
           groups[3].sound=="d4.mp3" && groups[4].sound=="d56.mp3" && groups[5].sound=="d78.mp3" && groups[6].sound=="d912.mp3");
    auto h=fingerprint("Level 1","abc","123");
    assert(h!=fingerprint("Level 1","def","123") && h!=fingerprint("Level 1","abc","124"));
    Route route{h,"Level \"1\"",100,tape,scan.results(),true,true,42,"Level \"1\""};
    std::stringstream encoded;
    assert(writeRoute(encoded,route));
    auto restored=readRoute(encoded);
    assert(restored && restored->fingerprint==h && restored->name==route.name && restored->tape==tape &&
           restored->endTick==100 && restored->windows.size()==tape.size() && restored->practiceMode &&
           restored->importedGdr2 && restored->sourceLevelId==42 && restored->sourceLevelName==route.sourceLevelName);
    for (auto const& w:restored->windows) assert(w && w->width()==6);
    route.windows.clear();
    std::stringstream unscanned;
    assert(writeRoute(unscanned,route));
    auto restoredUnscanned = readRoute(unscanned);
    assert(restoredUnscanned && restoredUnscanned->windows.empty() && restoredUnscanned->practiceMode);
    std::istringstream legacy("FWC2-2.2081 123 \"x\" 100 2 0\n10 1 1 1 0\n20 1 1 0 0\n");
    auto legacyRoute = readRoute(legacy);
    assert(legacyRoute && !legacyRoute->practiceMode && !legacyRoute->importedGdr2 && legacyRoute->tape.size() == 2);
    std::istringstream legacy3("FWC3-2.2081 123 \"x\" 100 2 0 1\n10 1 1 1 0\n20 1 1 0 0\n");
    auto legacy3Route = readRoute(legacy3);
    assert(legacy3Route && legacy3Route->practiceMode && !legacy3Route->importedGdr2);
    Route pendingGDR2{0,"Test Level",100,tape,{},false,true,42,"Test Level"};
    std::stringstream pendingEncoded;
    assert(writeRoute(pendingEncoded,pendingGDR2));
    auto pendingRestored = readRoute(pendingEncoded);
    assert(pendingRestored && pendingRestored->fingerprint==0 && pendingRestored->importedGdr2 &&
           pendingRestored->sourceLevelId==42 && pendingRestored->sourceLevelName=="Test Level");
    Route rawImported{987,"Eclipse raw events",713,
        {{1,1,true,false},{81,1,true,true},{123,1,true,false},{158,1,true,false}},
        {},false,true,0,"frame window test 2"};
    std::stringstream rawEncoded;
    assert(writeRoute(rawEncoded, rawImported));
    auto rawRestored = readRoute(rawEncoded);
    assert(rawRestored && rawRestored->importedGdr2 && rawRestored->tape == rawImported.tape);
    std::istringstream invalid("FWC2-2.2081 123 \"x\" 100 2 0\n20 1 1 1 0\n10 1 1 0 0\n");
    assert(!readRoute(invalid));
    std::istringstream duplicate("FWC2-2.2081 123 \"x\" 100 2 0\n10 1 1 1 0\n20 1 1 1 0\n");
    assert(!readRoute(duplicate));
    std::cout << "All frame-window scan, grouping and route-storage tests passed.\n";
}
