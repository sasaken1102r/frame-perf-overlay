#include "widget_text.h"

#include <cstdio>

namespace frame_perf_overlay {

namespace {

const WidgetText kJapanese = {
    WidgetLanguage::Ja,
    "",  // 日本語は理由の文だけで分かるので前に何も付けない
    // Titles
    "フレーム",
    "CPU",
    "GPU・メモリ",
    "電力",
    "電池",
    "温度",
    "通信",
    "その他",
    // Frame
    "計測待ち",
    "SteamVR 未接続",
    "再投影 ",
    "落ち ",
    // CPU
    "（最大コア ",
    "）",
    // GPU & RAM
    "負荷",
    "クロック ",
    "メモリ ",
    // Power
    "各ch計 ",
    // Battery
    "実際の残量の %。Steam の表示はこれより高め",
    "電池へ",
    "電池から",
    "充電中",
    "放電中",
    "満充電",
    "給電中",
    "待機",
    // Temp
    "℃ CPU",
    "℃",
    "ファン ",
    "熱で制限中 ",
    "CPU・GPU",
    "DDR",
    "電池",
    "画面",
    "排気",
    "放熱",
    // Network
    "直通",
    "Wi-Fi",
    "未接続",
    "リンク ",
    // General
    "コントローラー",
    "左手 ",
    "右手 ",
    "現在時刻",
    // 小さく表示しないときの行と、プロセスの一覧
    "CPU 上位",
    "メモリ上位",
    " ms  ·  最大 ",
    "本来 ",
    "未計測",
    "容量",
    "設計",
    "満充電まで",
    "空になるまで",
    "電池の状態",
    "サイクル",
    "充電モード",
    "設定電流",
    "USB",
    "未接続",
    "PD 出力",
    "実際の入力",
    "電圧の落ち",
    " 大きめ",
    "NPU",
    "カメラ",
    "映像",
    "Wi-Fi",
    "ストレージ",
    "nRF",
    "端子",
    "1 コアに対する %",
    "実メモリ",
    "IP ",
    "起動から",
    "アプリ",
    "なし（SteamVR ホーム）",
    "パネル負荷",
    "hide_rules.json にエラー。前のルールを使っています",
    "電源オフ",
    "クラッシュ",
    // Logs: the end-of-session card and the last session
    "%lld 時間 %02lld 分",
    "%lld 分 %02lld 秒",
    "fps 平均 %.1f · 落ち %.0f",
    "電力 平均 %.1f W · 最大 %.1f W",
    "電池 %.0f%% → %.0f%%（%+.0f ポイント）",
    "最高 ",
    "CPU",
    "GPU",
    "電池",
    "前回: ",
    "電池 %.0f%% → %.0f%%",
    "CPU 最高 %.0f °C",
    "PC ストリーミング",
    "クラッシュのログを保存済み（%s）",
    "通常の再起動",
    "通常の電源オフ",
    // クラシック（0.3.x の決まった形のパネル。文言もそのころのもの）
    "クラシック",
    "落ち ",
    "電池 ",
    "画面 ",
    "排気 ",
    "放熱 ",
    "直通",
    "リンク ",
    "電池 ",
    "コントローラー なし",
    "メモリ",
    "現在時刻",
    // Redux（flamingonads さんの frame-perf-redux から）
    "概要",
    "メモリ",
    "Wi-Fi",
    "電力・電池",
    "Frame",
    "再投影",
    "落ちたフレーム",
    "解像度 · SteamVR %",
    "ゲームの倍率",
    "自動",
    "1/%d に制限",
    "熱で制限中",
    "上限 %.1f GHz",
    "%ld時間%02ld分",
    "%ld分",
    "アプリ",
    "リンク速度",
    "未接続",
    " 入力",
    "（充電器 %sW）",
    "%sで満充電",
    "あと%s",
};

const WidgetText kEnglish = {
    WidgetLanguage::En,
    "N/A: ",
    // Titles
    "Frame",
    "CPU",
    "GPU & RAM",
    "Power",
    "Battery",
    "Temp",
    "Network",
    "General",
    // Frame
    "Measuring",
    "No SteamVR",
    "Reproj ",
    "Dropped ",
    // CPU
    " (max core ",
    ")",
    // GPU & RAM
    "load",
    "Clock ",
    "RAM ",
    // Power
    "Rails ",
    // Battery
    "Real gauge %. Steam shows a higher number",
    "Into battery",
    "From battery",
    "Charging",
    "On battery",
    "Full",
    "Plugged",
    "Idle",
    // Temp
    "°C CPU",
    "°C",
    "Fan ",
    "Thermal limit ",
    "CPU+GPU",
    "DDR",
    "Battery",
    "Display",
    "Exhaust",
    "Heatsink",
    // Network
    "Dongle",
    "Wi-Fi",
    "Not connected",
    "Link ",
    // General
    "Controllers",
    "L ",
    "R ",
    "Time",
    // The full (non-compact) rows and the process lists
    "CPU items",
    "RAM items",
    " ms  ·  max ",
    "capped from ",
    "Unmeasured",
    "Charge",
    "design",
    "To full",
    "To empty",
    "Health",
    "cycles",
    "Charger",
    "Set current",
    "USB",
    "Unplugged",
    "PD offered",
    "Arriving",
    "Sag",
    " high",
    "NPU",
    "Camera",
    "Video",
    "Wi-Fi",
    "Flash",
    "nRF",
    "Connector",
    "CPU % of one core",
    "RSS",
    "IP ",
    "Uptime",
    "App",
    "none (SteamVR home)",
    "HUD cost",
    "hide_rules.json has an error, using the last rules",
    "Power-off",
    "Crash",
    // Logs: the end-of-session card and the last session (the summary file's card is this English)
    "%lld h %02lld min",
    "%lld min %02lld s",
    "fps avg %.1f · %.0f dropped",
    "Power avg %.1f W · peak %.1f W",
    "Battery %.0f%% to %.0f%% (%+.0f points)",
    "Peak ",
    "CPU",
    "GPU",
    "battery",
    "Last: ",
    "Battery %.0f%% to %.0f%%",
    "peak CPU %.0f °C",
    "PC stream",
    "Crash log kept (%s)",
    "Normal restart",
    "Normal shutdown",
    // Classic (the 0.3.x fixed panel, in its own words)
    "Classic",
    "Drop ",
    "Batt ",
    "Disp ",
    "Exh ",
    "Sink ",
    "Link",
    "Rate ",
    "Batt ",
    "No controllers",
    "Mem",
    "Local time",
    // Redux (from flamingonads' frame-perf-redux)
    "Overview",
    "Memory",
    "Wi-Fi",
    "Power & batteries",
    "Frame",
    "REPROJECTED",
    "FRAMES DROPPED",
    "RESOLUTION · STEAMVR %",
    "GAME MULTIPLIER",
    "Auto",
    "1/%d rate",
    "Thermal limit",
    "Capped %.1f GHz",
    "%ldh %02ldm",
    "%ldm",
    "Apps",
    "Link rate",
    "not connected",
    " in",
    " out of %sW offered",
    "%s to full",
    "%s left",
};

}  // namespace

const WidgetText& widgetText(WidgetLanguage language) {
    return language == WidgetLanguage::En ? kEnglish : kJapanese;
}

const char* reasonLabel(const WidgetText& t, Reason reason) {
    if (t.language == WidgetLanguage::En) return reasonText(reason);
    switch (reason) {
        case Reason::None: return "正常";
        case Reason::NotSampledYet: return "読み取り待ち";
        case Reason::SensorMissing: return "センサーなし";
        case Reason::ReadFailed: return "読み取り失敗";
        case Reason::NoSteamVr: return "SteamVR 未接続";
        case Reason::NoFrames: return "フレーム待ち";
        case Reason::NotConnected: return "未接続";
        case Reason::Paused: return "一時停止中（だれも見ていない）";
        case Reason::InvalidReading: return "意味のない値";
    }
    return "不明";
}

std::string crashLogKeptText(const WidgetText& t, const std::string& clock) {
    const std::string format = t.crashLogKeptFormat;
    const size_t at = format.find("%s");
    return at == std::string::npos ? format : format.substr(0, at) + clock + format.substr(at + 2);
}

std::string logNoteText(const WidgetText& t, const std::string& stored) {
    const WidgetText& en = widgetText(WidgetLanguage::En);
    if (stored == en.powerOffRestart) return t.powerOffRestart;
    if (stored == en.powerOffShutdown) return t.powerOffShutdown;
    // "Crash log kept (hh:mm)": the English format around the time
    const std::string format = en.crashLogKeptFormat;
    const size_t at = format.find("%s");
    if (at != std::string::npos) {
        const std::string before = format.substr(0, at), after = format.substr(at + 2);
        if (stored.size() > before.size() + after.size() && stored.compare(0, before.size(), before) == 0 &&
            stored.compare(stored.size() - after.size(), after.size(), after) == 0) {
            return crashLogKeptText(t, stored.substr(before.size(), stored.size() - before.size() - after.size()));
        }
    }
    return stored;
}

std::string throttleBadgeText(const WidgetText& t, double hz, int throttled) {
    char hzText[16];
    std::snprintf(hzText, sizeof(hzText), "%.0f", hz);
    const std::string fraction = "1/" + std::to_string(throttled + 1);
    if (t.language == WidgetLanguage::En) return "Throttled to " + fraction + " of " + hzText + "Hz (reproj)";
    return std::string(hzText) + "Hz の" + (throttled == 1 ? std::string("半分") : fraction) + "に制限（再投影）";
}

}  // namespace frame_perf_overlay
