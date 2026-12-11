// The dashboard layout editor (the Layout page). Drives LayoutEditor (and, for the Look row, the close path and the
// Profiles page, SettingsPanel) with pointer events: the rows' buttons, the target column, empty columns, the Add
// chips, drag / drop, the selected widget's settings, the hover preview.
// No SteamVR; the drawing is checked only where a hit box must sit where it's painted.
#include "config.h"
#include "draw.h"
#include "i18n.h"
#include "layout_editor.h"
#include "layout_edit.h"
#include "metric_store.h"
#include "settings_panel.h"
#include "widgets.h"

#include <cairo.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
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

using frame_perf_overlay::Layout;
using frame_perf_overlay::WidgetInstance;
using frame_perf_overlay::WidgetRef;
using W = frame_perf_overlay::WidgetType;
using Setting = LayoutEditor::Setting;
using Control = LayoutEditor::Control;
using Outcome = LayoutEditor::CommitOutcome;

// The rects SettingsPanel gives its editor: under the Look row (kCardY 124 + 84 + 12), Current panel 1000 wide on the
// left, Add on the right, down to where the placement cards end (124 + 468)
const EditorRect kLayoutCard {28, 220, 1000, 372};
const EditorRect kPaletteCard {1052, 220, 520, 372};

WidgetInstance inst(W type) {
    WidgetInstance w;
    w.type = type;
    w.compact = false;  // the layouts these tests build start with the Compact switch off (a palette add is on)
    return w;
}

Layout make(const std::vector<std::vector<W>>& columns, uint32_t version = 1) {
    Layout layout;
    layout.version = version;
    for (const std::vector<W>& types : columns) {
        frame_perf_overlay::LayoutColumn column;
        for (const W t : types) column.widgets.push_back(inst(t));
        layout.columns.push_back(column);
    }
    return layout;
}

bool columnIs(const Layout& layout, size_t column, const std::vector<W>& types) {
    if (column >= layout.columns.size()) return false;
    const std::vector<WidgetInstance>& widgets = layout.columns[column].widgets;
    if (widgets.size() != types.size()) return false;
    for (size_t i = 0; i < types.size(); ++i) {
        if (widgets[i].type != types[i]) return false;
    }
    return true;
}

struct Pt {
    double x, y;
};

bool overlaps(const EditorRect& a, const EditorRect& b) {
    return !(a.x >= b.x + b.w || b.x >= a.x + a.w || a.y >= b.y + b.h || b.y >= a.y + a.h);
}

bool inside(const EditorRect& inner, const EditorRect& outer) {
    return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w &&
           inner.y + inner.h <= outer.y + outer.h;
}

/** An editor plus the "config.layout" the caller keeps for it. */
struct Rig {
    LayoutEditor ed {kLayoutCard, kPaletteCard};
    Layout layout;

    explicit Rig(Layout l) { set(std::move(l)); }

    void set(Layout l) {
        layout = std::move(l);
        ed.sync(layout);
    }

    EditorRect cardRect(WidgetRef ref) const {
        for (const auto& c : ed.cards()) {
            if (c.ref == ref) return c.rect;
        }
        std::printf("FAIL: no row (%d, %d)\n", ref.column, ref.index);
        ++failures;
        return {};
    }
    /** The row's name: where a press starts a drag or a tap selects (the buttons act on press) */
    Pt name(WidgetRef ref) const {
        const EditorRect r = cardRect(ref);
        return {r.x + 20, r.y + r.h / 2};
    }
    /** A point in the row's column just above / below the row's centre (the drop slot before / after it). */
    Pt above(WidgetRef ref) const {
        const EditorRect r = cardRect(ref);
        return {r.x + 20, r.y + 3};
    }
    Pt below(WidgetRef ref) const {
        const EditorRect r = cardRect(ref);
        return {r.x + 20, r.y + r.h - 3};
    }
    /** Inside a shown column, below its rows */
    Pt lane(int column) const {
        const EditorRect& box = ed.lanes()[static_cast<size_t>(column)];
        return {box.x + box.w / 2, box.y + box.h - 4};
    }
    const LayoutEditor::ControlBox* findControl(Control kind, int column = -1, WidgetRef ref = {}) const {
        for (const auto& c : ed.controls()) {
            if (c.control != kind) continue;
            if (kind == Control::Target || kind == Control::RemoveColumn) {
                if (c.column == column) return &c;
            } else if (kind == Control::AddColumn || c.ref == ref) {
                return &c;
            }
        }
        return nullptr;
    }
    bool hasControl(Control kind, int column = -1, WidgetRef ref = {}) const {
        return findControl(kind, column, ref) != nullptr;
    }
    Pt control(Control kind, int column = -1, WidgetRef ref = {}) const {
        const LayoutEditor::ControlBox* c = findControl(kind, column, ref);
        if (c == nullptr) {
            std::printf("FAIL: no control %d (%d, %d/%d)\n", static_cast<int>(kind), column, ref.column, ref.index);
            ++failures;
            return {0, 0};
        }
        return {c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2};
    }
    Pt row(Control kind, WidgetRef ref) const { return control(kind, ref.column, ref); }
    Pt addColumn() const { return control(Control::AddColumn); }
    Pt palette() const { return {kPaletteCard.x + kPaletteCard.w / 2, kPaletteCard.y + kPaletteCard.h - 6}; }
    EditorRect chipRect(W type) const {
        for (const auto& c : ed.chips()) {
            if (c.first == type) return c.second;
        }
        std::printf("FAIL: no chip\n");
        ++failures;
        return {};
    }
    Pt chip(W type) const {
        const EditorRect r = chipRect(type);
        return {r.x + r.w / 2, r.y + r.h / 2};
    }
    Pt setting(Setting s) const {
        for (const auto& b : ed.settingButtons()) {
            if (b.first == s) return {b.second.x + b.second.w / 2, b.second.y + b.second.h / 2};
        }
        std::printf("FAIL: no settings button\n");
        ++failures;
        return {};
    }
    bool hasSetting(Setting s) const {
        for (const auto& b : ed.settingButtons()) {
            if (b.first == s) return true;
        }
        return false;
    }

    /** Press at `from`, move well past the drag threshold, move to `to`, release. */
    void drag(Pt from, Pt to) {
        ed.pointerDown(from.x, from.y);
        ed.pointerMove(from.x + 30, from.y + 30);
        ed.pointerMove(to.x, to.y);
        ed.pointerUp(to.x, to.y);
    }
    void tap(Pt at) {
        ed.pointerDown(at.x, at.y);
        ed.pointerUp(at.x, at.y);
    }
    bool take(uint32_t& base, Layout& out) { return ed.takeCommit(base, out); }
    /** Takes a queued commit and plays the caller's part: trySetLayout accepted it. */
    bool apply() {
        uint32_t base = 0;
        Layout edited;
        if (!take(base, edited)) return false;
        layout = edited;
        layout.version = base + 1;
        ed.commitResult(Outcome::Applied);
        ed.sync(layout);
        return true;
    }
    bool nothingQueued() {
        uint32_t base = 0;
        Layout edited;
        return !take(base, edited);
    }
};

// 4 + 2 widgets: small enough that nothing scrolls and the drag edges never trigger an auto-scroll
Layout baseLayout(uint32_t version = 1) {
    return make({{W::Frame, W::Cpu, W::Network, W::General}, {W::Power, W::Battery}}, version);
}

void checkFitsWithoutScrolling(const Rig& rig) {
    for (const auto& c : rig.ed.cards()) {
        CHECK(c.rect.y >= kLayoutCard.y + 62 && c.rect.y + c.rect.h <= kLayoutCard.y + kLayoutCard.h - 14);
    }
    CHECK(rig.ed.scrollY() == 0.0);
}

// ---- Geometry ----

void testGeometry() {
    Rig rig(baseLayout());
    checkFitsWithoutScrolling(rig);
    CHECK(rig.ed.lanes().size() == 2);  // the two columns; [+ Add column] is a button, not a lane
    CHECK(rig.ed.shownColumns() == 2);
    CHECK(rig.ed.cards().size() == 6);
    CHECK(rig.ed.target() == 0);
    // Rows sit inside their column and don't overlap; every button sits inside its row, ≥ 44 px tall, apart
    for (const auto& c : rig.ed.cards()) {
        CHECK(inside(c.rect, rig.ed.lanes()[static_cast<size_t>(c.ref.column)]));
        for (const auto& o : rig.ed.cards()) CHECK(&o == &c || !overlaps(o.rect, c.rect));
    }
    for (const auto& b : rig.ed.controls()) {
        CHECK(b.rect.h >= 44);
        CHECK(b.rect.w >= 40);
        if (b.control == Control::AddColumn) {
            CHECK(inside(b.rect, kLayoutCard));
            continue;
        }
        if (b.ref.valid()) {
            CHECK(inside(b.rect, rig.cardRect(b.ref)));
        } else {
            CHECK(inside(b.rect, rig.ed.lanes()[static_cast<size_t>(b.column)]));
        }
        for (const auto& o : rig.ed.controls()) CHECK(&o == &b || !overlaps(o.rect, b.rect));
    }
    // Two columns in 968 px: every row has Compact (where the type has it), ↑ ↓ and ×
    CHECK(rig.hasControl(Control::Compact, 0, {0, 0}) && rig.hasControl(Control::Up, 0, {0, 0}) &&
          rig.hasControl(Control::Down, 0, {0, 0}) && rig.hasControl(Control::Remove, 0, {0, 0}));
    // ↑ is off on the first row, ↓ on the last
    CHECK(!rig.findControl(Control::Up, 0, {0, 0})->enabled && rig.findControl(Control::Down, 0, {0, 0})->enabled);
    CHECK(rig.findControl(Control::Up, 0, {0, 3})->enabled && !rig.findControl(Control::Down, 0, {0, 3})->enabled);
    // the Add card: 15 chips in their groups (Cards, Redux, Whole panel), inside the card, apart, ≥ 44 px tall
    const std::vector<W> order = {W::Frame,    W::Cpu,     W::GpuRam,    W::Power,        W::Battery,
                                  W::Temp,     W::CpuItems, W::RamItems, W::Network,      W::General,
                                  W::Overview, W::Memory,  W::LinkAudio, W::PowerBattery, W::Classic};
    CHECK(rig.ed.chips().size() == order.size());
    std::vector<double> rows;
    for (size_t i = 0; i < rig.ed.chips().size(); ++i) {
        const auto& c = rig.ed.chips()[i];
        CHECK(c.first == order[i]);
        CHECK(inside(c.second, kPaletteCard));
        CHECK(c.second.h >= 44);
        if (std::find(rows.begin(), rows.end(), c.second.y) == rows.end()) rows.push_back(c.second.y);
        for (const auto& o : rig.ed.chips()) CHECK(&o == &c || !overlaps(o.second, c.second));
    }
    CHECK(rows.size() == 5);  // Cards 4 + 4 + 2, Redux 4, Classic
    CHECK(rig.ed.settingButtons().empty());
    // 3 columns still have every button; 4 lose Compact; 8 keep only ×
    Rig three(make({{W::Frame}, {W::Cpu}, {W::Power}}));
    CHECK(three.hasControl(Control::Compact, 0, {0, 0}) && three.hasControl(Control::Up, 0, {0, 0}));
    Rig four(make({{W::Frame}, {W::Cpu}, {W::Power}, {W::Battery}}));
    CHECK(!four.hasControl(Control::Compact, 0, {0, 0}) && four.hasControl(Control::Up, 0, {0, 0}));
    Rig wide(make({{W::Frame}, {W::Cpu}, {W::Power}, {W::Battery}, {W::Temp}, {W::General}, {W::GpuRam}, {W::Network}}));
    CHECK(wide.ed.lanes().size() == 8);
    CHECK(wide.ed.cards().size() == 8);
    CHECK(!wide.hasControl(Control::Up, 0, {0, 0}) && wide.hasControl(Control::Remove, 0, {0, 0}));
    CHECK(!wide.findControl(Control::AddColumn)->enabled);  // 8 is the most
    for (const auto& c : wide.ed.cards()) CHECK(c.rect.w > 90);
    // Empty layout: one empty column to put things in, and it can't be removed
    Rig empty((Layout()));
    CHECK(empty.ed.lanes().size() == 1 && empty.ed.cards().empty() && empty.ed.shownColumns() == 1);
    CHECK(!empty.findControl(Control::RemoveColumn, 0)->enabled);
    CHECK(empty.findControl(Control::AddColumn)->enabled);
    // One column: Col × is off; two: on
    Rig one(make({{W::Frame}}));
    CHECK(!one.findControl(Control::RemoveColumn, 0)->enabled);
    CHECK(rig.findControl(Control::RemoveColumn, 0)->enabled && rig.findControl(Control::RemoveColumn, 1)->enabled);
}

