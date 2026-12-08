#include "session_service.h"

#include "atomic_file.h"
#include "power_off.h"

#include <cstdio>
#include <ctime>

namespace slog = frame_perf_overlay::slog;
using frame_perf_overlay::LogColumn;
using frame_perf_overlay::LogKind;
using frame_perf_overlay::MetricStore;
using frame_perf_overlay::Reason;
using frame_perf_overlay::SessionInfo;
using frame_perf_overlay::SourceId;
using frame_perf_overlay::atomicWriteFile;
using frame_perf_overlay::makeDirectories;
using frame_perf_overlay::sessionLogColumns;

namespace {

std::vector<LogKind> kindsOf(const std::vector<LogColumn>& columns) {
    std::vector<LogKind> kinds;
    for (const LogColumn& c : columns) kinds.push_back(c.kind);
    return kinds;
}

/** @return the file name part of a path */
std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

/** @return the file name without its suffix (".csv", ".json", ".csv.gz"): the stem pruneByCount counts */
std::string stemOf(const std::string& path) {
    const std::string name = baseName(path);
    return name.substr(0, name.find('.'));
}

}  // namespace

SessionService::SessionService(std::string stateDir)
    : stateDir_(std::move(stateDir)),
      columns_(sessionLogColumns()),
      log_(columns_, "headset"),
      ring_(columns_.size()),
      crash_(stateDir_) {}

void SessionService::start(bool crashRecorder, MetricStore& store, double now) {
    using namespace frame_perf_overlay::metric;
    std::string log;
    ui_.powerOff = poweroff::lastPowerOff(stateDir_, log);
    if (!log.empty()) std::fprintf(stderr, "[power] %s\n", log.c_str());
    if (ui_.powerOff.empty()) {
        store.setNa(kLastPowerOff, Reason::ReadFailed, now);
    } else {
        store.setText(kLastPowerOff, ui_.powerOff, now);
    }
    const std::string note = crash_.recover(log);
    if (!log.empty()) std::fprintf(stderr, "[crash] %s\n", log.c_str());
    ui_.crashStatus = note;
    if (note.empty()) {
        store.setNa(kCrashLogNote, Reason::NotConnected, now);
    } else {
        store.setText(kCrashLogNote, note, now);
    }
    setCrashRecorder(crashRecorder);
    changed();
}

void SessionService::setCrashRecorder(bool on) {
    if (on == crash_.enabled()) return;
    std::string error;
    if (crash_.setEnabled(on, error)) {
        std::fprintf(stderr, "[crash] Crash Record %s\n", on ? "on: 1 Hz ring in crash/ring.bin" : "off");
    } else {
        std::fprintf(stderr, "[crash] Crash Record couldn't start: %s\n", error.c_str());
        ui_.crashStatus = "Crash Record failed: " + error;
    }
    ui_.crashRecorderOn = crash_.enabled();
    changed();
}

void SessionService::setSessionLogs(bool on) {
    if (on == sessionLogs_) return;
    sessionLogs_ = on;
    if (!on) {
        const size_t dropped = log_.stop();  // the user turned it off: nothing is written
        hudCard_.clear();
        hudCardUntil_ = 0;
        std::fprintf(stderr, "[session] Session Record off%s\n", dropped ? " (the open session wasn't saved)" : "");
    } else {
        std::fprintf(stderr, "[session] Session Record on\n");
    }
    changed();
}

std::vector<SourceId> SessionService::pinnedSources() const {
    return crash_.enabled() ? crashrec::kitSources() : std::vector<SourceId>();
}

void SessionService::tick(double now, bool looking, const SessionInfo& session, const MetricStore& store) {
    tickAt(now, static_cast<int64_t>(std::time(nullptr)), looking, session, store);
}

void SessionService::tickAt(double now, int64_t unixNow, bool looking, const SessionInfo& session,
                            const MetricStore& store) {
    // Once per clock second, on the first loop pass in it. The loop passes at least twice a second, so every second
    // gets its row even when passes run late; the old 0.95 s stopwatch gate skipped every other second then
    if (unixNow == lastUnix_) return;
    lastUnix_ = unixNow;
    if (sessionLogs_) log_.observe(session, unixNow);
    if (looking) {
        const std::vector<float> values = slog::sampleColumns(store, columns_, now, perUpdateSec_);
        if (sessionLogs_) log_.add(unixNow, values);
        if (slog::anyValue(values)) ring_.add(unixNow, values);
        if (record_.isOpen()) {
            record_.add(unixNow, values, now);
            if (slog::anyValue(values)) slog::addToSummary(recordSummary_, columns_, unixNow, values);
            char line[48];
            const int64_t s = unixNow - recordStartUnix_;
            std::snprintf(line, sizeof(line), "Recording %lld:%02lld", static_cast<long long>(s / 60),
                          static_cast<long long>(s % 60));
            ui_.recordLine = record_.failed() ? "Direct Record failed: can't write " + ui_.recordPath : line;
            changed();
        }
    }
    crash_.tick(store, now, unixNow, perUpdateSec_);
    writeEnded(now);
}

