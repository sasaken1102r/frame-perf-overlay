// T11: the power-off reason decoder (headset/power_off): pure parse + decode against captured kernel lines.
// Never reads the real journal (the cache test reads only its own temp file and /proc's boot id).
#include "power_off.h"
#include "render/widget_text.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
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

using namespace poweroff;

const char* kP = "qcom-pon c400000.spmi:pmic@0:pon@1300: ";

std::string line(const std::string& rest) {
    return std::string(kP) + rest;
}

PonReport parseAll(const std::vector<std::string>& messages) {
    PonReport r;
    for (const std::string& m : messages) parseLine(m, r);
    return r;
}

/** 2026-10-11: Jack restarted from the Steam menu. */
PonReport normalRestart() {
    return parseAll({line("PON_POFF_REASON1 0x02"), line("PON_OFF_REASON1 0x00000080"), line("PON_ON_REASON 0x80"),
                     line("PON_WARM_RESET_REASON1 0x02"), line("PON: trigger: Hard reset")});
}

/** 2026-10-17 12:54 boot: Jack shut down normally on 10-15, powered on with the power key. */
PonReport normalShutdown() {
    return parseAll({line("PON_PON_REASON1 0x80"), line("PON_WARM_RESET_REASON1 0x02"), line("PON_ON_REASON 0x80"),
                     line("PON_POFF_REASON1 0x02"), line("PON_OFF_REASON1 0x00000080"),
                     line("PON_PBS_FAULT_REASON1 0x00000000"), line("PON: type: PON reset seq"),
                     line("PON: trigger: KPDPWR_N")});
}

void parsesNormalRestart() {
    PonReport r;
    CHECK(!r.any());
    CHECK(parseLine(line("PON_POFF_REASON1 0x02"), r));
    CHECK(r.any());
    CHECK(r.regs.at("PON_POFF_REASON1") == 0x02);
    CHECK(parseLine(line("PON_OFF_REASON1 0x00000080"), r));
    CHECK(r.regs.at("PON_OFF_REASON1") == 0x80);
    CHECK(parseLine(line("PON: trigger: Hard reset"), r));
    CHECK(r.trigger == "Hard reset");

    const PonReport full = normalRestart();
    CHECK(full.regs.size() == 4);
    CHECK(full.regs.at("PON_ON_REASON") == 0x80);
    CHECK(full.regs.at("PON_WARM_RESET_REASON1") == 0x02);
    CHECK(full.trigger == "Hard reset");
    CHECK(full.type.empty());
    CHECK(decode(full) == "Normal restart");
    CHECK(complete(full));
    PonReport part;
    parseLine(line("PON_POFF_REASON1 0x02"), part);
    parseLine(line("PON: trigger: Hard reset"), part);
    CHECK(!complete(part));  // no PON_OFF_REASON1 yet
}

void parsesNormalShutdown() {
    const PonReport r = normalShutdown();
    CHECK(r.trigger == "KPDPWR_N");
    CHECK(r.type == "PON reset seq");
    CHECK(r.regs.at("PON_POFF_REASON1") == 0x02);
    CHECK(r.regs.at("PON_OFF_REASON1") == 0x80);
    CHECK(r.regs.at("PON_PBS_FAULT_REASON1") == 0);
    CHECK(r.regs.at("PON_ON_REASON") == 0x80);
    CHECK(r.regs.size() == 6);
    // the register's own name is kept whole ("PON_PON_REASON1" holds "PON_" twice)
    CHECK(r.regs.count("PON_PON_REASON1") == 1);
    CHECK(r.regs.count("PON_REASON1") == 0);
    // same off registers as the restart; the power-key trigger tells them apart
    CHECK(rawText(r) == "POFF 0x02 OFF 0x80 KPDPWR_N");
    CHECK(decode(r) == "Normal shutdown");
    CHECK(decode(r).size() <= 31);
}

void ignoresOtherLines() {
    PonReport r;
    CHECK(!parseLine("usb 1-1: new high-speed USB device number 2 using xhci-hcd", r));
    CHECK(!parseLine("PON_POFF_REASON1 0x02", r));  // right shape, not the pon driver
    CHECK(!parseLine("", r));
    CHECK(!parseLine(line("registered"), r));            // pon driver, but no register
    CHECK(!parseLine(line("PON_POFF_REASON1"), r));      // no value
    CHECK(!parseLine(line("PON_POFF_REASON1 zzz"), r));  // not hex
    CHECK(!parseLine(line("PON_POFF_REASON1 0x"), r));
    CHECK(!r.any());
    CHECK(r.regs.empty() && r.trigger.empty() && r.type.empty());
    // a good line after the noise still lands
    CHECK(parseLine(line("PON_POFF_REASON1 0x02"), r));
    CHECK(r.regs.size() == 1);
}

