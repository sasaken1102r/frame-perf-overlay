// 文章を幅で折り返して行に分ける（純粋な計算。文字の幅を測るのは呼び出し側が渡す関数）。
// 英語は今までどおり半角スペースの所だけで折る。日本語（かな・漢字・全角の記号）は、文字と文字の間でも折る。
// 行頭に「、。」や閉じかっこ、行末に開きかっこが来る折り方はしない（その分は前の文字ごと次の行へ送る）。
// UTF-8 の途中では絶対に切らない。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace frame_perf_overlay {

namespace text_wrap_detail {

/** UTF-8 の 1 文字を読んで、コードポイントと長さ（バイト）を返す。壊れた並びは 1 バイトずつ進む。 */
inline uint32_t decodeUtf8(const std::string& s, size_t pos, size_t& len) {
    const auto b0 = static_cast<unsigned char>(s[pos]);
    size_t need = 0;
    uint32_t cp = b0;
    if (b0 >= 0xF0 && b0 < 0xF8) {
        need = 3;
        cp = b0 & 0x07;
    } else if (b0 >= 0xE0 && b0 < 0xF0) {
        need = 2;
        cp = b0 & 0x0F;
    } else if (b0 >= 0xC0 && b0 < 0xE0) {
        need = 1;
        cp = b0 & 0x1F;
    }
    // ASCII、途中の byte、足りない・壊れた並びは 1 byte だけ進む
    if (need == 0 || pos + need >= s.size()) {
        len = 1;
        return b0;
    }
    for (size_t i = 1; i <= need; ++i) {
        const auto b = static_cast<unsigned char>(s[pos + i]);
        if ((b & 0xC0) != 0x80) {
            len = 1;
            return b0;
        }
        cp = (cp << 6) | (b & 0x3F);
    }
    len = need + 1;
    return cp;
}

/** かな・漢字・全角の記号（文字と文字の間で折ってよい種類）か。 */
inline bool isCjk(uint32_t cp) {
    return (cp >= 0x2E80 && cp <= 0x2FDF) ||    // 部首
           (cp >= 0x3000 && cp <= 0x30FF) ||    // 句読点・かな
           (cp >= 0x3130 && cp <= 0x33FF) ||    // 注音・かな拡張・囲み文字
           (cp >= 0x3400 && cp <= 0x4DBF) ||    // 漢字拡張 A
           (cp >= 0x4E00 && cp <= 0x9FFF) ||    // 漢字
           (cp >= 0xF900 && cp <= 0xFAFF) ||    // 互換漢字
           (cp >= 0xFE30 && cp <= 0xFE4F) ||    // 縦書き用の記号
           (cp >= 0xFF00 && cp <= 0xFFEF) ||    // 全角・半角形
           (cp >= 0x20000 && cp <= 0x2FFFF);    // 漢字拡張 B 以降
}

/** 行頭に置いてはいけない文字か（、。・閉じかっこ・長音・小さいかななど）。 */
inline bool noLineStart(uint32_t cp) {
    switch (cp) {
        case 0x3001: case 0x3002:                  // 、。
        case 0xFF0C: case 0xFF0E: case 0xFF1A: case 0xFF1B:  // ，．：；
        case 0xFF01: case 0xFF1F: case 0xFF05:    // ！？％
        case 0x30FB: case 0x30FC: case 0x2026: case 0x2025:  // ・ー…‥
        case 0x3005: case 0x309D: case 0x309E: case 0x30FD: case 0x30FE:  // 々ゝゞヽヾ
        case 0xFF09: case 0xFF3D: case 0xFF5D: case 0xFF60:  // ）］｝｠
        case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011:  // 〉》」』】
        case 0x3015: case 0x3017: case 0x3019: case 0x301F:  // 〕〗〙〟
        case 0x2019: case 0x201D:                  // ’”
        case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049:  // ぁぃぅぇぉ
        case 0x3063: case 0x3083: case 0x3085: case 0x3087: case 0x308E:  // っゃゅょゎ
        case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9:  // ァィゥェォ
        case 0x30C3: case 0x30E3: case 0x30E5: case 0x30E7: case 0x30EE:  // ッャュョヮ
        case 0x30F5: case 0x30F6:                  // ヵヶ
            return true;
        default:
            return false;
    }
}

/** 行末に置いてはいけない文字か（開きかっこ）。 */
inline bool noLineEnd(uint32_t cp) {
    switch (cp) {
        case 0x3008: case 0x300A: case 0x300C: case 0x300E: case 0x3010:  // 〈《「『【
        case 0x3014: case 0x3016: case 0x3018: case 0x301D:               // 〔〖〘〝
        case 0xFF08: case 0xFF3B: case 0xFF5B: case 0xFF5F:               // （［｛｟
        case 0x2018: case 0x201C:                                         // ‘“
            return true;
        default:
            return false;
    }
}

/** 折り返しの最小の塊 1 つ。 */
struct Atom {
    std::string text;
    bool spaceBefore = false;  ///< 前の塊と半角スペースで区切られている（折る所では、そのスペースは捨てる）
    uint32_t first = 0;        ///< 先頭の文字
    uint32_t last = 0;         ///< 最後の文字
};

/** この塊の前で折ってよいか（スペースの所はいつも可。文字と文字の間は、行頭・行末の禁則に当たらないとき）。 */
inline bool canBreakBefore(const Atom& prev, const Atom& next) {
    if (next.spaceBefore) return true;
    return !noLineStart(next.first) && !noLineEnd(prev.last);
}

}  // namespace text_wrap_detail

