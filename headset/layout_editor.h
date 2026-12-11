// The dashboard tab's layout editor: the Layout page below its Look row (SettingsPanel draws that row).
// Left card "Current panel": the layout's columns side by side. A column has a header ("Column N": tap = the column
// the Add card puts widgets in; [Col ×] removes the column with its widgets) and one row per widget: its name,
// [Compact] (types with a short card), [↑] [↓] (within the column) and [×] (remove). A row can also be dragged: to
// another place or column, onto [+ Add column] for a new one, or onto the right card to remove it. A tap on a row's
// name opens that widget's settings in place of the Add card (Close goes back).
// Right card "Add": chips grouped Cards / Redux / Whole panel. A tap appends that widget to the bottom of the target
// column, a drag drops it where it's released. Hovering a chip shows that widget alone, drawn as on the panel with
// the values the panel has, in a popover left of the card.
// [+ Add column] makes an empty column. It lives in the editor only until a widget goes into it: the layout file has
// no empty columns, so the config format stays as it was.
// Every change is handed out as a whole edited layout + the version it was made on; the caller sends it through
// LayoutAuthority::trySetLayout (a compare-and-set on the layout's version) and reports the outcome back.
#pragma once

#include "layout.h"
#include "layout_edit.h"
#include "widget_text.h"  // WidgetLanguage
#include "widgets.h"      // WidgetContext

#include <cstdint>
#include <string>
#include <vector>

struct Pen;
struct UiText;

namespace frame_perf_overlay {
class GridRenderer;
}

/** A rectangle in dashboard px. */
struct EditorRect {
    double x = 0, y = 0, w = 0, h = 0;
    bool contains(double px, double py) const { return px >= x && px <= x + w && py >= y && py <= y + h; }
};

class LayoutEditor {
public:
    /** What a commit came back as (LayoutAuthority's Outcome, without depending on it). */
    enum class CommitOutcome { Applied, Stale, Failed };

    /** A pointer has to move this far (px) after a press before it counts as a drag rather than a tap. */
    static constexpr double kDragStartPx = 14.0;

    /**
     * @param layoutCard the left card (Current panel)
     * @param paletteCard the right card (Add, or the selected widget's settings)
     * @param bounds the whole tab (the hover popover stays inside it)
     */
    LayoutEditor(EditorRect layoutCard, EditorRect paletteCard, EditorRect bounds = {0, 0, 1600, 738});

    /**
     * Takes the current layout (config.layout). Called before every draw and pointer event, so a layout changed by a
     * file reload or a profile shows at once. A press or drag in progress keeps the version it started on, unless the
     * version moved (then it's cancelled, and the empty columns made here go: the layout came from elsewhere).
     * @return true if the layout differed (redraw the tab)
     */
    bool sync(const frame_perf_overlay::Layout& layout);

    /** Draws both cards (and the hover popover over them). */
    void render(const Pen& pen, const UiText& text) const;

    /** Sets the language of the widget titles on the rows and chips. */
    void setLanguage(frame_perf_overlay::WidgetLanguage language) { language_ = language; }

    /**
     * What the hover popover draws with: the values the panel draws with, and the panel itself for the graphs of the
     * widgets it shows. Only the store is read: a widget that isn't on the panel shows what the store has for it
     * (N/A, "--", or its last value), no source is woken for it.
     * @param ctx the panel's context (ctx.store nullptr = no popover)
     * @param panel the panel's renderer (nullptr = no graphs)
     */
    void setPreviewSource(const frame_perf_overlay::WidgetContext& ctx, const frame_perf_overlay::GridRenderer* panel) {
        previewCtx_ = ctx;
        previewPanel_ = panel;
    }

