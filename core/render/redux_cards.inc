// The Redux cards: Overview, Memory, Wi-Fi and Power & batteries, one 512 px column.
//
// Ported from flamingonads' frame-perf-redux fork (https://github.com/flamingonads/frame-perf-redux, its
// core/render/panel_cards.inc), with its author's permission. Its look is kept; what this build leaves out is the
// PC side (the PC lanes and box, the Streaming card), the audio half of its Wi-Fi/Audio card (here the third tile
// shows the link's rate instead) and the voice alerts' charger verdict (the charger tile keeps the panel's own check).
// The words are in the panel's language (WidgetText's r* strings).
//
// Included inside widgets.cpp's anonymous namespace, so it uses the same helpers and colors.

// ---- Look ----
constexpr Color kReduxCard = hexColor(0x22262d);  // the cards: kCard 5 % lighter, so the dark tiles stand out
constexpr Color kTile = hexColor(0x1d2228);       // inner tiles, between the panel's ground and the card
constexpr Color kToneGreen = hexColor(0x2d723b);  // battery-bar tones, used for every green / yellow / red fill
constexpr Color kToneYellow = hexColor(0x7d6022);
constexpr Color kToneRed = hexColor(0x923938);
constexpr Color kTeal = hexColor(0x39c5bb);       // the game's own resolution setting
constexpr double kPad = 8;                         // card edge to tile
constexpr double kTileGap = 8;
constexpr double kEdge = kPad + 10;  // content edge of every Redux card: where text in a tile starts

// Heights
constexpr double kOvTopH = 170;       // fps tile (fps line, then four boxes) and clock tile, while an app runs
constexpr double kOvTopIdleH = 92;    // no app running: fps line only, no boxes
constexpr double kOvLeftW = 324;      // the fps tile, wide enough for "2880 × 2880 · 150 %"
constexpr double kOvLaneStripH = 116; // the Frame box: title line, CPU lane over GPU lane
constexpr int kOverviewH = static_cast<int>(kPad + kOvTopH + kTileGap + kOvLaneStripH + kPad);
constexpr int kOverviewIdleShrink = static_cast<int>(kOvTopH - kOvTopIdleH);  // no app: no boxes
constexpr int kMemoryH = 68;
constexpr double kGridTileH = 62;
constexpr int kLinkAudioH = static_cast<int>(kPad + kGridTileH + kPad);
constexpr int kPowerBatteryH = static_cast<int>(kPad + kGridTileH + kPad);

// RAM warning (no setting for it)
constexpr double kRamWarnPct = 85.0;
constexpr double kRamCritPct = 95.0;

/** Card title (Memory), on the content edge */
void reduxTitle(const Pen& pen, double x, double y, const std::string& title) {
    pen.text(x + kEdge, y + 25, title, 17, kTextMuted);
}

/** The static layer of a Redux card: the lighter card, and Memory's title (the others carry theirs in the tiles). */
void staticRedux(const Pen& pen, double x, double y, int h, const WidgetInstance& w, const WidgetText& t) {
    drawCard(pen, x, y, kCardW, h, 12, kReduxCard, kReduxCard, 0);
    if (w.type == WidgetType::Memory) reduxTitle(pen, x, y, t.memory);
}

Color toneOf(Level level) {
    return level == Level::Crit ? kToneRed : level == Level::Warn ? kToneYellow : kToneGreen;
}

void fillTile(const Pen& pen, double x, double y, double w, double h) {
    pen.color(kTile);
    pen.roundedRect(x, y, w, h, 8);
    cairo_fill(pen.cr);
}

/** A filled pill with light text. @return its width */
double drawTonePill(const Pen& pen, double x, double top, const std::string& s, Color fill, bool alignRight = false,
                    double size = 13) {
    const double w = pen.measure(s, size, true) + 16;
    const double left = alignRight ? x - w : x;
    pen.color(fill);
    pen.roundedRect(left, top, w, size + 8, (size + 8) / 2);
    cairo_fill(pen.cr);
    pen.text(left + 8, top + size + 2, s, size, kText, true);
    return w;
}

/** A format with one long ("%ldm") or two ("%ldh %02ldm") */
std::string formatLongs(const char* format, long a, long b = 0) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), format, a, b);
    return buffer;
}

/** A format with one "%s" */
std::string formatText(const char* format, const std::string& value) {
    const std::string f = format;
    const size_t at = f.find("%s");
    return at == std::string::npos ? f : f.substr(0, at) + value + f.substr(at + 2);
}

/** Play time: "2h 40m", "35m" */
std::string shortDuration(const WidgetText& t, double seconds) {
    if (std::isnan(seconds) || seconds < 0) return "";
    const long m = static_cast<long>(seconds / 60.0 + 0.5);
    return m >= 60 ? formatLongs(t.rHoursFormat, m / 60, m % 60) : formatLongs(t.rMinutesFormat, m);
}

/** Minutes only ("67m"), so "142m to full" still fits next to the battery */
std::string minutesText(const WidgetText& t, double seconds) {
    if (std::isnan(seconds) || seconds < 0) return "";
    return formatLongs(t.rMinutesFormat, static_cast<long>(seconds / 60.0 + 0.5));
}

/** A frame-time line colored per segment: normal color, yellow past warn, red past crit. */
void drawLevelSeries(const Pen& pen, const GraphArea& area, const History& history, Color c, double warn,
                     double crit) {
    cairo_save(pen.cr);
    pen.roundedRect(area.x, area.y, area.w, area.h, 6);
    cairo_clip(pen.cr);
    cairo_set_line_width(pen.cr, 2.0);
    cairo_set_line_cap(pen.cr, CAIRO_LINE_CAP_ROUND);
    bool have = false;
    double px = 0, py = 0, pv = 0;
    for (const auto& p : history.points()) {
        if (std::isnan(p.v)) {
            have = false;
            continue;
        }
        const double x = area.xOf(p.t), y = area.yOf(p.v);
        if (have) {
            const double v = std::max(pv, p.v);
            pen.color(v > crit ? kDanger : v > warn ? kWarn : c);
            cairo_move_to(pen.cr, px, py);
            cairo_line_to(pen.cr, x, y);
            cairo_stroke(pen.cr);
        }
        px = x;
        py = y;
        pv = p.v;
        have = true;
    }
    cairo_restore(pen.cr);
}

