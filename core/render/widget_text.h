// UI strings for the widgets, in Japanese and English. Drawing code never contains UI text; it looks it up here.
// The words the fixed panel had (headset/i18n.cpp before the widget grid) keep their Japanese.
#pragma once

#include "reason.h"

#include <string>

namespace frame_perf_overlay {

/** The widgets' language (the headset maps its Language setting onto this). */
enum class WidgetLanguage { Ja, En };

struct WidgetText {
    WidgetLanguage language;
    const char* naPrefix;  ///< before a reason: "N/A: "
    // Titles
    const char* frame;
    const char* cpu;
    const char* gpuRam;
    const char* power;
    const char* battery;
    const char* temp;
    const char* network;
    const char* general;
    // Frame
    const char* waiting;    ///< connected to SteamVR, no frames yet
    const char* noSteamVr;  ///< not connected to SteamVR
    const char* reproj;     ///< followed by %
    const char* dropped;    ///< followed by a count
    // CPU
    const char* maxCoreOpen;   ///< before the busiest core's % (" (max core ")
    const char* maxCoreClose;  ///< after it (")")
    // GPU & RAM
    const char* gpuLoad;  ///< after the big %: frame GPU ms × app fps, not the whole GPU (core/gpu_load.h)
    const char* clock;
    const char* ram;
    // Power
    const char* rails;  ///< sum of measured rails, followed by W
    // Battery
    const char* batteryNote;  ///< the gauge % vs Steam's number
    const char* flowIn;       ///< W into the battery
    const char* flowOut;      ///< W out of it
    const char* statusCharging;
    const char* statusDischarging;
    const char* statusFull;
    const char* statusPlugged;
    const char* statusIdle;
    // Temp
    const char* cpuTempUnit;  ///< after the big CPU temperature ("°C CPU")
    const char* celsius;
    const char* fan;
    const char* thermalLimit;  ///< badge, followed by CPU / GPU / CPU+GPU
    const char* cpuAndGpu;     ///< both throttled
    const char* tDdr;
    const char* tBattery;
    const char* tDisplay;
    const char* tExhaust;
    const char* tHeatsink;
    // Network
    const char* linkDongle;  ///< the Steam Link dongle has a peer
    const char* linkHome;    ///< home Wi-Fi (also when neither is connected)
    const char* notConnected;
    const char* link;  ///< PHY rate, followed by tx/rx
    // General
    const char* controllers;
    const char* left;
    const char* right;
    const char* time;
    // The full (non-compact) rows and the process lists
    const char* cpuItems;   ///< title of widget 7
    const char* ramItems;   ///< title of widget 8
    const char* msMaxSep;   ///< Frame times: between the average and the worst ("ms · max")
    const char* capped;     ///< CPU cluster under a Playtime cap, followed by the hardware max GHz
    const char* unmeasured; ///< Power: vph minus the measured rails
    const char* charge;     ///< Battery rows
    const char* design;     ///< after the charge: "(design N)"
    const char* toFull;
    const char* toEmpty;
    const char* health;
    const char* cycles;
    const char* charger;
    const char* setCurrent;
    const char* usb;
    const char* unplugged;
    const char* pdOffered;
    const char* arriving;
    const char* sag;
    const char* sagHigh;    ///< after the sag volts when it's 10% or more of the offered volts
    const char* tNpu;       ///< Temp spots
    const char* tCamera;
    const char* tVideo;
    const char* tWifi;
    const char* tFlash;
    const char* tNrf;
    const char* tConnector;
    const char* pctOfCore;  ///< CPU items' column heading
    const char* rss;        ///< RAM items' column heading
    const char* ip;         ///< Network, followed by the address
    const char* uptime;     ///< General rows
    const char* app;
    const char* noApp;      ///< no scene app (SteamVR Home)
    const char* hudCost;
    const char* hideRulesError;  ///< CPU / RAM items with Hide system: hide_rules.json didn't load
    const char* powerOff;        ///< General (full card): the last power-off reason
    const char* crashLog;        ///< General (full card): a crash log was kept at start
    // Logs: the end-of-session card over the panel and the last session on the Logs page (slog::endCard / shortCard).
    // The summary file's card is always English
    const char* durationHoursFormat;    ///< "%lld h %02lld min" (hours, minutes)
    const char* durationMinutesFormat;  ///< "%lld min %02lld s" (minutes, seconds)
    const char* cardFpsFormat;          ///< "fps avg %.1f · %.0f dropped"
    const char* cardPowerFormat;        ///< "Power avg %.1f W · peak %.1f W"
    const char* cardBatteryFormat;      ///< "Battery %.0f%% to %.0f%% (%+.0f points)"
    const char* cardPeak;               ///< "Peak ", then the peak temperatures
    const char* cardCpu;                ///< the peak temperatures' names
    const char* cardGpu;
    const char* cardBattery;
    const char* lastSession;            ///< "Last: ", then the game and its duration
    const char* shortBatteryFormat;     ///< "Battery %.0f%% to %.0f%%"
    const char* shortPeakCpuFormat;     ///< "peak CPU %.0f °C"
    const char* pcStream;               ///< the session of PC streaming (its files keep "PC stream")
    // Logs: what general.crash_log_note / general.last_power_off hold (stored in English, shown in the language)
    const char* crashLogKeptFormat;     ///< "Crash log kept (%s)", the time as hh:mm
    const char* powerOffRestart;        ///< "Normal restart"
    const char* powerOffShutdown;       ///< "Normal shutdown"
    // Classic: the 0.3.x fixed panel as one widget, with that panel's own words where they differ from the cards'
    const char* classic;          ///< title (palette chip, editor)
    const char* cDropped;         ///< Frame row: followed by a count ("Drop ")
    const char* cBattTemp;        ///< Temp row: battery temperature
    const char* cDisplay;         ///< Temp row: near the display
    const char* cExhaust;         ///< Temp row: exhaust
    const char* cHeatsink;        ///< Temp row: heatsink
    const char* cDirect;          ///< link line: the Steam Link dongle has a peer
    const char* cRate;            ///< link line: PHY rate, followed by tx/rx
    const char* cBattery;         ///< battery line: before the headset's %
    const char* cNoControllers;   ///< battery line: neither controller is there
    const char* cMemory;          ///< battery line: before the memory, right-aligned
    const char* cClock;           ///< the clock line's label
    // Redux: the cards from flamingonads' frame-perf-redux fork (their look; units, "fps", "SteamVR" stay as they are)
    const char* overview;          ///< titles (the editor; Memory's is also on its card)
    const char* memory;
    const char* wifi;              ///< widget 22: the fork's Wi-Fi/Audio card, its Wi-Fi half
    const char* powerBattery;
    const char* rFrame;            ///< the headset's name: the pill after the fps and the strips' box
    const char* rReprojected;      ///< the small boxes' labels: reprojected since the game started
    const char* rDropped;          ///< frames dropped since the game started
    const char* rResolution;       ///< render resolution · SteamVR's setting
    const char* rMultiplier;       ///< the game's own resolution setting
    const char* rAuto;             ///< SteamVR's resolution on Auto
    const char* rRateFormat;       ///< the fps line's pill while SteamVR throttles the app ("1/%d rate")
    const char* rThermalLimit;     ///< the strips' box pill
    const char* rCappedFormat;     ///< the strips' box pill: the fastest cluster's max, GHz ("Capped %.1f GHz")
    const char* rHoursFormat;      ///< play time ("%ldh %02ldm")
    const char* rMinutesFormat;    ///< play time and battery time ("%ldm")
    const char* rApps;             ///< the memory bar's share that isn't the GPU's
    const char* rLinkRate;         ///< Wi-Fi card: the third tile's label (PHY rate up / down)
    const char* rUsbNotConnected;  ///< charger tile, under "USB-C"
    const char* rIn;               ///< charger tile, after the watts without a PD contract (" in")
    const char* rOfferedFormat;    ///< charger tile, after the watts: what the charger offers (" out of %sW offered")
    const char* rToFullFormat;     ///< battery tile ("%s to full")
    const char* rLeftFormat;       ///< battery tile ("%s left")
};

/**
 * @param language the language
 * @return its strings (static)
 */
const WidgetText& widgetText(WidgetLanguage language);

/**
 * Why a reading is missing, in the strings' language (English is reasonText).
 * @param t the strings
 * @param reason the code
 * @return static text
 */
const char* reasonLabel(const WidgetText& t, Reason reason);

/**
 * The throttle badge: SteamVR is holding the app to 1/(throttled + 1) of the refresh rate.
 * @param t the strings
 * @param hz refresh rate
 * @param throttled throttle steps (1 or more)
 */
std::string throttleBadgeText(const WidgetText& t, double hz, int throttled);

/**
 * "Crash log kept (12:55)" in the strings' language. general.crash_log_note keeps it in English
 * (crashLogKeptText(widgetText(WidgetLanguage::En), ...)); logNoteText shows it in the panel's language.
 * @param t the strings
 * @param clock when the crashed run's last record was, "hh:mm"
 */
std::string crashLogKeptText(const WidgetText& t, const std::string& clock);

/**
 * A stored general.last_power_off / general.crash_log_note in the strings' language. They're kept in English (the
 * value is data, and a short string); the known texts are translated here: "Normal restart", "Normal shutdown" and
 * "Crash log kept (hh:mm)". Anything else (raw registers, an error) is shown as it is.
 * @param t the strings
 * @param stored the value as stored
 */
std::string logNoteText(const WidgetText& t, const std::string& stored);

}  // namespace frame_perf_overlay