// ---- The rows' buttons ----

void testRowButtons() {
    uint32_t base = 0;
    Layout edited;

    // × removes in one tap
    Rig rig(baseLayout(3));
    rig.tap(rig.row(Control::Remove, {0, 1}));
    CHECK(rig.take(base, edited) && base == 3);
    CHECK(columnIs(edited, 0, {W::Frame, W::Network, W::General}) && columnIs(edited, 1, {W::Power, W::Battery}));
    // the last widget of a column: the column goes with it
    rig.set(make({{W::Frame}, {W::Power, W::Battery}}, 4));
    rig.tap(rig.row(Control::Remove, {0, 0}));
    CHECK(rig.take(base, edited));
    CHECK(edited.columns.size() == 1 && columnIs(edited, 0, {W::Power, W::Battery}));

    // ↑ / ↓ move within the column
    rig.set(baseLayout(5));
    rig.tap(rig.row(Control::Up, {0, 2}));
    CHECK(rig.take(base, edited) && base == 5);
    CHECK(columnIs(edited, 0, {W::Frame, W::Network, W::Cpu, W::General}));
    rig.tap(rig.row(Control::Down, {0, 0}));
    CHECK(rig.take(base, edited));
    CHECK(columnIs(edited, 0, {W::Cpu, W::Frame, W::Network, W::General}));
    rig.tap(rig.row(Control::Down, {1, 0}));
    CHECK(rig.take(base, edited));
    CHECK(columnIs(edited, 1, {W::Battery, W::Power}) && columnIs(edited, 0, {W::Frame, W::Cpu, W::Network, W::General}));
    // at the ends they're off: a press does nothing (and doesn't select the row either)
    rig.tap(rig.row(Control::Up, {0, 0}));
    CHECK(rig.nothingQueued());
    rig.tap(rig.row(Control::Down, {0, 3}));
    CHECK(rig.nothingQueued());
    CHECK(rig.ed.selected() == WidgetRef());

    // Compact flips that widget's switch only
    rig.set(baseLayout(6));
    rig.tap(rig.row(Control::Compact, {1, 1}));
    CHECK(rig.take(base, edited));
    WidgetInstance want = inst(W::Battery);
    want.compact = true;
    CHECK(edited.columns[1].widgets[1] == want);
    CHECK(edited.columns[0] == rig.layout.columns[0]);
    rig.layout = edited;
    rig.layout.version = base + 1;
    rig.ed.commitResult(Outcome::Applied);
    rig.ed.sync(rig.layout);
    rig.tap(rig.row(Control::Compact, {1, 1}));
    CHECK(rig.take(base, edited) && !edited.columns[1].widgets[1].compact);
    // a type without a short card has no Compact button
    Rig gpu(make({{W::GpuRam, W::CpuItems, W::Classic, W::Overview}}));
    for (int i = 0; i < 4; ++i) CHECK(!gpu.hasControl(Control::Compact, 0, {0, i}));

    // An edit keeps the open settings on their widget (it follows its type)
    rig.set(baseLayout(8));
    rig.tap(rig.name({0, 2}));  // Network
    CHECK(rig.ed.selected() == WidgetRef({0, 2}));
    rig.tap(rig.row(Control::Up, {0, 2}));
    CHECK(rig.apply());
    CHECK(rig.ed.selected() == WidgetRef({0, 1}));
    rig.tap(rig.row(Control::Remove, {0, 0}));  // Frame, above it
    CHECK(rig.apply());
    CHECK(rig.ed.selected() == WidgetRef({0, 0}));
    rig.tap(rig.row(Control::Remove, {0, 0}));  // Network itself: back to Add
    CHECK(rig.apply());
    CHECK(rig.ed.selected() == WidgetRef());
    CHECK(!rig.ed.chips().empty());
}

// ---- Columns: the target, adding and removing ----

void testColumns() {
    uint32_t base = 0;
    Layout edited;
    Rig rig(baseLayout(2));
    CHECK(rig.ed.target() == 0);
    // A chip tap goes to the bottom of the target column
    rig.tap(rig.chip(W::Temp));
    CHECK(rig.take(base, edited) && base == 2);
    CHECK(columnIs(edited, 0, {W::Frame, W::Cpu, W::Network, W::General, W::Temp}));
    // Tap column 2's name: it's the target now
    rig.tap(rig.control(Control::Target, 1));
    CHECK(rig.ed.target() == 1);
    CHECK(rig.nothingQueued());
    rig.tap(rig.chip(W::Temp));
    CHECK(rig.take(base, edited));
    CHECK(columnIs(edited, 1, {W::Power, W::Battery, W::Temp}));
    // A chip of a widget that's there (✓) does nothing
    rig.tap(rig.chip(W::Frame));
    CHECK(rig.nothingQueued());

    // + Add column: an empty column, the target, nothing saved yet
    rig.set(baseLayout(2));
    rig.tap(rig.addColumn());
    CHECK(rig.nothingQueued());
    CHECK(rig.ed.shownColumns() == 3 && rig.ed.lanes().size() == 3 && rig.ed.target() == 2);
    CHECK(rig.findControl(Control::RemoveColumn, 2)->enabled);
    // a chip fills it: the layout gets a third column, and it stays the target
    rig.tap(rig.chip(W::Temp));
    CHECK(rig.take(base, edited));
    CHECK(edited.columns.size() == 3 && columnIs(edited, 2, {W::Temp}));
    rig.layout = edited;
    rig.layout.version = base + 1;
    rig.ed.commitResult(Outcome::Applied);
    rig.ed.sync(rig.layout);
    CHECK(rig.ed.shownColumns() == 3 && rig.ed.target() == 2);
    // Removing an empty column saves nothing
    rig.tap(rig.addColumn());
    CHECK(rig.ed.shownColumns() == 4);
    rig.tap(rig.control(Control::RemoveColumn, 3));
    CHECK(rig.nothingQueued());
    CHECK(rig.ed.shownColumns() == 3);
    // Removing a column with widgets takes them with it (one tap); the target moves with its column
    rig.tap(rig.control(Control::RemoveColumn, 0));
    CHECK(rig.take(base, edited));
    CHECK(edited.columns.size() == 2 && columnIs(edited, 0, {W::Power, W::Battery}) && columnIs(edited, 1, {W::Temp}));
    rig.layout = edited;
    rig.layout.version = base + 1;
    rig.ed.commitResult(Outcome::Applied);
    rig.ed.sync(rig.layout);
    CHECK(rig.ed.target() == 1);
    // A failed commit leaves the empty column and the target as they were
    rig.tap(rig.addColumn());
    CHECK(rig.ed.shownColumns() == 3 && rig.ed.target() == 2);
    rig.tap(rig.chip(W::Frame));
    CHECK(rig.take(base, edited));
    rig.ed.commitResult(Outcome::Stale);
    CHECK(rig.ed.shownColumns() == 3 && rig.ed.target() == 2);
    // A layout from elsewhere (a built-in one, a profile): the empty columns go
    rig.set(make({{W::Classic}}, 50));
    CHECK(rig.ed.shownColumns() == 1 && rig.ed.target() == 0);

    // The last of a column's widgets moved out: a target to its right shifts with it
    rig.set(make({{W::Frame}, {W::Power}, {W::Cpu}}, 9));
    rig.tap(rig.control(Control::Target, 2));
    rig.tap(rig.row(Control::Remove, {0, 0}));
    CHECK(rig.apply());
    CHECK(rig.ed.target() == 1 && columnIs(rig.layout, 1, {W::Cpu}));

    // Every widget removed: one empty column stays to add to, its × off
    rig.set(make({{W::Frame}}, 11));
    rig.tap(rig.row(Control::Remove, {0, 0}));
    CHECK(rig.apply());
    CHECK(rig.layout.columns.empty() && rig.ed.shownColumns() == 1);
    CHECK(!rig.findControl(Control::RemoveColumn, 0)->enabled);
    rig.tap(rig.chip(W::Cpu));
    CHECK(rig.take(base, edited) && edited.columns.size() == 1 && columnIs(edited, 0, {W::Cpu}));

    // At 8 columns, + Add column is off
    rig.set(make({{W::Frame}, {W::Cpu}, {W::Power}, {W::Battery}, {W::Temp}, {W::General}, {W::GpuRam}}, 12));
    rig.tap(rig.addColumn());
    CHECK(rig.ed.shownColumns() == 8);
    rig.tap(rig.addColumn());
    CHECK(rig.ed.shownColumns() == 8);
    CHECK(rig.nothingQueued());
}

// ---- Drag within a column ----

