// core/ scheduler tests: reference counting, visibility rules, intervals (CTest runs them; no platform code).
#include "layout.h"
#include "scheduler.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

#define CHECK(expr)                                                              \
    do {                                                                         \
        if (!(expr)) {                                                           \
            std::printf("FAIL line %d: %s\n", __LINE__, #expr);                  \
            ++failures;                                                          \
        }                                                                        \
    } while (false)

using namespace frame_perf_overlay;
using W = WidgetType;
using S = SourceId;

// 3 sources, 3 widgets. CpuLoad is shared by Cpu and General; Ram has two metrics (shortest interval wins).
const std::vector<MetricDef> kDefs = {
    {1, "cpu.a", "", W::Cpu, S::CpuLoad, 500, WireType::F32},
    {2, "cpu.shared", "", W::General, S::CpuLoad, 1000, WireType::F32},
    {3, "gpu.busy", "", W::GpuRam, S::GpuClock, 2000, WireType::F32},
    {4, "ram.used", "", W::GpuRam, S::Ram, 2000, WireType::F32},
    {5, "ram.total", "", W::GpuRam, S::Ram, 1000, WireType::F32},
};

struct Counts {
    int cpu = 0, gpu = 0, ram = 0;
    bool lastCpuResumed = false;
    std::vector<bool> cpuResumed;
};

struct Rig {
    Scheduler sched {kDefs};
    Counts c;
    double now = 0.0;
    Rig() {
        sched.addSource(S::CpuLoad, [this](double, bool resumed) {
            ++c.cpu;
            c.lastCpuResumed = resumed;
            c.cpuResumed.push_back(resumed);
        });
        sched.addSource(S::GpuClock, [this](double, bool) { ++c.gpu; });
        sched.addSource(S::Ram, [this](double, bool) { ++c.ram; });
    }
    /** Runs the scheduler on a 500 ms tick for the given number of ticks. */
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            sched.runDue(now);
            now += 0.5;
        }
    }
    void look() {
        DemandInputs d;
        d.editorOpen = true;
        sched.setDemand(d);
    }
};

void testNothingWithoutWidgets() {
    Rig r;
    r.look();
    r.run(10);
    CHECK(r.c.cpu == 0 && r.c.gpu == 0 && r.c.ram == 0);
    CHECK(r.sched.refCount(S::CpuLoad) == 0);
}

void testEnableDisable() {
    Rig r;
    r.look();
    r.sched.setEnabledWidgets({W::Cpu});
    CHECK(r.sched.refCount(S::CpuLoad) == 1);
    CHECK(r.sched.refCount(S::GpuClock) == 0);
    r.run(4);
    CHECK(r.c.cpu == 4);  // 500 ms source, 500 ms ticks
    CHECK(r.sched.readCount(S::CpuLoad) == 4);
    CHECK(r.c.gpu == 0);

    r.sched.setEnabledWidgets({});
    CHECK(r.sched.refCount(S::CpuLoad) == 0);
    const int frozen = r.c.cpu;
    r.run(10);
    CHECK(r.c.cpu == frozen);
}

void testSharedSource() {
    Rig r;
    r.look();
    r.sched.setEnabledWidgets({W::Cpu, W::General});
    CHECK(r.sched.refCount(S::CpuLoad) == 2);
    r.sched.setEnabledWidgets({W::General});
    CHECK(r.sched.refCount(S::CpuLoad) == 1);
    r.run(4);
    CHECK(r.c.cpu > 0);
}

void testTwoInstances() {
    Rig r;
    r.look();
    r.sched.setEnabledWidgets({W::Cpu, W::Cpu});
    CHECK(r.sched.refCount(S::CpuLoad) == 2);
}

void testVisibility() {
    Rig r;
    r.sched.setEnabledWidgets({W::Cpu});

    DemandInputs d;
    d.hudShown = true;
    d.hmdInUse = false;
    r.sched.setDemand(d);
    r.run(4);
    CHECK(r.c.cpu == 0);  // shown but headset in standby

    d.hmdInUse = true;
    r.sched.setDemand(d);
    r.run(4);
    CHECK(r.c.cpu == 4);

    d.hudShown = false;
    r.sched.setDemand(d);
    const int frozen = r.c.cpu;
    r.run(6);
    CHECK(r.c.cpu == frozen);
}

void testSingleSignals() {
    // the editor alone is enough; the HUD alone (headset in standby) is not
    {
        Rig r;
        r.sched.setEnabledWidgets({W::Cpu});
        DemandInputs d;
        d.editorOpen = true;
        r.sched.setDemand(d);
        r.run(4);
        CHECK(r.c.cpu == 4);

        r.sched.setDemand(DemandInputs {});
        const int frozen = r.c.cpu;
        r.run(10);
        CHECK(r.c.cpu == frozen);
    }
    {
        Rig r;
        r.sched.setEnabledWidgets({W::Cpu});
        DemandInputs d;
        d.hmdInUse = true;  // on the head, but the HUD is off
        r.sched.setDemand(d);
        r.run(4);
        CHECK(r.c.cpu == 0);
    }
}