/**
 * 文章を、幅 maxW を超えない行に分ける（欲張り法）。
 * @param text 文章（UTF-8）
 * @param maxW 1 行の最大の幅
 * @param measure 文字列の幅を返す関数 double(const std::string&)
 * @return 行のリスト（空の行は入れない）。1 つの塊（英単語など）が maxW より長いときは、その行だけはみ出す
 */
template <typename Measure>
std::vector<std::string> wrapLines(const std::string& text, double maxW, Measure measure) {
    using text_wrap_detail::Atom;
    std::vector<std::string> lines;
    std::vector<Atom> line;
    const auto join = [](const std::vector<Atom>& atoms) {
        std::string out;
        for (size_t i = 0; i < atoms.size(); ++i) {
            if (i > 0 && atoms[i].spaceBefore) out += ' ';
            out += atoms[i].text;
        }
        return out;
    };
    size_t pos = 0;
    while (pos < text.size()) {
        size_t space = text.find(' ', pos);
        if (space == std::string::npos) space = text.size();
        const std::string word = text.substr(pos, space - pos);
        pos = space + 1;
        // 単語を塊に分ける: 日本語は 1 文字ずつ、そのほか（ASCII の単語など）は続く限り 1 つ
        std::vector<Atom> atoms;
        size_t i = 0;
        bool prevCjk = false;
        while (i < word.size()) {
            size_t len = 1;
            const uint32_t cp = text_wrap_detail::decodeUtf8(word, i, len);
            const bool cjk = text_wrap_detail::isCjk(cp);
            if (atoms.empty() || cjk || prevCjk) {
                atoms.emplace_back();
                atoms.back().first = cp;
            }
            atoms.back().text.append(word, i, len);
            atoms.back().last = cp;
            prevCjk = cjk;
            i += len;
        }
        if (atoms.empty()) atoms.emplace_back();  // 連続したスペースの間の空の単語（今までと同じに、スペースだけ足す）
        atoms.front().spaceBefore = true;
        for (Atom& atom : atoms) {
            if (line.empty() || (line.size() == 1 && line.front().text.empty())) {
                atom.spaceBefore = false;  // 行の頭（空の塊だけのときも、頭に空白は出さない）
                line.clear();
                line.push_back(std::move(atom));
                continue;
            }
            std::vector<Atom> candidate = line;
            candidate.push_back(atom);
            if (measure(join(candidate)) <= maxW) {
                line.push_back(std::move(atom));
                continue;
            }
            // 入らない: 折れる所まで戻って、そこから次の行にする（禁則の文字は前の文字ごと送る）
            size_t at = line.size();  // line[at] から次の行になる（at == line.size() は今の塊から）
            const auto allowed = [&](size_t k) {
                return k == line.size() ? text_wrap_detail::canBreakBefore(line.back(), atom)
                                        : text_wrap_detail::canBreakBefore(line[k - 1], line[k]);
            };
            while (at > 0 && !allowed(at)) --at;
            if (at == 0) {
                line.push_back(std::move(atom));  // 折れる所がない（長い単語）。はみ出したまま続ける
                continue;
            }
            std::vector<Atom> next(std::make_move_iterator(line.begin() + static_cast<std::ptrdiff_t>(at)),
                                   std::make_move_iterator(line.end()));
            line.resize(at);
            lines.push_back(join(line));
            line = std::move(next);
            line.push_back(std::move(atom));
            line.front().spaceBefore = false;
        }
    }
    if (!line.empty()) {
        const std::string last = join(line);
        if (!last.empty()) lines.push_back(last);
    }
    return lines;
}

}  // namespace frame_perf_overlay