void testDragWithinColumn() {
    Rig rig(baseLayout(7));
    checkFitsWithoutScrolling(rig);

    // Row 0 dragged below row 2 → ends at index 2
    const Pt from = rig.name({0, 0});
    rig.ed.pointerDown(from.x, from.y);
    CHECK(rig.ed.busy());
    CHECK(rig.ed.dropTarget().first == -1);  // not a drag yet
    CHECK(!rig.ed.pointerMove(from.x + 5, from.y + 5));  // under the threshold: still a press
    CHECK(rig.ed.dropTarget().first == -1);
    const Pt to = rig.below({0, 2});
    CHECK(rig.ed.pointerMove(to.x, to.y));
    CHECK(rig.ed.dropTarget() == std::make_pair(0, 3));  // the slot after row 2
    CHECK(rig.ed.pointerUp(to.x, to.y));
    CHECK(!rig.ed.busy());
    uint32_t base = 0;
    Layout edited;
    CHECK(rig.take(base, edited));
    CHECK(base == 7);
    CHECK(columnIs(edited, 0, {W::Cpu, W::Network, W::Frame, W::General}));
    CHECK(columnIs(edited, 1, {W::Power, W::Battery}));
    CHECK(!rig.take(base, edited));  // taken once
    CHECK(rig.ed.selected() == WidgetRef());  // a drag doesn't open the settings

    // Row 3 dragged to the very top
    rig.set(baseLayout(7));
    rig.drag(rig.name({0, 3}), rig.above({0, 0}));
    CHECK(rig.take(base, edited));
    CHECK(columnIs(edited, 0, {W::General, W::Frame, W::Cpu, W::Network}));

    // Dropping on its own slot, or just below itself: no marker, no commit
    for (int index = 0; index < 4; ++index) {
        for (const bool below : {false, true}) {
            rig.set(baseLayout(7));
            const WidgetRef ref {0, index};
            const Pt target = below ? rig.below(ref) : rig.above(ref);
            const Pt start = rig.name(ref);
            rig.ed.pointerDown(start.x, start.y);
            rig.ed.pointerMove(start.x + 20, start.y + 20);
            rig.ed.pointerMove(target.x, target.y);
            CHECK(rig.ed.dropTarget().first == -1);
            rig.ed.pointerUp(target.x, target.y);
            CHECK(rig.nothingQueued());
        }
    }
}

// ---- Drag between columns, to a new one, to the Add card ----

void testDragBetweenColumns() {
    uint32_t base = 0;
    Layout edited;
    Rig rig(baseLayout(2));

    // Into the middle of the other column
    rig.drag(rig.name({0, 1}), rig.above({1, 1}));
    CHECK(rig.take(base, edited) && base == 2);
    CHECK(columnIs(edited, 0, {W::Frame, W::Network, W::General}));
    CHECK(columnIs(edited, 1, {W::Power, W::Cpu, W::Battery}));

    // Into the LAST slot of the other column
    rig.set(baseLayout(2));
    {
        const Pt start = rig.name({0, 0});
        const Pt to = rig.below({1, 1});
        rig.ed.pointerDown(start.x, start.y);
        rig.ed.pointerMove(start.x + 20, start.y);
        rig.ed.pointerMove(to.x, to.y);
        CHECK(rig.ed.dropTarget() == std::make_pair(1, 2));
        rig.ed.pointerUp(to.x, to.y);
    }
    CHECK(rig.take(base, edited));
    CHECK(columnIs(edited, 0, {W::Cpu, W::Network, W::General}));
    CHECK(columnIs(edited, 1, {W::Power, W::Battery, W::Frame}));
    rig.layout = edited;
    rig.layout.version = base + 1;
    rig.ed.commitResult(Outcome::Applied);
    rig.ed.sync(rig.layout);
    CHECK(rig.layout.version == 3);
    // The next edit's base version is the new one
    rig.drag(rig.name({1, 2}), rig.above({0, 0}));
    CHECK(rig.take(base, edited) && base == 3);

    // Below the rows of a column (empty space in its box) = its last slot
    rig.set(baseLayout(2));
    rig.drag(rig.name({0, 3}), rig.lane(1));
    CHECK(rig.take(base, edited));
    CHECK(columnIs(edited, 1, {W::Power, W::Battery, W::General}));
}

void testDragToNewColumn() {
    uint32_t base = 0;
    Layout edited;

    // Onto + Add column: a new column on the right
    Rig rig(baseLayout(5));
    {
        const Pt start = rig.name({1, 0});
        const Pt to = rig.addColumn();
        rig.ed.pointerDown(start.x, start.y);
        rig.ed.pointerMove(start.x + 20, start.y + 20);
        rig.ed.pointerMove(to.x, to.y);
        CHECK(rig.ed.dropTarget() == std::make_pair(2, 0));  // one past the shown columns
        rig.ed.pointerUp(to.x, to.y);
    }
    CHECK(rig.take(base, edited));
    CHECK(edited.columns.size() == 3);
    CHECK(columnIs(edited, 2, {W::Power}) && columnIs(edited, 1, {W::Battery}));

    // Into an empty column made here: it becomes the layout's third column, and isn't empty any more
    rig.set(baseLayout(5));
    rig.tap(rig.addColumn());
    CHECK(rig.ed.shownColumns() == 3);
    {
        const Pt start = rig.name({0, 2});
        const Pt to = rig.lane(2);
        rig.ed.pointerDown(start.x, start.y);
        rig.ed.pointerMove(start.x + 20, start.y + 20);
        rig.ed.pointerMove(to.x, to.y);
        CHECK(rig.ed.dropTarget() == std::make_pair(2, 0));
        rig.ed.pointerUp(to.x, to.y);
    }
    CHECK(rig.apply());
    CHECK(rig.layout.columns.size() == 3 && columnIs(rig.layout, 2, {W::Network}));
    CHECK(rig.ed.shownColumns() == 3);

    // A column's only widget moved out: the column goes
    rig.set(make({{W::Frame}, {W::Power, W::Battery}}, 9));
    rig.drag(rig.name({0, 0}), rig.below({1, 1}));
    CHECK(rig.take(base, edited) && base == 9);
    CHECK(edited.columns.size() == 1 && columnIs(edited, 0, {W::Power, W::Battery, W::Frame}));

    // A widget alone in the last column dragged to + Add column: nothing would change → no marker, no commit
    rig.set(make({{W::Power, W::Battery}, {W::Frame}}, 15));
    {
        const Pt start = rig.name({1, 0});
        const Pt to = rig.addColumn();
        rig.ed.pointerDown(start.x, start.y);
        rig.ed.pointerMove(start.x + 20, start.y + 20);
        rig.ed.pointerMove(to.x, to.y);
        CHECK(rig.ed.dropTarget().first == -1);
        rig.ed.pointerUp(to.x, to.y);
    }
    CHECK(rig.nothingQueued());
}

void testDragToPaletteRemoves() {
    uint32_t base = 0;
    Layout edited;
    Rig rig(baseLayout(4));
    {
        const Pt start = rig.name({0, 1});
        const Pt to = rig.palette();
        rig.ed.pointerDown(start.x, start.y);
        rig.ed.pointerMove(start.x + 20, start.y + 20);
        rig.ed.pointerMove(to.x, to.y);
        CHECK(rig.ed.dropTarget().first == -1);  // over the Add card there's no insert marker
        rig.ed.pointerUp(to.x, to.y);
    }
    CHECK(rig.take(base, edited) && base == 4);
    CHECK(columnIs(edited, 0, {W::Frame, W::Network, W::General}));
    CHECK(columnIs(edited, 1, {W::Power, W::Battery}));

    // The last widget of a column: the column goes too
    rig.set(make({{W::Frame}, {W::Power, W::Battery}}, 4));
    rig.drag(rig.name({0, 0}), rig.palette());
    CHECK(rig.take(base, edited));
    CHECK(edited.columns.size() == 1 && columnIs(edited, 0, {W::Power, W::Battery}));
    // While a widget's settings show, the right card takes the drop the same way
    rig.set(baseLayout(4));
    rig.tap(rig.name({0, 0}));
    CHECK(rig.ed.selected().valid());
    rig.drag(rig.name({1, 1}), rig.palette());
    CHECK(rig.take(base, edited));
    CHECK(columnIs(edited, 1, {W::Power}));
}

// ---- Taps, cancel, stale ----

void testTapOpensSettings() {
    Rig rig(baseLayout());
    const Pt c = rig.name({0, 1});
    CHECK(rig.ed.selected() == WidgetRef());
    rig.ed.pointerDown(c.x, c.y);
    rig.ed.pointerMove(c.x + 6, c.y + 6);  // a wobble under 14 px is still a tap
    rig.ed.pointerUp(c.x + 6, c.y + 6);
    CHECK(rig.ed.selected() == WidgetRef({0, 1}));
    CHECK(rig.nothingQueued());
    // its settings take the Add card's place: Close and Cpu's Compact pair; no chips meanwhile
    CHECK(rig.ed.chips().empty());
    CHECK(rig.ed.settingButtons().size() == 3);
    CHECK(rig.hasSetting(Setting::Close) && rig.hasSetting(Setting::CompactOn));
    // Another row: the settings switch to it
    rig.tap(rig.name({1, 0}));
    CHECK(rig.ed.selected() == WidgetRef({1, 0}));
    // Tapping the open row again goes back to Add
    rig.tap(rig.name({1, 0}));
    CHECK(rig.ed.selected() == WidgetRef());
    CHECK(rig.ed.settingButtons().empty() && !rig.ed.chips().empty());
    CHECK(rig.nothingQueued());
    // Close goes back to Add
    rig.tap(rig.name({0, 0}));
    CHECK(rig.ed.selected() == WidgetRef({0, 0}));
    rig.tap(rig.setting(Setting::Close));
    CHECK(rig.ed.selected() == WidgetRef());
    CHECK(rig.nothingQueued());
    // So does a tap on empty space in the columns
    rig.tap(rig.name({0, 0}));
    rig.tap(rig.lane(1));
    CHECK(rig.ed.selected() == WidgetRef());
    // A press outside everything does nothing
    CHECK(!rig.ed.pointerDown(5, 5));
    CHECK(!rig.ed.busy());
    // 14 px exactly counts as a drag
    const Pt s = rig.name({0, 0});
    rig.ed.pointerDown(s.x, s.y);
    CHECK(rig.ed.pointerMove(s.x + LayoutEditor::kDragStartPx, s.y));
    rig.ed.pointerLeave();
}

