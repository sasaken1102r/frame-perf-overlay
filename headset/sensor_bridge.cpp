#include "sensor_bridge.h"

#include "system_metrics.h"
#include "vr_overlay.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

using frame_perf_overlay::Reason;
using frame_perf_overlay::SourceId;
using frame_perf_overlay::WidgetType;
namespace metric = frame_perf_overlay::metric;

namespace {

std::string batteryStatusString(int64_t code) {
    using frame_perf_overlay::BatteryStatus;
    switch (static_cast<BatteryStatus>(code)) {
        case BatteryStatus::Charging: return "Charging";
        case BatteryStatus::Discharging: return "Discharging";
        case BatteryStatus::Full: return "Full";
        case BatteryStatus::NotCharging: return "Not charging";
        case BatteryStatus::Unknown: break;
    }
    return "";
}

}  // namespace

SensorBridge::SensorBridge(Sensors& sensors, VrOverlay* vr, frame_perf_overlay::MetricStore& store)
    : sensors_(sensors), vr_(vr), store_(store) {}

std::vector<WidgetType> SensorBridge::allWidgets() {
    return {WidgetType::Frame,    WidgetType::Cpu,      WidgetType::GpuRam,  WidgetType::Power,
            WidgetType::Battery,  WidgetType::Temp,     WidgetType::CpuItems, WidgetType::RamItems,
            WidgetType::Network,  WidgetType::General,  WidgetType::Overview, WidgetType::Memory,
            WidgetType::LinkAudio, WidgetType::PowerBattery};
}

void SensorBridge::registerSources(frame_perf_overlay::Scheduler& scheduler) {
    registerSystemSources(scheduler, sensors_, store_);
    scheduler.addSource(SourceId::FrameTiming, [this](double now, bool) { readFrameTiming(now); });
    scheduler.addSource(SourceId::Controllers, [this](double now, bool) { readControllers(now); });
    scheduler.addSource(SourceId::Processes, [this](double now, bool resumed) { readProcesses(now, resumed); });
    scheduler.addSource(SourceId::SceneApp, [this](double now, bool) { refreshSceneApp(now); });
    scheduler.addSource(SourceId::SessionStats, [this](double now, bool) { readSession(now); });
}

void SensorBridge::setProcessOptions(const frame_perf_overlay::Layout& layout) {
    ProcessListOptions options;
    options.cpuMax = 0;
    options.ramMax = 0;
    bool ramSum = false;
    for (const frame_perf_overlay::LayoutColumn& column : layout.columns) {
        for (const frame_perf_overlay::WidgetInstance& w : column.widgets) {
            if (w.type == WidgetType::CpuItems) {
                options.cpuMax = std::max<size_t>(options.cpuMax, w.maxItems);
                options.sumSameName = options.sumSameName || w.sumSameName;
                options.cpuHideSystem = options.cpuHideSystem || w.hideSystem;
            } else if (w.type == WidgetType::RamItems) {
                options.ramMax = std::max<size_t>(options.ramMax, w.maxItems);
                ramSum = ramSum || w.sumSameName;
                options.ramHideSystem = options.ramHideSystem || w.hideSystem;
            }
        }
    }
    options.ramSumSameName = ramSum ? 1 : 0;
    processOptions_ = options;
}

void SensorBridge::readProcesses(double now, bool resumed) {
    // CPU % is a delta: after a pause, start a fresh one rather than average over the pause
    if (resumed) processes_.reset();
    const ProcessLists& l = processes_.scan(now, processOptions_);
    const auto convert = [](const std::vector<ProcessRow>& rows) {
        std::vector<frame_perf_overlay::ProcessItem> out;
        out.reserve(rows.size());
        for (const ProcessRow& r : rows) {
            frame_perf_overlay::ProcessItem item;
            item.name = r.name;
            item.pid = r.pid;
            item.count = r.count;
            item.cpuCorePct = r.cpuCorePct;
            item.rssMiB = r.rssMiB;
            out.push_back(std::move(item));
        }
        return out;
    };
    processView_.byCpu = convert(l.byCpu);
    processView_.byRam = convert(l.byRam);
    processView_.cpuValid = l.cpuValid;
    processView_.hideRulesError = l.hideRulesError;
    ++processView_.generation;
    if (l.scanned == 0) {
        for (uint16_t id : {metric::kProcScanned, metric::kProcVanished, metric::kProcScanMs, metric::kCpuItemsRows,
                            metric::kRamItemsRows}) {
            store_.setNa(id, Reason::ReadFailed, now);
        }
        return;
    }
    store_.setI32(metric::kProcScanned, l.scanned, now);
    store_.setI32(metric::kProcVanished, l.vanished, now);
    store_.setF32(metric::kProcScanMs, l.scanMs, now);
    if (l.cpuValid) {
        store_.setI32(metric::kCpuItemsRows, static_cast<int32_t>(l.byCpu.size()), now);
    } else {
        store_.setNa(metric::kCpuItemsRows, Reason::NotSampledYet, now);
    }
    store_.setI32(metric::kRamItemsRows, static_cast<int32_t>(l.byRam.size()), now);
}