void decodeNeedsTheWholeMatch() {
    // same registers, other trigger: the table row doesn't apply, raw text instead
    PonReport r = normalRestart();
    r.trigger = "Soft reset";
    CHECK(decode(r) == "POFF 0x02 OFF 0x80 Soft reset");
    // other OFF register
    r = normalRestart();
    r.regs["PON_OFF_REASON1"] = 0x40;
    CHECK(decode(r) == "POFF 0x02 OFF 0x40 Hard reset");
    // a missing register: no table lookup
    r = normalRestart();
    r.regs.erase("PON_OFF_REASON1");
    CHECK(decode(r) == "POFF 0x02 Hard reset");
    // nothing parsed: nothing to say
    CHECK(decode(PonReport()).empty());
    CHECK(rawText(PonReport()).empty());
    // only a trigger
    PonReport t;
    t.trigger = "KPDPWR_N";
    CHECK(decode(t) == "KPDPWR_N");
}

void resultFitsAShortString() {
    PonReport r = normalRestart();
    r.trigger = std::string(80, 'x');
    CHECK(decode(r).size() <= 31);
    CHECK(!decode(r).empty());
    r.regs["PON_POFF_REASON1"] = 0xFFFFFFFFu;
    r.regs["PON_OFF_REASON1"] = 0xFFFFFFFFu;
    CHECK(decode(r).size() <= 31);
}

// A boot read before a decode row existed: the cached registers are decoded again at start (no journal read), so
// the new row applies without waiting for the next boot
void cachedRegistersAreDecodedAgain() {
    const std::string boot = currentBootId();
    CHECK(!boot.empty());
    char dirTemplate[] = "/tmp/fpo-poweroff-XXXXXX";
    const char* dir = mkdtemp(dirTemplate);
    CHECK(dir != nullptr);
    if (dir == nullptr || boot.empty()) return;
    const std::string path = std::string(dir) + "/power_off.json";
    {
        std::ofstream f(path);
        f << "{\n  \"boot_id\": \"" << boot << "\",\n  \"text\": \"POFF 0x02 OFF 0x80 KPDPWR_N\",\n"
          << "  \"regs\": { \"PON_OFF_REASON1\": 128, \"PON_POFF_REASON1\": 2 },\n"
          << "  \"trigger\": \"KPDPWR_N\",\n  \"type\": \"PON reset seq\"\n}\n";
    }
    std::string log;
    CHECK(lastPowerOff(dir, log) == "Normal shutdown");
    CHECK(log.empty());  // the cache was used: no journal read, nothing logged
    std::remove(path.c_str());
    rmdir(dir);
}

void parsesHexCaseAndSpacing() {
    PonReport r;
    CHECK(parseLine(line("PON_POFF_REASON1 0X0A  "), r));
    CHECK(r.regs.count("PON_POFF_REASON1") == 1 && r.regs.at("PON_POFF_REASON1") == 0x0A);
    CHECK(parseLine(line("PON: trigger:   Hard reset  "), r));
    CHECK(r.trigger == "Hard reset");  // trimmed
}

}  // namespace