void testPointerLeaveCancelsDrag() {
    Rig rig(baseLayout());
    const Pt start = rig.name({0, 0});
    const Pt to = rig.below({0, 3});
    rig.ed.pointerDown(start.x, start.y);
    rig.ed.pointerMove(start.x + 20, start.y + 20);
    rig.ed.pointerMove(to.x, to.y);
    CHECK(rig.ed.busy());
    CHECK(rig.ed.dropTarget().first == 0);
    CHECK(rig.ed.pointerLeave());
    CHECK(!rig.ed.busy());
    CHECK(rig.ed.dropTarget().first == -1);
    CHECK(rig.nothingQueued());
    // The Up that may still arrive does nothing
    CHECK(!rig.ed.pointerUp(to.x, to.y));
    CHECK(rig.nothingQueued());
    CHECK(rig.ed.selected() == WidgetRef());
    // Leaving with nothing held (and no chip hovered): no redraw
    CHECK(!rig.ed.pointerLeave());
    // A chip drag too
    Rig rig2(make({{W::Frame}, {W::Cpu}}));
    const Pt chip2 = rig2.chip(W::Power);
    rig2.ed.pointerDown(chip2.x, chip2.y);
    rig2.ed.pointerMove(chip2.x - 100, chip2.y + 100);
    const Pt lane = rig2.above({0, 0});
    rig2.ed.pointerMove(lane.x, lane.y);
    CHECK(rig2.ed.dropTarget().first == 0);
    rig2.ed.pointerLeave();
    rig2.ed.pointerUp(lane.x, lane.y);
    CHECK(rig2.nothingQueued());
}

void testSyncMidDragCancels() {
    Rig rig(baseLayout(3));
    const Pt start = rig.name({0, 0});
    const Pt to = rig.below({0, 3});
    rig.ed.pointerDown(start.x, start.y);
    rig.ed.pointerMove(start.x + 20, start.y + 20);
    rig.ed.pointerMove(to.x, to.y);
    CHECK(rig.ed.busy());

    // Same version, same widgets: the drag goes on
    rig.ed.sync(baseLayout(3));
    CHECK(rig.ed.busy());

    // A PC changed the layout meanwhile (newer version): the indices are stale, the drag is cancelled
    Layout newer = make({{W::Cpu, W::Frame}, {W::Power}}, 4);
    rig.ed.sync(newer);
    CHECK(!rig.ed.busy());
    CHECK(rig.ed.dropTarget().first == -1);
    rig.ed.pointerMove(to.x, to.y);
    rig.ed.pointerUp(to.x, to.y);
    CHECK(rig.nothingQueued());
    // The editor shows the new layout
    CHECK(rig.ed.cards().size() == 3);

    // A newer version with the same widgets cancels too (the version is what the commit's base is checked on)
    rig.set(baseLayout(3));
    rig.ed.pointerDown(start.x, start.y);
    rig.ed.pointerMove(start.x + 20, start.y + 20);
    rig.ed.sync(baseLayout(4));
    CHECK(!rig.ed.busy());
    rig.ed.pointerUp(start.x + 20, start.y + 20);
    CHECK(rig.nothingQueued());

    // The open settings follow their widget; after a PC removes it they close
    Rig sel(baseLayout(3));
    sel.tap(sel.name({1, 1}));  // Battery
    CHECK(sel.ed.selected() == WidgetRef({1, 1}));
    sel.ed.sync(make({{W::Frame, W::Battery}, {W::Power}}, 4));
    CHECK(sel.ed.selected() == WidgetRef({0, 1}));
    sel.ed.sync(make({{W::Frame}, {W::Power}}, 5));
    CHECK(sel.ed.selected() == WidgetRef());
}

void testCommitOutcomes() {
    Rig rig(baseLayout(1));
    rig.drag(rig.name({0, 0}), rig.below({1, 1}));
    uint32_t base = 0;
    Layout edited;
    CHECK(rig.take(base, edited));
    // Stale / Failed: the editor keeps what it showed
    rig.ed.commitResult(Outcome::Stale);
    CHECK(rig.ed.cards().size() == 6);
    CHECK(columnIs(rig.layout, 0, {W::Frame, W::Cpu, W::Network, W::General}));
    rig.ed.commitResult(Outcome::Failed);
    CHECK(rig.ed.cards().size() == 6);
}

// ---- The Add card ----

// Every widget is single-instance: the chip adds it once, then it's a ✓ chip that does nothing
void testChipAddsOnce() {
    Rig rig(make({{W::Frame}, {W::Cpu}}));
    rig.tap(rig.chip(W::Network));
    CHECK(rig.apply());
    CHECK(frame_perf_overlay::countType(rig.layout, W::Network) == 1);
    CHECK(columnIs(rig.layout, 0, {W::Frame, W::Network}));
    CHECK(rig.layout.version == 2);
    rig.tap(rig.chip(W::Network));
    CHECK(rig.nothingQueued());
    CHECK(rig.ed.selected() == WidgetRef());  // nor does it open anything
    // Dragging a ✓ chip does not add a second one either
    const Pt c = rig.chip(W::Frame);
    const Pt to = rig.above({1, 0});
    rig.ed.pointerDown(c.x, c.y);
    rig.ed.pointerMove(to.x, to.y);
    CHECK(rig.ed.dropTarget().first == -1);
    rig.ed.pointerUp(to.x, to.y);
    CHECK(rig.nothingQueued());
    // The Redux cards and Classic are offered like the rest
    for (const W type : {W::Overview, W::Memory, W::LinkAudio, W::PowerBattery, W::Classic}) {
        rig.tap(rig.chip(type));
        CHECK(rig.apply());
        CHECK(frame_perf_overlay::countType(rig.layout, type) == 1);
    }
    CHECK(columnIs(rig.layout, 0, {W::Frame, W::Network, W::Overview, W::Memory, W::LinkAudio, W::PowerBattery, W::Classic}));
}

void testUnofferedChips() {
    // Only the widgets this version has get a chip; None and the reserved numbers don't
    CHECK(!frame_perf_overlay::isOfferedInPalette(W::None));
    for (const int reserved : {10, 12, 13, 24, 25}) {
        CHECK(!frame_perf_overlay::isOfferedInPalette(static_cast<W>(reserved)));
    }
    Rig rig(baseLayout(2));
    for (const auto& chip : rig.ed.chips()) CHECK(frame_perf_overlay::isOfferedInPalette(chip.first));
}

void testChipDrag() {
    uint32_t base = 0;
    Layout edited;
    Rig rig(make({{W::Frame, W::Cpu}, {W::Battery, W::Temp}}, 8));
    // Into the middle of a column (not the target: a drag goes where it's dropped)
    {
        const Pt c = rig.chip(W::Power);
        const Pt to = rig.above({1, 1});
        rig.ed.pointerDown(c.x, c.y);
        rig.ed.pointerMove(c.x - 10, c.y + 60);
        rig.ed.pointerMove(to.x, to.y);
        CHECK(rig.ed.dropTarget() == std::make_pair(1, 1));
        rig.ed.pointerUp(to.x, to.y);
    }
    CHECK(rig.take(base, edited) && base == 8);
    CHECK(columnIs(edited, 1, {W::Battery, W::Power, W::Temp}));
    CHECK(frame_perf_overlay::countType(edited, W::Power) == 1);
    // Onto + Add column: a new column
    rig.set(make({{W::Frame, W::Cpu}, {W::Battery, W::Temp}}, 8));
    rig.drag(rig.chip(W::Power), rig.addColumn());
    CHECK(rig.take(base, edited));
    CHECK(edited.columns.size() == 3 && columnIs(edited, 2, {W::Power}));
    // Onto the Add card itself: nothing (a chip isn't removable)
    rig.set(make({{W::Frame, W::Cpu}, {W::Battery, W::Temp}}, 8));
    rig.drag(rig.chip(W::Power), rig.palette());
    CHECK(rig.nothingQueued());
}

void testLimitsInEditor() {
    // Every column full and 8 columns: nothing is addable, chips do nothing
    Layout packed = make({}, 3);
    for (size_t c = 0; c < frame_perf_overlay::kMaxColumns; ++c) {
        frame_perf_overlay::LayoutColumn column;
        column.widgets.assign(frame_perf_overlay::kMaxWidgetsPerColumn, inst(W::Network));
        packed.columns.push_back(column);
    }
    Rig rig(packed);
    CHECK(rig.ed.lanes().size() == frame_perf_overlay::kMaxColumns);
    rig.tap(rig.chip(W::Frame));
    CHECK(rig.nothingQueued());
    // Drag from a chip: refused up front
    const Pt c = rig.chip(W::Power);
    rig.ed.pointerDown(c.x, c.y);
    CHECK(!rig.ed.pointerMove(c.x + 50, c.y + 50));
    rig.ed.pointerUp(c.x + 50, c.y + 50);
    CHECK(rig.nothingQueued());

    // The target column is full: a tap does nothing; another target with room takes it
    Layout almost = packed;
    almost.columns[7].widgets.pop_back();
    rig.set(almost);
    rig.tap(rig.chip(W::Frame));
    CHECK(rig.nothingQueued());
    rig.tap(rig.control(Control::Target, 7));
    rig.tap(rig.chip(W::Frame));
    uint32_t base = 0;
    Layout edited;
    CHECK(rig.take(base, edited));
    CHECK(edited.columns[7].widgets.size() == frame_perf_overlay::kMaxWidgetsPerColumn);
    CHECK(edited.columns[7].widgets.back().type == W::Frame);
}

// ---- The selected widget's settings ----

/** Presses a settings button; @return the edited widget (the one at `ref`) if a commit was queued. */
bool pressSetting(Rig& rig, Setting s, WidgetRef ref, WidgetInstance& out) {
    const Pt p = rig.setting(s);
    rig.ed.pointerDown(p.x, p.y);
    rig.ed.pointerUp(p.x, p.y);
    uint32_t base = 0;
    Layout edited;
    if (!rig.take(base, edited)) return false;
    out = *frame_perf_overlay::widgetAt(edited, ref);
    return true;
}

void testSettingsButtons() {
    // Which buttons show for which widget: Close always, Compact where the card has extra rows, items / sum / hide
    // for the process lists
    for (const W type : {W::Frame, W::Cpu, W::GpuRam, W::Power, W::Battery, W::Temp, W::CpuItems, W::RamItems, W::Network,
                         W::General, W::Classic, W::Overview, W::Memory, W::LinkAudio, W::PowerBattery}) {
        Rig rig(make({{type}}));
        rig.tap(rig.name({0, 0}));
        const bool compact = frame_perf_overlay::hasCompactView(type);
        const bool list = frame_perf_overlay::isProcessList(type);
        CHECK(rig.hasSetting(Setting::Close));
        CHECK(rig.hasSetting(Setting::CompactOn) == compact && rig.hasSetting(Setting::CompactOff) == compact);
        CHECK(rig.hasSetting(Setting::ItemsMore) == list && rig.hasSetting(Setting::SumOn) == list &&
              rig.hasSetting(Setting::HideOff) == list);
        const size_t expected = 1 + (compact ? 2 : 0) + (list ? 6 : 0);
        CHECK(rig.ed.settingButtons().size() == expected);
        // They all sit inside the right card, ≥ 44 px tall, apart
        for (const auto& b : rig.ed.settingButtons()) {
            CHECK(inside(b.second, kPaletteCard));
            CHECK(b.second.h >= 44);
            for (const auto& o : rig.ed.settingButtons()) CHECK(&o == &b || !overlaps(o.second, b.second));
        }
        // pressing flips only that field; a no-op press queues nothing
        if (compact) {
            WidgetInstance out;
            WidgetInstance want = rig.layout.columns[0].widgets[0];
            CHECK(!pressSetting(rig, Setting::CompactOff, {0, 0}, out));
            CHECK(pressSetting(rig, Setting::CompactOn, {0, 0}, out));
            want.compact = true;
            CHECK(out == want);
        }
    }

    // A settings edit keeps the selection (once applied) and bases on the press-time version
    {
        Rig rig(make({{W::Frame, W::Battery}}, 12));
        rig.tap(rig.name({0, 1}));
        const Pt p = rig.setting(Setting::CompactOn);
        rig.ed.pointerDown(p.x, p.y);
        rig.ed.pointerUp(p.x, p.y);
        uint32_t base = 0;
        Layout edited;
        CHECK(rig.take(base, edited) && base == 12);
        CHECK(edited.columns[0].widgets[1].compact);
        rig.layout = edited;
        rig.layout.version = 13;
        rig.ed.commitResult(Outcome::Applied);
        rig.ed.sync(rig.layout);
        CHECK(rig.ed.selected() == WidgetRef({0, 1}));
        // ... and with Compact on, Off queues the way back
        WidgetInstance out;
        CHECK(!pressSetting(rig, Setting::CompactOn, {0, 1}, out));
        CHECK(pressSetting(rig, Setting::CompactOff, {0, 1}, out) && !out.compact);
    }
}