void SessionService::writeEnded(double now) {
    for (const auto& s : log_.takeEnded()) {
        const std::string app = s->info.appName.empty() ? s->info.appKey : s->info.appName;
        if (s->dataSeconds < slog::kMinSessionSec) {
            ++sessionsSkipped_;
            std::fprintf(stderr, "[session] Session %d (%s) ended with %lld s of data: not saved (under %lld s)\n",
                         s->info.id, app.c_str(), static_cast<long long>(s->dataSeconds),
                         static_cast<long long>(slog::kMinSessionSec));
            continue;
        }
        const std::string stem = slog::fileTime(s->info.startUnix) + "_" + slog::fileSafeApp(s->info);
        std::string error;
        if (slog::writeSession(stateDir_ + "/sessions", stem, *s, columns_, slog::kKeepSessions, error)) {
            ++sessionsWritten_;
            std::fprintf(stderr, "[session] Session %d (%s) saved: sessions/%s.json (%lld s of data, %zu rows)\n",
                         s->info.id, app.c_str(), stem.c_str(), static_cast<long long>(s->dataSeconds),
                         s->timeline.rows());
        } else {
            std::fprintf(stderr, "[session] Session %d (%s) couldn't be saved: %s\n", s->info.id, app.c_str(),
                         error.c_str());
        }
        ui_.lastCard = slog::shortCard(*s, columns_);  // the Logs tab: 3 lines
        hudCard_ = slog::endCard(*s, columns_);       // the panel's 10 s card: the whole card
        hudCardUntil_ = now + kHudCardSec;
        changed();
    }
}

void SessionService::setRecord(bool on, const SessionInfo& session, double now) {
    if (on == record_.isOpen()) return;
    if (!on) {
        const uint64_t rows = record_.rows();
        const std::string name = baseName(record_.path());
        closeRecord();
        ui_.recordLine = record_.failed() ? "Direct Record failed: can't write saves/" + name
                                          : "Recorded " + std::to_string(rows) + " s";
        ui_.recordPath = "saves/" + name;
        ui_.recording = false;
        std::fprintf(stderr, "[record] Direct Record stopped: %llu rows in saves/%s + .json%s\n",
                     static_cast<unsigned long long>(rows), name.c_str(),
                     record_.failed() ? " (writing the CSV failed: it's incomplete)" : "");
        changed();
        return;
    }
    (void)now;
    recordStartUnix_ = static_cast<int64_t>(std::time(nullptr));
    SessionInfo named = session;
    if (named.id == 0) named.appName = "no-game";
    const std::string path = stateDir_ + "/saves/" + slog::fileTime(recordStartUnix_) + "_" +
                             slog::fileSafeApp(named) + "_record.csv";
    std::string error;
    if (record_.open(path, columns_, error)) {
        SessionInfo window = named;
        window.startUnix = recordStartUnix_;
        recordSummary_ = slog::emptySummary(window, columns_, "headset");
        recordSummary_.note = "Direct Record: summary of the recorded window";
        ui_.recordLine = "Recording 0:00";
        ui_.recordPath = "saves/" + baseName(path);
        std::fprintf(stderr, "[record] Direct Record started: %s (flushed every 5 s)\n", path.c_str());
    } else {
        ui_.recordLine = "Direct Record failed: " + error;
        ui_.recordPath.clear();
        std::fprintf(stderr, "[record] Direct Record couldn't start: %s\n", error.c_str());
    }
    ui_.recording = record_.isOpen();  // a failed start stays visibly off
    changed();
}

