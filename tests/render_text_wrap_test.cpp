// wrapLines: the settings panel's line wrapping. English breaks only at spaces (as before); Japanese also breaks
// between characters, but never puts 、。」） at the start of a line or 「（ at the end, and never splits UTF-8.
#include "text_wrap.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

/** A fake pen: ASCII is 1 wide, everything else (a whole UTF-8 character) is 2 wide. */
double width(const std::string& s) {
    double w = 0;
    for (const char c : s) {
        const auto b = static_cast<unsigned char>(c);
        if (b < 0x80) w += 1;
        else if ((b & 0xC0) == 0xC0 || b >= 0xF0) w += 2;  // the lead byte of a multi-byte character
    }
    return w;
}

using Lines = std::vector<std::string>;

Lines wrap(const std::string& text, double maxW) {
    return frame_perf_overlay::wrapLines(text, maxW, width);
}

void expect(const char* what, const std::string& text, double maxW, const Lines& want) {
    const Lines got = wrap(text, maxW);
    if (got != want) {
        std::printf("FAIL %s (maxW %g)\n  got:", what, maxW);
        for (const auto& l : got) std::printf(" [%s]", l.c_str());
        std::printf("\n  want:");
        for (const auto& l : want) std::printf(" [%s]", l.c_str());
        std::printf("\n");
        ++failures;
    }
}

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

/** True if every line is whole UTF-8 (no line starts in the middle of a character) */
bool wholeUtf8(const Lines& lines) {
    for (const auto& l : lines) {
        if (!l.empty() && (static_cast<unsigned char>(l[0]) & 0xC0) == 0x80) return false;
    }
    return true;
}

}  // namespace

int main() {
    // English: the same as the old greedy split at spaces
    expect("english", "aaa bbb ccc", 7, {"aaa bbb", "ccc"});
    expect("english fits", "aaa bbb", 20, {"aaa bbb"});
    expect("long word stays whole", "ab abcdefghij cd", 5, {"ab", "abcdefghij", "cd"});
    expect("double space kept", "a  b", 20, {"a  b"});
    expect("empty", "", 10, {});

    // Japanese breaks between characters (3 characters = width 6 per line)
    expect("japanese", "あいうえおかきくけこ", 6, {"あいう", "えおか", "きくけ", "こ"});
    expect("kanji", "漢字を並べる", 8, {"漢字を並", "べる"});

    // Never 、。」） at the start of a line: the character before it goes down too
    expect("period not at line start", "あい。う", 4, {"あ", "い。", "う"});
    expect("comma not at line start", "あいう、え", 6, {"あい", "う、え"});
    expect("close bracket not at line start", "あ（い）う", 6, {"あ", "（い）", "う"});
    expect("long vowel mark", "あカー", 4, {"あ", "カー"});
    // Never 「（ at the end of a line
    expect("open bracket not at line end", "あ「い", 4, {"あ", "「い"});

    // ASCII words stay whole next to Japanese; a space is dropped at a break
    expect("ascii word whole", "ログ Frame が", 8, {"ログ", "Frame が"});
    expect("open bracket stays with the ascii after it", "あ時系列（CSV）だけ", 12, {"あ時系列", "（CSV）だけ"});
    expect("ascii word not split from )", "あいうCSV）え", 10, {"あいう", "CSV）え"});
    expect("ascii glued to a Japanese character", "10分を", 3, {"10", "分", "を"});

    // The real strings: wrapping loses nothing and never starts a line with a forbidden character
    const std::string hint = "直前の 10 分を、ディスクの上で書き換えながら残します。Frame が落ちたり電源が切れたりしても、"
                             "ほかと違ってログが残ります。時系列（CSV）だけです";
    for (double w = 6; w <= 120; w += 1) {
        const Lines lines = wrap(hint, w);
        std::string joined;
        for (const auto& l : lines) {
            joined += l;
            check(l.rfind("、", 0) != 0 && l.rfind("。", 0) != 0 && l.rfind("）", 0) != 0, "forbidden line start");
        }
        std::string expected;
        for (const char c : hint) {
            if (c != ' ') expected += c;
        }
        std::string joinedNoSpace;
        for (const char c : joined) {
            if (c != ' ') joinedNoSpace += c;
        }
        check(joinedNoSpace == expected, "text is kept");
        check(wholeUtf8(lines), "whole UTF-8");
    }

    // Broken UTF-8 (a cut-off character) must not crash or loop; the bytes come back
    {
        const std::string broken = "あい\xE3\x81";
        const Lines lines = wrap(broken, 4);
        std::string joined;
        for (const auto& l : lines) joined += l;
        check(joined == broken, "broken UTF-8 is kept as is");
    }

    if (failures == 0) std::printf("render-text-wrap: all passed\n");
    return failures == 0 ? 0 : 1;
}