// The list settings change only their own field
void testCompactSwitch() {
    WidgetInstance out;
    for (const W type : {W::Frame, W::Cpu, W::Power, W::Battery, W::Temp, W::Network, W::General}) {
        Layout l = make({{type}});
        l.columns[0].widgets[0].compact = false;
        Rig rig(l);
        rig.tap(rig.name({0, 0}));
        CHECK(!pressSetting(rig, Setting::CompactOff, {0, 0}, out));  // already off: nothing queued
        CHECK(pressSetting(rig, Setting::CompactOn, {0, 0}, out) && out.compact);
    }
    {
        Rig rig(make({{W::CpuItems}}));
        rig.tap(rig.name({0, 0}));
        CHECK(!pressSetting(rig, Setting::SumOff, {0, 0}, out));
        CHECK(pressSetting(rig, Setting::ItemsMore, {0, 0}, out) && out.maxItems == frame_perf_overlay::kDefaultListItems + 1);
        CHECK(pressSetting(rig, Setting::HideOn, {0, 0}, out) && out.hideSystem && !out.sumSameName);
        CHECK(pressSetting(rig, Setting::ItemsFewer, {0, 0}, out) && out.maxItems == frame_perf_overlay::kDefaultListItems - 1);
    }
}

// Compact is one pill over two adjacent halves (the two Setting rects)
void testPills() {
    for (const W type : {W::Battery, W::Temp}) {
        Rig rig(make({{type}}));
        rig.tap(rig.name({0, 0}));
        EditorRect a {}, b {};
        for (const auto& s : rig.ed.settingButtons()) {
            if (s.first == Setting::CompactOn) a = s.second;
            if (s.first == Setting::CompactOff) b = s.second;
        }
        CHECK(a.w > 0 && b.w > 0);
        CHECK(a.y == b.y && a.h == b.h && a.w == b.w);
        CHECK(a.x + a.w == b.x);
    }
}

// A widget added from the Add card starts compact, whatever the type, and Battery / Temp then write "compact": true
void testPaletteAddIsCompact() {
    for (const W type : {W::Frame, W::Power, W::Battery, W::Temp, W::General}) {
        Rig rig(make({{W::Cpu}}));
        rig.tap(rig.chip(type));
        uint32_t base = 0;
        Layout edited;
        CHECK(rig.take(base, edited));
        CHECK(frame_perf_overlay::countType(edited, type) == 1);
        for (const auto& column : edited.columns) {
            for (const WidgetInstance& w : column.widgets) {
                if (w.type == type) {
                    CHECK(w.compact);
                    const std::string json = frame_perf_overlay::layoutToJson(edited, 0);
                    CHECK((json.find("\"compact\":true") != std::string::npos) == (type == W::Battery || type == W::Temp));
                }
            }
        }
    }
}

// sync() says whether the tab must redraw, so a PC's edit (no pointer event) refreshes the open tab
void testSyncReportsChange() {
    Rig rig(baseLayout(1));
    CHECK(!rig.ed.sync(baseLayout(1)));  // same layout: no redraw
    CHECK(rig.ed.sync(baseLayout(2)));   // a newer version (a PC's LAYOUT_SET)
    CHECK(!rig.ed.sync(baseLayout(2)));
    CHECK(rig.ed.sync(make({{W::Frame}, {W::Power}}, 2)));  // same version, other widgets (a file reload)
    CHECK(rig.ed.cards().size() == 2);
}

// Scrolled down, then the layout gets shorter → the offset is clamped before the rows are placed
void testShrinkClampsScroll() {
    Layout tall = make({{}}, 1);
    tall.columns[0].widgets.assign(12, inst(W::Temp));  // more rows than a real layout has, to overflow
    Rig rig(tall);
    const EditorRect lane = rig.ed.lanes().front();
    rig.ed.pointerMove(lane.x + lane.w / 2, kLayoutCard.y + 150);
    CHECK(rig.ed.scroll(-20));  // to the bottom
    CHECK(rig.ed.scrollY() > 100);
    // the buttons of a row scrolled out of view aren't hittable
    const Pt hidden = rig.row(Control::Remove, {0, 0});
    rig.tap(hidden);
    CHECK(rig.nothingQueued());
    rig.set(make({{W::Power, W::Battery}}, 2));  // fits now
    CHECK(rig.ed.scrollY() == 0.0);
    checkFitsWithoutScrolling(rig);
    CHECK(rig.ed.lanes().front().y == kLayoutCard.y + 62);  // the column starts at the top, not clipped above it
}

