#pragma once
// im-touch widget kit (docs/im-touch-ui-plan.md, Phase 1) - the five
// primitives the mockup is built from, so shell screens stay declarative.
// All sizes scale with uiScale(); every hit target is >= 44pt. Render inside
// a touchui::Scope (TouchTheme.h) for the intended look.

#include <imgui.h>
#include <cstddef>   // size_t

namespace materializr {
namespace touchui {

// Vertical rail entry: icon over a small label, accent-filled rounded rect
// when active. Fills the current content width (or `width` when > 0 - used
// by the lite shell's horizontal tool bar). `solid` gives the inactive state
// a panel-coloured fill too, so the button reads as solid standing alone on
// the viewport (not just when hovered/active) without a separate backing
// window. `hasMenu` marks a button that opens a menu of variants (a group
// flyout, or a tool with options on a second press) with a small corner
// wedge, so the menu is not hidden behind an unmarked button. Returns true on
// press.
//
// A button with a menu has a second target: the corner wedge and a fingertip's
// margin round it. `menuZonePressed`, when given, is set true on a press that
// started there, so the caller can open the menu on the FIRST tap instead of
// waiting for a second one.
bool railButton(const char* id, const char* icon, const char* label, bool active,
                float width = 0.0f, bool solid = false, bool hasMenu = false,
                bool* menuZonePressed = nullptr);
// Did the press now ending start in the bottom-right `zone` px of the item?
bool menuZoneHit(const ImVec2& itemMin, const ImVec2& itemMax, float zone);

// The corner wedge itself, for buttons drawn by other code (the classic
// toolbar's text buttons). `max` is the button's bottom-right corner; `size`
// the icon size the wedge scales with.
void drawMenuMark(ImDrawList* dl, const ImVec2& max, float size, ImU32 col);
// Draw a catalogue icon (an MZ_ICON_* glyph OR one of the hand-drawn sentinel
// icons - chamfer, primitive, thread, pattern...) centred on `center` at
// `size` px. Lets classic's text buttons carry the same icons as the rails.
void drawIcon(ImDrawList* dl, const ImVec2& center, float size, const char* icon, ImU32 col);

// Floating action button: filled accent circle with a centered icon
// (im-touch-lite's "+ create"). Returns true on press.
bool fab(const char* id, const char* icon, float diameter = 0.0f);

// Rounded pill with an icon and optional label (top-bar actions). Returns
// true on press. `accent` fills it with the accent color (primary action).
bool pillButton(const char* id, const char* icon, const char* label = nullptr,
                bool accent = false);
// A compact TWO-ROW toggle: a small dim caption stacked over a bold value
// (e.g. "Inference" / "Full"). Cycles/acts on click like a pill, but stays
// narrow because the two short rows sit vertically instead of side by side.
// Width = widest of the two rows + padding. Returns true when clicked.
bool twoRowButton(const char* id, const char* caption, const char* value,
                  bool accent = false);
float twoRowButtonWidth(const char* caption, const char* value);

// Exact width pillButton(icon, label) will occupy - for right-aligned layout
// math (the top bar). Shares the sizing code so the two can't drift.
float pillButtonWidth(const char* icon, const char* label = nullptr);

// Square icon-only button (undo/redo/⋯). Side defaults to frame height.
bool iconButton(const char* id, const char* icon, float side = 0.0f);

// Segmented control (the Items | History switcher). Returns the active index
// (== `active` when untouched).
int segmented(const char* id, const char* const items[], int count, int active);

// Small-caps grey group header ("BODIES") with breathing room above.
void sectionHeader(const char* text);

// Fusion-style history timeline box (im-touch-lite bottom strip): a rounded
// square holding the step's op icon. `current` fills it with the accent (the
// history marker sits on this step); `editing` outlines it (its properties
// popup is open); `dim` greys the icon (undone / disabled steps); `iconCol`
// overrides the icon colour when non-zero (frozen amber, failed red).
// Returns true on press.
// A non-empty `label` widens the box into a pill (icon + name to its right)
// so a strip of steps reads as words, not a wall of identical glyphs.
// A non-zero `outline` rings the box in that colour (a step linked to the
// current selection).
bool timelineBox(const char* id, const char* icon, bool current, bool editing,
                 bool dim, ImU32 iconCol = 0, float side = 0.0f,
                 const char* label = nullptr, ImU32 outline = 0);

// Calculator-style value readout for the number pad: large right-aligned
// text in a framed well. `dim` styles placeholder/default values. `width`
// should match the pad below it (numberPadWidth) so they read as one unit.
void valueReadout(const char* id, const char* text, bool dim, float width);
// Total width of a numberPad with the given key width (3 keys + 2 gaps).
float numberPadWidth(float keyW = 0.0f);

// In-app numeric keypad (7 8 9 / 4 5 6 / 1 2 3 / . 0 ⌫) editing `buf` in
// place. Exists because the NATIVE mobile keyboard is a dead end for the
// im-touch dimension fields - raising iOS's keyboard from the SDL loop
// starved/froze the app, and a CAD dimension only ever needs digits and a
// dot anyway. Pure ImGui buttons: no SDL_StartTextInput, no IME, no focus.
// `allowSign` adds a full-width ± key (push/pull's negative = cut).
// Returns true when a key changed the buffer this frame.
//
// Keys are WIDER THAN TALL by default. A square grid is the phone-dialler
// shape, but this pad lives in a side panel: height is the scarce axis and
// width is the one going spare, so the keys spend the width they have.
bool numberPad(const char* id, char* buf, size_t bufSize, float keyW = 0.0f,
               float keyH = 0.0f, bool allowSign = false);

// One-line numeric AMOUNT field for the im-touch layout: label + the value
// in a tappable well; tapping opens a number-pad popup (big readout, keys,
// ✗/✓). ✓ (with a valid entry) writes back into *v and returns true.
// Callers keep their InputText path for the other layouts and call this
// only when im-touch hosts the panel. minV<maxV clamps the committed value.
// The pad popup is PINNED: below the field's own well by default, or at
// `padPos` (screen coords) when given - multi-field dialogs (rectangle
// W/H) pass one shared anchor so the pad never jumps between fields.
bool amountField(const char* id, const char* label, double* v,
                 const char* suffix = "mm", int decimals = 1,
                 bool allowSign = false, double minV = 0.0, double maxV = 0.0,
                 const ImVec2* padPos = nullptr);

// Touch numeric entry: a tappable well showing the current value, which
// UNFOLDS the pad inline beneath itself. Returns true when the pad commits.
//
// Fourth attempt, and each earlier one ruled something out:
//
//  1. A full self-designed keyboard - clunky once it had to cover digits AND
//     symbols AND letters, and it appeared whenever a dialog opened rather
//     than when a field was focused. Hence digits only (letters keep the
//     native keyboard, see inputNumber), and it unfolds only on a tap.
//  2. The native keyboard (aab4bfb) - fixed a field-width bug but left
//     tablets at the mercy of whatever the OS shows: a half-screen slab on
//     stock Android, and on iOS one that froze the app when raised from the
//     SDL loop.
//  3. A pad in an ImGui popup - the popup had to be positioned by hand, which
//     meant computing its height to keep it on screen (it was clipped off the
//     bottom when that estimate ran low), flipping it above the field so it
//     didn't cover the value being edited, and it could not be moved. On
//     im-touch it also nested a popup inside the step-props popup.
//
// Unfolding in place deletes that entire category: no position to compute, no
// clipping, nothing to cover the field, and the host panel scrolls it into
// view like any other content. Only one field is unfolded at a time.
//
// The pad carries digits, decimal and backspace, plus sign, Enter (commit) and
// ✗ (collapse, leaving the value untouched).
// `opened`, when non-null, is set true on the frame the pad UNFOLDS. Some
// callers must snapshot state at the moment editing begins rather than when it
// commits - the sketch constraint fields take a copy of the whole sketch there
// to serve as the undo "before". That was ImGui::IsItemActivated() on the
// InputText they used to be; this is the equivalent.
// `hint`, when non-null, marks a field whose EMPTY state is meaningful (the
// im-touch circle bubble: no typed value = keep the dragged diameter). While
// *v <= 0 the collapsed well shows the hint dimmed instead of "0", and the
// pad unfolds with an EMPTY entry - Enter with nothing typed commits nothing
// and just folds, preserving the "keep the drag" contract.
// A number typed but not entered counts too when the user goes on: a tap on
// another field, or on a confirm button wrapped in confirmTap() below. The well
// shows it all along, so using the old value there was silent and wrong.
// `wellW`, when > 0, sizes the collapsed well instead of the full row - for a
// field that shares its line with a unit suffix (the pad still unfolds at the
// panel's width beneath it).
bool numberField(const char* id, const char* label, double* v,
                 const char* fmt = "%g", bool* opened = nullptr,
                 const char* hint = nullptr, float wellW = 0.0f);
// For a button that USES the numbers beside it (Apply, Confirm, Create, Finish):
//     if (touchui::confirmTap(ImGui::Button(tr("Apply")))) ...
// Pass it the button's result right after the button. With a number typed but
// not entered in the open pad, the field takes it first and the tap comes
// through two frames later, when the panel has acted on the new value.
// Otherwise the result is passed on as it is. Not for Cancel or Close.
bool confirmTap(bool pressed);
// True while the open pad holds a number that was typed but not entered. For a
// confirm button that is greyed out until there is a value: it has to be
// tappable then, or the typed number has no way in but Enter. confirmTap()
// drops the tap if the button is still greyed out with the new value.
bool numberTyped();
bool amountField(const char* id, const char* label, float* v,
                 const char* suffix = "mm", int decimals = 1,
                 bool allowSign = false, float minV = 0.0f, float maxV = 0.0f,
                 const ImVec2* padPos = nullptr);

// Fusion-style browser tree rows (the im-touch transparent Items overlay).
// Group header: disclosure triangle + label + count. Returns true on tap -
// the caller flips its open flag. When rightClicked is non-null it reports a
// right-click / long-press on the header. trailingLabel, when set, draws a
// visible action pill (e.g. "+ Folder") on the right with its own hit area;
// trailingClicked reports a tap on it.
bool treeGroup(const char* id, const char* label, int count, bool open,
               bool* rightClicked = nullptr,
               const char* trailingLabel = nullptr,
               bool* trailingClicked = nullptr);
// Leaf under a group: eye visibility toggle (own hit area) + type icon +
// name, indented. Row tap = select; selected rows get a soft accent fill;
// hidden items render dimmed. rightClicked reports a right-click / long-press
// on the row body (the touch layer synthesizes right-clicks on press-and-hold)
// so the caller can open a per-row context menu.
struct TreeLeafAction {
    bool eyeToggled    = false;  // *visible already flipped
    bool clicked       = false;  // row body tapped (select)
    bool rightClicked  = false;  // row body long-pressed (open context menu)
    bool swatchClicked = false;  // colour swatch tapped (open a picker)
    bool doubleClicked = false;  // row body double-tapped (open for editing)
};
// swatchRGB, when non-null, points at 3 contiguous floats (an rgb colour, e.g.
// &glm::vec3::x); treeLeaf draws a colour swatch on the right with its own hit
// area and reports a tap via swatchClicked. Pass nullptr for kinds without a
// colour (sketches, planes, axes).
TreeLeafAction treeLeaf(const char* id, const char* icon, const char* label,
                        bool* visible, bool selected,
                        const float* swatchRGB = nullptr);

// 44pt list row: leading visibility checkbox, label, trailing ⋯ button.
// Returns which part was pressed this frame.
struct ListRowAction {
    bool toggled  = false;  // checkbox changed (*checked already updated)
    bool clicked  = false;  // row body tapped (select)
    bool overflow = false;  // ⋯ tapped (caller opens its popup)
};
ListRowAction listRow(const char* id, bool* checked, const char* label,
                      bool selected = false, bool withOverflow = true);

} // namespace touchui
} // namespace materializr