    /** @return true if a redraw is needed (a drag moved, or the chip under the pointer changed) */
    bool pointerMove(double x, double y);
    /** @return true if a redraw is needed. A button acts on the press and may queue a commit (takeCommit) */
    bool pointerDown(double x, double y);
    /** Ends a press: a drop, a tap. May queue a commit. @return true if a redraw is needed */
    bool pointerUp(double x, double y);
    /** The pointer left the tab (or the dashboard closed): a drag is cancelled, nothing is committed. */
    bool pointerLeave();
    /**
     * Smooth scroll (VREvent_ScrollSmooth) over the columns.
     * @param dy the event's ydelta (+ = towards the top of the content)
     * @return true if a redraw is needed
     */
    bool scroll(double dy);

    /**
     * Takes the queued commit, if any.
     * @param baseVersion the layout version the edit was made on
     * @param layout the edited layout
     * @return false if nothing is queued
     */
    bool takeCommit(uint32_t& baseVersion, frame_perf_overlay::Layout& layout);

    /** Reports how the last commit went (the status line in the Current panel card). */
    void commitResult(CommitOutcome outcome);

    /** @return true while a press or a drag is held (the caller polls input faster) */
    bool busy() const { return press_ != Press::None; }

    /** @return true while the hover popover shows (the caller redraws it as the values change) */
    bool previewShown() const;

    // ---- For tests: the geometry the hit-testing uses ----

    /** One widget's row in the columns, in dashboard px (scroll applied). */
    struct CardBox {
        frame_perf_overlay::WidgetRef ref;
        EditorRect rect;  ///< the whole row; its name is the part left of the buttons
    };
    /** The buttons of the Current panel card. */
    enum class Control {
        Target,        ///< a column's header: the Add card's target
        RemoveColumn,  ///< [Col ×]
        AddColumn,     ///< [+ Add column] (in the card's title row)
        Compact,       ///< a row's Compact toggle
        Up,
        Down,
        Remove,        ///< a row's ×
    };
    struct ControlBox {
        Control control;
        int column = -1;                ///< shown column (Target, RemoveColumn)
        frame_perf_overlay::WidgetRef ref;  ///< the row's widget (Compact, Up, Down, Remove)
        EditorRect rect;
        bool enabled = true;            ///< drawn faded and does nothing when false
    };
    /** @return the shown columns' boxes: the layout's columns, then the empty ones made here */
    const std::vector<EditorRect>& lanes() const { return lanes_; }
    /** @return every row */
    const std::vector<CardBox>& cards() const { return cards_; }
    /** @return every button of the Current panel card */
    const std::vector<ControlBox>& controls() const { return controls_; }
    /** @return the Add card's chips, in the card's order (none while a widget's settings show) */
    const std::vector<std::pair<frame_perf_overlay::WidgetType, EditorRect>>& chips() const { return chips_; }
    /**
     * @return where a drop would land: (shown column, slot), (shown columns, 0) for [+ Add column], or column −1 when
     *         nowhere
     */
    std::pair<int, int> dropTarget() const { return {dropColumn_, dropSlot_}; }
    /** @return the widget whose settings show (invalid ref = none: the Add card shows) */
    frame_perf_overlay::WidgetRef selected() const { return selected_; }
    /** @return the shown column a chip tap appends to */
    int target() const { return target_; }
    /** @return the shown columns (the layout's + the empty ones made here; at least 1) */
    int shownColumns() const { return static_cast<int>(layout_.columns.size()) + extraColumns_; }
    /** @return the scroll offset (px) */
    double scrollY() const { return scrollY_; }
    /** @return the chip under the pointer (None = none) */
    frame_perf_overlay::WidgetType hoveredChip() const;
    /** @return the popover's box as it would be drawn now (w == 0: none) */
    EditorRect previewRect() const;
    /** The selected widget's settings buttons, by id */
    enum class Setting {
        Close,                  ///< back to the Add card
        CompactOn, CompactOff,  // hasCompactView types (off adds the extra rows)
        ItemsFewer, ItemsMore,  // CPU / RAM items: rows shown
        SumOn, SumOff,          // CPU / RAM items: one row per name
        HideOn, HideOff,        // CPU / RAM items: Hide system
    };
    const std::vector<std::pair<Setting, EditorRect>>& settingButtons() const { return settings_; }

private:
    enum class Press { None, Card, Chip, Setting, Control, Lanes };