// No chip label may shrink to fitSize's minimum (same formula as LayoutEditor::drawPalette)
void testChipLabelSizes() {
    Config cfg;
    FontSet fonts;
    fonts.load(cfg.fontPath, cfg.boldFontPath);
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 8, 8);
    cairo_t* cr = cairo_create(surface);
    const Pen pen {cr, &fonts};
    for (const Language lang : {Language::En, Language::Ja}) {
        const UiText& text = uiText(lang);
        Rig rig(make({{W::Frame}}));
        for (const auto& chip : rig.ed.chips()) {
            const W type = chip.first;
            std::string label;
            if (type == W::Network) {
                label = text.paletteNetwork;
            } else {
                WidgetInstance w;
                w.type = type;
                label = frame_perf_overlay::widgetTitle(w, widgetLanguage(lang));
            }
            const double size = fitSize(pen, "＋ " + label, 16, 11, chip.second.w - 16, false);
            if (!(size > 11)) std::printf("  (chip label too long: %s)\n", label.c_str());
            CHECK(size > 11);
        }
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

// ---- The hover preview ----

void testHoverPreview() {
    Rig rig(baseLayout());
    const Pt c = rig.chip(W::Classic);
    // A chip under the pointer is noted (a redraw), the same chip again isn't
    CHECK(rig.ed.pointerMove(c.x, c.y));
    CHECK(rig.ed.hoveredChip() == W::Classic);
    CHECK(!rig.ed.pointerMove(c.x + 2, c.y));
    // No values to draw with: no popover
    CHECK(!rig.ed.previewShown());
    CHECK(rig.ed.previewRect().w == 0);
    frame_perf_overlay::MetricStore store;
    frame_perf_overlay::WidgetContext ctx;
    ctx.store = &store;
    rig.ed.setPreviewSource(ctx, nullptr);
    CHECK(rig.ed.previewShown());
    // Left of the Add card, over the Current panel card, inside the tab; Classic (tall) scaled to fit the height
    const EditorRect r = rig.ed.previewRect();
    CHECK(r.w > 300 && r.w <= 470);
    CHECK(r.x + r.w <= kPaletteCard.x);
    CHECK(r.x > kLayoutCard.x && r.x < kLayoutCard.x + kLayoutCard.w);
    CHECK(r.y >= 0 && r.y + r.h <= 738);
    // Every chip's popover fits, a tall list too
    for (const auto& chip : rig.ed.chips()) {
        rig.ed.pointerMove(chip.second.x + 4, chip.second.y + 4);
        CHECK(rig.ed.hoveredChip() == chip.first);
        const EditorRect p = rig.ed.previewRect();
        CHECK(p.w > 0 && p.y >= 0 && p.y + p.h <= 738 && p.x + p.w <= kPaletteCard.x);
    }
    // It doesn't take input: a press where it's drawn goes to what's under it (a row's name here)
    rig.ed.pointerMove(c.x, c.y);
    const Pt row = rig.name({0, 0});
    CHECK(rig.ed.pointerDown(row.x, row.y));
    CHECK(!rig.ed.previewShown());  // a press hides it
    rig.ed.pointerUp(row.x, row.y);
    CHECK(rig.ed.selected() == WidgetRef({0, 0}));
    // Off the chips it goes
    rig.ed.pointerMove(c.x, c.y);  // the settings show: no chips there now
    CHECK(rig.ed.hoveredChip() == W::None);
    rig.tap(rig.setting(Setting::Close));
    CHECK(rig.ed.pointerMove(c.x, c.y));
    CHECK(rig.ed.previewShown());
    CHECK(rig.ed.pointerMove(kLayoutCard.x + 5, kLayoutCard.y + 5));
    CHECK(!rig.ed.previewShown());
    rig.ed.pointerMove(c.x, c.y);
    CHECK(rig.ed.pointerLeave());
    CHECK(!rig.ed.previewShown());
}

// ---- Drawing: the hit boxes are where the rows are painted; the popover draws ----

void testRenderMatchesHitBoxes() {
    Config cfg;
    cfg.language = Language::En;
    FontSet fonts;
    fonts.load(cfg.fontPath, cfg.boldFontPath);
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1600, 738);
    cairo_t* cr = cairo_create(surface);
    {
        Rig rig(baseLayout());
        rig.tap(rig.name({0, 1}));
        const Pen pen {cr, &fonts};
        rig.ed.render(pen, uiText(Language::En));
        cairo_surface_flush(surface);
        const unsigned char* data = cairo_image_surface_get_data(surface);
        const int stride = cairo_image_surface_get_stride(surface);
        const auto pixelAt = [&](double x, double y) {
            const unsigned char* p = data + static_cast<int>(y) * stride + static_cast<int>(x) * 4;
            return (static_cast<unsigned>(p[2]) << 16) | (static_cast<unsigned>(p[1]) << 8) | p[0];
        };
        // The row's body is painted differently from the column behind it
        for (const auto& c : rig.ed.cards()) {
            const unsigned inside = pixelAt(c.rect.x + 4, c.rect.y + c.rect.h / 2);
            const unsigned outside = pixelAt(c.rect.x - 4, c.rect.y + c.rect.h / 2);
            CHECK(inside != outside);
        }
        // The popover paints over the Current panel card, with every widget, in both languages
        frame_perf_overlay::MetricStore store;
        frame_perf_overlay::WidgetContext ctx;
        ctx.store = &store;
        rig.ed.setPreviewSource(ctx, nullptr);
        rig.tap(rig.setting(Setting::Close));
        for (const Language lang : {Language::En, Language::Ja}) {
            rig.ed.setLanguage(widgetLanguage(lang));
            for (const auto& chip : rig.ed.chips()) {
                rig.ed.pointerMove(chip.second.x + 4, chip.second.y + 4);
                const EditorRect p = rig.ed.previewRect();
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_paint(cr);
                rig.ed.render(pen, uiText(lang));
                cairo_surface_flush(surface);
                CHECK(pixelAt(p.x + 1.5, p.y + p.h / 2) != 0);  // its accent border
            }
        }
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

// ---- SettingsPanel: the dashboard closing mid-drag ----

void testPanelLeaveCancelsDrag() {
    Config cfg;
    cfg.language = Language::En;
    FontSet fonts;
    fonts.load(cfg.fontPath, cfg.boldFontPath);
    SettingsPanel panel(fonts);
    CHECK(panel.page() == SettingsPage::Placement);  // Placement is the first page now
    panel.showPage(SettingsPage::Layout);           // this test drives the editor
    const AutostartStatus service {AutostartStatus::State::Enabled, false, false};
    cfg.layout = baseLayout(9);  // render() takes the layout from the config, like the agent's loop
    panel.syncLayout(cfg.layout);
    panel.render(cfg, service, {});

    const auto nameOf = [&](WidgetRef ref) {
        for (const auto& c : panel.editor().cards()) {
            if (c.ref == ref) return Pt {c.rect.x + 20, c.rect.y + c.rect.h / 2};
        }
        ++failures;
        std::printf("FAIL: panel has no row\n");
        return Pt {0, 0};
    };
    const Pt start = nameOf({0, 0});
    const Pt to = nameOf({1, 1});
    CHECK(panel.pointerDown(start.x, start.y, 1) == SettingsAction::None);
    CHECK(panel.editorBusy());
    panel.pointerMove(start.x + 30, start.y + 30);
    panel.pointerMove(to.x, to.y);
    CHECK(panel.editor().dropTarget().first == 1);
    CHECK(panel.pointerLeave());  // the dashboard closed / the laser left
    CHECK(!panel.editorBusy());
    CHECK(panel.editor().dropTarget().first == -1);
    uint32_t base = 0;
    Layout edited;
    CHECK(!panel.takeLayoutCommit(base, edited));
    panel.pointerUp(to.x, to.y);  // a late Up
    CHECK(!panel.takeLayoutCommit(base, edited));

    // The same drag, released normally, does commit (so the check above can fail)
    panel.pointerDown(start.x, start.y, 2);
    panel.pointerMove(start.x + 30, start.y + 30);
    panel.pointerMove(to.x, to.y);
    panel.pointerUp(to.x, to.y);
    const bool got = panel.takeLayoutCommit(base, edited);
    CHECK(got && base == 9);
    CHECK(frame_perf_overlay::countType(edited, W::Frame) == 1 && edited.columns[0].widgets.size() == 3);

    // The panel's editor matches the rects these tests use
    CHECK(panel.editor().lanes().front().x == kLayoutCard.x + 16 && panel.editor().lanes().front().y == kLayoutCard.y + 62);
    CHECK(panel.editor().chips().front().second.x == kPaletteCard.x + 20);

    // Switching to the placement page also drops a press
    panel.pointerDown(start.x, start.y, 3);
    CHECK(panel.editorBusy());
    panel.pointerLeave();
    panel.showPage(SettingsPage::Placement);
    CHECK(panel.page() == SettingsPage::Placement);
    CHECK(!panel.editorBusy());
}

// ---- The Look row (the built-in layouts) on the Layout page ----

void testLookTiles() {
    Config cfg;
    cfg.language = Language::En;
    FontSet fonts;
    fonts.load(cfg.fontPath, cfg.boldFontPath);
    SettingsPanel panel(fonts);
    const AutostartStatus service {AutostartStatus::State::Enabled, false, false};
    panel.showPage(SettingsPage::Layout);
    const auto& presets = frame_perf_overlay::layoutPresets();
    CHECK(presets.size() == 3);

    // Which tile is in use: the one the live layout equals (the version isn't compared), else Custom
    for (size_t i = 0; i < presets.size(); ++i) {
        cfg.layout = presets[i].build();
        cfg.layout.version = 40 + static_cast<uint32_t>(i);
        panel.syncLayout(cfg.layout);
        panel.render(cfg, service, {});
        CHECK(panel.lookInUse() == static_cast<int>(i));
    }
    Layout custom = frame_perf_overlay::cardLayout();
    custom.columns[0].widgets[0].compact = !custom.columns[0].widgets[0].compact;  // one switch differs
    cfg.layout = custom;
    panel.syncLayout(cfg.layout);
    panel.render(cfg, service, {});
    CHECK(panel.lookInUse() == static_cast<int>(presets.size()));
    cfg.layout = Layout();  // every widget removed
    panel.render(cfg, service, {});
    CHECK(panel.lookInUse() == static_cast<int>(presets.size()));

    // A tile per built-in layout, in a row above the editor's cards, ≥ 44 px tall; Custom isn't a button
    double x[3], y[3];
    for (int i = 0; i < 3; ++i) {
        CHECK(panel.buttonCenter(static_cast<SettingsAction>(static_cast<int>(SettingsAction::ProfilePreset0) + i), x[i],
                                 y[i]));
    }
    double ox, oy;
    CHECK(!panel.buttonCenter(SettingsAction::ProfilePreset3, ox, oy));
    CHECK(y[0] == y[1] && y[1] == y[2] && x[0] < x[1] && x[1] < x[2]);
    CHECK(y[0] < panel.editor().lanes().front().y);
    CHECK(y[0] > 124 && y[0] < 124 + 84);

    // A tap switches (the caller applies ProfilePreset0 + i). With unsaved changes it takes two
    panel.setProfilesUnsaved(false);
    CHECK(panel.pointerDown(x[1], y[1], 10) == SettingsAction::ProfilePreset1);
    panel.pointerUp(x[1], y[1]);
    panel.setProfilesUnsaved(true);
    CHECK(panel.pointerDown(x[2], y[2], 20) == SettingsAction::None);
    panel.pointerUp(x[2], y[2]);
    panel.render(cfg, service, {});  // the armed tile draws ("Tap again")
    CHECK(panel.pointerDown(x[2], y[2], 21) == SettingsAction::ProfilePreset2);
    panel.pointerUp(x[2], y[2]);
    // armed Classic, then a press in the editor: disarmed
    CHECK(panel.pointerDown(x[0], y[0], 30) == SettingsAction::None);
    panel.pointerUp(x[0], y[0]);
    const EditorRect lane = panel.editor().lanes().front();
    panel.pointerDown(lane.x + lane.w / 2, lane.y + lane.h - 5, 30.5);
    panel.pointerUp(lane.x + lane.w / 2, lane.y + lane.h - 5);
    CHECK(panel.pointerDown(x[0], y[0], 31) == SettingsAction::None);
    panel.pointerUp(x[0], y[0]);
    // ... and it expires
    CHECK(panel.tick(40));
    CHECK(panel.pointerDown(x[0], y[0], 40.5) == SettingsAction::None);
    panel.pointerUp(x[0], y[0]);
    // The Japanese page draws, with the tiles where they were
    Config ja = cfg;
    ja.language = Language::Ja;
    panel.render(ja, service, {});
    double jx, jy;
    CHECK(panel.buttonCenter(SettingsAction::ProfilePreset1, jx, jy) && jx == x[1] && jy == y[1]);
    // The tiles belong to the Layout page only
    panel.showPage(SettingsPage::Profiles);
    panel.render(cfg, service, {});
    for (int i = 0; i < 4; ++i) {
        CHECK(!panel.buttonCenter(static_cast<SettingsAction>(static_cast<int>(SettingsAction::ProfilePreset0) + i), ox, oy));
    }
}

// ---- The Profiles page (two-tap Use / Delete, selection, disabled buttons) ----

// The two-tap rule uses "unsaved" as of the press (a PC's edit after the last draw), and any other
// press, even one that returns early (Quit, a page tab), cancels a pending second tap
void testProfilesReviewFixes() {
    Config cfg;
    cfg.language = Language::En;
    FontSet fonts;
    fonts.load(cfg.fontPath, cfg.boldFontPath);
    SettingsPanel panel(fonts);
    const AutostartStatus service {AutostartStatus::State::Enabled, false, false};
    panel.syncLayout(cfg.layout);
    ProfilesUiState ui;
    ui.items = {{"profile-1", "Gaming"}, {"profile-2", "Desk"}};
    ui.activeId = "profile-1";
    ui.unsaved = false;  // drawn clean...
    panel.showPage(SettingsPage::Profiles);
    panel.render(cfg, service, {}, ui);
    double ux = 0, uy = 0, qx = 0, qy = 0;
    CHECK(panel.buttonCenter(SettingsAction::ProfileUse, ux, uy));
    CHECK(panel.buttonCenter(SettingsAction::Quit, qx, qy));

    // ...then a PC's edit lands before the next draw: the agent passes the current state before the press
    panel.setProfilesUnsaved(true);
    CHECK(panel.pointerDown(ux, uy, 10) == SettingsAction::None);  // asks first: the PC's edit isn't silently lost
    panel.pointerUp(ux, uy);
    CHECK(panel.pointerDown(ux, uy, 11) == SettingsAction::ProfileUse);
    panel.pointerUp(ux, uy);

    // Use → Quit → Use: Quit (an early return) cancels the armed Use, so the last tap only arms again
    CHECK(panel.pointerDown(ux, uy, 20) == SettingsAction::None);
    panel.pointerUp(ux, uy);
    CHECK(panel.pointerDown(qx, qy, 20.5) == SettingsAction::None);  // Quit's first tap
    panel.pointerUp(qx, qy);
    CHECK(panel.pointerDown(ux, uy, 21) == SettingsAction::None);
    panel.pointerUp(ux, uy);
    CHECK(panel.pointerDown(ux, uy, 21.5) == SettingsAction::ProfileUse);
    panel.pointerUp(ux, uy);

    // and back to clean: Use goes on the first tap
    panel.setProfilesUnsaved(false);
    CHECK(panel.pointerDown(ux, uy, 30) == SettingsAction::ProfileUse);
    panel.pointerUp(ux, uy);
}

void testProfilesPanel() {
    Config cfg;
    cfg.language = Language::En;
    FontSet fonts;
    fonts.load(cfg.fontPath, cfg.boldFontPath);
    SettingsPanel panel(fonts);
    const AutostartStatus service {AutostartStatus::State::Enabled, false, false};
    CHECK(panel.page() == SettingsPage::Placement);  // the tab opens on the first page
    panel.syncLayout(cfg.layout);

    ProfilesUiState ui;
    ui.items = {{"profile-1", "Gaming"}, {"profile-2", "Desk"}};
    ui.activeId = "profile-1";
    ui.unsaved = true;
    panel.showPage(SettingsPage::Profiles);
    panel.render(cfg, service, {}, ui);
    CHECK(panel.selectedProfileId() == "profile-1");  // the active one is selected first

    const auto centre = [&](SettingsAction a, double& x, double& y) {
        const bool ok = panel.buttonCenter(a, x, y);
        CHECK(ok);
        return ok;
    };
    double x = 0, y = 0;

    // tab bar order: Placement | Layout | Profiles
    double px, py, lx, ly, fx, fy;
    CHECK(centre(SettingsAction::PagePlacement, px, py) && centre(SettingsAction::PageLayout, lx, ly) &&
          centre(SettingsAction::PageProfiles, fx, fy));
    CHECK(px < lx && lx < fx);
    CHECK(py == ly && ly == fy);

    // The built-in layouts aren't here any more (the Layout page's Look row has them): no preset buttons
    for (int i = 0; i < 4; ++i) {
        CHECK(!panel.buttonCenter(static_cast<SettingsAction>(static_cast<int>(SettingsAction::ProfilePreset0) + i), x, y));
    }

    // Use with unsaved changes: two taps within 3 s
    CHECK(centre(SettingsAction::ProfileUse, x, y));
    CHECK(panel.pointerDown(x, y, 100) == SettingsAction::None);
    panel.pointerUp(x, y);
    CHECK(panel.pointerDown(x, y, 101.5) == SettingsAction::ProfileUse);
    panel.pointerUp(x, y);
    // ...and the arm is spent: the next tap arms again
    CHECK(panel.pointerDown(x, y, 102) == SettingsAction::None);
    panel.pointerUp(x, y);
    // an arm expires: tick(now + 4) drops it
    CHECK(panel.tick(106));
    CHECK(panel.pointerDown(x, y, 106.5) == SettingsAction::None);  // re-arms, not a confirm
    panel.pointerUp(x, y);
    CHECK(panel.pointerDown(x, y, 107) == SettingsAction::ProfileUse);
    panel.pointerUp(x, y);
    // even without a tick, a second tap after the 3 s is a fresh first tap
    CHECK(panel.pointerDown(x, y, 200) == SettingsAction::None);
    panel.pointerUp(x, y);
    CHECK(panel.pointerDown(x, y, 204) == SettingsAction::None);
    panel.pointerUp(x, y);
    // arming Use then tapping another button cancels it
    double rx, ry;
    CHECK(centre(SettingsAction::ProfileRename, rx, ry));
    CHECK(panel.pointerDown(rx, ry, 205) == SettingsAction::ProfileRename);
    panel.pointerUp(rx, ry);
    CHECK(panel.pointerDown(x, y, 205.5) == SettingsAction::None);  // Use was disarmed by Rename

    // Delete always needs two taps, unsaved or not
    double dx, dy;
    CHECK(centre(SettingsAction::ProfileDelete, dx, dy));
    CHECK(panel.pointerDown(dx, dy, 300) == SettingsAction::None);
    panel.pointerUp(dx, dy);
    CHECK(panel.pointerDown(dx, dy, 301) == SettingsAction::ProfileDelete);
    panel.pointerUp(dx, dy);
    CHECK(panel.pointerDown(dx, dy, 302) == SettingsAction::None);  // spent
    panel.pointerUp(dx, dy);
    CHECK(panel.tick(310));
    CHECK(panel.pointerDown(dx, dy, 311) == SettingsAction::None);
    panel.pointerUp(dx, dy);
    // Use then Delete: the armed action is Delete's, so Use is not confirmed by Delete's second tap
    CHECK(panel.pointerDown(x, y, 320) == SettingsAction::None);
    panel.pointerUp(x, y);
    CHECK(panel.pointerDown(dx, dy, 320.5) == SettingsAction::None);
    panel.pointerUp(dx, dy);
    double nx, ny;
    CHECK(centre(SettingsAction::ProfileNew, nx, ny) && ny > y);

    // unsaved = false: Use goes through on the first tap; Delete still needs two
    ui.unsaved = false;
    ui.revision++;
    panel.render(cfg, service, {}, ui);
    CHECK(centre(SettingsAction::ProfileUse, x, y));
    CHECK(panel.pointerDown(x, y, 500) == SettingsAction::ProfileUse);
    panel.pointerUp(x, y);
    CHECK(centre(SettingsAction::ProfileDelete, dx, dy));
    CHECK(panel.pointerDown(dx, dy, 502) == SettingsAction::None);
    panel.pointerUp(dx, dy);

    // Tapping row 2 selects profile-2; tapping a row also cancels an armed Delete
    CHECK(centre(SettingsAction::ProfileRow1, x, y));
    CHECK(panel.pointerDown(x, y, 503) == SettingsAction::None);
    panel.pointerUp(x, y);
    CHECK(panel.selectedProfileId() == "profile-2");
    CHECK(panel.pointerDown(dx, dy, 504) == SettingsAction::None);  // Delete armed again (cancelled by the row tap)
    panel.pointerUp(dx, dy);
    CHECK(centre(SettingsAction::ProfileRow0, x, y));
    CHECK(panel.pointerDown(x, y, 504.5) == SettingsAction::None);
    panel.pointerUp(x, y);
    CHECK(panel.selectedProfileId() == "profile-1");
    CHECK(panel.pointerDown(dx, dy, 505) == SettingsAction::None);  // not confirmed: the row tap disarmed it
    panel.pointerUp(dx, dy);
    // selectProfile() is what the caller / tests use
    panel.selectProfile("profile-2");
    CHECK(panel.selectedProfileId() == "profile-2");
    // a row that doesn't exist (only 2 items) has no button to hit
    double ox, oy;
    CHECK(!panel.buttonCenter(SettingsAction::ProfileRow5, ox, oy) ||
          panel.pointerDown(ox, oy, 506) == SettingsAction::None);
    CHECK(panel.selectedProfileId() == "profile-2");

    // New: not hittable with 8 items
    CHECK(centre(SettingsAction::ProfileNew, x, y));
    CHECK(panel.pointerDown(x, y, 600) == SettingsAction::ProfileNew);  // 2 of 8: fine
    panel.pointerUp(x, y);
    ProfilesUiState full = ui;
    full.items.clear();
    for (int i = 1; i <= 8; ++i) full.items.push_back({"profile-" + std::to_string(i), "P" + std::to_string(i)});
    full.revision++;
    panel.render(cfg, service, {}, full);
    CHECK(centre(SettingsAction::ProfileNew, x, y));
    CHECK(panel.pointerDown(x, y, 601) == SettingsAction::None);
    panel.pointerUp(x, y);
    // the 8th row is selectable
    CHECK(centre(SettingsAction::ProfileRow7, x, y));
    CHECK(panel.pointerDown(x, y, 602) == SettingsAction::None);
    CHECK(panel.selectedProfileId() == "profile-8");
    panel.pointerUp(x, y);

    // Save: not hittable with no active profile, hittable with one
    ProfilesUiState none = ui;
    none.activeId = "";
    none.revision++;
    panel.render(cfg, service, {}, none);
    CHECK(centre(SettingsAction::ProfileSave, x, y));
    CHECK(panel.pointerDown(x, y, 700) == SettingsAction::None);
    panel.pointerUp(x, y);
    // an active id that isn't in the list counts as none
    ProfilesUiState gone = ui;
    gone.activeId = "profile-7";
    gone.revision++;
    panel.render(cfg, service, {}, gone);
    CHECK(centre(SettingsAction::ProfileSave, x, y));
    CHECK(panel.pointerDown(x, y, 701) == SettingsAction::None);
    panel.pointerUp(x, y);
    panel.render(cfg, service, {}, ui);  // active = profile-1
    CHECK(centre(SettingsAction::ProfileSave, x, y));
    CHECK(panel.pointerDown(x, y, 702) == SettingsAction::ProfileSave);
    panel.pointerUp(x, y);

    // nothing selected (no profiles): Use / Rename / Delete are not hittable
    ProfilesUiState empty;
    empty.revision = 99;
    SettingsPanel blank(fonts);
    blank.showPage(SettingsPage::Profiles);
    blank.syncLayout(cfg.layout);
    blank.render(cfg, service, {}, empty);
    CHECK(blank.selectedProfileId().empty());
    for (const SettingsAction a : {SettingsAction::ProfileUse, SettingsAction::ProfileRename, SettingsAction::ProfileDelete,
                                   SettingsAction::ProfileSave}) {
        if (blank.buttonCenter(a, x, y)) CHECK(blank.pointerDown(x, y, 800) == SettingsAction::None);
    }
    if (blank.buttonCenter(SettingsAction::ProfileNew, x, y)) CHECK(blank.pointerDown(x, y, 801) == SettingsAction::ProfileNew);

    // Page buttons switch pages and drop an armed second tap
    CHECK(centre(SettingsAction::PagePlacement, px, py));
    CHECK(panel.pointerDown(px, py, 900) == SettingsAction::None);
    CHECK(panel.page() == SettingsPage::Placement);
    panel.pointerUp(px, py);
    panel.render(cfg, service, {}, ui);
    CHECK(centre(SettingsAction::PageProfiles, fx, fy));
    CHECK(panel.pointerDown(fx, fy, 901) == SettingsAction::None);
    CHECK(panel.page() == SettingsPage::Profiles);
    panel.pointerUp(fx, fy);
}

// ---- Logs page ----

std::string slurpFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// The Logs switches: saved ones change the config, the caller's ones (Direct Record / Save) never do
void testLogsSettingsActions() {
    Config c;
    CHECK(!c.sessionLogs && !c.crashRecorder);
    CHECK(applySettingsAction(SettingsAction::SessionLogsOn, c));
    CHECK(c.sessionLogs && !c.crashRecorder);
    CHECK(!applySettingsAction(SettingsAction::SessionLogsOn, c));  // already on: nothing changed
    CHECK(applySettingsAction(SettingsAction::CrashRecorderOn, c));
    CHECK(c.sessionLogs && c.crashRecorder);  // the two don't touch each other
    CHECK(!applySettingsAction(SettingsAction::CrashRecorderOn, c));
    CHECK(applySettingsAction(SettingsAction::SessionLogsOff, c));
    CHECK(!c.sessionLogs && c.crashRecorder);
    CHECK(!applySettingsAction(SettingsAction::SessionLogsOff, c));
    CHECK(applySettingsAction(SettingsAction::CrashRecorderOff, c));
    CHECK(!c.sessionLogs && !c.crashRecorder);
    CHECK(!applySettingsAction(SettingsAction::CrashRecorderOff, c));

    // the caller's actions and the page button change nothing in the config
    c.sessionLogs = true;
    c.crashRecorder = true;
    for (const SettingsAction a : {SettingsAction::RecordOn, SettingsAction::RecordOff, SettingsAction::SaveNow,
                                   SettingsAction::PageLogs}) {
        Config d = c;
        CHECK(!applySettingsAction(a, d));
        CHECK(d.sessionLogs && d.crashRecorder);
    }

    // Reset: the display settings go back, the log switches stay; a Reset that changes nothing says so
    Config untouched;
    CHECK(!applySettingsAction(SettingsAction::Reset, untouched));
    c.alpha = 0.5;
    CHECK(applySettingsAction(SettingsAction::Reset, c));
    CHECK(c.alpha == Config().alpha);
    CHECK(c.sessionLogs && c.crashRecorder);

    // a config that never used Logs: Reset leaves exactly the bytes a default config saves, with no logs keys
    for (const Attachment a : {Attachment::Head, Attachment::LeftWrist, Attachment::RightWrist}) {
        Config old;
        old.attachment = a;
        old.alpha = 0.6;
        CHECK(applySettingsAction(SettingsAction::Reset, old));
        const std::string dir = std::filesystem::temp_directory_path().string();
        const std::string mine = dir + "/fpo-led-logs-reset-" + std::to_string(static_cast<int>(a)) + ".json";
        const std::string fresh = dir + "/fpo-led-logs-default.json";
        std::string error;
        CHECK(saveConfig(mine, old, error));
        CHECK(saveConfig(fresh, Config(), error));
        CHECK(slurpFile(mine) == slurpFile(fresh));
        CHECK(slurpFile(mine).find("session_logs") == std::string::npos);
        CHECK(slurpFile(mine).find("crash_recorder") == std::string::npos);
        std::remove(mine.c_str());
        std::remove(fresh.c_str());
    }
}

// The 4th page pill (Logs) and the page's buttons: they exist, sit where they're painted, and return their actions
void testLogsPage() {
    Config cfg;
    cfg.language = Language::En;
    FontSet fonts;
    fonts.load(cfg.fontPath, cfg.boldFontPath);
    SettingsPanel panel(fonts);
    const AutostartStatus service {AutostartStatus::State::Enabled, false, false};
    panel.syncLayout(cfg.layout);
    CHECK(panel.page() == SettingsPage::Placement);
    panel.render(cfg, service, {});

    const auto centre = [&](SettingsAction a, double& x, double& y) {
        const bool ok = panel.buttonCenter(a, x, y);
        CHECK(ok);
        return ok;
    };

    // tab bar: Placement | Layout | Profiles | Logs, one row, left to right
    double px = 0, py = 0, lx = 0, ly = 0, fx = 0, fy = 0, gx = 0, gy = 0;
    CHECK(centre(SettingsAction::PagePlacement, px, py) && centre(SettingsAction::PageLayout, lx, ly) &&
          centre(SettingsAction::PageProfiles, fx, fy) && centre(SettingsAction::PageLogs, gx, gy));
    CHECK(px < lx && lx < fx && fx < gx);
    CHECK(py == ly && ly == fy && fy == gy);
    // the four pills are equal parts of one switch
    CHECK(std::fabs((lx - px) - (fx - lx)) < 1e-6 && std::fabs((fx - lx) - (gx - fx)) < 1e-6);

    // the Logs buttons belong to the Logs page only
    for (const SettingsAction a : {SettingsAction::SessionLogsOn, SettingsAction::SessionLogsOff,
                                   SettingsAction::RecordOn, SettingsAction::RecordOff, SettingsAction::SaveNow,
                                   SettingsAction::CrashRecorderOn, SettingsAction::CrashRecorderOff}) {
        double x, y;
        CHECK(!panel.buttonCenter(a, x, y));
    }

    // tapping the pill shows the Logs page
    CHECK(panel.pointerDown(gx, gy, 1.0) == SettingsAction::None);
    CHECK(panel.page() == SettingsPage::Logs);
    panel.pointerUp(gx, gy);

    LogsUiState idle;
    panel.render(cfg, service, {}, ProfilesUiState(), idle);
    const std::vector<uint8_t> idlePixels = panel.toRgba();
    CHECK(idlePixels.size() == static_cast<size_t>(panel.width()) * static_cast<size_t>(panel.height()) * 4);

    // the pills stay put and the page's buttons are there
    double nx = 0, ny = 0;
    CHECK(centre(SettingsAction::PageLogs, nx, ny) && nx == gx && ny == gy);
    struct Pair {
        SettingsAction on, off;
    };
    const Pair pairs[] = {{SettingsAction::SessionLogsOn, SettingsAction::SessionLogsOff},
                          {SettingsAction::RecordOn, SettingsAction::RecordOff},
                          {SettingsAction::CrashRecorderOn, SettingsAction::CrashRecorderOff}};
    double now = 10.0;
    for (const Pair& p : pairs) {
        double ox = 0, oy = 0, ex = 0, ey = 0;
        CHECK(centre(p.on, ox, oy) && centre(p.off, ex, ey));
        CHECK(ox < ex && oy == ey);  // On | Off, one pill
        CHECK(panel.pointerDown(ox, oy, now += 1.0) == p.on);
        panel.pointerUp(ox, oy);
        CHECK(panel.pointerDown(ex, ey, now += 1.0) == p.off);
        panel.pointerUp(ex, ey);
        CHECK(panel.page() == SettingsPage::Logs);  // a switch doesn't leave the page
    }
    double sx = 0, sy = 0;
    CHECK(centre(SettingsAction::SaveNow, sx, sy));
    CHECK(panel.pointerDown(sx, sy, now += 1.0) == SettingsAction::SaveNow);
    panel.pointerUp(sx, sy);
    // the four cards are a 2x2 grid: Session Record top left, Direct Record top right, Direct Save bottom left,
    // Crash Record bottom right (the controls sit top right in each card)
    double ax = 0, ay = 0, bx = 0, by = 0, cx = 0, cy = 0, dx = 0, dy = 0;
    CHECK(centre(SettingsAction::SessionLogsOn, ax, ay) && centre(SettingsAction::RecordOn, bx, by) &&
          centre(SettingsAction::SaveNow, cx, cy) && centre(SettingsAction::CrashRecorderOn, dx, dy));
    CHECK(ay == by && cy == dy && ay < cy);
    CHECK(ax < bx);
    CHECK(centre(SettingsAction::Quit, nx, ny));  // the footer is still there

    // the page draws every state without trouble, and the state shows
    LogsUiState busy;
    busy.recording = true;
    busy.recordLine = "Recording 3:12";
    busy.recordPath = "saves/2026-10-17_130518_VRChat_record.csv";
    busy.saveLine = "Saved 13:05:09 (600 s)";
    busy.savePath = "saves/2026-10-17_130509_VRChat_save";
    busy.crashRecorderOn = true;
    busy.crashStatus = "Crash log kept (12:55)";
    busy.powerOff = "Normal restart";
    busy.lastCard = {"Last: VRChat \xC2\xB7 1 h 05 min", "fps avg 71.8 \xC2\xB7 12 dropped \xC2\xB7 9.4 W",
                     "Battery 82% to 61% \xC2\xB7 peak CPU 71 \xC2\xB0" "C"};
    busy.revision = 7;
    Config on = cfg;
    on.sessionLogs = true;
    on.crashRecorder = true;
    panel.render(on, service, {}, ProfilesUiState(), busy);
    CHECK(panel.toRgba() != idlePixels);
    // an error on Save is shown in the same line
    LogsUiState failed;
    failed.saveLine = "Direct Save failed: can't write /x";
    panel.render(cfg, service, {}, ProfilesUiState(), failed);
    CHECK(panel.toRgba() != idlePixels);
    // the Japanese page draws too, with its buttons where they were
    Config ja = cfg;
    ja.language = Language::Ja;
    panel.render(ja, service, {}, ProfilesUiState(), busy);
    CHECK(!panel.toRgba().empty());
    CHECK(centre(SettingsAction::SaveNow, sx, sy));
    CHECK(panel.pointerDown(sx, sy, now += 1.0) == SettingsAction::SaveNow);
    panel.pointerUp(sx, sy);

    // leaving the page takes the Logs buttons with it; the pill comes back from the other pages
    panel.render(cfg, service, {}, ProfilesUiState(), idle);
    CHECK(centre(SettingsAction::PagePlacement, px, py));
    CHECK(panel.pointerDown(px, py, now += 1.0) == SettingsAction::None);
    CHECK(panel.page() == SettingsPage::Placement);
    panel.pointerUp(px, py);
    panel.render(cfg, service, {}, ProfilesUiState(), idle);
    for (const SettingsAction a : {SettingsAction::SessionLogsOn, SettingsAction::RecordOn, SettingsAction::SaveNow,
                                   SettingsAction::CrashRecorderOff}) {
        double x, y;
        CHECK(!panel.buttonCenter(a, x, y));
    }
    CHECK(centre(SettingsAction::PageLogs, gx, gy));
    CHECK(panel.pointerDown(gx, gy, now += 1.0) == SettingsAction::None);
    CHECK(panel.page() == SettingsPage::Logs);
    panel.pointerUp(gx, gy);
    // and from the Layout page too
    panel.showPage(SettingsPage::Layout);
    panel.render(cfg, service, {}, ProfilesUiState(), idle);
    CHECK(centre(SettingsAction::PageLogs, gx, gy));
    CHECK(panel.pointerDown(gx, gy, now += 1.0) == SettingsAction::None);
    CHECK(panel.page() == SettingsPage::Logs);
    panel.pointerUp(gx, gy);
}

}  // namespace

int main() {
    testGeometry();
    testRowButtons();
    testColumns();
    testDragWithinColumn();
    testDragBetweenColumns();
    testDragToNewColumn();
    testDragToPaletteRemoves();
    testTapOpensSettings();
    testPointerLeaveCancelsDrag();
    testSyncMidDragCancels();
    testCommitOutcomes();
    testChipAddsOnce();
    testUnofferedChips();
    testChipDrag();
    testLimitsInEditor();
    testSettingsButtons();
    testCompactSwitch();
    testPills();
    testPaletteAddIsCompact();
    testSyncReportsChange();
    testShrinkClampsScroll();
    testChipLabelSizes();
    testHoverPreview();
    testRenderMatchesHitBoxes();
    testPanelLeaveCancelsDrag();
    testLookTiles();
    testProfilesReviewFixes();
    testProfilesPanel();
    testLogsSettingsActions();
    testLogsPage();
    if (failures == 0) std::printf("layout-editor-test: all passed\n");
    return failures == 0 ? 0 : 1;
}
