// The dashboard tab's layout editor.
#include "layout_editor.h"

#include "draw.h"
#include "grid_renderer.h"  // layoutGrid, GridRenderer::history
#include "i18n.h"
#include "theme.h"
#include "widgets.h"  // widgetHeight, widgetTitle, ellipsize

#include <cairo.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>

namespace {

using frame_perf_overlay::WidgetType;

// The Current panel card
constexpr double kCardPadX = 16;
constexpr double kTitleRowH = 62;     // the title row; the columns start below it
constexpr double kColGap = 12;
constexpr double kMaxColW = 480;
constexpr double kColPad = 8;         // inside a column box
constexpr double kColHeadH = 44;      // "Column N" and [Col ×]
constexpr double kRowH = 50;          // a widget's row
constexpr double kRowGap = 6;
constexpr double kBtnH = 44;          // every button: an easy laser target
constexpr double kArrowW = 40;        // [↑] [↓] [×]
constexpr double kBtnGap = 4;
constexpr double kPillW = 72;         // [Compact]
constexpr double kNameMinW = 64;
constexpr double kEmptyH = 64;        // an empty column's hint
constexpr double kAddColumnW = 200;
constexpr double kRemoveColumnW = 64; // [Col ×] (44 in narrow columns)
// A row with everything: name, [Compact], [↑] [↓] [×]; without [Compact]; without the arrows either
constexpr double kRowFullW = 12 + kNameMinW + 6 + kPillW + 6 + 3 * kArrowW + 2 * kBtnGap + 3;
constexpr double kRowArrowsW = 12 + kNameMinW + 6 + 3 * kArrowW + 2 * kBtnGap + 3;
constexpr double kAutoScrollEdge = 40;  // dragging this close to the columns' top / bottom scrolls them
constexpr double kAutoScrollStep = 18;
constexpr double kScrollPxPerUnit = 120;  // VREvent_ScrollSmooth ydelta → px
// The Add card
constexpr double kPalettePadX = 20;
constexpr int kChipColumns = 4;
constexpr double kChipH = 44;
constexpr double kChipGap = 8;
constexpr double kChipRowGap = 6;
constexpr double kGroupTop = 50;      // the first group's top, from the card's top
constexpr double kGroupLabelH = 20;   // a group's heading above its chips
constexpr double kGroupGap = 10;
// The selected widget's settings (in place of the Add card)
constexpr double kSetRowH = 44;
constexpr double kSetRowGap = 10;
constexpr double kSetControlW = 270;
constexpr double kCloseW = 130;
// The hover popover
constexpr double kPopMaxW = 420;  // the widget's width in it (a panel column is 512)
constexpr double kPopPad = 14;
constexpr double kPopTitleH = 34;
constexpr double kPopGap = 14;    // between it and the Add card
constexpr double kPopMargin = 12; // from the tab's edges

/** The Add card's groups, top to bottom: Cards, Redux, Whole panel (Classic). */
const std::vector<std::vector<WidgetType>>& chipGroups() {
    using W = WidgetType;
    static const std::vector<std::vector<WidgetType>> kGroups = {
        {W::Frame, W::Cpu, W::GpuRam, W::Power, W::Battery, W::Temp, W::CpuItems, W::RamItems, W::Network, W::General},
        {W::Overview, W::Memory, W::LinkAudio, W::PowerBattery},
        {W::Classic},
    };
    return kGroups;
}

/**
 * A chip's share of its row (1 = a quarter of the card): the Redux row gives its long "Power & batteries" what the
 * short "Wi-Fi" doesn't need. A full row's shares add up to 4.
 */
double chipWeight(WidgetType type) {
    switch (type) {
        case WidgetType::Memory: return 0.9;
        case WidgetType::LinkAudio: return 0.8;
        case WidgetType::PowerBattery: return 1.3;
        default: return 1.0;
    }
}

/** Palette label of a type. */
std::string chipLabel(WidgetType type, const UiText& text, frame_perf_overlay::WidgetLanguage language) {
    if (type == WidgetType::Network) return text.paletteNetwork;
    frame_perf_overlay::WidgetInstance w;
    w.type = type;
    return frame_perf_overlay::widgetTitle(w, language);
}

/** @return where the widget of this type is, invalid if the layout has none */
frame_perf_overlay::WidgetRef findType(const frame_perf_overlay::Layout& layout, WidgetType type) {
    if (type == WidgetType::None) return {};
    for (size_t c = 0; c < layout.columns.size(); ++c) {
        const auto& widgets = layout.columns[c].widgets;
        for (size_t i = 0; i < widgets.size(); ++i) {
            if (widgets[i].type == type) return {static_cast<int>(c), static_cast<int>(i)};
        }
    }
    return {};
}

/** A column box's height for this many rows. */
double columnHeight(size_t rows) {
    const double body = rows == 0 ? kEmptyH : rows * kRowH + (rows - 1) * kRowGap;
    return kColPad + kColHeadH + 6 + body + kColPad;
}

/** Draws something faded (a disabled button): call begin, draw, then end. */
void beginFaded(cairo_t* cr, bool faded) {
    if (faded) cairo_push_group(cr);
}
void endFaded(cairo_t* cr, bool faded) {
    if (!faded) return;
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, 0.32);
}

/** A dashed rounded outline. */
void dashedRounded(const Pen& pen, double x, double y, double w, double h, double r, Color c, double width) {
    const double dashes[] = {8, 6};
    cairo_set_dash(pen.cr, dashes, 2, 0);
    strokeRounded(pen, x, y, w, h, r, c, width);
    cairo_set_dash(pen.cr, nullptr, 0, 0);
}

/** Splits "First sentence. Second" / 「…。…」 at its first sentence break (the break stays on the first line). */
std::pair<std::string, std::string> splitSentence(const std::string& s) {
    size_t cut = s.find("。");
    if (cut != std::string::npos) return {s.substr(0, cut + 3), s.substr(cut + 3)};
    cut = s.find(". ");
    if (cut != std::string::npos) return {s.substr(0, cut + 1), s.substr(cut + 2)};
    return {s, ""};
}

}  // namespace

LayoutEditor::LayoutEditor(EditorRect layoutCard, EditorRect paletteCard, EditorRect bounds)
    : layoutCard_(layoutCard), paletteCard_(paletteCard), bounds_(bounds) {
    viewport_ = {layoutCard.x + kCardPadX, layoutCard.y + kTitleRowH, layoutCard.w - 2 * kCardPadX,
                 layoutCard.h - kTitleRowH - 14};
    addColumn_ = {layoutCard.x + layoutCard.w - kCardPadX - kAddColumnW, layoutCard.y + 10, kAddColumnW, kBtnH};
    relayout();
}

