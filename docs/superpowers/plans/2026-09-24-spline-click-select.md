# Spline click-select

_Round 3 revision after Codex review (see the review log next to this file)._

## Problem

In sketch Select mode a spline cannot be picked by clicking. Four defects
combine:

1. `SketchTool::handleSelectTool` (src/modeling/SketchTool.cpp) hit-tests
   points, lines, circles and arcs, never splines. Its non-additive clear
   also skips `m_selectedSplines`, so a plain click leaves a box-selected
   spline selected.
2. The app's click path (src/app/Application_Viewport.cpp, `pickSketchAt`)
   pre-picks the RAW cursor. No hit means a box-select starts and the click
   never reaches `onMouseDown`/`handleSelectTool`. So (1) alone changes
   nothing a user can see.
3. `onMouseDown` grid-snaps the position before `handleSelectTool`. A
   snapped click can move up to 0.707 grid steps off a diagonal curve, past
   the pick tolerance. The app pre-pick (raw) and the tool pick (snapped)
   can also disagree. Tolerances differ too: tool uses
   `max(tolStep()*0.5, 0.5)*snapScale()`, `pickSketchAt` uses
   `max(gridStep*0.5, 0.5)`.
4. `SketchTool::selectAll()` (Ctrl+A, double-click on empty space) neither
   clears nor fills `m_selectedSplines`.

## Change

### `SketchTool.h` / `SketchTool.cpp`

Two public const helpers:

```cpp
// Pick radius (sketch units) for clicking lines and curves in Select mode.
float selectTolerance() const {
    return std::max(tolStep() * 0.5f, 0.5f) * snapScale();
}
// Nearest spline whose sampled curve (sampleSpline2D(sp, 12), the polyline
// the renderer draws) passes within `tol` of `pos`; -1 if none.
int pickSpline(glm::vec2 pos, float tol) const;
```

`pickSpline`: min over consecutive sample pairs of point-to-segment
distance (clamp-project, same math as the line case); nearest spline wins;
fewer than 2 samples skipped. Closed splines: `interpolate2D(..., closed)`
already returns the closing samples; a test pins that.

`onMouseDown`: `case Select: handleSelectTool(pos);` (raw cursor, like
the Offset case). `snapped` is still computed exactly as today, so
`snap()`'s side effects (`m_snapRimId`, inferences) and the post-dispatch
rim block are unchanged; no stale-state path is introduced. In Select mode
the position is used only by `handleSelectTool`'s hit tests; drags compute
their deltas in `onMouseMove` from `m_currentPos`, which is unchanged.
Effect on points/lines/circles: they are now hit-tested at the raw cursor
too, matching `pickSketchAt`.

`handleSelectTool`:

- `tol = selectTolerance()` (same value as today).
- Priority unchanged: point, then line, then curve. `nearSpline =
  pickSpline(pos, tol)` inside the existing `if (nearLine < 0)` block.
- Dispatch chain circle, arc, then `else if (nearSpline >= 0)`: first
  matching type wins, as arc vs circle today.
- `reclickedSelected` includes the spline; the non-additive clear clears
  `m_selectedSplines`.
- Spline branch mirrors circle/arc: `m_lastDownAddedToSel` toggles, else
  insert. No `m_isDragging` (circles/arcs do not start a drag).

`selectAll()`: clear and fill `m_selectedSplines` like the other four sets.

Ctrl/Shift: the tool only sees `addToSel`; the spline branch uses it like
the other types. The app passes `io.KeyCtrl`. Shift plumbing would change
every element type, so it is out of scope.

### `Application_Viewport.cpp` `pickSketchAt`

- `lineTol = m_sketchTool->selectTolerance()` so pre-pick and tool agree.
- After circles/arcs in its curve block, when `outCurveId < 0`:
  `outCurveId = m_sketchTool->pickSpline(pos, lineTol);`. `outCurveId` is
  read only as a hit flag; the double-click path branches on `hitLn` only.

## Tests

New `tests/test_sketch_spline_click_select.cpp`, registered in
`tests/CMakeLists.txt` like `test_sketch_select_delete_polygon` (links
`materializr_core gtest gtest_main`, same `SvgImport::place` /
`TextSketch::generate` stubs).

Setup: Select-mode tool, grid step 1, grid snap ON (default) and
`InferenceLevel::Off` (so `snap()` is pure grid rounding and cannot
project the click back onto the spline), clicks through the real
`onMouseDown`. Spline
through (0,0), (10,10), (20,0). Click target = a mid-span sample of
`sampleSpline2D(sp, 12)` chosen so its grid-rounded point misses the
spline (guard: `pickSpline(round(click), tol) == -1`, so a snapping
implementation misses). Guards: `tool.coincidentPoint(click) == -1` (the weld lookup
that decides point priority); distance to the control polyline >
selectTolerance() (so a control-polygon implementation fails; raise the
apex to (10,20) if needed). The miss point gets `coincidentPoint == -1`
and `pickSpline(miss, tol) == -1` as preconditions.

1. `ClickSelectsSpline`: pre-select an unrelated line; plain click on the
   curve selects exactly the spline (line cleared, no points).
2. `CtrlClickTogglesSpline`: select a line; Ctrl-click adds the spline,
   line kept; second Ctrl-click removes it, line kept.
3. `ClickMissSelectsNothing`: select the spline by click, then plain click
   off the curve: nothing selected.
4. `PickSplineReturnsNearest`: two splines both within tol of one point;
   the closer id wins, in both declaration orders.
5. `PickSplineClosedSeam`: closed spline (first control id repeated at the
   end); a point on the closing span picks it.
6. `SelectAllIncludesSplines`: `setSelectionFull` with a stale spline id
   (999), then `selectAll()`: the spline set equals exactly the sketch's
   spline ids.

Mutation checks (full rebuild each, `rm` the object per the stale-binary
note, grep for `Building CXX object`), each must turn a test red:
- M1 `pickSpline` always returns -1.
- M2 drop `m_selectedSplines.clear()` from the non-additive clear.
- M3 Ctrl branch inserts instead of toggling.
- M4 distance against control points/polygon instead of samples.
- M5 first-within-tol instead of nearest.
- M6 Select back to the snapped position.
- M7 drop the spline fill in `selectAll()`.

`pickSketchAt` is GUI code with no headless harness; checked by build and
reading (it delegates to the tested helpers).

## Out of scope

- Deleting a click-selected spline: `deleteSelectedSketchElements` reads
  only points and lines, so circles and arcs have the same gap. Separate
  change.
- Shift as an additive modifier (see above).
- `pickSketchAt`'s fixed 0.3 point radius vs the tool's weld radius.

## Gates

- Full build + `ctest` (unsandboxed; file-IO suites fail sandboxed).
- `python3 tools/no_em_dashes.py`.
- Grep new code for `\bfar\b|\bnear\b` (Windows macros).
- Commit without a Claude co-author trailer.
