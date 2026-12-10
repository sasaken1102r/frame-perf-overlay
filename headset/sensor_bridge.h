// Bridge between the readers (Sensors, VrOverlay) and the metric registry. Each scheduler source calls one reader
// and stores its metrics in the MetricStore; the widgets read the store.
#pragma once

#include "history.h"
#include "layout.h"
#include "metric_store.h"
#include "process_scan.h"
#include "scheduler.h"
#include "sensors.h"
#include "session_tracker.h"
#include "widgets.h"

#include <string>
#include <vector>

class HideRules;
class VrOverlay;

class SensorBridge {
public:
    /**
     * @param sensors the sensors (discover() already called)
     * @param vr the overlay for frame timings and controllers, or nullptr when running without OpenVR
     * @param store where values go
     */
    SensorBridge(Sensors& sensors, VrOverlay* vr, frame_perf_overlay::MetricStore& store);

    /** Registers one reader per source with the scheduler. */
    void registerSources(frame_perf_overlay::Scheduler& scheduler);

    /** @return the sensor sample, rebuilt from the store (N/A → NaN / false / empty), for --print */
    SensorSample sample() const;

    /** @return every widget type, for --print (reads every system source) */
    static std::vector<frame_perf_overlay::WidgetType> allWidgets();

    /** Takes the CPU / RAM items widgets' settings (rows, one row per name, Hide system) from the layout. */
    void setProcessOptions(const frame_perf_overlay::Layout& layout);
    /** The rules Hide system uses (nullptr = nothing is hidden). Not owned; must outlive the bridge. */
    void setHideRules(HideRules* rules) { processes_.setHideRules(rules); }
    /** @return the process lists of the last scan, for WidgetContext::processes */
    const frame_perf_overlay::ProcessListsView& processLists() const { return processView_; }

    /**
     * The SceneApp source's reader (VREvent_SceneApplicationChanged makes it due: Scheduler::requestRead). It also
     * feeds the session tracker (1107 / 1108), so with Session Record on the caller runs it directly on connect and
     * on the scene-app event, whoever is looking.
     */
    void refreshSceneApp(double now);
    /**
     * Ends the session once its app has been gone kSessionDetourSec. The scene app is only re-queried on events, so
     * call this once a second.
     */
    void expireSession(double now);
    /** @return the current game session (id 0 = none) */
    const frame_perf_overlay::SessionInfo& session() const { return session_.current(); }
    /** @return one line about the session, for the debug dump */
    std::string sessionText() const;

private:
    Sensors& sensors_;
    VrOverlay* vr_;
    frame_perf_overlay::MetricStore& store_;
    ProcessScanner processes_;
    ProcessListOptions processOptions_;
    frame_perf_overlay::ProcessListsView processView_;
    frame_perf_overlay::SessionTracker session_;
    int32_t previousSessionId_ = 0;  ///< the session before the current one (a resume logs "Resumed")

    /** Puts the session's id and start in the store (N/A NotConnected while there's none). */
    void storeSession(double now);
    void readFrameTiming(double now);
    void readControllers(double now);
    void readProcesses(double now, bool resumed);
    /** The SessionStats source (the Overview card): SteamVR's running totals and the render resolution. */
    void readSession(double now);
    uint32_t sessionPid_ = 0;     ///< the scene process the totals were last read for
    uint64_t lastDropped_ = 0;    ///< its dropped count then (a rise = "dropped recently")
};