bool LayoutEditor::sync(const frame_perf_overlay::Layout& layout) {
    if (layout.version == layout_.version && layout.sameWidgets(layout_)) return false;
    const bool versionMoved = layout.version != layout_.version;
    // An empty layout shows one empty column it doesn't have: once there are widgets again, it isn't needed
    if (layout_.columns.empty() && !layout.columns.empty()) extraColumns_ = 0;
    layout_ = layout;
    if (versionMoved) {
        // A press made on another version would apply its indices to the wrong layout: drop it. The layout came from
        // elsewhere (a built-in one, a profile, a file): the empty columns made for the old one go too
        if (press_ != Press::None && press_ != Press::Setting && press_ != Press::Control) cancelPress();
        extraColumns_ = 0;
    }
    selected_ = findType(layout_, selectedType_);
    if (!selected_.valid()) selectedType_ = WidgetType::None;
    relayout();
    return true;
}

void LayoutEditor::relayout() {
    const int real = static_cast<int>(layout_.columns.size());
    const int maxColumns = static_cast<int>(frame_perf_overlay::kMaxColumns);
    extraColumns_ = std::clamp(extraColumns_, real == 0 ? 1 : 0, std::max(real == 0 ? 1 : 0, maxColumns - real));
    const int shown = real + extraColumns_;
    target_ = std::clamp(target_, 0, shown - 1);
    const double colW = std::min(kMaxColW, (viewport_.w - (shown - 1) * kColGap) / shown);
    const double rowW = colW - 2 * kColPad;
    rowArrows_ = rowW >= kRowArrowsW;
    rowPill_ = rowW >= kRowFullW;

    // Measure → clamp → place: a layout that got shorter must not keep a scroll offset only the old height allowed
    contentH_ = 0.0;
    for (int c = 0; c < shown; ++c) {
        const size_t rows = c < real ? layout_.columns[static_cast<size_t>(c)].widgets.size() : 0;
        contentH_ = std::max(contentH_, columnHeight(rows));
    }
    clampScroll();

    lanes_.clear();
    cards_.clear();
    controls_.clear();
    for (int c = 0; c < shown; ++c) {
        const size_t rows = c < real ? layout_.columns[static_cast<size_t>(c)].widgets.size() : 0;
        const EditorRect box {viewport_.x + c * (colW + kColGap), viewport_.y - scrollY_, colW, columnHeight(rows)};
        lanes_.push_back(box);
        const double headY = box.y + kColPad;
        const double removeW = std::clamp(rowW * 0.3, kBtnH, kRemoveColumnW);
        const double removeX = box.x + box.w - kColPad - removeW;
        controls_.push_back({Control::Target, c, {}, {box.x + kColPad, headY, removeX - 6 - (box.x + kColPad), kBtnH}});
        controls_.push_back({Control::RemoveColumn, c, {}, {removeX, headY, removeW, kBtnH}, shown > 1});
        double y = headY + kColHeadH + 6;
        for (size_t k = 0; k < rows; ++k) {
            const frame_perf_overlay::WidgetRef ref {c, static_cast<int>(k)};
            const EditorRect row {box.x + kColPad, y, rowW, kRowH};
            cards_.push_back({ref, row});
            const double by = row.y + (kRowH - kBtnH) / 2;
            double bx = row.x + row.w - 3 - kArrowW;
            controls_.push_back({Control::Remove, c, ref, {bx, by, kArrowW, kBtnH}});
            if (rowArrows_) {
                bx -= kBtnGap + kArrowW;
                controls_.push_back({Control::Down, c, ref, {bx, by, kArrowW, kBtnH}, k + 1 < rows});
                bx -= kBtnGap + kArrowW;
                controls_.push_back({Control::Up, c, ref, {bx, by, kArrowW, kBtnH}, k > 0});
            }
            const WidgetType type = layout_.columns[static_cast<size_t>(c)].widgets[k].type;
            if (rowPill_ && frame_perf_overlay::hasCompactView(type)) {
                controls_.push_back({Control::Compact, c, ref, {bx - 6 - kPillW, by, kPillW, kBtnH}});
            }
            y += kRowH + kRowGap;
        }
    }
    controls_.push_back({Control::AddColumn, -1, {}, addColumn_, shown < maxColumns});

    // The right card: the Add chips, or the selected widget's settings
    chips_.clear();
    groupLabels_.clear();
    settings_.clear();
    const double px = paletteCard_.x + kPalettePadX;
    const double pw = paletteCard_.w - 2 * kPalettePadX;
    const frame_perf_overlay::WidgetInstance* w = frame_perf_overlay::widgetAt(layout_, selected_);
    if (w == nullptr) {
        const double chipW = (pw - (kChipColumns - 1) * kChipGap) / kChipColumns;
        double top = paletteCard_.y + kGroupTop;
        const auto& groups = chipGroups();
        for (size_t g = 0; g < groups.size(); ++g) {
            groupLabels_.push_back({static_cast<int>(g), top + 14});
            const double chipsY = top + kGroupLabelH;
            int i = 0;
            double cx = px;
            for (const WidgetType type : groups[g]) {
                if (!frame_perf_overlay::isOfferedInPalette(type)) continue;
                if (i % kChipColumns == 0) cx = px;
                const double w = chipW * chipWeight(type) + (chipWeight(type) - 1.0) * kChipGap;
                chips_.push_back({type, {cx, chipsY + (i / kChipColumns) * (kChipH + kChipRowGap), w, kChipH}});
                cx += w + kChipGap;
                ++i;
            }
            const int rows = (i + kChipColumns - 1) / kChipColumns;
            top = chipsY + rows * kChipH + (rows - 1) * kChipRowGap + kGroupGap;
        }
        if (hoverChip_ >= static_cast<int>(chips_.size())) hoverChip_ = -1;
        return;
    }
    hoverChip_ = -1;
    settings_.push_back({Setting::Close, {px + pw - kCloseW, paletteCard_.y + 12, kCloseW, kBtnH}});
    const double controlX = px + pw - kSetControlW;
    double row = paletteCard_.y + 70;
    const auto pair = [&](Setting a, Setting b) {
        settings_.push_back({a, {controlX, row, kSetControlW / 2, kSetRowH}});
        settings_.push_back({b, {controlX + kSetControlW / 2, row, kSetControlW / 2, kSetRowH}});
        row += kSetRowH + kSetRowGap;
    };
    if (frame_perf_overlay::hasCompactView(w->type)) pair(Setting::CompactOn, Setting::CompactOff);
    if (frame_perf_overlay::isProcessList(w->type)) {
        // − value +: the value sits between the two buttons
        settings_.push_back({Setting::ItemsFewer, {controlX, row, kSetRowH * 1.5, kSetRowH}});
        settings_.push_back({Setting::ItemsMore, {controlX + kSetControlW - kSetRowH * 1.5, row, kSetRowH * 1.5, kSetRowH}});
        row += kSetRowH + kSetRowGap;
        pair(Setting::SumOn, Setting::SumOff);
        pair(Setting::HideOn, Setting::HideOff);
    }
}

