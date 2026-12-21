#include "../src/WindowScan.hpp"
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
    std::cout << "All frame-window scan tests passed.\n";
}