void SensorBridge::refreshSceneApp(double now) {
    SceneApp app;
    if (vr_ == nullptr || !vr_->readSceneApp(app)) {
        for (uint16_t id : {metric::kSceneAppKey, metric::kSceneAppName, metric::kScenePid, metric::kSessionId,
                            metric::kSessionStartUnix}) {
            store_.setNa(id, Reason::NoSteamVr, now);
        }
        return;
    }
    // The game session the logs follow. pid 0 (the compositor between scenes) parks it; a short detour keeps it.
    // PC streaming's scene app is vrlink, not the game, so that session is "PC stream" (General's App row keeps
    // what SteamVR says)
    const int32_t before = session_.current().id;
    const std::string sessionName =
        app.key == frame_perf_overlay::kPcStreamAppKey ? std::string(frame_perf_overlay::kPcStreamName) : app.name;
    if (session_.update(app.key, sessionName, static_cast<int64_t>(std::time(nullptr)))) {
        const frame_perf_overlay::SessionInfo& s = session_.current();
        std::fprintf(stderr, "[session] %s session %d: %s (%s), scene pid %u\n",
                     s.id == previousSessionId_ ? "Resumed" : "New", s.id, s.appKey.c_str(),
                     s.appName.empty() ? "no name" : s.appName.c_str(), app.pid);
        previousSessionId_ = before;
    }
    storeSession(now);
    store_.setI32(metric::kScenePid, static_cast<int32_t>(app.pid), now);
    if (app.key.empty()) {  // the compositor (SteamVR Home) is showing
        store_.setNa(metric::kSceneAppKey, Reason::NotConnected, now);
        store_.setNa(metric::kSceneAppName, Reason::NotConnected, now);
        return;
    }
    store_.setText(metric::kSceneAppKey, app.key, now);
    if (app.name.empty()) {
        store_.setNa(metric::kSceneAppName, Reason::NotConnected, now);
    } else {
        store_.setText(metric::kSceneAppName, app.name, now);
    }
}

void SensorBridge::storeSession(double now) {
    const frame_perf_overlay::SessionInfo& s = session_.current();
    if (s.id == 0) {
        store_.setNa(metric::kSessionId, Reason::NotConnected, now);
        store_.setNa(metric::kSessionStartUnix, Reason::NotConnected, now);
        return;
    }
    store_.setI32(metric::kSessionId, s.id, now);
    store_.setI32(metric::kSessionStartUnix, static_cast<int32_t>(s.startUnix), now);
}

void SensorBridge::expireSession(double now) {
    const int32_t id = session_.current().id;
    const int64_t left = session_.current().leftUnix;
    if (!session_.expire(static_cast<int64_t>(std::time(nullptr)))) return;
    const std::time_t leftTime = static_cast<std::time_t>(left);
    std::tm tm {};
    localtime_r(&leftTime, &tm);
    char since[16];
    std::strftime(since, sizeof(since), "%H:%M:%S", &tm);
    std::fprintf(stderr, "[session] Session %d ended: no app since %s (%lld s)\n", id, since,
                 static_cast<long long>(frame_perf_overlay::kSessionDetourSec));
    previousSessionId_ = 0;
    storeSession(now);
}

std::string SensorBridge::sessionText() const {
    const frame_perf_overlay::SessionInfo& s = session_.current();
    char line[256];
    std::snprintf(line, sizeof(line), "session: id %d, app %s (%s), started %lld%s\n", s.id,
                  s.appKey.empty() ? "-" : s.appKey.c_str(), s.appName.empty() ? "-" : s.appName.c_str(),
                  static_cast<long long>(s.startUnix), s.leftUnix != 0 ? ", its app is gone" : "");
    return line;
}