void testResumed() {
    Rig r;
    r.look();
    r.sched.setEnabledWidgets({W::Cpu});
    r.run(3);
    CHECK(r.c.cpuResumed.size() == 3);
    CHECK(r.c.cpuResumed.size() == 3 && r.c.cpuResumed[0] && !r.c.cpuResumed[1] && !r.c.cpuResumed[2]);

    // pause, then reactivate: first read is resumed again
    r.sched.setDemand(DemandInputs {});
    r.run(4);
    r.look();
    r.c.cpuResumed.clear();
    r.run(3);
    CHECK(r.c.cpuResumed.size() == 3);
    CHECK(r.c.cpuResumed.size() == 3 && r.c.cpuResumed[0] && !r.c.cpuResumed[1] && !r.c.cpuResumed[2]);
}

void testIntervals() {
    Rig r;
    CHECK(std::fabs(r.sched.interval(S::CpuLoad) - 0.5) < 1e-9);  // shortest of 500 / 1000
    CHECK(std::fabs(r.sched.interval(S::GpuClock) - 2.0) < 1e-9);
    CHECK(std::fabs(r.sched.interval(S::Ram) - 1.0) < 1e-9);       // shortest of 2000 / 1000
    CHECK(r.sched.interval(S::Fan) == 0.0);                        // no metric uses it

    CHECK(std::isinf(r.sched.nextDue(0.0)));  // nothing active

    r.look();
    r.sched.setEnabledWidgets({W::GpuRam});
    r.run(8);  // 4 seconds of 500 ms ticks
    CHECK(r.c.gpu == 2);  // reads at t=0 and t=2 only (t=4 not reached)
    CHECK(r.c.ram == 4);  // 1 s interval: t=0,1,2,3
    CHECK(!std::isinf(r.sched.nextDue(r.now)));

    r.sched.setEnabledWidgets({});
    CHECK(std::isinf(r.sched.nextDue(r.now)));
}

/** Runs the scheduler over `seconds` of fake time in `step` increments from `*now`. @return reads of `source` */
uint64_t readsOver(Rig& r, double* now, double seconds, double step, S source) {
    const uint64_t before = r.sched.readCount(source);
    const int n = static_cast<int>(std::lround(seconds / step));
    for (int i = 0; i < n; ++i) {
        r.sched.runDue(*now);
        *now += step;
    }
    return r.sched.readCount(source) - before;
}

// setUpdateInterval moves the sources with a 500 ms (per update) metric and leaves the fixed ones alone
void testUpdateInterval() {
    // kDefs: CpuLoad has a 500 ms metric (per update); GpuClock is a fixed 2 s; Ram is 1 s / 2 s
    {
        Rig r;
        r.look();
        r.sched.setEnabledWidgets({W::Cpu, W::GpuRam});
        r.sched.setUpdateInterval(0.1);
        CHECK(std::fabs(r.sched.interval(S::CpuLoad) - 0.1) < 1e-9);
        CHECK(std::fabs(r.sched.interval(S::GpuClock) - 2.0) < 1e-9);
        CHECK(std::fabs(r.sched.interval(S::Ram) - 1.0) < 1e-9);
        double now = 0.0;
        const uint64_t cpu = readsOver(r, &now, 2.1, 0.1, S::CpuLoad);  // ticks at 0.0 .. 2.0
        CHECK(cpu == 21);  // every 100 ms tick
        CHECK(r.sched.readCount(S::GpuClock) == 2);  // t = 0 and t = 2: still 2 s
    }
    {
        Rig r;
        r.look();
        r.sched.setEnabledWidgets({W::Cpu});
        r.sched.setUpdateInterval(1.0);
        double now = 0.0;
        const uint64_t cpu = readsOver(r, &now, 5.0, 0.1, S::CpuLoad);
        CHECK(cpu >= 5 && cpu <= 6);  // every second
    }

    // A caller polling faster than the interval (every 20 ms) still reads a 100 ms source about 10 times a second,
    // not 20: the early-read slack is at most a quarter of the interval
    {
        Rig r;
        r.look();
        r.sched.setEnabledWidgets({W::Cpu});
        r.sched.setUpdateInterval(0.1);
        double now = 0.0;
        const uint64_t cpu = readsOver(r, &now, 1.0, 0.02, S::CpuLoad);
        CHECK(cpu >= 9 && cpu <= 11);
    }

    // Shortening after a read takes effect at lastRead + the new interval, not after the old one
    {
        Rig r;
        r.look();
        r.sched.setEnabledWidgets({W::Cpu});
        r.sched.setUpdateInterval(5.0);
        r.sched.runDue(0.0);  // the baseline read, then the quick refill read
        r.sched.runDue(0.25);
        CHECK(r.sched.readCount(S::CpuLoad) == 2);
        r.sched.runDue(1.0);
        CHECK(r.sched.readCount(S::CpuLoad) == 2);  // 5 s: not due
        r.sched.setUpdateInterval(0.1);
        r.sched.runDue(1.05);
        CHECK(r.sched.readCount(S::CpuLoad) == 3);  // lastRead (0.25) + 0.1 has long passed
        r.sched.runDue(1.06);  // just read at 1.05: the next one is a tick away
        CHECK(r.sched.readCount(S::CpuLoad) == 3);
        r.sched.runDue(1.20);
        CHECK(r.sched.readCount(S::CpuLoad) == 4);
    }

    // Zero and negative are ignored
    {
        Rig r;
        r.sched.setUpdateInterval(0.2);
        r.sched.setUpdateInterval(0.0);
        r.sched.setUpdateInterval(-3.0);
        CHECK(std::fabs(r.sched.interval(S::CpuLoad) - 0.2) < 1e-9);
    }

    // Demand gating still applies: nobody looking, no reads at any interval
    {
        Rig r;
        r.sched.setEnabledWidgets({W::Cpu});
        r.sched.setUpdateInterval(0.1);
        double now = 0.0;
        CHECK(readsOver(r, &now, 2.0, 0.1, S::CpuLoad) == 0);
        DemandInputs d;
        d.hudShown = true;  // shown but the headset is off the head
        r.sched.setDemand(d);
        CHECK(readsOver(r, &now, 2.0, 0.1, S::CpuLoad) == 0);
        d.hmdInUse = true;
        r.sched.setDemand(d);
        CHECK(readsOver(r, &now, 1.0, 0.1, S::CpuLoad) >= 9);
        d.hudShown = false;  // hidden again
        r.sched.setDemand(d);
        CHECK(readsOver(r, &now, 2.0, 0.1, S::CpuLoad) == 0);
    }
}