// ---- Icons (line drawings, about 16-22 px) ----

void iconHeadset(const Pen& pen, double x, double cy, Color c) {
    cairo_save(pen.cr);
    cairo_new_path(pen.cr);
    pen.color(c);
    cairo_set_line_width(pen.cr, 1.6);
    cairo_set_line_join(pen.cr, CAIRO_LINE_JOIN_ROUND);
    const double t = cy - 6, b = cy + 6;
    cairo_move_to(pen.cr, x + 3, t);
    cairo_line_to(pen.cr, x + 19, t);
    cairo_curve_to(pen.cr, x + 21, t, x + 21, t, x + 21, t + 2);
    cairo_line_to(pen.cr, x + 21, b - 3);
    cairo_curve_to(pen.cr, x + 21, b, x + 21, b, x + 18, b);
    cairo_line_to(pen.cr, x + 15, b);
    cairo_line_to(pen.cr, x + 13, b - 3);
    cairo_line_to(pen.cr, x + 9, b - 3);
    cairo_line_to(pen.cr, x + 7, b);
    cairo_line_to(pen.cr, x + 4, b);
    cairo_curve_to(pen.cr, x + 1, b, x + 1, b, x + 1, b - 3);
    cairo_line_to(pen.cr, x + 1, t + 2);
    cairo_curve_to(pen.cr, x + 1, t, x + 1, t, x + 3, t);
    cairo_close_path(pen.cr);
    cairo_stroke(pen.cr);
    cairo_restore(pen.cr);
}

/** Fan: four blades round a hub, 11 x 11 */
void iconFan(const Pen& pen, double x, double cy, Color c) {
    cairo_save(pen.cr);
    pen.color(c);
    const double cx = x + 5.5;
    for (int k = 0; k < 4; ++k) {
        cairo_save(pen.cr);
        cairo_translate(pen.cr, cx, cy);
        cairo_rotate(pen.cr, k * M_PI / 2);
        cairo_new_path(pen.cr);
        cairo_move_to(pen.cr, 0, -1.2);
        cairo_curve_to(pen.cr, -1, -4, 0.5, -5.5, 2, -4.8);
        cairo_curve_to(pen.cr, 3, -4.2, 2, -2.2, 0.6, -1.2);
        cairo_close_path(pen.cr);
        cairo_fill(pen.cr);
        cairo_restore(pen.cr);
    }
    cairo_new_path(pen.cr);
    cairo_arc(pen.cr, cx, cy, 1.3, 0, 2 * M_PI);
    cairo_fill(pen.cr);
    cairo_restore(pen.cr);
}

/** Two controllers leaning apart in an open V, 22 x 18 */
void iconController(const Pen& pen, double x, double cy, Color c) {
    const auto one = [&](double px, double angle) {
        cairo_save(pen.cr);
        cairo_translate(pen.cr, px, cy + 8);  // pivot at the bottom of the handle
        cairo_rotate(pen.cr, angle);
        cairo_new_path(pen.cr);
        cairo_arc(pen.cr, 0, -12, 4.2, 0, 2 * M_PI);
        cairo_stroke(pen.cr);
        cairo_move_to(pen.cr, -2, -8);
        cairo_line_to(pen.cr, -1.5, 0);
        cairo_line_to(pen.cr, 1.5, 0);
        cairo_line_to(pen.cr, 2, -8);
        cairo_stroke(pen.cr);
        cairo_restore(pen.cr);
    };
    cairo_save(pen.cr);
    pen.color(c);
    cairo_set_line_width(pen.cr, 1.6);
    one(x + 8, -0.28);
    one(x + 14, 0.28);
    cairo_restore(pen.cr);
}

void iconPlug(const Pen& pen, double x, double cy, Color c, bool crossed) {
    cairo_save(pen.cr);
    pen.color(c);
    const double t = cy - 8;
    cairo_rectangle(pen.cr, x + 4, t, 2, 5);
    cairo_rectangle(pen.cr, x + 10, t, 2, 5);
    cairo_fill(pen.cr);
    cairo_move_to(pen.cr, x + 2, t + 5);
    cairo_line_to(pen.cr, x + 14, t + 5);
    cairo_line_to(pen.cr, x + 14, t + 8);
    cairo_arc(pen.cr, x + 8, t + 8, 6, 0, M_PI);
    cairo_close_path(pen.cr);
    cairo_fill(pen.cr);
    cairo_rectangle(pen.cr, x + 7, t + 13, 2, 4);
    cairo_fill(pen.cr);
    if (crossed) {
        cairo_set_line_width(pen.cr, 1.6);
        cairo_move_to(pen.cr, x + 1, cy + 9);
        cairo_line_to(pen.cr, x + 16, cy - 8);
        cairo_stroke(pen.cr);
    }
    cairo_restore(pen.cr);
}