void LayoutEditor::clampScroll() {
    const double maxScroll = std::max(0.0, contentH_ - viewport_.h);
    scrollY_ = std::clamp(scrollY_, 0.0, maxScroll);
}

frame_perf_overlay::WidgetRef LayoutEditor::cardAt(double x, double y) const {
    if (!viewport_.contains(x, y)) return {};
    for (const CardBox& c : cards_) {
        if (c.rect.contains(x, y)) return c.ref;
    }
    return {};
}

int LayoutEditor::chipAt(double x, double y) const {
    for (size_t i = 0; i < chips_.size(); ++i) {
        if (chips_[i].second.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

int LayoutEditor::settingAt(double x, double y) const {
    for (size_t i = 0; i < settings_.size(); ++i) {
        if (settings_[i].second.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

int LayoutEditor::controlAt(double x, double y) const {
    for (size_t i = 0; i < controls_.size(); ++i) {
        const ControlBox& c = controls_[i];
        // The columns' buttons scroll with them: only the visible part is hittable
        if (c.control != Control::AddColumn && !viewport_.contains(x, y)) continue;
        if (c.rect.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

frame_perf_overlay::WidgetType LayoutEditor::hoveredChip() const {
    return hoverChip_ >= 0 && hoverChip_ < static_cast<int>(chips_.size()) ? chips_[static_cast<size_t>(hoverChip_)].first
                                                                          : WidgetType::None;
}

bool LayoutEditor::previewShown() const {
    return press_ == Press::None && hoveredChip() != WidgetType::None && previewCtx_.store != nullptr;
}

std::string LayoutEditor::columnName(const UiText& text, int column) const {
    return fillFormat(text.editorColumnFormat, {std::to_string(column + 1)});
}

void LayoutEditor::cancelPress() {
    press_ = Press::None;
    dragging_ = false;
    dropColumn_ = -1;
    overPalette_ = false;
}

void LayoutEditor::select(frame_perf_overlay::WidgetRef ref) {
    const frame_perf_overlay::WidgetInstance* w = frame_perf_overlay::widgetAt(layout_, ref);
    selected_ = w != nullptr ? ref : frame_perf_overlay::WidgetRef();
    selectedType_ = w != nullptr ? w->type : WidgetType::None;
    relayout();
}

void LayoutEditor::updateDrop(double x, double y) {
    dropColumn_ = -1;
    overPalette_ = press_ == Press::Card && paletteCard_.contains(x, y);
    if (overPalette_) return;
    const int real = static_cast<int>(layout_.columns.size());
    const int shown = shownColumns();
    /** Whether dropping at (layout column, slot) would change the layout: only then is there a marker */
    const auto changes = [&](int column, int slot) {
        frame_perf_overlay::Layout trial = layout_;
        return press_ == Press::Card
                   ? frame_perf_overlay::moveWidget(trial, pressedCard_, column, slot)
                   : frame_perf_overlay::insertWidget(trial, frame_perf_overlay::newInstance(pressedChip_, layout_),
                                                      column, slot);
    };
    // [+ Add column]: a new column on the right
    if (addColumn_.contains(x, y)) {
        if (changes(real, 0)) {
            dropColumn_ = shown;
            dropSlot_ = 0;
        }
        return;
    }
    // Near the top / bottom edge of the columns: scroll a step per pointer move
    if (x >= viewport_.x && x <= viewport_.x + viewport_.w) {
        const double before = scrollY_;
        if (y < viewport_.y + kAutoScrollEdge) scrollY_ -= kAutoScrollStep;
        if (y > viewport_.y + viewport_.h - kAutoScrollEdge) scrollY_ += kAutoScrollStep;
        clampScroll();
        if (scrollY_ != before) relayout();
    }
    if (y < viewport_.y || y > viewport_.y + viewport_.h) return;
    for (size_t i = 0; i < lanes_.size(); ++i) {
        const EditorRect& lane = lanes_[i];
        if (x < lane.x || x > lane.x + lane.w) continue;
        const int column = static_cast<int>(i);
        int slot = 0;
        if (column < real) {
            std::vector<double> centers;
            for (const CardBox& c : cards_) {
                if (c.ref.column == column) centers.push_back(c.rect.y + c.rect.h / 2);
            }
            slot = frame_perf_overlay::dropSlot(centers, y);
        }
        // An empty column made here becomes the layout's next column
        if (changes(column < real ? column : real, slot)) {
            dropColumn_ = column;
            dropSlot_ = slot;
        }
        return;
    }
}

void LayoutEditor::queueCommit(const frame_perf_overlay::Layout& edited, int extraAfter, int targetAfter) {
    commitQueued_ = true;
    commitBase_ = pressVersion_;
    commitLayout_ = edited;
    commitExtra_ = std::max(0, extraAfter);
    commitTarget_ = std::max(0, targetAfter);
}

int LayoutEditor::targetAfterPrune(const frame_perf_overlay::Layout& edited, int column) const {
    const bool pruned = edited.columns.size() < layout_.columns.size();
    return pruned && column < target_ ? target_ - 1 : target_;
}

bool LayoutEditor::takeCommit(uint32_t& baseVersion, frame_perf_overlay::Layout& layout) {
    if (!commitQueued_) return false;
    commitQueued_ = false;
    baseVersion = commitBase_;
    layout = commitLayout_;
    return true;
}

void LayoutEditor::commitResult(CommitOutcome outcome) {
    status_ = static_cast<int>(outcome);
    if (outcome != CommitOutcome::Applied) return;
    // The caller's config.layout is the edited one now: take it, with the empty columns and target it was made for
    layout_ = commitLayout_;
    layout_.version = commitBase_ + 1;
    extraColumns_ = commitExtra_;
    target_ = commitTarget_;
    selected_ = findType(layout_, selectedType_);
    if (!selected_.valid()) selectedType_ = WidgetType::None;
    relayout();
}

void LayoutEditor::applySetting(Setting setting) {
    if (setting == Setting::Close) {
        select({});
        return;
    }
    const frame_perf_overlay::WidgetInstance* w = frame_perf_overlay::widgetAt(layout_, selected_);
    if (w == nullptr) return;
    frame_perf_overlay::Layout edited = layout_;
    frame_perf_overlay::WidgetInstance& e =
        edited.columns[static_cast<size_t>(selected_.column)].widgets[static_cast<size_t>(selected_.index)];
    switch (setting) {
        case Setting::CompactOn: e.compact = true; break;
        case Setting::CompactOff: e.compact = false; break;
        case Setting::ItemsFewer: e.maxItems = std::max<uint32_t>(1, e.maxItems - 1); break;
        case Setting::ItemsMore: e.maxItems = std::min(frame_perf_overlay::kMaxListItems, e.maxItems + 1); break;
        case Setting::SumOn: e.sumSameName = true; break;
        case Setting::SumOff: e.sumSameName = false; break;
        case Setting::HideOn: e.hideSystem = true; break;
        case Setting::HideOff: e.hideSystem = false; break;
        case Setting::Close: break;
    }
    if (e != *w) queueCommit(edited, extraColumns_, target_);
}

void LayoutEditor::applyControl(const ControlBox& control) {
    if (!control.enabled) return;
    const int real = static_cast<int>(layout_.columns.size());
    frame_perf_overlay::Layout edited = layout_;
    const frame_perf_overlay::WidgetRef ref = control.ref;
    switch (control.control) {
        case Control::Target:
            target_ = control.column;
            relayout();
            return;
        case Control::AddColumn:
            ++extraColumns_;
            target_ = shownColumns() - 1;  // the new column is where the next chip goes
            relayout();
            return;
        case Control::RemoveColumn:
            if (control.column >= real) {  // an empty one made here: nothing to save
                --extraColumns_;
                if (target_ > control.column) --target_;
                relayout();
                return;
            }
            edited.columns.erase(edited.columns.begin() + control.column);
            queueCommit(edited, extraColumns_, target_ > control.column ? target_ - 1 : target_);
            return;
        case Control::Compact: {
            frame_perf_overlay::WidgetInstance& e =
                edited.columns[static_cast<size_t>(ref.column)].widgets[static_cast<size_t>(ref.index)];
            e.compact = !e.compact;
            queueCommit(edited, extraColumns_, target_);
            return;
        }
        case Control::Up:
            if (frame_perf_overlay::moveWidget(edited, ref, ref.column, ref.index - 1)) {
                queueCommit(edited, extraColumns_, target_);
            }
            return;
        case Control::Down:  // the slot after the next row (slots count as the column is before the move)
            if (frame_perf_overlay::moveWidget(edited, ref, ref.column, ref.index + 2)) {
                queueCommit(edited, extraColumns_, target_);
            }
            return;
        case Control::Remove:
            if (frame_perf_overlay::removeWidget(edited, ref)) {
                queueCommit(edited, extraColumns_, targetAfterPrune(edited, ref.column));
            }
            return;
    }
}

bool LayoutEditor::pointerMove(double x, double y) {
    pointerX_ = x;
    pointerY_ = y;
    if (press_ == Press::None) {
        // The chip under the pointer: its popover
        const int hover = chipAt(x, y);
        if (hover == hoverChip_) return false;
        hoverChip_ = hover;
        return true;
    }
    if (press_ != Press::Card && press_ != Press::Chip) return false;
    if (!dragging_) {
        if (std::hypot(x - pressX_, y - pressY_) < kDragStartPx) return false;
        if (press_ == Press::Chip && !frame_perf_overlay::canAdd(layout_, pressedChip_)) return false;
        dragging_ = true;
    }
    updateDrop(x, y);
    return true;  // the ghost follows the pointer
}

bool LayoutEditor::pointerDown(double x, double y) {
    if (press_ != Press::None) cancelPress();  // an Up we never got
    pointerX_ = pressX_ = x;
    pointerY_ = pressY_ = y;
    pressVersion_ = layout_.version;
    status_ = -1;
    hoverChip_ = -1;  // the popover goes while something is held
    const int s = settingAt(x, y);
    if (s >= 0) {
        press_ = Press::Setting;
        pressedSetting_ = settings_[static_cast<size_t>(s)].first;
        applySetting(pressedSetting_);  // like the dashboard's buttons: acts on press
        return true;
    }
    const int c = chipAt(x, y);
    if (c >= 0) {
        press_ = Press::Chip;
        pressedChip_ = chips_[static_cast<size_t>(c)].first;
        return true;
    }
    const int k = controlAt(x, y);
    if (k >= 0) {
        press_ = Press::Control;
        pressedControl_ = controls_[static_cast<size_t>(k)];
        applyControl(pressedControl_);
        return true;
    }
    const frame_perf_overlay::WidgetRef card = cardAt(x, y);
    if (card.valid()) {
        press_ = Press::Card;
        pressedCard_ = card;
        return true;
    }
    if (viewport_.contains(x, y)) press_ = Press::Lanes;
    return false;
}

bool LayoutEditor::pointerUp(double x, double y) {
    if (press_ == Press::None) return false;
    pointerX_ = x;
    pointerY_ = y;
    const Press press = press_;
    const bool dragged = dragging_;
    if (dragged) updateDrop(x, y);
    const int column = dropColumn_;
    const int slot = dropSlot_;
    const bool toPalette = overPalette_;
    cancelPress();
    const int real = static_cast<int>(layout_.columns.size());
    const int shown = shownColumns();
    // A drop on an empty column made here fills it (one fewer empty one); on [+ Add column] it makes a new one
    const int layoutColumn = column < real ? column : real;
    const int extraAfter = column >= real && column < shown ? extraColumns_ - 1 : extraColumns_;

    if (press == Press::Card) {
        if (!dragged) {
            // Tap on the name: its settings (again = back to Add)
            select(selected_ == pressedCard_ ? frame_perf_overlay::WidgetRef() : pressedCard_);
            return true;
        }
        frame_perf_overlay::Layout edited = layout_;
        if (toPalette) {
            if (frame_perf_overlay::removeWidget(edited, pressedCard_)) {
                queueCommit(edited, extraColumns_, targetAfterPrune(edited, pressedCard_.column));
            }
            return true;
        }
        if (column < 0 || !frame_perf_overlay::moveWidget(edited, pressedCard_, layoutColumn, slot)) return true;
        queueCommit(edited, extraAfter, targetAfterPrune(edited, pressedCard_.column));
        return true;
    }
    if (press == Press::Chip) {
        if (!frame_perf_overlay::canAdd(layout_, pressedChip_)) return true;  // already there (a ✓ chip)
        frame_perf_overlay::Layout edited = layout_;
        const frame_perf_overlay::WidgetInstance widget = frame_perf_overlay::newInstance(pressedChip_, layout_);
        if (dragged) {
            if (column >= 0 && frame_perf_overlay::insertWidget(edited, widget, layoutColumn, slot)) {
                queueCommit(edited, extraAfter, target_);
            }
            return true;
        }
        // Tap: the bottom of the target column (an empty one made here becomes the layout's next column)
        const int t = std::min(target_, shown - 1);
        if (t < real) {
            if (frame_perf_overlay::insertWidget(edited, widget, t, INT_MAX)) queueCommit(edited, extraColumns_, t);
        } else if (frame_perf_overlay::insertWidget(edited, widget, real, 0)) {
            queueCommit(edited, extraColumns_ - 1, real);
        }
        return true;
    }
    if (press == Press::Lanes && !dragged && selected_.valid()) select({});  // tap on empty space: back to Add
    return true;
}

bool LayoutEditor::pointerLeave() {
    const bool changed = press_ != Press::None || hoverChip_ >= 0;
    hoverChip_ = -1;
    cancelPress();
    return changed;
}

bool LayoutEditor::scroll(double dy) {
    if (!viewport_.contains(pointerX_, pointerY_) && press_ == Press::None) return false;
    const double before = scrollY_;
    scrollY_ -= dy * kScrollPxPerUnit;
    clampScroll();
    if (scrollY_ == before) return false;
    relayout();
    if (dragging_) updateDrop(pointerX_, pointerY_);
    return true;
}

// ---- Drawing ----

void LayoutEditor::render(const Pen& pen, const UiText& text) const {
    if (selected_.valid()) {
        drawSettings(pen, text);
    } else {
        drawPalette(pen, text);
    }
    drawColumns(pen, text);
    drawPreview(pen, text);
    drawGhost(pen, text);  // last: the dragged row can go over the right card
}

void LayoutEditor::drawColumns(const Pen& pen, const UiText& text) const {
    cairo_t* cr = pen.cr;
    const EditorRect& card = layoutCard_;
    drawCard(pen, card.x, card.y, card.w, card.h, 20, kCard, kCard, 0);
    const double titleX = card.x + 20;
    const double titleW = pen.text(titleX, card.y + 40, text.editorTitle, 22, kText, true);
    // The status of the last edit, else the hint
    std::string line = text.editorHint;
    Color color = kTextMuted;
    bool bold = false;
    if (status_ == static_cast<int>(CommitOutcome::Applied)) {
        line = text.layoutSaved;
        color = kSuccess;
        bold = true;
    } else if (status_ == static_cast<int>(CommitOutcome::Stale)) {
        line = text.layoutStale;
        color = kWarn;
        bold = true;
    } else if (status_ == static_cast<int>(CommitOutcome::Failed)) {
        line = text.layoutSaveFailed;
        color = kDanger;
        bold = true;
    }
    const double lineX = titleX + titleW + 14;
    const double lineSize = fitSize(pen, line, 15, 11, addColumn_.x - 14 - lineX, bold);
    pen.text(lineX, card.y + 39, line, lineSize, color, bold);

    // [+ Add column]: dashed; while a widget is dragged it's a drop target for a new column
    const int real = static_cast<int>(layout_.columns.size());
    const int shown = shownColumns();
    const bool canAddColumn = shown < static_cast<int>(frame_perf_overlay::kMaxColumns);
    {
        const EditorRect& r = addColumn_;
        const bool dropping = dragging_ && canAddColumn;
        const bool onIt = dragging_ && dropColumn_ == shown;
        const bool pressed = press_ == Press::Control && pressedControl_.control == Control::AddColumn;
        beginFaded(cr, !canAddColumn);
        if (onIt || pressed) {
            pen.color(onIt ? kAccent : kControlHover);
            pen.roundedRect(r.x, r.y, r.w, r.h, 12);
            cairo_fill(cr);
        } else {
            dashedRounded(pen, r.x + 1, r.y + 1, r.w - 2, r.h - 2, 12, dropping ? kAccent : kBorder, 2);
        }
        const std::string label = dropping ? text.editorDropNewColumn : text.editorAddColumn;
        const double size = fitSize(pen, label, 17, 11, r.w - 20, onIt);
        textCentered(pen, r.x + r.w / 2, centerBaseline(r.y, r.h, size), label, size,
                     onIt ? kOnAccent : (dropping ? kAccentText : kText), onIt);
        endFaded(cr, !canAddColumn);
    }

    cairo_save(cr);
    cairo_rectangle(cr, viewport_.x, viewport_.y, viewport_.w, viewport_.h);
    cairo_clip(cr);
    const auto pressedOn = [&](Control kind, int column, frame_perf_overlay::WidgetRef ref) {
        return press_ == Press::Control && pressedControl_.control == kind && pressedControl_.column == column &&
               pressedControl_.ref == ref;
    };
    for (size_t i = 0; i < lanes_.size(); ++i) {
        const int column = static_cast<int>(i);
        const EditorRect& box = lanes_[i];
        const bool isTarget = column == target_;
        const bool dropHere = dragging_ && dropColumn_ == column;
        pen.color(kBg);
        pen.roundedRect(box.x, box.y, box.w, box.h, 14);
        cairo_fill(cr);
        if (isTarget || dropHere) strokeRounded(pen, box.x + 1, box.y + 1, box.w - 2, box.h - 2, 14, kAccent, 2);
        // The header: "Column N  ← adding here" and [Col ×]
        for (const ControlBox& c : controls_) {
            if (c.column != column) continue;
            const EditorRect& r = c.rect;
            if (c.control == Control::Target) {
                if (pressedOn(Control::Target, column, {})) {
                    pen.color(kControlHover);
                    pen.roundedRect(r.x, r.y, r.w, r.h, 10);
                    cairo_fill(cr);
                }
                // "Column 3", or just "3" in a narrow column
                std::string name = columnName(text, column);
                double size = fitSize(pen, name, 17, 12, r.w - 14, true);
                if (pen.measure(name, size, true) > r.w - 14) {
                    name = std::to_string(column + 1);
                    size = 17;
                }
                const double nameW = pen.text(r.x + 8, centerBaseline(r.y, r.h, size), name, size,
                                              isTarget ? kAccent : kText, true);
                if (isTarget) {
                    const double room = r.w - 8 - nameW - 12 - 6;
                    const double tsize = fitSize(pen, text.editorAddTarget, 15, 11, room, true);
                    if (pen.measure(text.editorAddTarget, tsize, true) <= room) {
                        pen.text(r.x + 8 + nameW + 12, centerBaseline(r.y, r.h, tsize), text.editorAddTarget, tsize,
                                 kAccentText, true);
                    }
                }
            } else if (c.control == Control::RemoveColumn) {
                beginFaded(cr, !c.enabled);
                pen.color(pressedOn(Control::RemoveColumn, column, {}) ? kControlHover : kBg);
                pen.roundedRect(r.x, r.y, r.w, r.h, 12);
                cairo_fill(cr);
                strokeRounded(pen, r.x + 0.75, r.y + 0.75, r.w - 1.5, r.h - 1.5, 12, kBorder, 1.5);
                const double size = fitSize(pen, text.editorRemoveColumn, 15, 10, r.w - 6, false);
                textCentered(pen, r.x + r.w / 2, centerBaseline(r.y, r.h, size), text.editorRemoveColumn, size, kText,
                             false);
                endFaded(cr, !c.enabled);
            }
        }
        if (column >= real || layout_.columns[i].widgets.empty()) {
            // Empty: a dashed hint where the rows would be
            const EditorRect hint {box.x + kColPad, box.y + kColPad + kColHeadH + 6, box.w - 2 * kColPad, kEmptyH};
            dashedRounded(pen, hint.x + 1, hint.y + 1, hint.w - 2, hint.h - 2, 12, dropHere ? kAccent : kControlHover, 2);
            const auto [first, second] = splitSentence(text.editorEmptyColumn);
            const double maxW = hint.w - 16;
            const double size = std::min(fitSize(pen, first, 15, 10, maxW, false),
                                         second.empty() ? 15.0 : fitSize(pen, second, 15, 10, maxW, false));
            if (second.empty()) {
                textCentered(pen, hint.x + hint.w / 2, centerBaseline(hint.y, hint.h, size), first, size, kTextMuted,
                             false);
            } else {
                textCentered(pen, hint.x + hint.w / 2, hint.y + hint.h / 2 - 4, first, size, kTextMuted, false);
                textCentered(pen, hint.x + hint.w / 2, hint.y + hint.h / 2 + size + 2, second, size, kTextMuted, false);
            }
        }
    }
    // The rows
    for (const CardBox& c : cards_) {
        const frame_perf_overlay::WidgetInstance* w = frame_perf_overlay::widgetAt(layout_, c.ref);
        if (w == nullptr) continue;
        const bool lifted = dragging_ && press_ == Press::Card && c.ref == pressedCard_;
        const bool selected = c.ref == selected_;
        const bool held = press_ == Press::Card && !dragging_ && c.ref == pressedCard_;
        beginFaded(cr, lifted);
        pen.color(held ? kControlHover : kControl);
        pen.roundedRect(c.rect.x, c.rect.y, c.rect.w, c.rect.h, 12);
        cairo_fill(cr);
        if (selected) strokeRounded(pen, c.rect.x + 1, c.rect.y + 1, c.rect.w - 2, c.rect.h - 2, 12, kAccent, 2.5);
        // Its buttons, and the name in what's left of them
        double nameRight = c.rect.x + c.rect.w - 6;
        for (const ControlBox& b : controls_) {
            if (b.ref != c.ref) continue;
            const EditorRect& r = b.rect;
            nameRight = std::min(nameRight, r.x - 6);
            const bool pressed = pressedOn(b.control, b.column, b.ref);
            if (b.control == Control::Compact) {
                const bool on = w->compact;
                pen.color(on ? (pressed ? kAccentPressed : kAccent) : (pressed ? kControlHover : kControl));
                pen.roundedRect(r.x, r.y, r.w, r.h, r.h / 2);
                cairo_fill(cr);
                if (!on) strokeRounded(pen, r.x + 0.75, r.y + 0.75, r.w - 1.5, r.h - 1.5, r.h / 2, kBorder, 1.5);
                const double size = fitSize(pen, text.editorCompact, 14, 10, r.w - 12, true);
                textCentered(pen, r.x + r.w / 2, centerBaseline(r.y, r.h, size), text.editorCompact, size,
                             on ? kOnAccent : kTextMuted, true);
                continue;
            }
            beginFaded(cr, !b.enabled);
            const bool danger = b.control == Control::Remove;
            const Color fill = danger ? blendColor(kDanger, kBg, pressed ? 0.32 : 0.16) : (pressed ? kBorder : kControlHover);
            pen.color(fill);
            pen.roundedRect(r.x, r.y, r.w, r.h, 12);
            cairo_fill(cr);
            const char* glyph = b.control == Control::Up ? "↑" : (b.control == Control::Down ? "↓" : "×");
            const double size = danger ? 24 : 19;
            textCentered(pen, r.x + r.w / 2, centerBaseline(r.y, r.h, size), glyph, size, danger ? kDanger : kText,
                         !danger);
            endFaded(cr, !b.enabled);
        }
        const std::string title = frame_perf_overlay::widgetTitle(*w, language_);
        const double nameW = nameRight - (c.rect.x + 14);
        const double size = fitSize(pen, title, 18, 13, nameW, false);
        pen.text(c.rect.x + 14, centerBaseline(c.rect.y, c.rect.h, size),
                 frame_perf_overlay::ellipsize(pen, title, size, nameW, false), size, kText, false);
        endFaded(cr, lifted);
    }
    // Drop marker (an empty column shows it by its outline)
    if (dragging_ && dropColumn_ >= 0 && dropColumn_ < real) {
        const EditorRect& lane = lanes_[static_cast<size_t>(dropColumn_)];
        double y = lane.y + kColPad + kColHeadH + 3;
        int k = 0;
        for (const CardBox& c : cards_) {
            if (c.ref.column != dropColumn_) continue;
            if (k == dropSlot_) {
                y = c.rect.y - kRowGap / 2;
                break;
            }
            y = c.rect.y + c.rect.h + kRowGap / 2;
            ++k;
        }
        pen.color(kAccent);
        pen.roundedRect(lane.x + 6, y - 3, lane.w - 12, 6, 3);
        cairo_fill(cr);
        drawDisc(cr, lane.x + 8, y, 7, kAccent);
        drawDisc(cr, lane.x + lane.w - 8, y, 7, kAccent);
    }
    // Scroll bar
    if (contentH_ > viewport_.h) {
        const double trackX = viewport_.x + viewport_.w - 6;
        const double thumbH = std::max(40.0, viewport_.h * viewport_.h / contentH_);
        const double thumbY = viewport_.y + (viewport_.h - thumbH) * scrollY_ / (contentH_ - viewport_.h);
        pen.color(kBorder, 0.8);
        pen.roundedRect(trackX, thumbY, 5, thumbH, 2.5);
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

void LayoutEditor::drawPalette(const Pen& pen, const UiText& text) const {
    cairo_t* cr = pen.cr;
    const EditorRect& card = paletteCard_;
    drawCard(pen, card.x, card.y, card.w, card.h, 20, kCard, overPalette_ ? kDanger : kCard, overPalette_ ? 3 : 0);
    const double x = card.x + kPalettePadX;
    const double titleW = pen.text(x, card.y + 40, overPalette_ ? text.editorDropToRemove : text.paletteTitle, 22,
                                   overPalette_ ? kDanger : kText, true);
    if (!overPalette_) {
        const std::string hint = fillFormat(text.paletteHintFormat, {columnName(text, target_)});
        const double hx = x + titleW + 14;
        const double size = fitSize(pen, hint, 15, 11, card.x + card.w - kPalettePadX - hx, false);
        pen.text(hx, card.y + 39, hint, size, kTextMuted);
    }
    const char* groupNames[3] = {text.paletteGroupCards, text.paletteGroupRedux, text.paletteGroupWhole};
    for (const auto& [group, baseline] : groupLabels_) {
        pen.text(x, baseline, groupNames[group], 14, kTextMuted, true);
    }
    for (size_t i = 0; i < chips_.size(); ++i) {
        const auto& [type, r] = chips_[i];
        const bool present = !frame_perf_overlay::canAdd(layout_, type) && frame_perf_overlay::countType(layout_, type) > 0;
        const bool pressed = press_ == Press::Chip && pressedChip_ == type;
        const bool hovered = static_cast<int>(i) == hoverChip_;
        pen.color(pressed || hovered ? kControlHover : kControl);
        pen.roundedRect(r.x, r.y, r.w, r.h, r.h / 2);
        cairo_fill(cr);
        if (!present) {
            strokeRounded(pen, r.x + 0.75, r.y + 0.75, r.w - 1.5, r.h - 1.5, r.h / 2,
                          pressed || hovered ? kAccent : kBorder, 1.5);
        }
        // "+ Frame" to add; "✓ Frame" (muted) when it's on the panel already
        const std::string label = chipLabel(type, text, language_);
        const std::string shown = present ? label : "＋ " + label;
        const double checkW = present ? 18 : 0;
        const double size = fitSize(pen, shown, 16, 11, r.w - 16 - checkW, false);
        const double tw = pen.measure(shown, size, false) + checkW;
        const double tx = r.x + (r.w - tw) / 2;
        if (present) drawCheck(cr, tx + 6, r.y + r.h / 2, 12, kTextMuted);
        pen.text(tx + checkW, centerBaseline(r.y, r.h, size), shown, size, present ? kTextMuted : kText, false);
    }
}

void LayoutEditor::drawSettings(const Pen& pen, const UiText& text) const {
    cairo_t* cr = pen.cr;
    const EditorRect& card = paletteCard_;
    drawCard(pen, card.x, card.y, card.w, card.h, 20, kCard, overPalette_ ? kDanger : kCard, overPalette_ ? 3 : 0);
    const double sx = card.x + kPalettePadX;
    const double sw = card.w - 2 * kPalettePadX;
    const frame_perf_overlay::WidgetInstance* w = frame_perf_overlay::widgetAt(layout_, selected_);
    if (w == nullptr) return;
    const auto button = [&](Setting s, const std::string& label, double size) {
        for (const auto& [id, r] : settings_) {
            if (id != s) continue;
            const bool pressed = press_ == Press::Setting && pressedSetting_ == s;
            pen.color(pressed ? kControlHover : kControl);
            pen.roundedRect(r.x, r.y, r.w, r.h, 12);
            cairo_fill(cr);
            strokeRounded(pen, r.x + 0.75, r.y + 0.75, r.w - 1.5, r.h - 1.5, 12, kBorder, 1.5);
            const double fs = fitSize(pen, label, size, 12, r.w - 16, true);
            textCentered(pen, r.x + r.w / 2, centerBaseline(r.y, r.h, fs), label, fs, kText, true);
        }
    };
    // Two-way settings are the dashboard's segmented pill, the halves being the two buttons
    const auto pill = [&](Setting a, Setting b, bool aSelected) {
        const EditorRect* ra = nullptr;
        const EditorRect* rb = nullptr;
        for (const auto& [id, r] : settings_) {
            if (id == a) ra = &r;
            if (id == b) rb = &r;
        }
        if (ra == nullptr || rb == nullptr) return;
        const auto part = [&](Setting s, const std::string& label) {
            return PillPart {label, press_ == Press::Setting && pressedSetting_ == s, false};
        };
        drawSegmentedPill(pen, ra->x, ra->y, rb->x + rb->w - ra->x, ra->h, {part(a, text.on), part(b, text.off)},
                          aSelected ? 0 : 1, true, 20);
    };
    if (overPalette_) {
        pen.text(sx, card.y + 40, text.editorDropToRemove, 22, kDanger, true);
    } else {
        const std::string title = frame_perf_overlay::widgetTitle(*w, language_);
        pen.text(sx, card.y + 40, title, fitSize(pen, title, 22, 14, sw - kCloseW - 16, true), kText, true);
    }
    button(Setting::Close, text.settingsClose, 18);
    double row = card.y + 70;
    const auto label = [&](const char* s) {
        pen.text(sx, centerBaseline(row, kSetRowH, 18), s, fitSize(pen, s, 18, 12, sw - kSetControlW - 12, false),
                 kTextMuted);
    };
    bool any = false;
    if (frame_perf_overlay::hasCompactView(w->type)) {
        label(text.rowCompact);
        pill(Setting::CompactOn, Setting::CompactOff, w->compact);
        row += kSetRowH + kSetRowGap;
        any = true;
    }
    if (frame_perf_overlay::isProcessList(w->type)) {
        label(text.rowItems);
        button(Setting::ItemsFewer, "−", 24);
        button(Setting::ItemsMore, "+", 24);
        textCentered(pen, sx + sw - kSetControlW / 2, centerBaseline(row, kSetRowH, 20), std::to_string(w->maxItems), 20,
                     kText, true);
        row += kSetRowH + kSetRowGap;
        label(text.rowSumSameName);
        pill(Setting::SumOn, Setting::SumOff, w->sumSameName);
        row += kSetRowH + kSetRowGap;
        label(text.rowHideSystem);
        pill(Setting::HideOn, Setting::HideOff, w->hideSystem);
        row += kSetRowH + kSetRowGap;
        any = true;
    }
    if (!any) {
        pen.text(sx, centerBaseline(row, kSetRowH, 18), text.noSettings,
                 fitSize(pen, text.noSettings, 18, 12, sw, false), kTextMuted);
    }
}

namespace {

/** The popover's layout for one widget: where it goes and how much the one-widget panel is scaled. */
struct PreviewBox {
    EditorRect box;
    double scale = 1.0;
    double contentX = 0, contentY = 0;  ///< the panel's top left
    frame_perf_overlay::GridGeometry grid;
    frame_perf_overlay::WidgetInstance widget;
};

/**
 * @param layout the live layout (a widget on it keeps its settings in the preview)
 * @param type the hovered chip
 * @param chip the chip's box
 * @param palette the Add card (the popover sits left of it)
 * @param bounds the tab
 * @param ctx the values (its row counts decide some heights)
 */
PreviewBox previewBox(const frame_perf_overlay::Layout& layout, WidgetType type, const EditorRect& chip,
                      const EditorRect& palette, const EditorRect& bounds, const frame_perf_overlay::WidgetContext& ctx) {
    PreviewBox p;
    const frame_perf_overlay::WidgetRef at = findType(layout, type);
    p.widget = at.valid() ? *frame_perf_overlay::widgetAt(layout, at) : frame_perf_overlay::newInstance(type, layout);
    frame_perf_overlay::Layout one;
    one.columns.push_back({{p.widget}});
    p.grid = frame_perf_overlay::layoutGrid(one, &ctx);
    if (p.grid.slots.empty() || p.grid.width <= 0 || p.grid.height <= 0) return p;
    const double maxH = bounds.h - 2 * kPopMargin - kPopTitleH - 2 * kPopPad;
    p.scale = std::min(kPopMaxW / p.grid.width, maxH / p.grid.height);
    const double w = p.grid.width * p.scale + 2 * kPopPad;
    const double h = p.grid.height * p.scale + kPopTitleH + 2 * kPopPad;
    const double x = palette.x - kPopGap - w;
    const double y = std::clamp(chip.y + chip.h / 2 - h / 2, bounds.y + kPopMargin, bounds.y + bounds.h - kPopMargin - h);
    p.box = {x, y, w, h};
    p.contentX = x + kPopPad;
    p.contentY = y + kPopPad + kPopTitleH;
    return p;
}

}  // namespace

EditorRect LayoutEditor::previewRect() const {
    if (!previewShown()) return {};
    return previewBox(layout_, hoveredChip(), chips_[static_cast<size_t>(hoverChip_)].second, paletteCard_, bounds_,
                      previewCtx_)
        .box;
}

void LayoutEditor::drawPreview(const Pen& pen, const UiText& text) const {
    if (!previewShown()) return;
    cairo_t* cr = pen.cr;
    const WidgetType type = hoveredChip();
    const PreviewBox p =
        previewBox(layout_, type, chips_[static_cast<size_t>(hoverChip_)].second, paletteCard_, bounds_, previewCtx_);
    if (p.box.w <= 0) return;
    const EditorRect& b = p.box;
    // A soft shadow, then the card with the accent border
    for (int i = 4; i >= 1; --i) {
        pen.color(hexColor(0x000000), 0.10);
        pen.roundedRect(b.x - i * 2 + 4, b.y - i * 2 + 8, b.w + i * 4, b.h + i * 4, 18 + i * 2);
        cairo_fill(cr);
    }
    pen.color(kCard);
    pen.roundedRect(b.x, b.y, b.w, b.h, 18);
    cairo_fill(cr);
    strokeRounded(pen, b.x + 1, b.y + 1, b.w - 2, b.h - 2, 18, kAccent, 2);
    const std::string title = fillFormat(text.previewFormat, {chipLabel(type, text, language_)});
    pen.text(b.x + kPopPad + 4, b.y + kPopPad + 20, title, fitSize(pen, title, 17, 12, b.w - 2 * kPopPad - 8, true),
             kText, true);

    // The widget alone, as the panel draws it: background, static layer, values
    const frame_perf_overlay::WidgetSlot& slot = p.grid.slots.front();
    frame_perf_overlay::WidgetHistory own;
    const frame_perf_overlay::WidgetHistory* history = previewPanel_ != nullptr ? previewPanel_->history(type) : nullptr;
    if (history == nullptr) {  // not on the panel: one sample of what the store has
        frame_perf_overlay::pushWidgetHistory(p.widget, previewCtx_, own);
        history = &own;
    }
    cairo_save(cr);
    cairo_translate(cr, p.contentX, p.contentY);
    cairo_scale(cr, p.scale, p.scale);
    cairo_rectangle(cr, 0, 0, p.grid.width, p.grid.height);
    cairo_clip(cr);
    pen.color(kBg);
    pen.roundedRect(0, 0, p.grid.width, p.grid.height, 16);
    cairo_fill(cr);
    frame_perf_overlay::drawWidgetStatic(pen, slot.x, slot.y, slot.widget, language_, slot.h);
    frame_perf_overlay::drawWidgetDynamic(pen, slot.x, slot.y, slot.widget, previewCtx_, *history);
    cairo_restore(cr);
}

void LayoutEditor::drawGhost(const Pen& pen, const UiText& text) const {
    if (!dragging_) return;
    cairo_t* cr = pen.cr;
    std::string title;
    double w = 260;
    if (press_ == Press::Card) {
        for (const CardBox& c : cards_) {
            if (c.ref == pressedCard_) w = c.rect.w;
        }
        if (const frame_perf_overlay::WidgetInstance* lifted = frame_perf_overlay::widgetAt(layout_, pressedCard_)) {
            title = frame_perf_overlay::widgetTitle(*lifted, language_);
        }
    } else {
        title = chipLabel(pressedChip_, text, language_);
    }
    const double h = kRowH;
    const double gx = pointerX_ - w / 2;
    const double gy = pointerY_ - 20;
    pen.color(kControlHover, 0.92);
    pen.roundedRect(gx, gy, w, h, 12);
    cairo_fill(cr);
    strokeRounded(pen, gx, gy, w, h, 12, overPalette_ ? kDanger : kAccent, 3);
    const double size = fitSize(pen, title, 18, 13, w - 28, true);
    pen.text(gx + 14, centerBaseline(gy, h, size), title, size, kText, true);
}