// A delta source (CPU %) shows nothing on its first read after a pause, so the second one comes within 0.25 s
// instead of a whole interval later; the other sources keep the full interval
void testResumeRefill() {
    Rig r;
    r.look();
    r.sched.setEnabledWidgets({W::Cpu, W::GpuRam});
    r.sched.setUpdateInterval(2.0);  // CpuLoad: 2 s; GpuClock stays a fixed 2 s
    double now = 0.0;
    for (int i = 0; i < 4; ++i, now += 0.05) r.sched.runDue(now);  // polled every 50 ms
    CHECK(r.c.cpu == 1 && r.c.gpu == 1);                           // the first reads, both "resumed"
    CHECK(r.c.cpuResumed.size() == 1 && r.c.cpuResumed[0]);
    for (int i = 0; i < 4; ++i, now += 0.05) r.sched.runDue(now);  // now = 0.4: past 0.25
    CHECK(r.c.cpu == 2 && !r.c.lastCpuResumed);                    // the refill read, a real delta
    CHECK(r.c.gpu == 1);                                           // GpuClock waits for its 2 s
    for (; now < 1.9; now += 0.05) r.sched.runDue(now);
    CHECK(r.c.cpu == 2 && r.c.gpu == 1);                           // back to the normal interval
    for (; now < 2.4; now += 0.05) r.sched.runDue(now);
    CHECK(r.c.cpu == 3 && r.c.gpu == 2);

    // A pause and a resume does it again; an interval below 0.25 s is simply the interval
    r.sched.setDemand(DemandInputs {});
    r.look();
    r.c.cpuResumed.clear();
    const int before = r.c.cpu;
    const double start = now;
    for (; now < start + 0.4; now += 0.05) r.sched.runDue(now);
    CHECK(r.c.cpu == before + 2);
    CHECK(r.c.cpuResumed.size() == 2 && r.c.cpuResumed[0] && !r.c.cpuResumed[1]);
    r.sched.setUpdateInterval(0.1);
    r.sched.setDemand(DemandInputs {});
    r.look();
    r.c.cpuResumed.clear();
    const int before2 = r.c.cpu;
    const double start2 = now;
    for (; now < start2 + 0.12; now += 0.05) r.sched.runDue(now);
    CHECK(r.c.cpu - before2 >= 2);  // second read within one 0.1 s interval, not 0.25
}

// The process scan and the HUD's own cost are deltas too: a resumed read gets its refill ~0.25 s later, and
// Uptime (an absolute value) doesn't
void testResumeRefillProcessesAndSelfCost() {
    const std::vector<MetricDef> defs = {
        {1, "proc.rows", "", W::CpuItems, S::Processes, 2000, WireType::I32},
        {2, "self.cpu", "", W::General, S::SelfCost, 2000, WireType::F32},
        {3, "uptime", "", W::General, S::Uptime, 2000, WireType::I32},
    };
    Scheduler sched {defs};
    std::vector<bool> proc, self, up;
    sched.addSource(S::Processes, [&](double, bool resumed) { proc.push_back(resumed); });
    sched.addSource(S::SelfCost, [&](double, bool resumed) { self.push_back(resumed); });
    sched.addSource(S::Uptime, [&](double, bool resumed) { up.push_back(resumed); });
    sched.setEnabledWidgets({W::CpuItems, W::General});
    DemandInputs d;
    d.editorOpen = true;
    sched.setDemand(d);
    double now = 0.0;
    for (; now < 0.4; now += 0.05) sched.runDue(now);
    CHECK(proc.size() == 2 && proc[0] && !proc[1]);  // the resumed read, then the refill
    CHECK(self.size() == 2 && self[0] && !self[1]);
    CHECK(up.size() == 1);                           // Uptime waits for its interval
    for (; now < 1.9; now += 0.05) sched.runDue(now);
    CHECK(proc.size() == 2 && self.size() == 2 && up.size() == 1);
    for (; now < 2.4; now += 0.05) sched.runDue(now);
    CHECK(proc.size() == 3 && self.size() == 3 && up.size() == 2);
}

