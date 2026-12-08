#include "power_off.h"

#include "atomic_file.h"
#include "json.h"

#include <systemd/sd-journal.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace poweroff {

namespace {

/** A known power-off: the registers and the trigger as logged, and what it was. */
struct Known {
    uint32_t poff;        ///< PON_POFF_REASON1
    uint32_t off;         ///< PON_OFF_REASON1
    const char* trigger;  ///< "PON: trigger: ..."
    const char* text;     ///< at most 31 bytes
};

// Built from real events on a Frame. Add a row per captured event; an
// unknown combination shows its raw registers. The texts stay English (stored, and cached in power_off.json); the
// panel shows them in its language through WidgetText (powerOffRestart, powerOffShutdown: add a new text there too)
constexpr Known kKnown[] = {
    // 2026-10-11 19:55, restarted from the Steam menu
    {0x02, 0x80, "Hard reset", "Normal restart"},
    // 2026-10-15, shut down from the Steam menu; powered on with the power key on 2026-10-17 12:54
    {0x02, 0x80, "KPDPWR_N", "Normal shutdown"},
};

constexpr int kMaxEntries = 20000;  ///< kernel messages read at most (the qcom-pon lines come in the first second)

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool reg(const PonReport& r, const char* name, uint32_t& out) {
    const auto it = r.regs.find(name);
    if (it == r.regs.end()) return false;
    out = it->second;
    return true;
}

}  // namespace

namespace {

/**
 * The newer kernels' form (Linux 7.2, SteamOS 2026-11): "PON: poff_reason [0x02]: PS_HOLD", "PON: trigger [0x80]:
 * KPDPWR_N", with no driver prefix. The registers go in under the older names, so one decode table serves both.
 * @return true if it was such a line
 */
bool parseBracketLine(const std::string& message, PonReport& report) {
    const size_t pon = message.find("PON: ");
    if (pon == std::string::npos) return false;
    const size_t open = message.find(" [0x", pon);
    const size_t close = open == std::string::npos ? std::string::npos : message.find("]: ", open);
    if (close == std::string::npos) return false;
    const std::string name = message.substr(pon + 5, open - (pon + 5));
    if (name.empty() || name.find(' ') != std::string::npos) return false;
    char* end = nullptr;
    const std::string hex = message.substr(open + 4, close - (open + 4));
    const unsigned long v = std::strtoul(hex.c_str(), &end, 16);
    if (hex.empty() || end != hex.c_str() + hex.size()) return false;
    const std::string text = trim(message.substr(close + 3));
    if (name == "trigger") {
        report.trigger = text;
    } else if (name == "type") {
        report.type = text;
    } else if (name == "poff_reason") {
        report.regs["PON_POFF_REASON1"] = static_cast<uint32_t>(v);
    } else if (name == "off_reason") {
        report.regs["PON_OFF_REASON1"] = static_cast<uint32_t>(v);
    } else {
        std::string upper = "PON_";
        for (const char c : name) upper += static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
        report.regs[upper] = static_cast<uint32_t>(v);
    }
    return true;
}

}  // namespace

bool parseLine(const std::string& message, PonReport& report) {
    if (parseBracketLine(message, report)) return true;
    if (message.find("qcom-pon") == std::string::npos) return false;
    const size_t trigger = message.find("PON: trigger:");
    if (trigger != std::string::npos) {
        report.trigger = trim(message.substr(trigger + 13));
        return true;
    }
    const size_t type = message.find("PON: type:");
    if (type != std::string::npos) {
        report.type = trim(message.substr(type + 10));
        return true;
    }
    // "...: PON_POFF_REASON1 0x02": the register is the word before the value (PON_PON_REASON1 has "PON_" twice)
    const size_t lower = message.rfind(" 0x"), upper = message.rfind(" 0X");
    const size_t space = lower == std::string::npos ? upper : upper == std::string::npos ? lower : std::max(lower, upper);
    if (space == std::string::npos || space == 0) return false;
    const size_t before = message.rfind(' ', space - 1);
    const size_t name = before == std::string::npos ? 0 : before + 1;
    if (message.compare(name, 4, "PON_") != 0) return false;
    const std::string value = trim(message.substr(space + 1));
    if (value.size() < 3 || value[0] != '0' || (value[1] != 'x' && value[1] != 'X')) return false;
    char* end = nullptr;
    const unsigned long v = std::strtoul(value.c_str() + 2, &end, 16);
    if (end == value.c_str() + 2) return false;
    report.regs[message.substr(name, space - name)] = static_cast<uint32_t>(v);
    return true;
}

bool complete(const PonReport& report) {
    // All three: the older kernels log the trigger last, Linux 7.2 logs it first and off_reason after poff_reason
    return !report.trigger.empty() && report.regs.count("PON_POFF_REASON1") != 0 &&
           report.regs.count("PON_OFF_REASON1") != 0;
}

std::string rawText(const PonReport& report) {
    std::string out;
    char part[48];
    uint32_t v = 0;
    if (reg(report, "PON_POFF_REASON1", v)) {
        std::snprintf(part, sizeof(part), "POFF 0x%02X", v);
        out += part;
    }
    if (reg(report, "PON_OFF_REASON1", v)) {
        std::snprintf(part, sizeof(part), "%sOFF 0x%X", out.empty() ? "" : " ", v);
        out += part;
    }
    if (!report.trigger.empty()) out += (out.empty() ? "" : " ") + report.trigger;
    return out;
}

