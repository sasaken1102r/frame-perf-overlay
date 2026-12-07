// Session logs, wired into the main loop. Once a second it follows the session (SensorBridge's SessionTracker),
// samples the log columns while someone is looking, writes a session's files when it ends, feeds the 10-minute ring
// (Direct Save), Direct Record and Crash Record. Nothing touches the disk during play unless Direct Record or Crash
// Record is on: a session's files are written once, when it ends.
#pragma once

#include "crash_recorder.h"
#include "logs_ui.h"
#include "metric_store.h"
#include "session_log.h"
#include "session_tracker.h"

#include <cstdint>
#include <string>
#include <vector>

class SessionService {
public:
    /** How long the end card stays on the panel. */
    static constexpr double kHudCardSec = 10.0;

    /** @param stateDir ~/.local/state/frame-perf-overlay (sessions/, saves/, crashes/, crash/ go under it) */
    explicit SessionService(std::string stateDir);

    /**
     * At start: the last power-off reason (once per boot), a crash log left by an unclean end, then the crash
     * recorder as the config says. Sets general.last_power_off / general.crash_log_note.
     */
    void start(bool crashRecorder, frame_perf_overlay::MetricStore& store, double now);

    /**
     * Call every loop pass; it acts once per clock second, on the first pass in it.
     * @param looking someone is looking (only then are the columns sampled: a paused source is a gap, not data)
     */
    void tick(double now, bool looking, const frame_perf_overlay::SessionInfo& session, const frame_perf_overlay::MetricStore& store);
    /** tick() with the clock second given (tests drive it with their own). */
    void tickAt(double now, int64_t unixNow, bool looking, const frame_perf_overlay::SessionInfo& session,
                const frame_perf_overlay::MetricStore& store);

    /**
     * Direct Record on / off (it also counts as someone looking: the caller puts it in the demand). Off writes
     * <file>_record.json, the recorded window's summary (summaryJson), next to the CSV.
     */
    void setRecord(bool on, const frame_perf_overlay::SessionInfo& session, double now);
    bool recording() const { return record_.isOpen(); }

    /**
     * Direct Save: the last 10 minutes to saves/, now: the timeline, and in the JSON that window's own summary, plus
     * "session_so_far" (the open session's summary) while Session Record is on.
     */
    void save(const frame_perf_overlay::SessionInfo& session, double now);

    /**
     * Session logs on / off (the config's session_logs; off until called). Off: no session is followed, written or
     * shown (no end card); Save keeps the last 10 minutes without a session summary; Record and the crash recorder
     * are unaffected. Turning it off drops the open session unsaved.
     */
    void setSessionLogs(bool on);
    bool sessionLogs() const { return sessionLogs_; }
    /**
     * The interval of the sources read every update (update_interval_ms / 1000, 0.5 s by default): how old a value
     * may be and still count (slog::freshValue).
     */
    void setUpdateInterval(double seconds) { perUpdateSec_ = seconds; }
    /** The crash recorder on / off (the config's crash_recorder). */
    void setCrashRecorder(bool on);
    /** @return the sources the scheduler must keep reading for the crash recorder (empty when it's off) */
    std::vector<frame_perf_overlay::SourceId> pinnedSources() const;

    /** Clean exit (SIGTERM, SteamVR quitting, Quit): writes the open session, ends Record, removes the crash marker. */
    void shutdown();

    const LogsUiState& ui() const { return ui_; }
    /** @return the end card while it's on the panel (kHudCardSec after a session was saved), else empty */
    std::vector<std::string> hudCard(double now) const;
    /** @return a few lines for the debug dump */
    std::string debugText() const;

private:
    std::string stateDir_;
    std::vector<frame_perf_overlay::LogColumn> columns_;
    frame_perf_overlay::slog::SessionLog log_;
    frame_perf_overlay::slog::RecentRing ring_;
    frame_perf_overlay::slog::RecordWriter record_;
    int64_t recordStartUnix_ = 0;
    frame_perf_overlay::slog::SessionData recordSummary_;  ///< Direct Record's window, written as <file>_record.json when it stops
    crashrec::CrashRecorder crash_;
    LogsUiState ui_;
    int64_t lastUnix_ = 0;
    std::vector<std::string> hudCard_;
    double hudCardUntil_ = 0;
    uint64_t sessionsWritten_ = 0;
    uint64_t sessionsSkipped_ = 0;
    bool sessionLogs_ = false;
    double perUpdateSec_ = frame_perf_overlay::kPerUpdateMs / 1000.0;  ///< setUpdateInterval

    void writeEnded(double now);
    /** Direct Record off (or exit): closes the CSV and writes the window's summary next to it. */
    void closeRecord();
    void changed() { ++ui_.revision; }
};