// requestRead (the scene-app event): an early read only when the source is wanted
void testRequestRead() {
    const std::vector<MetricDef> defs = {
        {1, "app.key", "", W::General, S::SceneApp, 5000, WireType::ShortString},
    };
    int reads = 0;
    const auto rig = [&](Scheduler& sched, std::vector<W> widgets, bool look) {
        sched.addSource(S::SceneApp, [&reads](double, bool) { ++reads; });
        sched.setEnabledWidgets(widgets);
        DemandInputs d;
        d.hudShown = look;
        d.hmdInUse = look;
        sched.setDemand(d);
    };
    {  // wanted: one more read at once, and the 5 s cadence carries on
        Scheduler sched {defs};
        rig(sched, {W::General}, true);
        sched.runDue(0.0);
        CHECK(reads == 1);
        sched.runDue(1.0);
        CHECK(reads == 1);  // not due yet
        sched.requestRead(S::SceneApp);
        sched.runDue(1.05);
        CHECK(reads == 2);
        sched.runDue(3.0);
        CHECK(reads == 2);
        sched.runDue(6.2);
        CHECK(reads == 3);
    }
    reads = 0;
    {  // in the layout but nobody looking
        Scheduler sched {defs};
        rig(sched, {W::General}, false);
        sched.requestRead(S::SceneApp);
        sched.runDue(1.0);
        CHECK(reads == 0);
    }
    {  // looking but its widget isn't in the layout
        Scheduler sched {defs};
        rig(sched, {W::Cpu}, true);
        sched.requestRead(S::SceneApp);
        sched.runDue(1.0);
        CHECK(reads == 0);
    }
    {  // an invalid source is a no-op
        Scheduler sched {defs};
        rig(sched, {W::General}, true);
        sched.requestRead(S::None);
        sched.requestRead(S::Count);
        sched.runDue(0.0);
        CHECK(reads == 1);
    }
}

// A compact General doesn't show Uptime, the HUD cost or the app rows, so it doesn't make the scheduler read them
void testCompactGeneralReadsNothingExtra() {
    const std::vector<MetricDef> defs = {
        {1, "uptime", "", W::General, S::Uptime, 1000, WireType::I32},
        {2, "self.cpu", "", W::General, S::SelfCost, 1000, WireType::F32},
        {3, "app.key", "", W::General, S::SceneApp, 1000, WireType::ShortString},
        {4, "clock", "", W::General, S::Clock, 1000, WireType::I32},
    };
    struct General {
        Scheduler sched;
        int uptime = 0, self = 0, app = 0, clock = 0;
        std::vector<bool> uptimeResumed;
        double now = 0.0;
        explicit General(const std::vector<MetricDef>& d) : sched(d) {
            sched.addSource(S::Uptime, [this](double, bool resumed) {
                ++uptime;
                uptimeResumed.push_back(resumed);
            });
            sched.addSource(S::SelfCost, [this](double, bool) { ++self; });
            sched.addSource(S::SceneApp, [this](double, bool) { ++app; });
            sched.addSource(S::Clock, [this](double, bool) { ++clock; });
            DemandInputs demand;
            demand.editorOpen = true;
            sched.setDemand(demand);
        }
        void run(double seconds) {
            for (const double end = now + seconds; now < end; now += 0.05) sched.runDue(now);
        }
    };

    {  // (a) compact: only the compact card's own source is read, and requestRead does nothing
        General g(defs);
        g.sched.setEnabledWidgets({W::General}, {true});
        CHECK(g.sched.refCount(S::Uptime) == 0 && g.sched.refCount(S::SelfCost) == 0 &&
              g.sched.refCount(S::SceneApp) == 0);
        CHECK(g.sched.refCount(S::Clock) == 1);
        g.run(5.0);
        g.sched.requestRead(S::SceneApp);
        g.run(1.0);
        CHECK(g.uptime == 0 && g.self == 0 && g.app == 0);
        CHECK(g.clock > 0);
    }
    {  // (b) not compact: all three read
        General g(defs);
        g.sched.setEnabledWidgets({W::General}, {false});
        g.run(3.0);
        CHECK(g.uptime > 0 && g.self > 0 && g.app > 0 && g.clock > 0);
    }
    {  // (c) compact -> full -> compact: reads start on the switch (resumed), and stop again
        General g(defs);
        g.sched.setEnabledWidgets({W::General}, {true});
        g.run(2.0);
        CHECK(g.uptime == 0);
        g.sched.setEnabledWidgets({W::General}, {false});
        g.run(0.5);
        CHECK(g.uptime >= 1 && g.uptimeResumed[0]);
        CHECK(g.self >= 1 && g.app >= 1);
        g.sched.setEnabledWidgets({W::General}, {true});
        g.run(0.5);  // anything already due has been read; after this nothing more comes
        const int uptime = g.uptime, self = g.self, app = g.app;
        g.run(5.0);
        CHECK(g.uptime == uptime && g.self == self && g.app == app);
        CHECK(g.sched.refCount(S::Uptime) == 0);
    }
    {  // (d) the one-argument form treats every card as full
        General g(defs);
        g.sched.setEnabledWidgets({W::General});
        CHECK(g.sched.refCount(S::Uptime) == 1 && g.sched.refCount(S::SelfCost) == 1 &&
              g.sched.refCount(S::SceneApp) == 1);
        g.run(3.0);
        CHECK(g.uptime > 0 && g.self > 0 && g.app > 0);
    }
    {  // a compact flag list shorter than the widgets: the rest count as full
        General g(defs);
        g.sched.setEnabledWidgets({W::Cpu, W::General}, {true});
        CHECK(g.sched.refCount(S::Uptime) == 1);
    }
}

