// core/ registry and value store tests (CTest runs them; no SteamVR, no platform code).
#include "metric_registry.h"
#include "metric_store.h"

#include <algorithm>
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

bool hasProblem(const std::vector<std::string>& problems, const std::string& needle) {
    for (const std::string& p : problems) {
        if (p.find(needle) != std::string::npos) return true;
    }
    return false;
}

void testCompiledRegistry() {
    const std::vector<std::string> problems = validateRegistry(registry(), widgetReads());
    for (const std::string& p : problems) std::printf("registry problem: %s\n", p.c_str());
    CHECK(problems.empty());
}

void testBadTable() {
    using W = WidgetType;
    using S = SourceId;
    using T = WireType;
    const std::vector<MetricDef> bad = {
        {1, "a.ok", "", W::Cpu, S::CpuLoad, 500, T::F32},
        {1, "a.dup_id", "", W::Cpu, S::CpuLoad, 500, T::F32},       // duplicate id
        {2, "a.no_owner", "", W::None, S::CpuLoad, 500, T::F32},     // no owner
        {3, "a.shared", "", W::Cpu, S::CpuLoad, 500, T::F32},
        {4, "a.shared", "", W::Power, S::CpuLoad, 500, T::F32},      // same name, two owners
        {5, "a.no_source", "", W::Cpu, S::None, 500, T::F32},        // no source
        {6, "a.no_interval", "", W::Cpu, S::CpuLoad, 0, T::F32},     // zero interval
    };
    const std::vector<std::string> problems = validateRegistry(bad);
    CHECK(hasProblem(problems, "used more than once"));
    CHECK(hasProblem(problems, "no owner"));
    CHECK(hasProblem(problems, "two owners"));
    CHECK(hasProblem(problems, "no source"));
    CHECK(hasProblem(problems, "no read interval"));
}

// Readers: one owner per metric, any number of declared readers. Classic owns nothing and reads exactly what the
// 0.3.x panel read
void testReaders() {
    using W = WidgetType;
    using S = SourceId;
    CHECK(shownBy(W::Frame).empty() && shownBy(W::General).empty() && shownBy(W::None).empty());
    const std::vector<uint16_t>& classic = shownBy(W::Classic);
    CHECK(!classic.empty());
    std::vector<S> sources;
    for (const uint16_t id : classic) {
        const MetricDef* d = findMetric(id);
        CHECK(d != nullptr);
        if (d == nullptr) continue;
        CHECK(d->owner != W::Classic);
        if (std::find(sources.begin(), sources.end(), d->source) == sources.end()) sources.push_back(d->source);
    }
    for (const MetricDef& d : registry()) CHECK(d.owner != W::Classic);
    const std::vector<S> expected = {S::FrameTiming, S::CpuLoad,  S::CpuClock, S::GpuClock, S::Ram,
                                     S::Temps,       S::BoardTemps, S::Throttle, S::Fan,      S::Power,
                                     S::Battery,     S::Network,  S::Controllers, S::Clock};
    CHECK(sources.size() == expected.size());
    for (const S s : expected) CHECK(std::find(sources.begin(), sources.end(), s) != sources.end());
    for (const S s : {S::Uptime, S::SelfCost, S::SceneApp, S::Processes, S::SessionLog}) {
        CHECK(std::find(sources.begin(), sources.end(), s) == sources.end());
    }
    // the power row's second figure is the measured rails, not the retired all-channel sum (401)
    CHECK(std::find(classic.begin(), classic.end(), metric::kPowerRailsW) != classic.end());
    CHECK(std::find(classic.begin(), classic.end(), uint16_t {401}) == classic.end());

    // Bad reader tables
    const std::vector<MetricDef> defs = {
        {1, "a.cpu", "", W::Cpu, S::CpuLoad, 500, WireType::F32},
        {2, "a.power", "", W::Power, S::Power, 500, WireType::F32},
    };
    CHECK(validateRegistry(defs, {{W::Classic, {1, 2}}}).empty());
    CHECK(hasProblem(validateRegistry(defs, {{W::Classic, {1, 3}}}), "no such metric"));
    CHECK(hasProblem(validateRegistry(defs, {{W::Cpu, {1, 2}}}), "reads a metric it owns"));
    CHECK(hasProblem(validateRegistry(defs, {{W::Classic, {1, 1}}}), "listed more than once"));
    CHECK(hasProblem(validateRegistry(defs, {{W::Classic, {1}}, {W::Classic, {2}}}), "listed more than once"));
    CHECK(hasProblem(validateRegistry(defs, {{W::None, {1}}}), "not a widget type"));
}

/** @return the sources a reader's listed metrics come from, each once */
std::vector<SourceId> readerSources(WidgetType reader) {
    std::vector<SourceId> sources;
    for (const uint16_t id : shownBy(reader)) {
        const MetricDef* d = findMetric(id);
        if (d != nullptr && std::find(sources.begin(), sources.end(), d->source) == sources.end()) {
            sources.push_back(d->source);
        }
    }
    return sources;
}