/** Antenna mast + 4 bars. bars 0 = not connected (crossed). */
void iconAntenna(const Pen& pen, double x, double baseline, int bars, Color c) {
    cairo_save(pen.cr);
    cairo_set_line_width(pen.cr, 1.8);
    cairo_set_line_cap(pen.cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(pen.cr, CAIRO_LINE_JOIN_ROUND);
    pen.color(bars > 0 ? c : kTextMuted);
    cairo_move_to(pen.cr, x + 5, baseline);
    cairo_line_to(pen.cr, x + 5, baseline - 16);
    cairo_move_to(pen.cr, x + 1, baseline - 20);
    cairo_line_to(pen.cr, x + 5, baseline - 15);
    cairo_line_to(pen.cr, x + 9, baseline - 20);
    cairo_stroke(pen.cr);
    for (int k = 0; k < 4; ++k) {
        const double h = 5 + k * 4;
        if (k < bars) pen.color(c);
        else pen.color(kControlHover);
        pen.roundedRect(x + 14 + k * 6, baseline - h, 4, h, 1);
        cairo_fill(pen.cr);
    }
    if (bars == 0) {
        pen.color(kTextMuted);
        cairo_move_to(pen.cr, x + 2, baseline);
        cairo_line_to(pen.cr, x + 36, baseline - 20);
        cairo_stroke(pen.cr);
    }
    cairo_restore(pen.cr);
}

/** Battery with the % inside, filled in its tone. NaN = not connected ("--"). @return width */
double drawToneBattery(const Pen& pen, double x, double cy, double pct, Level level, bool charging, double w) {
    const double h = 22, top = cy - h / 2;
    cairo_save(pen.cr);
    pen.color(kBorder);
    cairo_set_line_width(pen.cr, 1.6);
    pen.roundedRect(x + 0.8, top + 0.8, w - 1.6, h - 1.6, 5);
    cairo_stroke(pen.cr);
    pen.roundedRect(x + w + 0.5, cy - 4, 3, 8, 1);
    cairo_fill(pen.cr);
    if (!std::isnan(pct)) {
        const double fw = std::max(2.0, (w - 6) * std::clamp(pct, 0.0, 100.0) / 100.0);
        pen.color(toneOf(level));
        pen.roundedRect(x + 3, top + 3, fw, h - 6, 3);
        cairo_fill(pen.cr);
    }
    const std::string s = std::isnan(pct) ? "--" : num(pct, 0) + "%";
    const double size = 14;
    const double tw = pen.measure(s, size, true) + (charging ? 11 : 0);
    double tx = x + (w - tw) / 2;
    tx += pen.text(tx, cy + 5, s, size, std::isnan(pct) ? kTextMuted : kText, true);
    if (charging) drawBolt(pen, tx + 1, cy + 6, kWarn);
    cairo_restore(pen.cr);
    return w + 4;
}

// ---- Overview ----

/** CPU or GPU word, load % and temperature on one line centred on cy */
void drawLoadLine(const Pen& pen, double x, double cy, bool gpu, const WidgetContext& ctx) {
    const Thresholds& th = ctx.thresholds;
    const double load = f(ctx, gpu ? kGpuBusyPct : kCpuUsagePct);
    const double temp = f(ctx, gpu ? kTempGpuC : kTempCpuC);
    const Level loadLevel = gpu ? levelOf(load, th.gpuWarnPct, th.gpuCritPct) : levelOf(load, th.cpuWarnPct, th.cpuCritPct);
    pen.text(x + 10, cy + 5, gpu ? "GPU" : "CPU", 14, gpu ? kGpu : kAccent, true);
    double lx = x + 10 + 38;
    const double base = cy + 9;
    lx += pen.text(lx, base, std::isnan(load) ? "--" : num(load, 0), 25, colorOf(loadLevel), true);
    lx += 3 + pen.text(lx + 3, base, "%", 14, kTextMuted);
    if (!std::isnan(temp)) {
        pen.text(lx + 8, base, num(temp, 0) + "°", 15, colorOf(levelOf(temp, th.tempWarnC, th.tempCritC), kTextMuted));
    }
}

// The graphs stop kGraphLabelW short so two small grey ms labels fit to their right, outside the graph:
// the budget level beside the dashed line, the latest value at the bottom
constexpr double kGraphLabelW = 28;

void drawGraphMs(const Pen& pen, const GraphArea& area, double budgetMs, const History& history) {
    const double lx = area.x + area.w + 4;
    if (budgetMs > 0) pen.text(lx, std::round(area.yOf(budgetMs)) + 3.5, num(budgetMs, 1), 9, kTextMuted);
    const auto& pts = history.points();
    if (!pts.empty() && !std::isnan(pts.back().v)) pen.text(lx, area.y + area.h - 1, num(pts.back().v, 1), 9, kTextMuted);
}

void drawStripLane(const Pen& pen, double x, double gx, double gy, double gw, double gh, bool gpu,
                   const WidgetContext& ctx, const History& history, double budgetMs) {
    const Thresholds& th = ctx.thresholds;
    drawLoadLine(pen, x, gy + gh / 2, gpu, ctx);
    pen.color(kBg);
    pen.roundedRect(gx, gy, gw, gh, 6);
    cairo_fill(pen.cr);
    const double maxV = budgetMs > 0 ? budgetMs * 1.5 : 16.7;
    const GraphArea area {gx, gy, gw, gh, 0.0, maxV, ctx.now, static_cast<double>(std::max(1, ctx.graphSeconds))};
    if (budgetMs > 0) drawGuide(pen, area, budgetMs, kTextMuted);
    const Color c = gpu ? kGpu : kAccent;
    drawSeriesFill(pen, area, history, c, kGpuFillAlpha);
    const double warn = budgetMs > 0 ? budgetMs * th.frameWarnRatio : 1e9;
    const double crit = budgetMs > 0 ? budgetMs * th.frameCritRatio : 1e9;
    drawLevelSeries(pen, area, history, c, warn, crit);
    drawGraphMs(pen, area, budgetMs, history);
}

/** The Frame box: "[headset] Frame" with the fan at the right, then a CPU lane over a GPU lane (worst frame times). */
void drawDeviceBox(const Pen& pen, double x, double y, double w, const WidgetContext& ctx, const History& cpuHistory,
                   const History& gpuHistory, double budgetMs) {
    const WidgetText& t = texts(ctx);
    const double boxH = kOvLaneStripH;
    fillTile(pen, x, y, w, boxH);
    const double tcy = y + 14;
    iconHeadset(pen, x + 10, tcy, kText);
    pen.text(x + 38, y + 20, t.rFrame, 15, kText, true);

    // Fan, right-aligned where the graphs end: the rpm text, the fan symbol before it
    double rx = x + w - 10 - kGraphLabelW;
    const double rpm = f(ctx, kFanRpm);
    const std::string rpmText = std::isnan(rpm) ? "--" : grouped(rpm);
    const double unitW = pen.measure(" rpm", 13.5);
    pen.text(rx - unitW, tcy + 4.5, " rpm", 13.5, kTextMuted);
    rx -= unitW;
    const double numW = pen.measure(rpmText, 13.5, true);
    pen.text(rx - numW, tcy + 4.5, rpmText, 13.5, kText, true);
    rx -= numW + 5 + 11;
    iconFan(pen, rx, tcy, kTextMuted);
    rx -= 10;

    // A pill left of the fan: thermal limit, else the CPU capped (the fastest capped cluster's max)
    const bool throttled = i(ctx, kThrottleCpu) != 0 || i(ctx, kThrottleGpu) != 0;
    if (throttled) {
        drawTonePill(pen, rx, y + 4, t.rThermalLimit, kToneRed, true);
    } else {
        double capped = std::nan("");
        for (uint16_t k = 0; k < kCpuClusterSlots; ++k) {
            const double mx = f(ctx, kCpuCluster0MaxMhz + k), hw = f(ctx, kCpuCluster0HwMaxMhz + k);
            if (!std::isnan(mx) && !std::isnan(hw) && mx < hw - 1.0) capped = mx;
        }
        if (!std::isnan(capped)) {
            char b[48];
            std::snprintf(b, sizeof(b), t.rCappedFormat, capped / 1000.0);
            drawTonePill(pen, rx, y + 4, b, kToneYellow, true);
        }
    }

    const double gx = x + 146, gw = w - 146 - 10 - kGraphLabelW, gy = y + 26, gh = boxH - 26 - 8;
    const double laneH = (gh - 6) / 2;
    drawStripLane(pen, x, gx, gy, gw, laneH, false, ctx, cpuHistory, budgetMs);
    drawStripLane(pen, x, gx, gy + laneH + 6, gw, laneH, true, ctx, gpuHistory, budgetMs);
    if (throttled) strokeRounded(pen, x + 1.5, y + 1.5, w - 3, boxH - 3, 7, kToneRed, 3.0);
}

/** A game or other scene app is running: the Overview shows its boxes */
bool appRunning(const WidgetContext& ctx) {
    return ok(ctx, kSceneAppName) || ok(ctx, kSceneAppKey);
}

/** A word-wrapped line of the game title: words, and whether the last one is the grey play time */
struct TitleLine {
    std::string text;
    bool tail = false;  // ends with the play time (drawn grey)
};

/** Wraps "title - 42m" into at most `maxLines` lines of `width`, right-aligned later. The play time never splits
 *  and always stays: if the title needs more lines, the last line ends in "…" before it. */
std::vector<TitleLine> wrapTitle(const Pen& pen, const std::string& title, const std::string& tail, double size,
                                 double width, int maxLines) {
    std::vector<std::string> words;
    for (size_t k = 0; k < title.size();) {
        const size_t sp = title.find(' ', k);
        const std::string w = title.substr(k, sp == std::string::npos ? std::string::npos : sp - k);
        if (!w.empty()) words.push_back(w);
        if (sp == std::string::npos) break;
        k = sp + 1;
    }
    const auto fits = [&](const std::string& s) { return pen.measure(s, size) <= width; };
    std::vector<std::string> lines;
    std::string cur;
    for (const std::string& w : words) {
        const std::string tryLine = cur.empty() ? w : cur + " " + w;
        if (cur.empty() || fits(tryLine)) {
            cur = tryLine;
        } else {
            lines.push_back(cur);
            cur = w;
        }
    }
    // The play time goes on the last line, or on a line of its own
    if (!tail.empty()) {
        const size_t sp = cur.rfind(" ");
        if (cur.empty() || fits(cur + tail)) {
            cur += tail;
        } else if (sp != std::string::npos && fits(cur.substr(sp + 1) + tail)) {
            // Take the last word down with the play time rather than leave the play time alone
            lines.push_back(cur.substr(0, sp));
            cur = cur.substr(sp + 1) + tail;
        } else {
            lines.push_back(cur);
            cur = tail.substr(1);
        }
    }
    if (!cur.empty()) lines.push_back(cur);
    if (static_cast<int>(lines.size()) > maxLines) {
        // Keep maxLines - 1 lines, then as much as fits of the rest with "…", then the play time
        std::string rest;
        for (size_t k = static_cast<size_t>(maxLines - 1); k < lines.size(); ++k) rest += (rest.empty() ? "" : " ") + lines[k];
        std::string body = tail.empty() ? rest : rest.substr(0, rest.size() - tail.size() + 1);  // without the play time
        while (!body.empty() && body.back() == ' ') body.pop_back();
        while (!body.empty() && !fits(body + "…" + tail)) {
            // Drop one whole character (UTF-8: continuation bytes, then the lead byte)
            while (!body.empty() && (static_cast<unsigned char>(body.back()) & 0xC0) == 0x80) body.pop_back();
            if (!body.empty()) body.pop_back();
        }
        lines.resize(static_cast<size_t>(maxLines - 1));
        lines.push_back(body + "…" + tail);
    }
    std::vector<TitleLine> out;
    for (size_t k = 0; k < lines.size(); ++k) out.push_back({lines[k], !tail.empty() && k + 1 == lines.size()});
    return out;
}

/** "HH:MM" or "h:MM AM" from the clock's "YYYY-MM-DD HH:MM:SS" (the Overview shows the time only, big) */
std::string overviewClock(const std::string& stamp, int format) {
    if (stamp.size() < 16) return "--";
    if (format != 12) return stamp.substr(11, 5);
    int hour = std::atoi(stamp.substr(11, 2).c_str());
    const char* ampm = hour >= 12 ? " PM" : " AM";
    hour %= 12;
    if (hour == 0) hour = 12;
    return std::to_string(hour) + ":" + stamp.substr(14, 2) + ampm;
}

void drawOverview(const Pen& pen, double x, double y, const WidgetContext& ctx, const WidgetHistory& h) {
    const Thresholds& th = ctx.thresholds;
    const WidgetText& t = texts(ctx);
    const bool app = appRunning(ctx);
    const double topH = app ? kOvTopH : kOvTopIdleH;
    const double innerW = kCardW - 2 * kPad;
    const double leftW = kOvLeftW;
    const double rightW = innerW - kTileGap - leftW;
    const double tx = x + kPad, ty = y + kPad;

    // fps tile
    fillTile(pen, tx, ty, leftW, topH);
    const double fps = f(ctx, kFrameAppFps);
    const double hz = f(ctx, kFrameDisplayHz);
    const Level fpsLevel = std::isnan(hz) ? Level::Normal : levelOf(fps, hz * th.fpsWarnRatio, hz * th.fpsCritRatio, true);
    double cx = tx + 10;
    cx += pen.text(cx, ty + 52, std::isnan(fps) ? "--" : num(fps, 0), 52, colorOf(fpsLevel), true);
    cx += 4 + pen.text(cx + 4, ty + 52, "fps", 20, kTextMuted);
    const int64_t throttled = ok(ctx, kFrameAppFps) ? i(ctx, kFrameThrottled) : 0;
    if (throttled > 0) {
        char rate[32];
        std::snprintf(rate, sizeof(rate), t.rRateFormat, static_cast<int>(throttled + 1));
        cx += 8 + drawTonePill(pen, cx + 8, ty + 37, rate, kToneYellow);
    } else if (!std::isnan(hz)) {
        cx += 6 + pen.text(cx + 6, ty + 52, "/ " + num(hz, 0) + " Hz", 17, kTextMuted);
    }
    {
        // Where the frames come from: "[headset] Frame", its text on the same baseline as "/ 90 Hz"
        const double pl = cx + 8, pt = ty + 37, pw = 8 + 22 + 5 + pen.measure(t.rFrame, 13, true) + 9;
        pen.color(kControl);
        pen.roundedRect(pl, pt, pw, 21, 10.5);
        cairo_fill(pen.cr);
        iconHeadset(pen, pl + 8, pt + 10.5, kText);
        pen.text(pl + 8 + 22 + 5, pt + 15, t.rFrame, 13, kText, true);
    }

    // Four boxes, a small grey label over each value: reprojected | resolution · SteamVR %,
    //                                                  frames dropped | game multiplier
    if (app) {
        const double boxGap = 6, boxH = 40, leftBoxW = 128, rightBoxW = leftW - 20 - boxGap - leftBoxW;
        const double row1 = ty + 74, row2 = row1 + boxH + boxGap;
        const auto box = [&](double bx, double by, double bw, const char* label) {
            pen.color(kBg);
            pen.roundedRect(bx, by, bw, boxH, 6);
            cairo_fill(pen.cr);
            pen.text(bx + 9, by + 14, label, 10, kTextMuted);
        };
        const double c1 = tx + 10, c2 = c1 + leftBoxW + boxGap;
        const double rp = f(ctx, kSessionReprojPct);
        box(c1, row1, leftBoxW, t.rReprojected);
        pen.text(c1 + 9, row1 + 33, ok(ctx, kSessionReprojPct) ? num(rp, rp < 10 ? 1 : 0) + " %" : "--", 16,
                 ok(ctx, kSessionReprojPct) ? colorOf(levelOf(rp, th.reprojWarnPct, th.reprojCritPct)) : kTextMuted, true);
        box(c1, row2, leftBoxW, t.rDropped);
        pen.text(c1 + 9, row2 + 33, ok(ctx, kSessionDropped) ? grouped(static_cast<double>(i(ctx, kSessionDropped))) : "--",
                 16, !ok(ctx, kSessionDropped) ? kTextMuted : i(ctx, kSessionDropRecent) != 0 ? kWarn : kText, true);
        box(c2, row1, rightBoxW, t.rResolution);
        if (ok(ctx, kRenderW) && ok(ctx, kRenderH)) {
            double vx = c2 + 9;
            vx += pen.text(vx, row1 + 33, num(f(ctx, kRenderW), 0) + " × " + num(f(ctx, kRenderH), 0), 16, kText, true);
            if (ok(ctx, kRenderVrPct)) {
                vx += pen.text(vx, row1 + 33, " · ", 16, kTextMuted);
                const double vr = f(ctx, kRenderVrPct);  // -1 = SteamVR on Auto
                pen.text(vx, row1 + 33, vr < 0 ? std::string(t.rAuto) : num(vr, 0) + " %", 16, kText, true);
            }
        } else {
            pen.text(c2 + 9, row1 + 33, "--", 16, kTextMuted, true);
        }
        box(c2, row2, rightBoxW, t.rMultiplier);
        const double game = f(ctx, kRenderGamePct);
        // Turquoise when the game has its own setting (not 100 %); white otherwise
        pen.text(c2 + 9, row2 + 33, ok(ctx, kRenderGamePct) ? num(game, 0) + " %" : "--", 16,
                 !ok(ctx, kRenderGamePct) ? kTextMuted : std::fabs(game - 100.0) > 0.5 ? kTeal : kText, true);
    }

    // Clock tile: time, then "Game title - 42m" on up to three right-aligned lines at the bottom (no scrolling)
    const double rx = tx + leftW + kTileGap;
    fillTile(pen, rx, ty, rightW, topH);
    pen.text(rx + rightW - 10, ty + 42, overviewClock(text(ctx, kClock), ctx.clockFormat), 34, kText, true, true);
    const double titleSize = 14, lineH = 18, lastBase = ty + topH - 14, right = rx + rightW - 10;
    if (app) {
        // PC streaming: the scene app is vrlink, not the game
        const std::string key = text(ctx, kSceneAppKey);
        const std::string game = key == kPcStreamAppKey    ? std::string(t.pcStream)
                                 : ok(ctx, kSceneAppName) ? text(ctx, kSceneAppName)
                                                          : key;
        const std::string tail = ok(ctx, kSessionSeconds)
                                     ? " - " + shortDuration(t, static_cast<double>(i(ctx, kSessionSeconds)))
                                     : "";
        const std::vector<TitleLine> lines = wrapTitle(pen, game, tail, titleSize, rightW - 20, 3);
        for (size_t k = 0; k < lines.size(); ++k) {
            const double base = lastBase - static_cast<double>(lines.size() - 1 - k) * lineH;
            const TitleLine& line = lines[k];
            if (line.tail && line.text.size() + 1 >= tail.size()) {
                // Title part white, play time grey
                const bool own = line.text.size() < tail.size();  // the play time alone on its line
                const std::string tailText = own ? line.text : tail;
                const std::string head = own ? "" : line.text.substr(0, line.text.size() - tail.size());
                const double tailW = pen.measure(tailText, titleSize);
                const double headW = pen.measure(head, titleSize);
                pen.text(right - tailW - headW, base, head, titleSize, kText);
                pen.text(right - tailW, base, tailText, titleSize, kTextMuted);
            } else {
                pen.text(right, base, line.text, titleSize, kText, false, true);
            }
        }
    } else {
        pen.text(right, lastBase, "SteamVR", titleSize, kTextMuted, false, true);
    }

    // The Frame box (CPU, then GPU) with its fan in the title line
    const double budget = std::isnan(hz) || hz <= 0 ? 0.0 : 1000.0 / hz;
    drawDeviceBox(pen, tx, ty + topH + kTileGap, innerW, ctx, h.c, h.d, budget);
}

// ---- Memory ----

/** Text inside a bar that inverts where the fill ends: dark over the fill, `light` over the empty part */
void barText(const Pen& pen, double left, double baseline, const std::string& s, double size, double barY,
             double barH, double fillEnd, Color light) {
    cairo_save(pen.cr);
    cairo_rectangle(pen.cr, left - 2, barY, std::max(0.0, fillEnd - left + 2), barH);
    cairo_clip(pen.cr);
    pen.text(left, baseline, s, size, kBg, true);
    cairo_restore(pen.cr);
    cairo_save(pen.cr);
    cairo_rectangle(pen.cr, fillEnd, barY, 4000, barH);
    cairo_clip(pen.cr);
    pen.text(left, baseline, s, size, light, true);
    cairo_restore(pen.cr);
}

struct BarPart {
    double gib;
    Color color;
    std::string label;
};

/** A memory bar: filled shares of `total`, their labels inside, the amount at the right end (all inverting) */
void drawMemBar(const Pen& pen, double bx, double by, double bw, double bh, double total,
                const std::vector<BarPart>& parts, const std::string& amount, Color amountColor, double size,
                double radius, double labelSize) {
    pen.color(kBg);
    pen.roundedRect(bx, by, bw, bh, radius);
    cairo_fill(pen.cr);
    double fillEnd = bx;
    cairo_save(pen.cr);
    pen.roundedRect(bx, by, bw, bh, radius);
    cairo_clip(pen.cr);
    bool first = true;
    for (const BarPart& p : parts) {
        if (std::isnan(p.gib) || !(total > 0) || p.gib <= 0) continue;
        const double start = fillEnd + (first ? 0.0 : 2.0);
        const double w = std::min(bx + bw, start + bw * p.gib / total) - start;
        if (w <= 0) continue;
        pen.color(p.color);
        cairo_rectangle(pen.cr, start, by, w, bh);
        cairo_fill(pen.cr);
        fillEnd = start + w;
        first = false;
    }
    cairo_restore(pen.cr);

    const double base = by + bh / 2 + size * 0.35;
    const double amountW = pen.measure(amount, size, true);
    const double amountX = bx + bw - 8 - amountW;
    barText(pen, amountX, base, amount, size, by, bh, fillEnd, amountColor);
    // Labels: each inside its own share when it fits there and stays clear of the amount
    double start = bx;
    first = true;
    for (const BarPart& p : parts) {
        if (std::isnan(p.gib) || !(total > 0)) continue;
        const double w = bw * std::max(0.0, p.gib) / total;
        const double s0 = start + (first ? 0.0 : 2.0);
        const bool only = parts.size() == 1;
        std::string label = p.label;
        // too narrow for "GPU 1.7": try just "GPU"
        if (!only && pen.measure(label, labelSize, true) + 14 > w && label.find(' ') != std::string::npos) {
            label = label.substr(0, label.find(' '));
        }
        const double lw = pen.measure(label, labelSize, true);
        const double lbase = by + bh / 2 + labelSize * 0.35;
        if (!label.empty() && (only || lw + 14 <= w) && s0 + 7 + lw + 10 <= amountX) {
            barText(pen, s0 + 7, lbase, label, labelSize, by, bh, fillEnd, kTextMuted);
        }
        start = s0 + w;
        first = false;
    }
}

void drawMemory(const Pen& pen, double x, double y, const WidgetContext& ctx) {
    const WidgetText& t = texts(ctx);
    const double used = f(ctx, kRamUsedGib), total = f(ctx, kRamTotalGib);
    const double pct = (!std::isnan(used) && total > 0) ? 100.0 * used / total : std::nan("");
    const double bx = x + kEdge, bw = kCardW - 2 * kEdge, by = y + 34, bh = 22;
    const std::string amount = std::isnan(used) ? "--" : num(used, 1) + " / " + num(total, 1) + " GB";
    std::vector<BarPart> parts;
    double gpu = f(ctx, kGpuMemGib);
    if (!std::isnan(gpu) && !std::isnan(used)) {
        gpu = std::min(gpu, used);
        parts.push_back({gpu, kGpu, "GPU " + num(gpu, 1)});
        parts.push_back({used - gpu, kAccent, std::string(t.rApps) + " " + num(used - gpu, 1)});
    } else {
        parts.push_back({used, kAccent, ""});  // the GPU's share can't be read: one plain bar, no split
    }
    drawMemBar(pen, bx, by, bw, bh, total, parts, amount, colorOf(levelOf(pct, kRamWarnPct, kRamCritPct)), 13, 6, 10);
}

// ---- Wi-Fi and Power & batteries ----

// Both cards share one grid: three tiles of these widths, so the tile edges line up between them
constexpr double kGridW1 = 118, kGridW2 = 168;
constexpr double kGridW3 = kCardW - 2 * kPad - kGridW1 - kGridW2 - 2 * kTileGap;

/** The Wi-Fi card (the fork's Wi-Fi/Audio card without its audio tile): rates, the link, the link's rate. */
void drawLinkAudio(const Pen& pen, double x, double y, const WidgetContext& ctx) {
    const Thresholds& th = ctx.thresholds;
    const WidgetText& t = texts(ctx);
    const double tx = x + kPad, ty = y + kPad;
    const double l1 = ty + 25, l2 = ty + 51;
    const double mx = tx + kGridW1 + kTileGap, ax = mx + kGridW2 + kTileGap;
    fillTile(pen, tx, ty, kGridW1, kGridTileH);
    fillTile(pen, mx, ty, kGridW2, kGridTileH);
    fillTile(pen, ax, ty, kGridW3, kGridTileH);
    const bool connected = i(ctx, kNetConnected) != 0;
    const bool home = i(ctx, kNetHomeWifi) != 0;

    // Rates: up over down
    for (int k = 0; k < 2; ++k) {
        const double b = k == 0 ? l1 : l2;
        double cx = tx + 10;
        if (!connected) {
            pen.text(cx, b, "--", 20, kTextMuted, true);
            continue;
        }
        const RateText r = formatRate(f(ctx, k == 0 ? kNetTxMbps : kNetRxMbps));
        cx += drawArrow(pen, cx, b, k == 0, kTextMuted) + 4;
        cx += pen.text(cx, b, r.value, 20, kText, true);
        pen.text(cx, b, r.unit, 13, kTextMuted);
    }

    // Link: name over signal, each line centered in the tile
    const auto centered = [&](double width) { return mx + (kGridW2 - width) / 2.0; };
    if (!connected) {
        const double c1 = centered(44 + pen.measure(t.notConnected, 14));
        iconAntenna(pen, c1, l1 + 2, 0, kTextMuted);
        pen.text(c1 + 44, l1, t.notConnected, 14, kTextMuted);
        pen.text(centered(pen.measure("--", 20, true)), l2, "--", 20, kTextMuted, true);
    } else {
        const double dbm = f(ctx, kNetSignalDbm);
        const Level sig = levelOf(dbm, th.wifiWarnDbm, th.wifiCritDbm, true);
        const std::string name = home ? t.linkHome : t.linkDongle;
        const std::string dv = std::isnan(dbm) ? "--" : num(dbm, 0);
        const double c1 = centered(44 + pen.measure(name, 15));
        iconAntenna(pen, c1, l1 + 2, std::max(1, wifiBars(dbm, th)), colorOf(sig));
        pen.text(c1 + 44, l1, name, 15, kTextMuted);
        const double c2 = centered(pen.measure(dv, 20, true) + 4 + pen.measure("dBm", 13));
        const double dw = pen.text(c2, l2, dv, 20, sig == Level::Normal ? kText : colorOf(sig), true);
        pen.text(c2 + dw + 4, l2, "dBm", 13, kTextMuted);
    }

    // The link's rate (PHY, Frame → peer / peer → Frame) under its label and band, where the fork had audio
    const double right = ax + kGridW3 - 10;
    pen.text(ax + 10, l1, t.rLinkRate, 15, kTextMuted);
    const int64_t band = i(ctx, (home ? kNetHomeBase : kNetDongleBase) + kNetAdapterBand);
    if (connected && band != 0) pen.text(right, l1, bandText(band), 13, kTextMuted, false, true);
    const double txLink = f(ctx, kNetTxLinkMbps), rxLink = f(ctx, kNetRxLinkMbps);
    if (!connected || (std::isnan(txLink) && std::isnan(rxLink))) {
        pen.text(ax + 10, l2, "--", 20, kTextMuted, true);
    } else {
        const std::string v = num(txLink, 0) + " / " + num(rxLink, 0);
        const double unitW = pen.measure(" Mbps", 13);
        const double size = fitSize(pen, v, 20, 14, right - (ax + 10) - unitW, true);
        const double vw = pen.text(ax + 10, l2, v, size, kText, true);
        pen.text(ax + 10 + vw, l2, " Mbps", 13, kTextMuted);
    }
}

/**
 * The weak-charger warning: plugged in, yet the battery has been giving power for the last 15 s and is not nearly
 * full. Near full the charger regulates in and out (5-11 W at 99 %), which would flash the warning on and off.
 */
bool sustainedDrain(const History& battW, double pct, double now) {
    if (!std::isnan(pct) && pct >= 95.0) return false;
    int n = 0;
    double first = now;
    for (const auto& p : battW.points()) {
        if (p.t < now - 15.0) continue;
        if (std::isnan(p.v) || p.v >= -0.3) return false;
        first = std::min(first, p.t);
        ++n;
    }
    return n >= 2 && now - first >= 9.0;
}

void drawPowerBattery(const Pen& pen, double x, double y, const WidgetContext& ctx, const WidgetHistory& h) {
    const Thresholds& th = ctx.thresholds;
    const WidgetText& t = texts(ctx);
    const double tx = x + kPad, ty = y + kPad;
    const double l1 = ty + 25, l2 = ty + 51;
    const double mx = tx + kGridW1 + kTileGap, bx0 = mx + kGridW2 + kTileGap;
    fillTile(pen, tx, ty, kGridW1, kGridTileH);
    fillTile(pen, mx, ty, kGridW2, kGridTileH);
    fillTile(pen, bx0, ty, kGridW3, kGridTileH);

    // Power and the draw
    pen.text(tx + 10, l1, t.power, 15, kTextMuted);
    const double draw = f(ctx, kPowerVphW);
    const double dw = pen.text(tx + 10, l2, std::isnan(draw) ? "--" : num(draw, 2), 20,
                               colorOf(levelOf(draw, th.powerWarnW, th.powerCritW)), true);
    pen.text(tx + 10 + dw + 3, l2, "W", 13, kTextMuted);

    // Charger: "USB-C PD" over "9.2W out of 30W offered", each line centered in the tile
    const bool plugged = i(ctx, kBatteryPlugged) != 0;
    const int64_t status = i(ctx, kBatteryStatus);
    const bool full = status == static_cast<int64_t>(BatteryStatus::Full) || text(ctx, kBatteryChargerMode) == "Full";
    const auto centered = [&](double width) { return mx + (kGridW2 - width) / 2.0; };
    if (!plugged) {
        const double c1 = centered(22 + pen.measure("USB-C", 15));
        iconPlug(pen, c1, l1 - 5, kTextMuted, true);
        pen.text(c1 + 22, l1, "USB-C", 15, kTextMuted);
        pen.text(centered(pen.measure(t.rUsbNotConnected, 15)), l2, t.rUsbNotConnected, 15, kTextMuted);
    } else {
        const double inW = f(ctx, kBatteryInputW);
        const double offered = f(ctx, kBatteryPdOfferedW);
        // Yellow when the battery keeps giving power on the charger (9 s of the panel's own readings)
        const bool draining = !full && sustainedDrain(h.a, f(ctx, kBatteryPct), ctx.now);
        std::string type = text(ctx, kBatteryUsbType);
        if (type == "C") type.clear();  // a plain USB-C charger: "USB-C", not "USB-C C"
        const Color c = draining ? kWarn : kText;
        if (draining) strokeRounded(pen, mx + 0.75, ty + 0.75, kGridW2 - 1.5, kGridTileH - 1.5, 8, kToneYellow, 1.5);
        const std::string label = "USB-C" + (type.empty() ? std::string() : " " + type);
        const double c1 = centered(22 + pen.measure(label, 15));
        iconPlug(pen, c1, l1 - 5, c, false);
        pen.text(c1 + 22, l1, label, 15, c);
        const std::string value = std::isnan(inW) ? "--" : num(inW, 1) + "W";
        const std::string tail = std::isnan(offered) ? std::string(t.rIn) : formatText(t.rOfferedFormat, num(offered, 0));
        const double c2 = centered(pen.measure(value, 13, true) + pen.measure(tail, 13));
        const double vw = pen.text(c2, l2, value, 13, c, true);
        pen.text(c2 + vw, l2, tail, 13, draining ? kWarn : kTextMuted);
    }

    // Batteries: all 52 px; the time and the right controller end at the tile's right edge
    const double bw = 52, right = bx0 + kGridW3 - 10;
    const double pct = f(ctx, kBatteryPct);
    const bool charging = status == static_cast<int64_t>(BatteryStatus::Charging);
    const double c1 = l1 - 5, c2 = l2 - 5;
    iconHeadset(pen, bx0 + 10, c1, kTextMuted);
    drawToneBattery(pen, bx0 + 38, c1, pct, levelOf(pct, th.batteryWarnPct, th.batteryCritPct, true), charging, bw);
    std::string left;
    // From 95 % the charger is topping up: the current tapers, so mAh left / current overshoots (50-90 min shown
    // when it was a few minutes), and the end depends on the charger's cut-off, which isn't readable
    if (charging && ok(ctx, kBatteryTimeToFullS) && !(pct >= 95.0)) {
        const std::string m = minutesText(t, static_cast<double>(i(ctx, kBatteryTimeToFullS)));
        if (!m.empty()) left = formatText(t.rToFullFormat, m);
    } else if (!plugged && ok(ctx, kBatteryTimeToEmptyS)) {
        const std::string m = minutesText(t, static_cast<double>(i(ctx, kBatteryTimeToEmptyS)));
        if (!m.empty()) left = formatText(t.rLeftFormat, m);
    }
    if (!left.empty()) {
        // right of the battery and its charging bolt; a longer wording (Japanese, hours) gets smaller, not over it
        const double room = right - (bx0 + 38 + bw + 12);
        pen.text(right, c1 + 5, left, fitSize(pen, left, 13, 10, room, false), kTextMuted, false, true);
    }

    const double lp = f(ctx, kCtrlLeftPct), rp = f(ctx, kCtrlRightPct);
    iconController(pen, bx0 + 10, c2, kTextMuted);
    drawToneBattery(pen, bx0 + 38, c2, lp, levelOf(lp, th.controllerWarnPct, th.controllerCritPct, true), false, bw);
    drawToneBattery(pen, right - 4 - bw, c2, rp, levelOf(rp, th.controllerWarnPct, th.controllerCritPct, true), false, bw);
}