// (e) the cards layout's General is compact, so the real registry's full-card-only sources are idle
void testCardLayoutGeneralIsCompact() {
    const Layout layout = cardLayout();
    const std::vector<W> widgets = enabledWidgets(layout);
    const std::vector<bool> compact = enabledCompact(layout);
    CHECK(compact.size() == widgets.size());
    bool sawGeneral = false;
    for (size_t i = 0; i < widgets.size() && i < compact.size(); ++i) {
        if (widgets[i] == W::General) {
            sawGeneral = true;
            CHECK(compact[i]);
        }
    }
    CHECK(sawGeneral);

    Scheduler sched;
    DemandInputs demand;
    demand.editorOpen = true;
    sched.setDemand(demand);
    sched.setEnabledWidgets(widgets, compact);
    CHECK(sched.refCount(S::Uptime) == 0);
    CHECK(sched.refCount(S::SelfCost) == 0);
    CHECK(sched.refCount(S::SceneApp) == 0);
    CHECK(sched.refCount(S::SessionLog) == 0);
    CHECK(sched.refCount(S::Clock) > 0);  // General's compact rows still read

    // the one-argument form (everything full) would have counted them
    sched.setEnabledWidgets(widgets);
    CHECK(sched.refCount(S::Uptime) > 0);
}

// A declared reader counts on its metrics' sources like an owner; without the reads table it counts on nothing
void testReaderCounts() {
    const std::vector<WidgetReads> reads = {{W::Classic, {1, 4}}};  // cpu.a (CpuLoad), ram.used (Ram)
    Scheduler sched {kDefs, reads};
    DemandInputs d;
    d.editorOpen = true;
    sched.setDemand(d);
    sched.setEnabledWidgets({W::Classic});
    CHECK(sched.refCount(S::CpuLoad) == 1 && sched.refCount(S::Ram) == 1 && sched.refCount(S::GpuClock) == 0);
    sched.setEnabledWidgets({W::Classic, W::Cpu});  // reader + owner: one reference each
    CHECK(sched.refCount(S::CpuLoad) == 2);

    Scheduler plain {kDefs};
    plain.setDemand(d);
    plain.setEnabledWidgets({W::Classic});
    CHECK(plain.refCount(S::CpuLoad) == 0 && plain.refCount(S::Ram) == 0);
}

/** The compiled-in registry with a counting reader on every source. */
struct AllSources {
    Scheduler sched;
    std::vector<int> reads = std::vector<int>(kSourceCount, 0);
    AllSources() {
        for (size_t k = 1; k < kSourceCount; ++k) {
            sched.addSource(static_cast<S>(k), [this, k](double, bool) { ++reads[k]; });
        }
    }
};

// Classic alone (the default layout) reads exactly the 0.3.x panel's 14 sources, and nothing while nobody looks
void testClassicSources() {
    const std::vector<S> expected = {S::FrameTiming, S::CpuLoad,    S::CpuClock, S::GpuClock, S::Ram,
                                     S::Temps,       S::BoardTemps, S::Throttle, S::Fan,      S::Power,
                                     S::Battery,     S::Network,    S::Controllers, S::Clock};
    const auto isExpected = [&](size_t k) {
        for (const S s : expected) {
            if (static_cast<size_t>(s) == k) return true;
        }
        return false;
    };
    AllSources a;
    const Layout layout = defaultLayout();
    a.sched.setEnabledWidgets(enabledWidgets(layout), enabledCompact(layout));
    // nobody looking: no references, no reads
    for (double t = 0.0; t < 20.0; t += 0.25) a.sched.runDue(t);
    for (size_t k = 1; k < kSourceCount; ++k) {
        CHECK(a.sched.refCount(static_cast<S>(k)) == 0);
        CHECK(a.reads[k] == 0);
    }
    // looking (HUD shown, headset in use): exactly the 14, one reference each
    DemandInputs look;
    look.hudShown = true;
    look.hmdInUse = true;
    a.sched.setDemand(look);
    for (double t = 20.0; t < 40.0; t += 0.25) a.sched.runDue(t);
    for (size_t k = 1; k < kSourceCount; ++k) {
        const uint32_t refs = a.sched.refCount(static_cast<S>(k));
        if (isExpected(k)) {
            CHECK(refs == 1);
            CHECK(a.reads[k] > 0);
        } else {
            if (refs != 0 || a.reads[k] != 0) std::printf("Classic reads %s\n", sourceName(static_cast<S>(k)));
            CHECK(refs == 0);
            CHECK(a.reads[k] == 0);
        }
    }
    // HUD shown but the headset off-head: nothing more is read
    const std::vector<int> before = a.reads;
    DemandInputs offHead;
    offHead.hudShown = true;
    a.sched.setDemand(offHead);
    for (double t = 40.0; t < 60.0; t += 0.25) a.sched.runDue(t);
    CHECK(a.reads == before);
}