    EditorRect layoutCard_;
    EditorRect paletteCard_;
    EditorRect bounds_;
    EditorRect viewport_;   ///< the columns' visible area inside layoutCard_
    EditorRect addColumn_;  ///< [+ Add column]

    frame_perf_overlay::Layout layout_;  ///< the layout the boxes below were made from
    frame_perf_overlay::WidgetLanguage language_ = frame_perf_overlay::WidgetLanguage::En;
    int extraColumns_ = 0;  ///< empty columns made here, shown after the layout's
    int target_ = 0;        ///< the shown column a chip tap appends to
    std::vector<EditorRect> lanes_;
    std::vector<CardBox> cards_;
    std::vector<ControlBox> controls_;
    std::vector<std::pair<frame_perf_overlay::WidgetType, EditorRect>> chips_;
    std::vector<std::pair<int, double>> groupLabels_;  ///< chip group (0 Cards, 1 Redux, 2 Whole) and its baseline
    std::vector<std::pair<Setting, EditorRect>> settings_;
    bool rowPill_ = true;     ///< the rows have room for [Compact]
    bool rowArrows_ = true;   ///< ... and for [↑] [↓]
    double contentH_ = 0.0;   ///< tallest column (px, unscrolled)
    double scrollY_ = 0.0;

    Press press_ = Press::None;
    frame_perf_overlay::WidgetRef pressedCard_;
    frame_perf_overlay::WidgetType pressedChip_ = frame_perf_overlay::WidgetType::None;
    Setting pressedSetting_ = Setting::Close;
    ControlBox pressedControl_ {Control::Target, -1, {}, {}};
    uint32_t pressVersion_ = 0;  ///< layout version when the press started (the commit's base)
    double pressX_ = 0, pressY_ = 0;
    double pointerX_ = -1, pointerY_ = -1;
    bool dragging_ = false;
    int dropColumn_ = -1;
    int dropSlot_ = 0;
    bool overPalette_ = false;  ///< dragging a row over the right card = remove on release
    int hoverChip_ = -1;        ///< index into chips_

    frame_perf_overlay::WidgetRef selected_;
    /** Every type is single-instance, so the selection follows its type through edits and syncs. */
    frame_perf_overlay::WidgetType selectedType_ = frame_perf_overlay::WidgetType::None;

    frame_perf_overlay::WidgetContext previewCtx_;
    const frame_perf_overlay::GridRenderer* previewPanel_ = nullptr;

    bool commitQueued_ = false;
    uint32_t commitBase_ = 0;
    frame_perf_overlay::Layout commitLayout_;
    int commitExtra_ = 0;   ///< extraColumns_ once the commit is applied
    int commitTarget_ = 0;  ///< target_ once the commit is applied
    int status_ = -1;       ///< -1 none, else a CommitOutcome

    void relayout();
    void clampScroll();
    void updateDrop(double x, double y);
    void queueCommit(const frame_perf_overlay::Layout& edited, int extraAfter, int targetAfter);
    /** @return target_ after an edit that took `column` out of the layout (its last widget left), if it did */
    int targetAfterPrune(const frame_perf_overlay::Layout& edited, int column) const;
    void applySetting(Setting setting);
    void applyControl(const ControlBox& control);
    void select(frame_perf_overlay::WidgetRef ref);
    void cancelPress();
    frame_perf_overlay::WidgetRef cardAt(double x, double y) const;
    int chipAt(double x, double y) const;
    int settingAt(double x, double y) const;
    int controlAt(double x, double y) const;
    /** @return the name of a shown column ("Column 2") */
    std::string columnName(const UiText& text, int column) const;

    void drawColumns(const Pen& pen, const UiText& text) const;
    void drawPalette(const Pen& pen, const UiText& text) const;
    void drawSettings(const Pen& pen, const UiText& text) const;
    void drawPreview(const Pen& pen, const UiText& text) const;
    void drawGhost(const Pen& pen, const UiText& text) const;
};