std::string decode(const PonReport& report) {
    uint32_t poff = 0, off = 0;
    const bool havePoff = reg(report, "PON_POFF_REASON1", poff);
    const bool haveOff = reg(report, "PON_OFF_REASON1", off);
    if (havePoff && haveOff) {
        for (const Known& k : kKnown) {
            if (k.poff == poff && k.off == off && report.trigger == k.trigger) return k.text;
        }
    }
    const std::string raw = rawText(report);
    return raw.size() > 31 ? raw.substr(0, 31) : raw;
}

std::string currentBootId() {
    std::ifstream file("/proc/sys/kernel/random/boot_id");
    std::string id;
    std::getline(file, id);
    std::string out;
    for (const char c : id) {
        if (c != '-' && c != '\n') out += c;
    }
    return out.size() == 32 ? out : std::string();
}

bool readJournal(const std::string& bootId, PonReport& report, std::string& error) {
    sd_journal* j = nullptr;
    int rc = sd_journal_open(&j, SD_JOURNAL_LOCAL_ONLY | SD_JOURNAL_SYSTEM);
    if (rc < 0) {
        error = std::string("sd_journal_open: ") + std::strerror(-rc);
        return false;
    }
    const std::string bootMatch = "_BOOT_ID=" + bootId;
    sd_journal_add_match(j, bootMatch.c_str(), 0);
    sd_journal_add_match(j, "_TRANSPORT=kernel", 0);
    sd_journal_seek_head(j);
    int entries = 0;
    while (entries < kMaxEntries && sd_journal_next(j) > 0) {
        ++entries;
        const void* data = nullptr;
        size_t length = 0;
        if (sd_journal_get_data(j, "MESSAGE", &data, &length) < 0) continue;
        const char* text = static_cast<const char*>(data);
        if (length < 8 || std::strncmp(text, "MESSAGE=", 8) != 0) continue;
        parseLine(std::string(text + 8, length - 8), report);
        if (complete(report)) break;  // they're logged together: nothing more to find
    }
    sd_journal_close(j);
    if (!report.any()) {
        error = "no qcom-pon lines in this boot's kernel journal (" + std::to_string(entries) + " messages read)";
        return false;
    }
    return true;
}

std::string cacheJson(const std::string& bootId, const std::string& text, const PonReport& report) {
    // "regs" + "trigger" are what a later start decodes; "text" is for people reading the file
    std::string regsJson;
    for (const auto& r : report.regs) {
        regsJson += (regsJson.empty() ? "" : ", ") + jsonString(r.first) + ": " + std::to_string(r.second);
    }
    return "{\n  \"boot_id\": " + jsonString(bootId) + ",\n  \"text\": " + jsonString(text) + ",\n  \"regs\": { " +
           regsJson + " },\n  \"trigger\": " + jsonString(report.trigger) + ",\n  \"type\": " +
           jsonString(report.type) + "\n}\n";
}

std::string lastPowerOff(const std::string& stateDir, std::string& log) {
    log.clear();
    const std::string path = stateDir + "/power_off.json";
    const std::string boot = currentBootId();
    {
        std::ifstream file(path, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        JsonValue root;
        std::string error;
        if (file && parseJson(text.str(), root, error)) {
            const JsonValue* id = root.get("boot_id");
            const JsonValue* regs = root.get("regs");
            const JsonValue* trigger = root.get("trigger");
            // Read once this boot already: decode the cached registers again, so a decode row added since applies
            // at once. A cache from before "regs" was written falls through and reads the journal one more time
            if (id != nullptr && id->isString() && id->text == boot && !boot.empty() && regs != nullptr &&
                regs->isObject()) {
                PonReport cached;
                for (const auto& r : regs->members) {
                    if (r.second.isNumber()) cached.regs[r.first] = static_cast<uint32_t>(r.second.number);
                }
                if (trigger != nullptr && trigger->isString()) cached.trigger = trigger->text;
                if (const JsonValue* type = root.get("type")) cached.type = type->isString() ? type->text : "";
                return decode(cached);
            }
        }
    }
    if (boot.empty()) {
        log = "can't read the boot id";
        return "";
    }
    PonReport report;
    std::string error;
    if (!readJournal(boot, report, error)) {
        log = "last power-off reason unknown: " + error;
        return "";  // not cached: the next start tries again (the kernel lines may not be in the journal yet)
    }
    const std::string text = decode(report);
    std::string regs;
    for (const auto& r : report.regs) {
        char part[64];
        std::snprintf(part, sizeof(part), "%s%s 0x%X", regs.empty() ? "" : ", ", r.first.c_str(), r.second);
        regs += part;
    }
    log = "last power-off: " + text + " (" + regs + "; trigger \"" + report.trigger + "\", type \"" + report.type +
          "\")";
    std::string saveError;
    if (!frame_perf_overlay::atomicWriteFile(path, cacheJson(boot, text, report), saveError)) log += "; can't remember it: " + saveError;
    return text;
}

}  // namespace poweroff