// The Redux layout reads exactly its cards' 15 sources (GPU memory and SteamVR's session totals among them), one
// reference each, and nothing while nobody looks; switching back to Classic drops what Classic doesn't read
void testReduxSources() {
    const std::vector<S> expected = {S::FrameTiming, S::CpuLoad,  S::CpuClock, S::Temps,       S::Throttle,
                                     S::Fan,         S::Clock,    S::SceneApp, S::SessionStats, S::Ram,
                                     S::GpuMem,      S::Network,  S::Power,    S::Battery,      S::Controllers};
    const auto isExpected = [&](size_t k) {
        for (const S s : expected) {
            if (static_cast<size_t>(s) == k) return true;
        }
        return false;
    };
    AllSources a;
    const Layout layout = findPreset("redux")->build();
    a.sched.setEnabledWidgets(enabledWidgets(layout), enabledCompact(layout));
    for (double t = 0.0; t < 20.0; t += 0.25) a.sched.runDue(t);
    for (size_t k = 1; k < kSourceCount; ++k) {
        CHECK(a.sched.refCount(static_cast<S>(k)) == 0);
        CHECK(a.reads[k] == 0);
    }
    DemandInputs look;
    look.hudShown = true;
    look.hmdInUse = true;
    a.sched.setDemand(look);
    for (double t = 20.0; t < 40.0; t += 0.25) a.sched.runDue(t);
    for (size_t k = 1; k < kSourceCount; ++k) {
        const uint32_t refs = a.sched.refCount(static_cast<S>(k));
        if (isExpected(k)) {
            if (refs != 1 || a.reads[k] == 0) std::printf("Redux: %s refs %u\n", sourceName(static_cast<S>(k)), refs);
            CHECK(refs == 1);
            CHECK(a.reads[k] > 0);
        } else {
            if (refs != 0 || a.reads[k] != 0) std::printf("Redux reads %s\n", sourceName(static_cast<S>(k)));
            CHECK(refs == 0);
            CHECK(a.reads[k] == 0);
        }
    }
    // the GPU memory walk is slow on purpose: about every 5 s, not every update
    CHECK(a.reads[static_cast<size_t>(S::GpuMem)] <= 5);
    // the headset taken off, then the panel hidden: nothing more is read
    const std::vector<int> before = a.reads;
    DemandInputs offHead;
    offHead.hudShown = true;
    a.sched.setDemand(offHead);
    for (double t = 40.0; t < 60.0; t += 0.25) a.sched.runDue(t);
    DemandInputs hidden;
    hidden.hmdInUse = true;
    a.sched.setDemand(hidden);
    for (double t = 60.0; t < 80.0; t += 0.25) a.sched.runDue(t);
    CHECK(a.reads == before);
    // back to Classic while looking: SteamVR's totals, GPU memory and the scene app go quiet
    a.sched.setDemand(look);
    const Layout classic = defaultLayout();
    a.sched.setEnabledWidgets(enabledWidgets(classic), enabledCompact(classic));
    for (const S s : {S::SessionStats, S::GpuMem, S::SceneApp}) CHECK(a.sched.refCount(s) == 0);
}

// Classic next to a compact General: the full-card-only sources stay idle; a full General reads them
void testClassicWithGeneral() {
    Scheduler sched;
    DemandInputs d;
    d.editorOpen = true;
    sched.setDemand(d);
    sched.setEnabledWidgets({W::Classic, W::General}, {false, true});
    CHECK(sched.refCount(S::Clock) == 2 && sched.refCount(S::Controllers) == 2);
    for (const S s : {S::Uptime, S::SelfCost, S::SceneApp, S::SessionLog, S::Processes}) CHECK(sched.refCount(s) == 0);
    sched.setEnabledWidgets({W::Classic, W::General}, {false, false});
    for (const S s : {S::Uptime, S::SelfCost, S::SceneApp, S::SessionLog}) CHECK(sched.refCount(s) == 1);
    // enabledCompact never calls Classic compact, whatever its flag says
    Layout layout = defaultLayout();
    layout.columns[0].widgets[0].compact = true;
    CHECK(enabledCompact(layout) == std::vector<bool> {false});
}

// The quick refill read doesn't move the cadence: the reads after it stay on the grid of the first one
void testResumeRefillKeepsGrid() {
    Rig r;
    r.look();
    r.sched.setEnabledWidgets({W::Cpu});
    r.sched.setUpdateInterval(1.0);
    std::vector<double> times;  // when CpuLoad was read, to the polling step (50 ms)
    int seen = 0;
    for (int i = 0; i <= 84; ++i) {  // 0 .. 4.2 s, polled every 50 ms
        const double t = i * 0.05;
        r.sched.runDue(t);
        if (r.c.cpu != seen) {
            seen = r.c.cpu;
            times.push_back(t);
        }
    }
    const double expected[] = {0.0, 0.25, 1.0, 2.0, 3.0, 4.0};  // first read, refill, then the 1 s grid
    CHECK(times.size() == 6);
    for (size_t k = 0; k < times.size() && k < 6; ++k) {
        if (std::fabs(times[k] - expected[k]) > 0.06) {
            std::printf("read %zu at %.2f, expected about %.2f\n", k, times[k], expected[k]);
            CHECK(false);
        }
    }
}

