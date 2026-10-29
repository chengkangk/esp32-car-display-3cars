#include "../components/CarDisplay/CarAutoProfile.hpp"
#include <iostream>
#include <stdexcept>

static void check(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
int main() {
    try {
        CarAutoProfile p;
        car_perf_stats_t stats{};
        const uint32_t start = 0xfffffff0u;
        p.begin(start, 7, true, 100, 1, stats);
        check(!p.observe(start+100,7,true,105,0,true,stats,0), "Early row");
        for (unsigned second=1; second<=30; ++second) {
            stats.frames += 25; stats.auto_prepared += 25;
            check(p.observe(start+1000*second,7,true,100+second,2,true,stats,48000), "Missing interval");
        }
        check(!p.active && p.complete && p.count == 31, "Full 30s run did not freeze");
        check(p.rows[1].min_depth == 0 && p.rows[1].max_depth == 2, "Queue range lost");
        check(p.rows[30].tick-p.rows[0].tick == 30000 && p.rows[30].totals.frames == 750, "Clock rollover/counts");
        check(!p.observe(start+40000,7,true,200,3,true,stats,0) && p.count==31, "Frozen run overwritten");
        p.begin(0,7,false,0,-1,stats);
        check(p.observe(1200,8,false,1,1,true,stats,0) && !p.active && !p.complete, "Epoch change not cancelled");
        p.begin(0,7,false,0,-1,stats);
        check(p.observe(400,7,true,1,1,true,stats,0) && !p.active && !p.complete, "Format change not cancelled");
        p.begin(0,7,false,0,-1,stats);
        check(p.observe(0,7,false,0,0,false,stats,0) && !p.active && !p.complete, "Pause not cancelled");
        p.begin(0,7,false,0,1,stats);
        check(p.observe(2500,7,false,1,1,true,stats,90000) && p.rows[1].tick==2500,
              "Delayed sample fabricated nominal 1s interval");
        std::cout << "PASS: normal Auto 30s profile, queue range, clock wrap, cancellations, frozen capture, actual spans\n";
    } catch (const std::exception &e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
}