void SessionService::save(const SessionInfo& session, double now) {
    (void)now;
    const int64_t unixNow = static_cast<int64_t>(std::time(nullptr));
    SessionInfo named = session;
    if (named.id == 0) named.appName = "no-game";
    const std::string stem = slog::fileTime(unixNow) + "_" + slog::fileSafeApp(named) + "_save";
    const std::string dir = stateDir_ + "/saves";
    // The timeline is the last 10 minutes, and the summary is that window's own (always). While Session Record is
    // on, the open session's summary so far rides along as "session_so_far"
    int64_t ringStart = 0;
    slog::Timeline window = ring_.timeline(kindsOf(columns_), ringStart, unixNow);
    SessionInfo windowInfo = named;
    windowInfo.startUnix = ringStart;
    slog::SessionData data = slog::emptySummary(windowInfo, columns_, "headset");
    for (size_t i = 0; i < window.rows(); ++i) {
        const slog::TimelineRow row = window.row(i);
        const std::vector<float> values(row.values, row.values + window.columns());
        slog::addToSummary(data, columns_, ringStart + row.offset, values);
    }
    if (data.lastUnix == 0) data.lastUnix = unixNow;  // an empty window still says when it was saved
    const slog::SessionData* current = sessionLogs_ ? log_.current() : nullptr;
    data.note = current != nullptr
                    ? "Direct Save: summary and timeline of the last 10 minutes; session_so_far is the open session's "
                      "summary so far"
                    : "Direct Save: summary and timeline of the last 10 minutes (Session Record is off or no session "
                      "is open: no session summary)";
    data.timeline = std::move(window);
    std::string json = slog::summaryJson(data, columns_);
    if (current != nullptr) {
        slog::SessionData so;  // the stats only: its timeline stays in RAM
        so.info = current->info;
        so.source = current->source;
        so.stats = current->stats;
        so.hist = current->hist;
        so.dataSeconds = current->dataSeconds;
        so.lastUnix = current->lastUnix;
        // summaryJson ends "\n}\n": the session's object goes in as one more key
        const size_t end = json.rfind('}');
        if (end != std::string::npos) {
            std::string inner = slog::summaryJson(so, columns_);
            while (!inner.empty() && inner.back() == '\n') inner.pop_back();
            json = json.substr(0, end);
            while (!json.empty() && json.back() == '\n') json.pop_back();
            json += ",\n  \"session_so_far\": " + inner + "\n}\n";
        }
    }
    std::string error;
    bool ok = makeDirectories(dir) && atomicWriteFile(dir + "/" + stem + ".json", json, error);
    if (ok) {
        const std::string gz = slog::gzip(slog::timelineCsv(data.timeline, columns_, ringStart));
        ok = !gz.empty() && atomicWriteFile(dir + "/" + stem + ".csv.gz", gz, error);
    }
    if (ok) {
        // the open Direct Record's CSV is still being written: it neither counts nor goes
        slog::pruneByCount(dir, slog::kKeepSaves, record_.isOpen() ? stemOf(record_.path()) : std::string());
        const std::string seconds = std::to_string(ring_.sizeWithin(unixNow));
        ui_.saveLine = "Saved " + slog::clockTime(unixNow) + " (" + seconds + " s)";
        ui_.savePath = "saves/" + stem;
        std::fprintf(stderr, "[save] Direct Save: %s/%s.json + .csv.gz (%zu s of the last 10 min)\n", dir.c_str(),
                     stem.c_str(), ring_.sizeWithin(unixNow));
    } else {
        ui_.saveLine = "Direct Save failed: " + (error.empty() ? std::string("can't write ") + dir : error);
        ui_.savePath.clear();
        std::fprintf(stderr, "[save] %s\n", ui_.saveLine.c_str());
    }
    changed();
}

void SessionService::shutdown() {
    log_.endAll();
    writeEnded(0);
    if (record_.isOpen()) closeRecord();
    ui_.recording = false;
    crash_.shutdown();
}

void SessionService::closeRecord() {
    std::string json = record_.path();
    record_.close();
    const size_t dot = json.rfind(".csv");
    json = (dot == std::string::npos ? json : json.substr(0, dot)) + ".json";
    std::string error;
    if (!atomicWriteFile(json, slog::summaryJson(recordSummary_, columns_), error)) {
        std::fprintf(stderr, "[record] Direct Record's summary couldn't be written: %s\n", error.c_str());
    }
    recordSummary_ = slog::SessionData();
    slog::pruneByCount(stateDir_ + "/saves", slog::kKeepSaves);
}

std::vector<std::string> SessionService::hudCard(double now) const {
    return now < hudCardUntil_ ? hudCard_ : std::vector<std::string>();
}

std::string SessionService::debugText() const {
    char line[320];
    const slog::SessionData* s = log_.current();
    std::snprintf(line, sizeof(line),
                  "== Session log ==\nopen session %d (%s): %lld s of data, %zu rows at %d s, %zu KB RAM | saved %llu, "
                  "skipped %llu | ring %zu s | record %s | crash recorder %s (%llu records)\n",
                  s ? s->info.id : 0, s ? s->info.appKey.c_str() : "-", s ? static_cast<long long>(s->dataSeconds) : 0LL,
                  s ? s->timeline.rows() : 0, s ? s->timeline.step() : 0, log_.bytes() / 1024,
                  static_cast<unsigned long long>(sessionsWritten_), static_cast<unsigned long long>(sessionsSkipped_),
                  ring_.size(), record_.isOpen() ? "on" : "off", crash_.enabled() ? "on" : "off",
                  static_cast<unsigned long long>(crash_.written()));
    return line;
}