void testRecomputeCount() {
    Rig r;
    const uint64_t start = r.sched.recomputeCount();
    DemandInputs d;
    d.editorOpen = true;
    r.sched.setDemand(d);
    CHECK(r.sched.recomputeCount() == start + 1);
    r.sched.setDemand(d);  // identical inputs
    CHECK(r.sched.recomputeCount() == start + 1);
    d.hudShown = true;
    d.hmdInUse = true;
    r.sched.setDemand(d);
    CHECK(r.sched.recomputeCount() == start + 2);
}

// Crash Record pins a source: it reads with nobody looking and an empty layout, at most once a second
void testPinnedSource() {
    Rig r;  // no widgets, no demand
    CHECK(!someoneLooking(r.sched.demand()));
    r.sched.setPinnedSources({S::CpuLoad});
    CHECK(r.sched.refCount(S::CpuLoad) == 1);
    CHECK(r.sched.refCount(S::GpuClock) == 0 && r.sched.refCount(S::Ram) == 0);
    r.run(6);
    // 500 ms source, pinned only: 1 s. The baseline read at 0 and its refill at 0.5 (CpuLoad is a delta), then 1, 2
    CHECK(r.c.cpu == 4);
    CHECK(r.c.gpu == 0 && r.c.ram == 0);
    CHECK(!someoneLooking(r.sched.demand()));  // pinning doesn't make anyone look

    // a slower pinned source keeps its own interval (Ram: 1 s, the shortest of its two metrics)
    r.sched.setPinnedSources({S::CpuLoad, S::Ram});
    CHECK(r.sched.refCount(S::Ram) == 1);
    const int cpuBefore = r.c.cpu;
    r.run(8);  // 4 s
    CHECK(r.c.cpu == cpuBefore + 4);
    CHECK(r.c.ram == 4);

    // the same set again changes nothing (no recompute)
    const uint64_t recomputes = r.sched.recomputeCount();
    r.sched.setPinnedSources({S::CpuLoad, S::Ram});
    CHECK(r.sched.recomputeCount() == recomputes);

    // unpinning stops the reads
    r.sched.setPinnedSources({});
    CHECK(r.sched.refCount(S::CpuLoad) == 0 && r.sched.refCount(S::Ram) == 0);
    const int cpuFrozen = r.c.cpu, ramFrozen = r.c.ram;
    r.run(10);
    CHECK(r.c.cpu == cpuFrozen && r.c.ram == ramFrozen);

    // an unpinned source with a widget that nobody looks at stays paused while another one is pinned
    Rig q;
    q.sched.setEnabledWidgets({W::GpuRam});
    q.sched.setPinnedSources({S::CpuLoad});
    q.run(6);
    CHECK(q.c.cpu == 4 && q.c.gpu == 0 && q.c.ram == 0);
    // pin + a widget that is looked at: both references count
    q.sched.setEnabledWidgets({W::Cpu});
    q.look();
    CHECK(q.sched.refCount(S::CpuLoad) == 2);
    q.sched.setDemand(DemandInputs {});
    CHECK(q.sched.refCount(S::CpuLoad) == 1);  // the pin stays when the panel isn't looked at
}

// A pinned source nobody's widget uses is read once a second, not at the update interval (Crash Record's kit with
// the panel hidden at update_interval_ms 100: Temps was read 10 times a second for a 1 Hz ring). While a widget on a
// looked-at panel uses it, its own interval again, at once
void testPinnedOnlyReadsOncePerSecond() {
    const std::vector<MetricDef> defs = {
        {1, "temp.cpu", "", W::Temp, S::Temps, kPerUpdateMs, WireType::F32},
    };
    Scheduler sched(defs);
    int reads = 0;
    std::vector<double> at;
    sched.addSource(S::Temps, [&](double now, bool) {
        ++reads;
        at.push_back(now);
    });
    sched.setUpdateInterval(0.1);
    sched.setEnabledWidgets({W::Temp});
    sched.setPinnedSources({S::Temps});
    CHECK(sched.refCount(S::Temps) == 1);
    CHECK(sched.interval(S::Temps) == 0.1);
    CHECK(sched.readInterval(S::Temps) == 1.0);  // nobody looking: pinned only
    double now = 0.0;
    const auto run = [&](double seconds) {
        for (const double end = now + seconds; now < end - 1e-9; now += 0.05) sched.runDue(now);
    };
    run(10.0);
    CHECK(reads >= 10 && reads <= 11);  // about once a second (the 50 ms loop doesn't pull it in), not 100 times

    // the panel shown, its Temp widget looked at: 100 ms again, from the last read, not a second later
    const double shownAt = now;
    DemandInputs d;
    d.hudShown = true;
    d.hmdInUse = true;
    sched.setDemand(d);
    CHECK(sched.refCount(S::Temps) == 2);
    CHECK(sched.readInterval(S::Temps) == 0.1);
    const int before = reads;
    run(1.0);
    CHECK(reads - before >= 9 && reads - before <= 11);
    CHECK(at.size() > static_cast<size_t>(before) && at[static_cast<size_t>(before)] - shownAt <= 0.1 + 1e-9);

    // hidden again: back to once a second
    sched.setDemand(DemandInputs {});
    CHECK(sched.readInterval(S::Temps) == 1.0);
    const int hidden = reads;
    run(5.0);
    CHECK(reads - hidden >= 4 && reads - hidden <= 6);

    // an update interval change doesn't pull a pinned-only source back to it
    sched.setUpdateInterval(0.2);
    const int moved = reads;
    run(3.0);
    CHECK(reads - moved >= 2 && reads - moved <= 4);
    CHECK(sched.readInterval(S::Temps) == 1.0);
}