// From flamingonads' frame-perf-redux fork (its Overview card). The play time is the game session the logs follow
// (SessionTracker), and a PC stream has no session here: its totals are the stream's, all of it reprojected
void SensorBridge::readSession(double now) {
    RenderRes rr;
    if (vr_ != nullptr && vr_->readRenderRes(rr)) {
        store_.setF32(metric::kRenderW, rr.width, now);
        store_.setF32(metric::kRenderH, rr.height, now);
        store_.setF32(metric::kRenderVrPct, rr.steamvrPct, now);  // -1 = Auto
        store_.setF32(metric::kRenderGamePct, rr.gamePct, now);
    } else {
        for (uint16_t id : {metric::kRenderW, metric::kRenderH, metric::kRenderVrPct, metric::kRenderGamePct}) {
            store_.setNa(id, vr_ != nullptr ? Reason::NotConnected : Reason::NoSteamVr, now);
        }
    }
    static constexpr uint16_t kIds[] = {metric::kSessionReprojPct, metric::kSessionDropped,
                                        metric::kSessionDropRecent, metric::kSessionSeconds};
    SessionCounts c;
    if (vr_ == nullptr || !vr_->readSessionCounts(c)) {
        for (uint16_t id : kIds) store_.setNa(id, Reason::NoSteamVr, now);
        return;
    }
    SceneApp app;
    if (c.pid != 0 && vr_->readSceneApp(app) && app.key == frame_perf_overlay::kPcStreamAppKey) c.pid = 0;
    if (c.pid == 0) {
        sessionPid_ = 0;
        for (uint16_t id : kIds) store_.setNa(id, Reason::NotConnected, now);
        return;
    }
    if (c.pid != sessionPid_) {  // a new game: no "dropped recently" from the previous one's count
        sessionPid_ = c.pid;
        lastDropped_ = c.dropped;
    }
    store_.setF32(metric::kSessionReprojPct,
                  c.presents > 0 ? 100.0 * static_cast<double>(c.reprojected) / static_cast<double>(c.presents) : 0.0,
                  now);
    store_.setI32(metric::kSessionDropped, static_cast<int32_t>(std::min<uint64_t>(c.dropped, INT32_MAX)), now);
    store_.setEnum(metric::kSessionDropRecent, c.dropped > lastDropped_ ? 1 : 0, now);
    lastDropped_ = c.dropped;
    const frame_perf_overlay::SessionInfo& s = session_.current();
    if (s.id != 0 && s.leftUnix == 0 && s.startUnix > 0) {
        const int64_t seconds = static_cast<int64_t>(std::time(nullptr)) - s.startUnix;
        store_.setI32(metric::kSessionSeconds, static_cast<int32_t>(std::clamp<int64_t>(seconds, 0, INT32_MAX)), now);
    } else {
        store_.setNa(metric::kSessionSeconds, Reason::NotSampledYet, now);
    }
}

void SensorBridge::readFrameTiming(double now) {
    static constexpr uint16_t kIds[] = {
        metric::kFrameAppFps,   metric::kFrameDisplayHz,      metric::kFrameGpuMs,   metric::kFrameCpuMs,
        metric::kFrameGpuMaxMs, metric::kFrameCpuMaxMs,       metric::kFrameReprojectedPct,
        metric::kFrameDropped,  metric::kFrameThrottled,      metric::kFrameCount,   metric::kGpuBusyPct,
    };
    // Batched: VrOverlay::readFrameStats aggregates every frame since the previous call
    const FrameStats f = vr_ != nullptr ? vr_->readFrameStats() : FrameStats();
    if (!f.valid) {
        for (uint16_t id : kIds) store_.setNa(id, vr_ != nullptr ? Reason::NoFrames : Reason::NoSteamVr, now);
        return;
    }
    store_.setF32(metric::kFrameAppFps, f.appFps, now, Reason::NoFrames);
    store_.setF32(metric::kFrameDisplayHz, f.displayHz > 0 ? f.displayHz : kNoValue, now);
    store_.setF32(metric::kFrameReprojectedPct, f.reprojectedPct, now);
    store_.setI32(metric::kFrameDropped, static_cast<int32_t>(f.dropped), now);
    store_.setEnum(metric::kFrameThrottled, static_cast<uint32_t>(f.throttledFrames), now);
    store_.setI32(metric::kFrameCount, static_cast<int32_t>(f.frames), now);
    // No new frame in this batch = no times (FrameStats::haveTimes)
    const Reason noTimes = Reason::NoFrames;
    store_.setF32(metric::kFrameGpuMs, f.haveTimes ? f.gpuMs : kNoValue, now, noTimes);
    store_.setF32(metric::kFrameCpuMs, f.haveTimes ? f.cpuMs : kNoValue, now, noTimes);
    store_.setF32(metric::kFrameGpuMaxMs, f.haveTimes ? f.gpuMaxMs : kNoValue, now, noTimes);
    store_.setF32(metric::kFrameCpuMaxMs, f.haveTimes ? f.cpuMaxMs : kNoValue, now, noTimes);
    store_.setF32(metric::kGpuBusyPct, f.haveTimes ? f.gpuBusyPct : kNoValue, now, noTimes);
}