/** 2026-12-06 18:49 boot on Linux 7.2 (SteamOS 2026-11): the lines have no driver prefix and a [hex]: name form. */
void parsesLinux72Form() {
    const std::vector<std::string> boot = {
        "mctp: management component transport protocol core",
        "PON: type [0x80]: PON reset seq",
        "PON: trigger [0x80]: KPDPWR_N",
        "PON: warm_reset_reason [0x02]: RESIN_N",
        "PON: poff_reason [0x02]: PS_HOLD",
        "PON: off_reason [0x80]: POFF_SEQ",
        "PON: fault_reason1 [0x00]: none",
        "PON: fault_reason2 [0x00]: none",
        "input: pmic_pwrkey as /devices/platform/soc@0/c400000.spmi/spmi-0/0-00/c400000.spmi:pmic@0:pon@1300:pwrkey/"
        "input/input0",
    };
    PonReport r;
    int taken = 0;
    size_t completeAt = boot.size();
    for (size_t i = 0; i < boot.size(); ++i) {
        taken += parseLine(boot[i], r) ? 1 : 0;
        if (completeAt == boot.size() && complete(r)) completeAt = i;
    }
    CHECK(taken == 7);  // the mctp and input lines aren't PON lines
    // the journal read stops at complete(): here the trigger comes first, so only after off_reason (line 5)
    CHECK(completeAt == 5);
    CHECK(r.trigger == "KPDPWR_N");
    CHECK(r.type == "PON reset seq");
    CHECK(r.regs.count("PON_POFF_REASON1") && r.regs.at("PON_POFF_REASON1") == 0x02);
    CHECK(r.regs.count("PON_OFF_REASON1") && r.regs.at("PON_OFF_REASON1") == 0x80);
    CHECK(r.regs.count("PON_WARM_RESET_REASON") && r.regs.at("PON_WARM_RESET_REASON") == 0x02);
    CHECK(r.regs.count("PON_FAULT_REASON1") && r.regs.at("PON_FAULT_REASON1") == 0x00);
    // the same registers and trigger as the older form's normal shutdown: the one table decodes both
    CHECK(decode(r) == "Normal shutdown");
    // not PON lines, or a broken one
    PonReport none;
    CHECK(!parseLine("PON: something without a value", none));
    CHECK(!parseLine("PON: poff_reason [0xzz]: PS_HOLD", none));
    CHECK(!parseLine("PON: two words [0x02]: x", none));
    CHECK(!none.any());
}

// The decoded texts are the English strings the panel translates (logNoteText): the two tables must agree
void decodedTextsAreTheTranslatedOnes() {
    const frame_perf_overlay::WidgetText& en = frame_perf_overlay::widgetText(frame_perf_overlay::WidgetLanguage::En);
    CHECK(decode(normalRestart()) == en.powerOffRestart);
    CHECK(decode(normalShutdown()) == en.powerOffShutdown);
}

// power_off.json is real JSON whatever the kernel logged: quotes, backslashes and control characters in the trigger
// or type are escaped, and a later start reads the same registers and trigger back (and decodes them again)
void cacheJsonEscapesStrings() {
    const std::string plain = cacheJson("abc", "Normal shutdown", normalShutdown());
    // the ordinary case writes the same file as before
    CHECK(plain == "{\n  \"boot_id\": \"abc\",\n  \"text\": \"Normal shutdown\",\n"
                   "  \"regs\": { \"PON_OFF_REASON1\": 128, \"PON_ON_REASON\": 128, \"PON_PBS_FAULT_REASON1\": 0, "
                   "\"PON_POFF_REASON1\": 2, \"PON_PON_REASON1\": 128, \"PON_WARM_RESET_REASON1\": 2 },\n"
                   "  \"trigger\": \"KPDPWR_N\",\n  \"type\": \"PON reset seq\"\n}\n");

    const std::string boot = currentBootId();
    CHECK(!boot.empty());
    char dirTemplate[] = "/tmp/fpo-poweroff-XXXXXX";
    const char* dir = mkdtemp(dirTemplate);
    CHECK(dir != nullptr);
    if (dir == nullptr || boot.empty()) return;
    PonReport odd;
    odd.regs["PON_POFF_REASON1"] = 2;
    odd.regs["PON_OFF_REASON1"] = 0x80;
    odd.trigger = "K \"x\" \\ y\tz";
    odd.type = "a\nb";
    const std::string text = decode(odd);  // unknown trigger: the raw text, quotes and all
    CHECK(text.find("\"x\"") != std::string::npos);
    const std::string path = std::string(dir) + "/power_off.json";
    std::ofstream(path) << cacheJson(boot, text, odd);
    std::string log;
    CHECK(lastPowerOff(dir, log) == text);  // the cache parsed: the same trigger decoded again, no journal read
    CHECK(log.empty());
    std::remove(path.c_str());
    rmdir(dir);
}

int main() {
    parsesNormalRestart();
    parsesNormalShutdown();
    cachedRegistersAreDecodedAgain();
    ignoresOtherLines();
    decodeNeedsTheWholeMatch();
    resultFitsAShortString();
    parsesHexCaseAndSpacing();
    parsesLinux72Form();
    cacheJsonEscapesStrings();
    decodedTextsAreTheTranslatedOnes();
    if (failures == 0) std::printf("power_off_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