// Direct Record: DemandInputs::record makes someone look, so the layout's sources read with the panel hidden
void testRecordDemand() {
    DemandInputs record;
    record.record = true;
    CHECK(someoneLooking(record));
    CHECK(!someoneLooking(DemandInputs {}));
    CHECK(record != DemandInputs {} && !(record == DemandInputs {}));
    DemandInputs hudNoHmd;
    hudNoHmd.hudShown = true;  // shown, but the headset is in standby
    CHECK(!someoneLooking(hudNoHmd));
    hudNoHmd.record = true;
    CHECK(someoneLooking(hudNoHmd));

    Rig r;
    r.sched.setEnabledWidgets({W::Cpu, W::GpuRam});
    r.sched.setDemand(DemandInputs {});
    r.run(4);
    CHECK(r.c.cpu == 0 && r.c.gpu == 0 && r.c.ram == 0);  // hidden, nobody looking

    r.sched.setDemand(record);  // panel still hidden (hudShown false), Record on
    CHECK(r.sched.refCount(S::CpuLoad) == 1 && r.sched.refCount(S::GpuClock) == 1 && r.sched.refCount(S::Ram) == 1);
    r.run(4);
    CHECK(r.c.cpu == 4);  // the layout's sources, at their own intervals
    CHECK(r.c.gpu > 0 && r.c.ram > 0);
    CHECK(r.sched.dump(r.now).find("record=1") != std::string::npos);

    r.sched.setDemand(DemandInputs {});  // Record off: paused again
    const int frozen = r.c.cpu;
    r.run(6);
    CHECK(r.c.cpu == frozen);
    CHECK(r.sched.dump(r.now).find("record=0") != std::string::npos);
}

// The last power-off and the crash note sit on General's full card only: a compact General doesn't count the
// SessionLog source, and a full one counts it but nothing reads it (the logger sets the values once at start)
void testSessionLogSourceIsFullCardOnly() {
    Scheduler sched;  // the real registry, no readers
    DemandInputs demand;
    demand.editorOpen = true;
    sched.setDemand(demand);

    sched.setEnabledWidgets({W::General}, {true});
    CHECK(sched.refCount(S::SessionLog) == 0);
    CHECK(sched.refCount(S::Uptime) == 0 && sched.refCount(S::SelfCost) == 0 && sched.refCount(S::SceneApp) == 0);

    sched.setEnabledWidgets({W::General}, {false});
    CHECK(sched.refCount(S::SessionLog) == 1);  // once per card, not once per metric
    CHECK(sched.refCount(S::Uptime) == 1 && sched.refCount(S::SelfCost) == 1 && sched.refCount(S::SceneApp) == 1);
    CHECK(sched.interval(S::SessionLog) > 0.0);
    for (double t = 0.0; t < 400.0; t += 0.5) sched.runDue(t);
    CHECK(sched.readCount(S::SessionLog) == 0);  // no reader: counted, never read

    sched.setEnabledWidgets({W::General});  // the one-argument form treats every card as full
    CHECK(sched.refCount(S::SessionLog) == 1);
    sched.setEnabledWidgets({W::General, W::General}, {true, false});
    CHECK(sched.refCount(S::SessionLog) == 1);  // only the full one
    sched.setEnabledWidgets({W::Cpu});
    CHECK(sched.refCount(S::SessionLog) == 0);
}

}  // namespace

int main() {
    testNothingWithoutWidgets();
    testEnableDisable();
    testSharedSource();
    testTwoInstances();
    testVisibility();
    testSingleSignals();
    testResumed();
    testIntervals();
    testUpdateInterval();
    testResumeRefill();
    testResumeRefillProcessesAndSelfCost();
    testRequestRead();
    testCompactGeneralReadsNothingExtra();
    testCardLayoutGeneralIsCompact();
    testReaderCounts();
    testClassicSources();
    testClassicWithGeneral();
    testReduxSources();
    testResumeRefillKeepsGrid();
    testRecomputeCount();
    testPinnedSource();
    testPinnedOnlyReadsOncePerSecond();
    testRecordDemand();
    testSessionLogSourceIsFullCardOnly();
    if (failures) std::printf("%d check(s) failed\n", failures);
    return failures ? 1 : 0;
}