void SensorBridge::readControllers(double now) {
    const ControllerStatus c = vr_ != nullptr ? vr_->readControllers() : ControllerStatus();
    const Reason absent = vr_ != nullptr ? Reason::NotConnected : Reason::NoSteamVr;
    const auto put = [&](const ControllerBattery& b, uint16_t pctId, uint16_t chargingId) {
        if (!b.present) {
            store_.setNa(pctId, absent, now);
            store_.setNa(chargingId, absent, now);
            return;
        }
        store_.setF32(pctId, b.pct, now);
        store_.setEnum(chargingId, b.charging ? 1 : 0, now);
    };
    put(c.left, metric::kCtrlLeftPct, metric::kCtrlLeftCharging);
    put(c.right, metric::kCtrlRightPct, metric::kCtrlRightCharging);
}

SensorSample SensorBridge::sample() const {
    const frame_perf_overlay::MetricStore& st = store_;
    const auto f = [&st](uint16_t id) { return st.f32Or(id, kNoValue); };
    const auto flag = [&st](uint16_t id) { return st.intOr(id, 0) != 0; };
    SensorSample s;
    s.cpuUsagePct = f(metric::kCpuUsagePct);
    s.cpuMaxCorePct = f(metric::kCpuMaxCorePct);
    s.cpuFreqMHz = f(metric::kCpuFastestClockMhz);
    s.gpuFreqMHz = f(metric::kGpuClockMhz);
    s.gpuMaxFreqMHz = f(metric::kGpuMaxClockMhz);
    s.cpuTempC = f(metric::kTempCpuC);
    s.gpuTempC = f(metric::kTempGpuC);
    s.ddrTempC = f(metric::kTempDdrC);
    s.batteryTempC = f(metric::kTempBatteryC);
    s.displayTempC = f(metric::kTempDisplayC);
    s.exhaustTempC = f(metric::kTempExhaustC);
    s.heatsinkTempC = f(metric::kTempHeatsinkC);
    s.throttleCpu = flag(metric::kThrottleCpu);
    s.throttleGpu = flag(metric::kThrottleGpu);
    s.wifi.interfaceUp = flag(metric::kNetInterfaceUp);
    s.wifi.connected = flag(metric::kNetConnected);
    s.wifi.homeWifi = flag(metric::kNetHomeWifi);
    s.wifi.signalDbm = f(metric::kNetSignalDbm);
    s.wifi.txLinkMbps = f(metric::kNetTxLinkMbps);
    s.wifi.rxLinkMbps = f(metric::kNetRxLinkMbps);
    s.wifi.rxMbps = f(metric::kNetRxMbps);
    s.wifi.txMbps = f(metric::kNetTxMbps);
    s.powerMainW = f(metric::kPowerVphW);
    s.powerRailsW = f(metric::kPowerRailsW);
    s.batteryPct = f(metric::kBatteryPct);
    s.batteryVoltageV = f(metric::kBatteryVoltageV);
    s.batteryCurrentMa = f(metric::kBatteryCurrentMa);
    s.batteryStatus = batteryStatusString(st.intOr(metric::kBatteryStatus, 0));
    s.chargerOnline = flag(metric::kBatteryChargerOnline);
    s.fanRpm = f(metric::kFanRpm);
    s.memUsedGiB = f(metric::kRamUsedGib);
    s.memTotalGiB = f(metric::kRamTotalGib);
    return s;
}