bool sameSet(std::vector<SourceId> a, std::vector<SourceId> b) {
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

// The Redux cards (from the frame-perf-redux fork): each owns only its own new metrics and lists exactly what it
// draws of the others'. No audio (the fork's 2200-2206), no PC link
void testReduxReaders() {
    using W = WidgetType;
    using S = SourceId;
    for (const W w : {W::Overview, W::Memory, W::LinkAudio, W::PowerBattery}) {
        CHECK(!shownBy(w).empty());
        for (const uint16_t id : shownBy(w)) {
            const MetricDef* d = findMetric(id);
            CHECK(d != nullptr && d->owner != w);
        }
    }
    // What each owns
    std::vector<uint16_t> overview, memory, other;
    for (const MetricDef& d : registry()) {
        if (d.owner == W::Overview) overview.push_back(d.id);
        if (d.owner == W::Memory) memory.push_back(d.id);
        if (d.owner == W::LinkAudio || d.owner == W::PowerBattery) other.push_back(d.id);
    }
    CHECK(overview == (std::vector<uint16_t> {2000, 2001, 2002, 2003, 2004, 2005, 2006, 2007}));
    for (const uint16_t id : overview) CHECK(findMetric(id)->source == S::SessionStats);
    CHECK(memory == std::vector<uint16_t> {metric::kGpuMemGib});
    CHECK(findMetric(metric::kGpuMemGib)->source == S::GpuMem && findMetric(metric::kGpuMemGib)->intervalMs >= 2000);
    CHECK(other.empty());
    for (uint16_t id = 2200; id <= 2206; ++id) CHECK(findMetric(id) == nullptr);  // the audio half is left out

    CHECK(sameSet(readerSources(W::Overview), {S::FrameTiming, S::CpuLoad, S::CpuClock, S::Temps, S::Throttle, S::Fan,
                                               S::Clock, S::SceneApp}));
    CHECK(sameSet(readerSources(W::Memory), {S::Ram}));
    CHECK(sameSet(readerSources(W::LinkAudio), {S::Network}));
    CHECK(sameSet(readerSources(W::PowerBattery), {S::Power, S::Battery, S::Controllers}));
    // never the processes, uptime, the panel's own cost or the board temperatures
    for (const W w : {W::Overview, W::Memory, W::LinkAudio, W::PowerBattery}) {
        for (const S s : readerSources(w)) {
            CHECK(s != S::Processes && s != S::Uptime && s != S::SelfCost && s != S::BoardTemps && s != S::SessionLog);
        }
    }
    CHECK(std::string(widgetName(W::Overview)) == "Overview" && std::string(sourceName(S::GpuMem)) == "gpu_mem" &&
          std::string(sourceName(S::SessionStats)) == "session_stats");
}

void testFindMetric() {
    const MetricDef* cpu = findMetric(metric::kCpuUsagePct);
    CHECK(cpu != nullptr);
    CHECK(cpu != nullptr && cpu->id == metric::kCpuUsagePct);
    CHECK(findMetric(65535) == nullptr);
}

void testStore() {
    MetricStore store;
    const MetricValue* v = store.get(metric::kCpuUsagePct);
    CHECK(v != nullptr);
    CHECK(v != nullptr && !v->ok && v->reason == Reason::NotSampledYet);
    CHECK(store.get(65535) == nullptr);

    CHECK(store.setF32(metric::kCpuUsagePct, 42.5, 1.0));
    v = store.get(metric::kCpuUsagePct);
    CHECK(v != nullptr && v->ok && v->reason == Reason::None && v->f32 == 42.5f);

    // NaN -> N/A with the given reason
    CHECK(store.setF32(metric::kCpuUsagePct, std::nan(""), 2.0, Reason::SensorMissing));
    v = store.get(metric::kCpuUsagePct);
    CHECK(v != nullptr && !v->ok && v->reason == Reason::SensorMissing);

    // wrong-type setters fail and leave the value alone
    CHECK(store.setF32(metric::kCpuUsagePct, 10.0, 3.0));
    CHECK(!store.setI32(metric::kCpuUsagePct, 7, 4.0));
    CHECK(!store.setEnum(metric::kCpuUsagePct, 1, 4.0));
    CHECK(!store.setText(metric::kCpuUsagePct, "x", 4.0));
    v = store.get(metric::kCpuUsagePct);
    CHECK(v != nullptr && v->ok && v->f32 == 10.0f && v->sampledAt == 3.0);
    CHECK(!store.setF32(65535, 1.0, 1.0));

    // setText cuts to kShortStringMax: needs a ShortString metric, so use a small table
    const std::vector<MetricDef> defs = {
        {1, "t.text", "", WidgetType::General, SourceId::Ram, 500, WireType::ShortString},
    };
    MetricStore textStore(defs);
    const std::string longText(kShortStringMax + 20, 'x');
    CHECK(textStore.setText(1, longText, 1.0));
    const MetricValue* t = textStore.get(1);
    CHECK(t != nullptr && t->ok && t->text.size() == kShortStringMax);
}

}  // namespace

int main() {
    testCompiledRegistry();
    testBadTable();
    testReaders();
    testReduxReaders();
    testFindMetric();
    testStore();
    if (failures) std::printf("%d check(s) failed\n", failures);
    return failures ? 1 : 0;
}
