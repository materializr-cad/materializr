# Plan Review Log: spline click-select
Started 2026-09-24. MAX_ROUNDS=5. Codex model gpt-5.6-sol.

## Round 1 - Codex

1. **High - Select All claim is false.** [`SketchTool::selectAll()`](../../../src/modeling/SketchTool.cpp:2289) neither clears nor populates `m_selectedSplines`, so double-click/Select All produces incomplete or stale spline selection.  
   Fix: Clear `m_selectedSplines`, insert every spline ID, and add a mixed-geometry `selectAll()` regression test.

2. **High - Tests hide the real click-path snapping failure.** The app pre-picks raw `sketchCoord`, but [`onMouseDown()`](../../../src/modeling/SketchTool.cpp:64) snaps it before selection; the proposed tests disable grid and inference, so they cannot catch a non-grid spline hit being rounded off-curve and then missed.  
   Fix: Hit-test Select mode using the raw cursor, or pass the pre-picked entity through, and test a non-grid curve sample with grid enabled and inference off.

3. **High - App and tool use different pick tolerances.** [`handleSelectTool()`](../../../src/modeling/SketchTool.cpp:2312) uses screen-aware `tolStep()` plus touch scaling, while [`pickSketchAt()`](../../../src/app/Application_Viewport.cpp:6164) uses grid-derived `lineTol`; at low zoom or touch scale the app can start box-select before the tool receives a valid spline hit.  
   Fix: Expose one selection tolerance/hit-test API from `SketchTool` and use it in both paths.

4. **Medium - “Nearest spline” is untested.** Every proposed test contains one spline, so returning the first spline within tolerance would pass despite violating the helper contract.  
   Fix: Add two splines within tolerance of one click and assert that the geometrically closer spline ID wins.

5. **Medium - Closed-spline seam behavior is asserted but untested.** `sampleSpline2D()` currently closes the sampled polyline, but the plan’s optional wrap-segment branch could regress without detection.  
   Fix: Add a closed spline with repeated first control-point ID and click specifically on its closing span.

6. **Medium - A click-selected spline cannot be deleted through the normal selection action.** [`deleteSelectedSketchElements()`](../../../src/app/Application.cpp:6666) reads only selected points and lines and returns early for a spline-only selection.  
   Fix: Either include spline IDs in deletion and test click-select-then-delete, or explicitly declare spline deletion a non-goal and prevent the UI from implying it works.

VERDICT: REVISE

### Claude's response

- 1 accepted: selectAll() omits splines; fill + clear them, test added.
- 2 accepted: Select hit-tests the raw cursor (added to the Trim/Dimension raw list); tests run with grid snap on and a non-lattice click.
- 3 accepted: SketchTool::selectTolerance() shared by handleSelectTool and pickSketchAt.
- 4, 5 accepted: nearest-spline and closed-seam tests.
- 6 rejected for this change: deleteSelectedSketchElements also ignores circles and arcs; listed out of scope.

## Round 2 - Codex

1. **High - M6 still will not fail.** With default inference, `snap()` projects an exact `sampleSpline2D(..., 12)` point back onto the spline via the 24-sample on-spline candidate, so restoring snapped Select behavior can still pass.  
   Fix: Set `InferenceLevel::Off` while keeping grid snap enabled for the click-path tests.

2. **High - Raw Select leaves stale rim-snap state active.** `snap()` normally resets `m_snapRimId`, but the proposed raw Select path skips it; the post-dispatch block can therefore attach a clicked point to a circle/arc remembered from the previous frame.  
   Fix: Reset `m_snapRimId` before choosing raw versus snapped input, and test that selecting a point after hovering a rim does not change `onCurveId`.

VERDICT: REVISE

### Claude's response

- 1 accepted: tests use InferenceLevel::Off with grid snap on.
- 2 accepted, different fix: snapped is still computed (snap() side effects unchanged); only handleSelectTool gets the raw pos, like the Offset case. No rim-state change, so no new test for it.

## Round 3 - Codex

1. **Medium - M6’s guard still does not prove the snapped click misses.** Distance from the click to its rounded lattice point can exceed `selectTolerance()` while that lattice point remains within tolerance of another spline segment.  
   Fix: Add `ASSERT_EQ(tool.pickSpline(roundToGrid(click), tol), -1)` and choose the sample based on that actual miss condition.

VERDICT: REVISE

### Claude's response

- Accepted: guard is now pickSpline(round(click), tol) == -1.

## Round 4 - Codex

No remaining material flaws. The revised plan resolves the raw-versus-snapped path, tolerance consistency, spline selection state, nearest/closed picking, and mutation-test coverage.

VERDICT: APPROVED
