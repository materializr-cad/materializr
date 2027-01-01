#include "SketchTool.h"
#include <iterator>
#include "SketchConstraints.h"
#include "TextSketchOp.h"
#include "../touch_mode.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <unordered_map>
#include <unordered_set>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace materializr {

SketchTool::SketchTool() {
    // Fresh installs on a touch device default to the Max inference tier (wider
    // catch ranges for fingertips); everywhere else starts at Full. A saved
    // setting overrides this on load (applyAppSettings).
    m_inferenceLevel = touchMode() ? InferenceLevel::Max : InferenceLevel::Full;
}

void SketchTool::setSketch(Sketch* sketch) {
    m_sketch = sketch;
}

void SketchTool::setSolver(SketchSolver* solver) {
    m_solver = solver;
}

void SketchTool::setMode(SketchToolMode mode) {
    // Cancel any in-progress operation when switching modes
    if (m_isPlacing) {
        onCancel();
    }
    // Select a segment, THEN pick Offset: the tool offsets what was selected
    // (just that, not the whole connected contour). Taken before the selection
    // is dropped below. Re-picking Offset with nothing selected keeps whatever
    // restriction is already standing.
    if (mode == SketchToolMode::Offset && m_mode != SketchToolMode::Offset) {
        std::set<int> sel(m_selectedLines);
        sel.insert(m_selectedCircles.begin(), m_selectedCircles.end());
        sel.insert(m_selectedArcs.begin(), m_selectedArcs.end());
        sel.insert(m_selectedSplines.begin(), m_selectedSplines.end());
        m_offsetOnly = std::move(sel);
    } else if (mode != SketchToolMode::Offset) {
        m_offsetOnly.clear();
    }
    const bool enteringOffset = mode == SketchToolMode::Offset && m_mode != SketchToolMode::Offset;
    // Text, SVG and Airfoil share the placement preview: what one tool put there
    // must not follow the cursor in the next (#268). Picking Text again keeps it:
    // the open panel only measures when the text changes.
    if (mode != m_mode) clearTextPreviewBox();
    m_mode = mode;
    m_refHover.clear();
    // Leaving select/move: drop element highlights so they don't linger as
    // golden geometry once the user goes back to drawing. Except for Offset
    // chosen WITH a selection: that selection is what the tool offsets, so it stays
    // lit while the tool is up (it vanished while still restricting the tool, so a
    // cancelled Offset looked deselected but only offset the old pick, #220) and
    // after the offset is applied (#221), until the user changes it.
    if (mode != SketchToolMode::Select && !(enteringOffset && !m_offsetOnly.empty()))
        clearElementSelection();
    m_clickCount = 0;
    m_isPlacing = false;
    m_lastPointId = -1;
    m_chainStartPointId = -1;
    m_isDragging = false;
    m_dragBefore.reset();
    m_dragPointId = -1;
    m_splinePoints.clear();
    m_activeSplineId = -1; // a partial spline stays committed (>=2 points)
    m_stampStack.clear(); // stamp-undo history is per tool session
    m_hasPrevLineDir = false;
    m_activeInferences.clear();
    m_rectDimStage = 0;
    m_rectDimH = 0.0f;
    m_mirrorActive = false; // switching tools aborts any in-progress mirror
    m_polygonSpec.hasSize = false;   // typed polygon values do not outlive the tool
    m_polygonSpec.hasAngle = false;
    clearShapeSpec();                // ... nor do the line / circle / rectangle / arc ones
    cancelOffset();         // ... and any in-progress offset
    // A selection made before choosing Offset IS the pick: go straight to the
    // distance step instead of asking for the same elements to be clicked again.
    if (enteringOffset && !m_offsetOnly.empty()) beginOffsetFromSelection();
    // Entering or leaving Dimension mode always starts a fresh pick sequence.
    clearDimState();
}

SketchToolMode SketchTool::getMode() const {
    return m_mode;
}

void SketchTool::flagNewElements(int firstId) {
    if (!m_constructionDraw || !m_sketch) return;
    switch (m_mode) {
        case SketchToolMode::Line:
        case SketchToolMode::Circle:
        case SketchToolMode::Rectangle:
        case SketchToolMode::Arc:
        case SketchToolMode::Spline:
        case SketchToolMode::Polygon:
        case SketchToolMode::Reference:
            m_sketch->setConstructionSince(firstId, true);
            break;
        default:
            // Text, SVG, Airfoil and the rest produce real geometry whatever
            // the toggle says; Trim keeps the flag of what it cuts instead.
            break;
    }
}

namespace {
// Flags what one input event created. A guard rather than a call at the end
// because onMouseDown and applyDimension both return from many places, and the
// dozen creation sites inside the drawing tools should not each know the mode.
struct NewElementGuard {
    SketchTool& tool;
    Sketch* sketch;
    int firstId;
    NewElementGuard(SketchTool& t, Sketch* s)
        : tool(t), sketch(s), firstId(s ? s->nextElementId() : 0) {}
    ~NewElementGuard() { if (sketch) tool.flagNewElements(firstId); }
};
} // namespace

void SketchTool::onMouseDown(glm::vec2 pos, bool addToSel) {
    if (!m_sketch) return;
    NewElementGuard newElements(*this, m_sketch);
    m_lastDownAddedToSel = addToSel;
    // Placing a point ends this segment's charge - re-hover to charge again.
    m_charged = {};
    m_hoverCandidate = {};

    // Trim, Dimension and Select pick by proximity to existing geometry;
    // snapping the cursor first would pull the click toward unrelated nearby
    // points/edges and pick wrong. For Select that was a real miss: with the
    // drawing aids Off only the grid snap is left, so a click on the rim of a
    // circle centred on a grid node (a 3 mm circle on a 1 mm grid) landed half
    // a grid step off the rim, right on the 0.5 mm pick tolerance, and the
    // circle would not select. With aids on the rim snap hid it.
    glm::vec2 snapped = (m_mode == SketchToolMode::Trim || m_mode == SketchToolMode::Dimension ||
                         m_mode == SketchToolMode::Select)
                             ? pos
                             : snap(pos);

    // Rectangle stage-1 (width typed-in, cursor still drives height): the
    // click that commits the second corner should use the LOCKED width on the
    // X axis, not whatever the cursor happens to be at horizontally.
    //
    // The HALF matters in Center mode: m_firstClick is the centre and
    // handleRectangleTool mirrors the corner through it, so the corner sits
    // half the typed width away. applyDimension has always halved here; these
    // re-application sites did not, which doubled any typed width the moment
    // the user clicked (rather than typed) the second side.
    if (m_mode == SketchToolMode::Rectangle && m_rectDimStage == 1 && m_isPlacing) {
        const float half = (m_rectMode == RectMode::Center) ? 0.5f : 1.0f;
        snapped.x = m_firstClick.x + m_rectDimH * half;
    }

    if (m_mode == SketchToolMode::None) return;

    // Touch stamp-placement flow: a finger has no hover, so a tap/drag POSITIONS
    // the preview anchor (the Move toggle frees the camera; two-finger still
    // pans/zooms) and the dialog's "Place" button commits. Desktop keeps its
    // hover→click-to-stamp flow untouched.
    if (touchMode() &&
        (m_mode == SketchToolMode::Text || m_mode == SketchToolMode::Svg)) {
        m_currentPos = snapped; // move the anchor; don't stamp yet
        return;
    }

    // Typed values from the panel (length, angle, width, height, chord, sweep /
    // radius) take over the moving end of the placement; the click only says
    // "now". Without any, the cursor rules, as it always did.
    // A typed size of 0 cannot place anything: say so, keep the placement live.
    if (m_isPlacing && typedSizeIsZero()) {
        m_shapeRejection = "Size must be greater than 0.";
        return;
    }
    if (m_isPlacing && m_shapeSpec.any() && commitTypedShape(snapped)) return;

    switch (m_mode) {
        case SketchToolMode::Select:
            // Raw cursor, like Offset: the app pre-picks the raw position, and
            // grid-rounding a click can move it off a diagonal curve past the
            // pick tolerance.
            handleSelectTool(pos);
            break;
        case SketchToolMode::Line:
            handleLineTool(snapped);
            break;
        case SketchToolMode::Circle:
            handleCircleTool(snapped);
            break;
        case SketchToolMode::Rectangle:
            handleRectangleTool(snapped);
            break;
        case SketchToolMode::Arc:
            // The 3rd click (apex) prefers a clean sweep angle over the grid,
            // computed from the RAW cursor; the chord ends still grid-snap.
            handleArcTool(m_clickCount == 2 ? arcApexSnap(pos) : snapped);
            break;
        case SketchToolMode::Spline:
            handleSplineTool(snapped);
            break;
        case SketchToolMode::Polygon:
            handlePolygonTool(snapped);
            break;
        case SketchToolMode::Trim:
            handleTrimTool(snapped);
            break;
        case SketchToolMode::Text:
            handleTextTool(snapped);
            break;
        case SketchToolMode::Svg:
            handleSvgTool(snapped);
            break;
        case SketchToolMode::Airfoil:
            handleAirfoilTool(snapped);
            break;
        case SketchToolMode::Dimension:
            handleDimensionTool(snapped);
            break;
        case SketchToolMode::Offset:
            // Raw cursor, like Trim: snapping first would pull the pick toward
            // an unrelated nearby point and grab the wrong chain.
            handleOffsetTool(pos);
            break;
        case SketchToolMode::Point:
            handlePointTool(snapped);
            break;
        case SketchToolMode::Reference:
            // Raw cursor, like Trim and Offset: the reference lines are what
            // is being aimed at, so snapping first would only pull the pick.
            handleReferenceTool(pos);
            break;
        case SketchToolMode::Corner:
            // Raw cursor too: it picks an existing vertex, it places nothing.
            handleCornerTool(pos);
            break;
        default:
            break;
    }

    // If that click landed on a circle/arc rim, mark whatever point ended up
    // there as stuck to it. Done HERE, once, rather than in each tool's
    // handler: every draw tool routes through this dispatch, so a new tool
    // cannot forget to do it.
    if (m_snapRimId >= 0 && m_sketch) {
        const int pid = findCoincidentPoint(snapped, -1);
        if (pid >= 0) m_sketch->setPointOnCurve(pid, m_snapRimId);
    }
    // A drag just began: baseline the snapped cursor with the DRAG's snap (the
    // hover before the press snapped differently - inference, no exclusion), or
    // the geometry would jump by the difference on its first move.
    if (m_mode == SketchToolMode::Select && m_isDragging && m_dragNeedsBaseline) {
        const std::set<int> dp = dragPoints();
        m_currentPos = dragAwareSnap(pos, dp);
        // A single dragged point keeps the offset it was grabbed at (see onMouseMove).
        m_dragGrab = glm::vec2(0.0f);
        if (dp.size() == 1)
            if (const SketchPoint* gp = m_sketch->getPoint(*dp.begin()))
                m_dragGrab = gp->pos - m_currentPos;
        m_activeInferences.clear();
    }
    m_dragNeedsBaseline = false;
}

namespace {
// Alignment-to-another-point's-X/Y band while moving a single point, in screen px.
constexpr float kAlignPx = 6.0f;
}

// The points a Select drag is moving (the same set the drag in onMouseMove moves).
std::set<int> SketchTool::dragPoints() const {
    std::set<int> pts;
    if (m_mode != SketchToolMode::Select || !m_isDragging || !m_sketch) return pts;
    pts = m_selectedPoints;
    for (int lid : m_selectedLines) {
        for (const auto& l : m_sketch->getLines()) {
            if (l.id == lid) {
                pts.insert(l.startPointId);
                pts.insert(l.endPointId);
                break;
            }
        }
    }
    if (pts.empty() && m_dragPointId >= 0) pts.insert(m_dragPointId);
    return pts;
}

// The cursor snap for the current gesture. Worked out knowing what is being
// dragged: the dragged geometry sits at the cursor, so snapping without that let
// it snap onto ITSELF - with grid snap off the first ~0.25 mm of every slow drag
// was swallowed (then it caught up in a jump, worst when zoomed in).
glm::vec2 SketchTool::dragAwareSnap(glm::vec2 pos, const std::set<int>& dragPts) {
    if (dragPts.size() > 1) {
        // A line / selection moves rigidly by the CURSOR's travel. Pulling the
        // cursor onto some unrelated endpoint would jump the whole selection by an
        // arbitrary amount, so the grid is the only thing that snaps it
        // (inference Off keeps grid only - see snap()).
        const InferenceLevel keep = m_inferenceLevel;
        m_inferenceLevel = InferenceLevel::Off;
        const glm::vec2 r = snap(pos);
        m_inferenceLevel = keep;
        return r;
    }
    if (dragPts.size() == 1) {
        // The cursor only gets the grid here: the point's own landing spot is what
        // the inference (point snaps, alignment, symmetry) acts on, further down in
        // onMouseMove. Pulling the cursor as well counted every inference twice.
        const InferenceLevel keep = m_inferenceLevel;
        m_inferenceLevel = InferenceLevel::Off;
        const glm::vec2 r = snap(pos);
        m_inferenceLevel = keep;
        return r;
    }
    return snap(pos);
}

void SketchTool::onMouseMove(glm::vec2 pos) {
    // Dimension mode has no drag/preview snapping of its own - just record the
    // raw cursor for the ghost-label / hover-highlight overlay and bail before
    // the snapping logic below (which doesn't apply to picking entities).
    // Fill picks whole regions (the app does it, see Application::
    // toggleSketchFillAt) and places nothing, so the same applies: no snap,
    // no inference guides.
    if (m_mode == SketchToolMode::Dimension || m_mode == SketchToolMode::Fill) {
        m_currentPos = pos;
        m_activeInferences.clear();
        return;
    }
    if (m_mode == SketchToolMode::Reference) {
        m_currentPos = pos;
        m_activeInferences.clear();
        updateReferenceHover(pos);
        return;
    }
    if (m_mode == SketchToolMode::Corner) {
        m_currentPos = pos;
        m_activeInferences.clear();
        m_cornerHover = pickCornerPoint(pos);
        return;
    }
    // Offset: the Pick phase hit-tests with the RAW cursor (as Trim does), the
    // Distance phase measures from the SNAPPED one so grid snap quantises the
    // distance to whole increments.
    if (m_mode == SketchToolMode::Offset) {
        if (m_offsetPhase == OffsetPhase::Pick) {
            m_currentPos = pos;
            updateOffsetHover(pos);
        } else {
            m_currentPos = snap(pos);
            if (!m_offsetLocked) updateOffsetDistance(m_currentPos);
        }
        return;
    }
    // Trim uses the raw cursor for picking; snapping would pull the click toward
    // unrelated nearby targets and pick the wrong element.
    const std::set<int> dragPts = dragPoints();
    glm::vec2 newPos = (m_mode == SketchToolMode::Trim) ? pos : dragAwareSnap(pos, dragPts);
    // Select/move only manipulates existing geometry - inference guides are
    // visual noise here. Keep the snapped position (handy when dragging an
    // element onto a grid point/endpoint) but drop the guide markers.
    if (m_mode == SketchToolMode::Select) m_activeInferences.clear();
    glm::vec2 delta  = newPos - m_currentPos;
    m_currentPos = newPos;

    // Rectangle two-stage typed input: after the user has typed width + Enter
    // (stage 1), the X side is locked. Override the cursor-driven X so the
    // live preview keeps the typed width visible while the user adjusts /
    // types / clicks for the height.
    if (m_mode == SketchToolMode::Rectangle && m_rectDimStage == 1) {
        const float half = (m_rectMode == RectMode::Center) ? 0.5f : 1.0f;
        m_currentPos.x = m_firstClick.x + m_rectDimH * half;
    }

    // Arc 3rd-click sweep snap to 15° increments. Snap is only meaningful
    // while the user is sweeping the bulge of the arc (clicks==2: two clicks
    // for the chord ends already placed, cursor steering which side and how
    // far the arc bows). Skipped when the global snap toggle is off.
    //
    // Geometry: given the chord (A=firstClick, B=secondClick) and a target
    // sweep θ, the apex of the arc passing through A and B with that sweep
    // sits on the perpendicular bisector of AB at signed distance
    //   d = (L/2) * tan(θ/4)
    // from the chord's midpoint, on whichever side the cursor currently is.
    // The cursor jumps to that apex when the natural sweep is within ±5° of
    // a 15° multiple, giving a sticky "click into a quarter / third / etc."
    // feel without locking out finer adjustments.
    // Live preview: snap the swept apex to a 15°-multiple sweep (esp. 180°).
    // Same helper the commit uses (handleArcTool), so preview == result.
    if (m_mode == SketchToolMode::Arc && m_clickCount == 2) {
        // Feed the RAW cursor (not the already-grid-snapped m_currentPos): the
        // apex should prefer a clean sweep angle over a grid square, which grid
        // quantization would otherwise block (issue #27).
        m_currentPos = arcApexSnap(pos);
    }

    // Circle live preview: snap the radius/diameter to the grid so what's
    // shown (and committed) is a clean whole-unit circle, not whatever
    // irrational distance two grid-snapped endpoints happen to span. Same
    // helper the commit uses, so preview == result.
    if (m_mode == SketchToolMode::Circle && m_isPlacing && m_snapToGridEnabled) {
        m_currentPos = snapRadialToGrid(m_firstClick, m_currentPos);
    }

    if (m_mode == SketchToolMode::Trim) {
        computeTrimHover(pos);
    } else if (!m_trimHoverPoints.empty()) {
        m_trimHoverPoints.clear();
    }

    // Drag the active selection (or the single dragged point if no broader
    // selection exists) by the cursor delta each frame.
    if (m_isDragging && m_sketch) {
        const std::set<int>& pts = dragPts;
        if (!m_dragBefore && !m_sketch->getArcs().empty())
            m_dragBefore = std::make_shared<Sketch>(*m_sketch);

        // When a single point is being dragged, run inference snap on its
        // target position so endpoint / midpoint / on-line / axis-from-point
        // guides fire mid-drag (the same as during placement). The dragged
        // point itself is excluded so it doesn't snap to its starting spot.
        // For multi-point drags we skip inference snap - there's no single
        // "cursor follows this point" semantic, and snapping one would slide
        // the others off.
        if (pts.size() == 1 && m_dragPointId >= 0) {
            const SketchPoint* p = m_sketch->getPoint(m_dragPointId);
            // `delta` is between SNAPPED cursor positions, so it is zero for any
            // move event that stays inside one grid cell - including the one that
            // follows a plain click. Re-snapping the point's own position then
            // yanked a merely-selected point onto the nearest grid node. Wait for
            // the cursor to actually travel before the magnet engages.
            if (p && delta != glm::vec2(0.0f)) {
                m_snapExcludePoints = pts;
                // Where the point WANTS to be: the cursor plus the fixed offset it
                // was grabbed at - not "where it is now + this frame's travel".
                // The relative form carried every pull (alignment, point snap)
                // forward as a permanent offset, so pulls piled up and a point
                // that had been pulled never came back to the cursor.
                glm::vec2 target = newPos + m_dragGrab;
                glm::vec2 inferred = snap(target);
                m_snapExcludePoints.clear();
                // A point already stuck to a rim rides it; snap()'s answer only
                // applies once the attachment has been let go.
                inferred = slideOrRelease(m_dragPointId, inferred,
                                          /*wholeSelection=*/false);
                m_sketch->movePoint(m_dragPointId, inferred);
            }
        } else {
            // Multi-point drag: every dragged point translates by the cursor
            // delta. With Snap-to-grid on, each resulting position is then
            // rounded to the nearest grid increment so a group drag still
            // adheres to the chosen step (otherwise the offset accumulates
            // sub-grid float drift across many drags).
            // Quantise the DELTA, not each point. Rounding every point to the
            // lattice teleported anything that was deliberately off it - a line
            // with its ends on two circles lost both, 0.6mm off the rim, and
            // came out rotated 30 -> 33.7 degrees and shorter. It also fired on
            // a drag of nearly zero length, so merely pressing and twitching on
            // a line moved it. A whole-step delta keeps the shape rigid and
            // still prevents sub-grid drift accumulating across many drags.
            glm::vec2 step = delta;
            if (m_snapToGridEnabled && m_gridStep > 0.0f) {
                step.x = std::round(step.x / m_gridStep) * m_gridStep;
                step.y = std::round(step.y / m_gridStep) * m_gridStep;
            }
            if (step != glm::vec2(0.0f)) {
                for (int pid : pts) {
                    const SketchPoint* p = m_sketch->getPoint(pid);
                    if (!p) continue;
                    m_sketch->movePoint(
                        pid, slideOrRelease(pid, p->pos + step,
                                            /*wholeSelection=*/true));
                }
            }
            // Multi-point drag doesn't fire inferences; clear any stale ones
            // so the overlay doesn't draw guides from the previous frame.
            m_activeInferences.clear();
        }
        if (m_dragBefore) m_sketch->refitArcs(*m_dragBefore, pts);
        if (m_solver) m_solver->solve(*m_sketch);
    }
}

void SketchTool::onMouseUp(glm::vec2 /*pos*/) {
    if (m_isDragging) {
        const bool singlePoint = dragPoints().size() == 1;
        const int dropped = m_dragPointId;
        m_isDragging = false;
        m_dragBefore.reset();
        m_dragPointId = -1;
        // A single point let go exactly on another point JOINS it, as drawing a line to
        // an existing point does. Without this, a corner dragged onto a line's end looked
        // closed but was two separate points, and the contour never closed (#203).
        if (m_sketch && singlePoint && dropped >= 0) {
            if (const int kept = m_sketch->mergePointIfCoincident(dropped); kept >= 0) {
                if (m_selectedPoints.erase(dropped)) m_selectedPoints.insert(kept);
                if (m_solver) m_solver->solve(*m_sketch);
            }
        }
        // No more drag - clear any drag-time inference guides so the overlay
        // doesn't linger after the user releases the mouse.
        m_activeInferences.clear();
    }
}

void SketchTool::onConfirm() {
    // Finalize spline if in spline mode with enough points
    if (m_mode == SketchToolMode::Spline && m_sketch) {
        // The spline is committed and grown per click; just reset the tool.
        m_splinePoints.clear();
        m_activeSplineId = -1;
    }

    // Finish the current chain (e.g., stop line chaining)
    m_isPlacing = false;
    m_clickCount = 0;
    m_lastPointId = -1;
    m_chainStartPointId = -1;
    m_chainStartPointCreated = false;
    m_hasPrevLineDir = false;
    m_activeInferences.clear();
    m_rectDimStage = 0;
    m_rectDimH = 0.0f;
    clearShapeSpec();
}

void SketchTool::onCancel() {
    // Dimension mode: Escape backs out of an in-progress pick/placement
    // first; only once nothing is pending does it fall through to exiting
    // the tool (the app maps that by switching to Select).
    if (m_mode == SketchToolMode::Dimension) {
        if (m_dimPhase != DimPhase::PickFirst || m_dimReady) {
            clearDimState();
        } else {
            setMode(SketchToolMode::Select);
        }
        return;
    }
    // Offset: Escape drops the captured chain first, so a mis-picked chain
    // costs one keystroke rather than exiting the tool; a second Escape then
    // falls through to the app's "leave the tool" handling.
    if (m_mode == SketchToolMode::Offset) {
        if (m_offsetPhase == OffsetPhase::Distance) {
            cancelOffset();
        } else {
            setMode(SketchToolMode::Select);
        }
        return;
    }
    // If only the first click of a line chain was made and we created its
    // anchor point fresh (no existing point was reused), drop that orphan so
    // a cancelled draw doesn't leave a stray yellow endpoint marker behind.
    if (m_sketch && m_mode == SketchToolMode::Line &&
        m_clickCount == 1 && m_chainStartPointCreated &&
        m_chainStartPointId >= 0) {
        m_sketch->removeElement(m_chainStartPointId);
    }
    // Spline-in-progress: drop every placed control point properly (each
    // freshly-created one is removed from the sketch) instead of clearing
    // the list and stranding orphan dots.
    while (!m_splinePoints.empty()) removeLastSplinePoint();
    m_isPlacing = false;
    m_clickCount = 0;
    m_lastPointId = -1;
    m_chainStartPointId = -1;
    m_chainStartPointCreated = false;
    m_hasPrevLineDir = false;
    m_activeInferences.clear();
    m_rectDimStage = 0;
    m_rectDimH = 0.0f;
    m_lineChain.clear();
    m_lineChainSegmentIds.clear();
}

bool SketchTool::dropLineChainTail() {
    // Surgically remove the chain's LAST segment by the IDs we tracked in
    // m_lineChain - not by undoing the top history step, which isn't reliably
    // the last segment - then re-anchor the live chain on the new tail so the
    // next press-drag continues from there. The front (start vertex) is the
    // floor: with only the start left there is no segment to back out.
    // (The caller wraps this in recordSketchMutation, so it's one undo step.)
    if (m_mode != SketchToolMode::Line || m_lineChain.size() < 2 || !m_sketch)
        return false;
    int tail = m_lineChain.back();

    // Delete the EXACT segment line this chain step created (tracked in
    // m_lineChainSegmentIds, pushed in lockstep with m_lineChain in
    // handleLineTool) - not re-derived from the endpoint pair, which picks
    // the WRONG line whenever another line (e.g. a pre-existing polygon
    // edge) already shares those same two endpoints.
    if (!m_lineChainSegmentIds.empty()) {
        m_sketch->removeElement(m_lineChainSegmentIds.back());
        m_lineChainSegmentIds.pop_back();
    }
    // Delete the tail vertex too, but only if nothing else references it - it
    // may have been snapped onto pre-existing geometry we mustn't disturb.
    bool stillUsed = false;
    for (const auto& l : m_sketch->getLines())
        if (l.startPointId == tail || l.endPointId == tail) { stillUsed = true; break; }
    // A polygon's center is never a line endpoint (only its vertices are), so
    // the line-only check above can't see it - without this, backtracking a
    // line chain that happened to weld onto a pre-existing polygon's center
    // point would delete the *entire* unrelated polygon as a side effect
    // (same failure shape removeLastSplinePoint already guards against for
    // splines, SketchTool.cpp:2947-2953). vertexPointIds is checked too for
    // defense in depth, symmetric with that guard.
    if (!stillUsed)
        for (const auto& pg : m_sketch->getPolygons()) {
            if (pg.centerPointId == tail) { stillUsed = true; break; }
            if (std::find(pg.vertexPointIds.begin(), pg.vertexPointIds.end(), tail) !=
                pg.vertexPointIds.end()) { stillUsed = true; break; }
        }
    if (!stillUsed) m_sketch->removeElement(tail);

    m_lineChain.pop_back();
    m_lastPointId = m_lineChain.back();
    if (const SketchPoint* p = m_sketch->getPoint(m_lastPointId)) {
        m_firstClick = p->pos;
        // Collapse the live preview onto the new tail. On touch there's no hover
        // to move the cursor, so m_currentPos is left at the old release point -
        // the rubber-band would otherwise redraw a phantom segment from the new
        // tail back toward the just-removed endpoint (looks like Back left the
        // endpoint behind). Zero-length preview until the user draws again.
        m_currentPos = p->pos;
    }
    if (m_clickCount > 1) m_clickCount--;
    m_hasPrevLineDir = false;   // recompute the perpendicular/parallel guide on next move
    m_activeInferences.clear();
    return true;
}

bool SketchTool::applyDimension(float value) {
    if (!m_sketch || !m_isPlacing || value <= 0.0f) return false;
    NewElementGuard newElements(*this, m_sketch);

    // Offset takes the typed value as a MAGNITUDE and keeps the side the
    // cursor already chose - a distance cannot express a direction. It only
    // requests the commit; see handleOffsetTool.
    if (m_mode == SketchToolMode::Offset) {
        if (m_offsetPhase != OffsetPhase::Distance || !m_offsetChain.valid())
            return false;
        setOffsetDistance((m_offsetDistance < 0.0f) ? -value : value);
        if (!m_offsetResult.valid) return false;
        m_offsetCommitRequested = true;
        return true;
    }

    // Direction from anchor toward current cursor position. If the cursor is on top
    // of the anchor, default to +X so something happens.
    glm::vec2 delta = m_currentPos - m_firstClick;
    float curLen = glm::length(delta);
    glm::vec2 dir = (curLen > 1e-6f) ? (delta / curLen) : glm::vec2(1.0f, 0.0f);

    switch (m_mode) {
        case SketchToolMode::Line: {
            auto addDistance = [&](int aId, int bId) {
                // One Distance constraint per segment: drop any prior one on
                // this pair so repeated refinements don't stack duplicates.
                for (const auto& c : m_sketch->getConstraints())
                    if (c.type == ConstraintType::Distance &&
                        ((c.entityA == aId && c.entityB == bId) ||
                         (c.entityA == bId && c.entityB == aId)))
                        m_sketch->removeConstraint(c.id);
                Constraint c;
                c.id = 0;
                c.type = ConstraintType::Distance;
                c.entityA = aId;
                c.entityB = bId;
                c.value = static_cast<double>(value);
                c.isSatisfied = true;
                m_sketch->addConstraint(c);
            };

            // `dir` is the AIM direction: anchor -> the last tap / press-hold
            // (m_currentPos), set WITHOUT committing a segment (the touch tap
            // handler routes to onMouseMove while placing). Typing the length
            // is what commits the segment, at anchor + dir*length. On TOUCH the
            // chain stays live so you can aim + type the next segment
            // (Steve: tap sets direction, type sets length, repeat). Desktop
            // keeps its place-and-finish behaviour (onConfirm ends the chain,
            // stopping the next click landing on the just-drawn line).
            glm::vec2 endPos = m_firstClick + dir * value;
            size_t lnBefore = m_sketch->getLines().size();
            handleLineTool(endPos);
            if (!materializr::touchMode()) onConfirm();
            if (m_sketch->getLines().size() > lnBefore) {
                const auto& l = m_sketch->getLines().back();
                addDistance(l.startPointId, l.endPointId);
            }
            return true;
        }
        case SketchToolMode::Circle: {
            // Popup asks for DIAMETER (matching the on-canvas "X.X mm dia"
            // readout). Convert to radius for the underlying circle.
            float radius = value * 0.5f;
            // Center mode: the second point sits on the rim (radius away).
            // TwoPoint mode: the typed value is the diameter, so the second
            // click is a full diameter from the first along the cursor dir.
            glm::vec2 second = (m_circleMode == CircleMode::TwoPoint)
                                   ? m_firstClick + dir * value
                                   : m_firstClick + dir * radius;
            // handleCircleTool always adds the Radius constraint now (exact=true
            // skips grid snapping, so the constraint's value matches this typed
            // radius exactly).
            handleCircleTool(second, /*exact=*/true);
            return true;
        }
        case SketchToolMode::Polygon: {
            // For polygon the typed value is the SIDE COUNT (≥3), not the
            // radius. We DON'T commit here - just update m_polygonSides so
            // the live preview re-renders with the new count, and the user
            // can keep dragging to size + rotation. The actual placement
            // commits on the second click as for any other polygon.
            m_polygonSides = std::max(3, static_cast<int>(std::round(value)));
            return true;
        }
        case SketchToolMode::Rectangle: {
            // Two-stage typed input: first Enter sets the horizontal side
            // (cursor X locks, user can still move cursor for Y), second Enter
            // sets the vertical side AND commits. Quadrant comes from where
            // the cursor is relative to the first click so the rectangle
            // grows in the user's intended direction.
            float sx = (delta.x >= 0.0f) ? 1.0f : -1.0f;
            float sy = (delta.y >= 0.0f) ? 1.0f : -1.0f;
            // In Center mode the typed value is the FULL side, but the cursor
            // (and the second corner handed to handleRectangleTool, which
            // mirrors it through the centre) is only half that from the centre.
            const float half = (m_rectMode == RectMode::Center) ? 0.5f : 1.0f;
            if (m_rectDimStage == 0) {
                m_rectDimH = value * sx;
                m_rectDimStage = 1;
                // Lock the preview's X to the typed horizontal while the user
                // either drags for vertical or types the second value.
                m_currentPos.x = m_firstClick.x + m_rectDimH * half;
                return true;
            } else {
                glm::vec2 corner =
                    m_firstClick + glm::vec2(m_rectDimH * half, value * sy * half);
                handleRectangleTool(corner);
                m_rectDimStage = 0;
                m_rectDimH = 0.0f;
                return true;
            }
        }
        case SketchToolMode::Arc: {
            // Click 2 - type the CHORD: the straight-line distance between the
            // arc's two ends, exactly like a line's length.
            if (m_clickCount == 1) {
                handleArcTool(m_firstClick + dir * value);
                return true;
            }
            if (m_clickCount != 2) return false;

            // Click 3 - the chord is already fixed, so ONE number pins the apex.
            // Which way the arc bows is a direction, not a dimension, so it
            // still comes from the side of the chord the cursor is on.
            const glm::vec2 A = m_firstClick, B = m_secondClick;
            const glm::vec2 chord = B - A;
            const float L = glm::length(chord);
            if (L < 1e-4f) return false;
            const glm::vec2 chordDir = chord / L;
            glm::vec2 perp(-chordDir.y, chordDir.x);
            const glm::vec2 M = 0.5f * (A + B);
            if (glm::dot(m_currentPos - M, perp) < 0.0f) perp = -perp;

            float d = 0.0f;
            if (m_arcDimMode == ArcDimMode::Sweep) {
                // Apex sits on the chord's perpendicular bisector at
                // (L/2)·tan(θ/4) - the same relation snapArcApex uses for its
                // 15° steps, so a typed 90 lands exactly where the snap would.
                // A full 360 has no apex to place (tan(90°) is infinite) and
                // would be a circle, not an arc; clamp just short of it.
                const float deg = glm::clamp(value, 0.1f, 359.9f);
                d = (L * 0.5f) *
                    std::tan(deg * static_cast<float>(M_PI) / 180.0f * 0.25f);
            } else {
                // Radius: the centre lies on the bisector at √(R² − (L/2)²)
                // from the midpoint, and the MINOR arc's apex is on the far
                // side of the chord, R minus that, away. Half the chord is the
                // floor - under it no arc passes through both endpoints at all.
                const float half = L * 0.5f;
                if (value < half - 1e-4f) return false;
                const float h =
                    std::sqrt(std::max(0.0f, value * value - half * half));
                d = value - h;
            }
            // Straight to the handler, NOT through arcApexSnap: a typed value
            // is exact and must not be pulled onto the nearest 15° sweep.
            handleArcTool(M + perp * d);
            return true;
        }
        default:
            return false;
    }
}

bool SketchTool::hasPreview() const {
    return m_isPlacing && m_mode != SketchToolMode::None;
}

glm::vec2 SketchTool::getPreviewStart() const {
    // The renderer + dimension overlay read (start, end) as the circle's
    // (centre, rim) and the rectangle's (corner, opposite corner). Return the
    // EFFECTIVE start for the active draw mode so both visuals match what the
    // click will actually create - no renderer changes needed.
    if (m_mode == SketchToolMode::Rectangle) {
        glm::vec2 c[4];
        if (rectResolve(m_currentPos, c)) return c[0];
    }
    if (m_mode == SketchToolMode::Circle && m_circleMode == CircleMode::TwoPoint)
        return 0.5f * (m_firstClick + shapeResolve(m_currentPos)); // diameter midpoint = centre
    return m_firstClick;
}

glm::vec2 SketchTool::getPreviewEnd() const {
    if (m_mode == SketchToolMode::Rectangle) {
        glm::vec2 c[4];
        if (rectResolve(m_currentPos, c)) return c[2];
    }
    return shapeResolve(m_currentPos);
}

SketchToolMode SketchTool::getPreviewType() const {
    return m_mode;
}

bool SketchTool::isActive() const {
    return m_isPlacing;
}

float SketchTool::arcMinRadius() const {
    if (m_mode != SketchToolMode::Arc || m_clickCount != 2) return 0.0f;
    return 0.5f * glm::length(m_secondClick - m_firstClick);
}

bool SketchTool::directionalAnchor(glm::vec2& out) const {
    if (!m_isPlacing || !m_sketch) return false;
    switch (m_mode) {
    case SketchToolMode::Line:
        // Chains: handleLineTool re-seats m_firstClick on every committed
        // vertex, so this is always the point being drawn FROM.
        out = m_firstClick;
        return true;
    case SketchToolMode::Spline:
        // m_firstClick stays on control point #1 for the life of the spline,
        // so it is the wrong anchor from the third point on - measure from the
        // point actually being extended.
        if (m_splinePoints.empty()) return false;
        if (const SketchPoint* p = m_sketch->getPoint(m_splinePoints.back())) {
            out = p->pos;
            return true;
        }
        return false;
    case SketchToolMode::Arc:
        // Click 2 places the far end of the chord - a direction from the start
        // point, exactly like a line. Click 3 sweeps the apex, which has its
        // own 15-degree sweep snap (arcApexSnap); a directional guide there
        // would pull against it.
        if (m_clickCount != 1) return false;
        out = m_firstClick;
        return true;
    case SketchToolMode::Polygon:
        // The drag sets the circumradius AND the polygon's rotation, so the
        // direction is real geometry - snapping it is how you get a hexagon
        // sitting flat instead of a degree and a half off.
        out = m_firstClick;
        return true;
    case SketchToolMode::Circle:
        // Two-point mode drags a DIAMETER, whose direction is real. In
        // centre-radius the direction means nothing - only the distance does -
        // and steering it would just perturb the radius, which
        // snapRadialToGrid already looks after.
        if (m_circleMode != CircleMode::TwoPoint) return false;
        out = m_firstClick;
        return true;
    default:
        // Rectangle is axis-aligned by construction; Select/Trim/Dimension/
        // Text/Svg place no directed point.
        return false;
    }
}

glm::vec2 SketchTool::rectifyNearAxis(glm::vec2 target) const {
    // Directional inferences (perpendicular / parallel / tangent / axis /
    // angle) override grid snap by design - but when the inferred segment
    // comes out NEARLY axis-aligned, "nearly" is the bug: 1° over 80 mm is
    // a visibly crooked line the user never asked for, and every later
    // inference aligns to it, breeding more. Rule (Steve's): keep the
    // inference while it's genuinely slanted; once it gets close to
    // parallel with an axis, the axis wins - flatten exactly, and re-grid
    // the free coordinate so the endpoint is lattice-true again.
    glm::vec2 anchor;
    if (!directionalAnchor(anchor)) return target;
    glm::vec2 d = target - anchor;
    float len = glm::length(d);
    if (len < 1e-4f) return target;
    const float axisTol = glm::radians(4.0f) * angleScale();
    float ang = std::atan2(d.y, d.x);
    const float PI = static_cast<float>(M_PI);
    auto nearAng = [&](float ref) {
        float dd = std::abs(ang - ref);
        if (dd > PI) dd = 2.0f * PI - dd;
        return dd < axisTol;
    };
    const bool gridOn = m_snapToGridEnabled && m_gridStep > 0.0f;
    auto grid = [&](float v) {
        return gridOn ? std::round(v / m_gridStep) * m_gridStep : v;
    };
    // With grid on, only flatten genuinely sub-cell drift: if the segment ends
    // a full grid row (or more) off the axis, that's a deliberate 1/X-slope
    // line, not drift - leave it. Slightly over half a cell so the exact
    // boundary still flattens onto the axis grid line. Grid off keeps the pure
    // 4° rule. (Steve: a 1 mm rise over a long run must not snap to horizontal.)
    const float crossCap = gridOn ? m_gridStep * 0.5f + 1e-3f : 1e30f;
    if ((nearAng(0.0f) || nearAng(PI) || nearAng(-PI)) &&
        std::abs(target.y - anchor.y) < crossCap) {
        target.y = anchor.y;             // exactly horizontal
        target.x = grid(target.x);
    } else if ((nearAng(PI * 0.5f) || nearAng(-PI * 0.5f)) &&
               std::abs(target.x - anchor.x) < crossCap) {
        target.x = anchor.x;             // exactly vertical
        target.y = grid(target.y);
    }
    return target;
}

void SketchTool::updateHoverCharge(double tNow, glm::vec2 cursor) {
    // Only charge while actively placing a DIRECTED point at the Full or Max
    // tier - the charged reference exists to give perpendicular/axis guides off
    // the dwelt-on feature, which is meaningless where no direction is picked.
    glm::vec2 chargeAnchor;
    if (!m_sketch || !directionalAnchor(chargeAnchor) ||
        (m_inferenceLevel != InferenceLevel::Full &&
         m_inferenceLevel != InferenceLevel::Max)) {
        m_hoverCandidate = {};
        m_charged = {};
        return;
    }
    // Nearest chargeable reference within the hover band. Wider than the
    // endpoint-snap radius so you can charge by hovering NEAR a candidate
    // without landing exactly on top of it.
    // Candidates (priority by closeness, not by kind):
    //   - sketch points (vertices)
    //   - sketch line midpoints
    //   - host-face vertices ("corners")
    //   - host-face edge midpoints
    // The face-ref kinds give axis + perpendicular guides off the host
    // geometry without needing a sketch element there yet - they only
    // exist while the sketch is open, so the cyan ring is naturally
    // hidden in the regular 3D view.
    // Band scales with the grid but gently: the old 0.9x grid band plus a
    // 0.6x linger tolerance meant a SLOW drive-by anywhere near a candidate
    // charged it at coarse grid steps (zoomed out) - "latching to edges I
    // never hovered". Charging is a deliberate act: tighter catch, and the
    // linger tolerance below is a small fraction of a cell.
    const float band = pickTol(0.6f, 0.4f);
    ChargedRef best;
    float bestD = band;
    for (const auto& pt : m_sketch->getPoints()) {
        if (pt.fromText) continue;
        if (m_snapExcludePoints.count(pt.id)) continue;
        float d = glm::length(cursor - pt.pos);
        if (d < bestD) {
            bestD = d;
            best.kind = ChargedRef::Kind::SketchPoint;
            best.pos = pt.pos;
            best.sourceId = pt.id;
        }
    }
    for (const auto& ln : m_sketch->getLines()) {
        if (ln.fromText) continue;
        if (m_snapExcludePoints.count(ln.startPointId) ||
            m_snapExcludePoints.count(ln.endPointId)) continue;
        const SketchPoint* p1 = m_sketch->getPoint(ln.startPointId);
        const SketchPoint* p2 = m_sketch->getPoint(ln.endPointId);
        if (!p1 || !p2) continue;
        glm::vec2 mid = 0.5f * (p1->pos + p2->pos);
        float d = glm::length(cursor - mid);
        if (d < bestD) {
            bestD = d;
            best.kind = ChargedRef::Kind::SketchLineMid;
            best.pos = mid;
            best.sourceId = ln.id;
        }
    }
    for (const auto& fp : m_sketch->getFaceReferences().points) {
        float d = glm::length(cursor - fp);
        if (d < bestD) {
            bestD = d;
            best.kind = ChargedRef::Kind::FacePoint;
            best.pos = fp;
            best.sourceId = -1;
        }
    }
    for (const auto& fl : m_sketch->getFaceReferences().lines) {
        glm::vec2 mid = 0.5f * (fl.first + fl.second);
        float d = glm::length(cursor - mid);
        if (d < bestD) {
            bestD = d;
            best.kind = ChargedRef::Kind::FaceLineMid;
            best.pos = mid;
            best.sourceId = -1;
        }
    }
    if (best.kind == ChargedRef::Kind::None) {
        // Not hovering any candidate - keep whatever is already charged
        // (so the guide survives while you drag away to align against it).
        m_hoverCandidate = {};
        return;
    }
    // Dwell: cursor must linger ~0.3 s on the same candidate (without
    // wandering off it) before it charges. "Same candidate" = same kind
    // and same sourceId; FacePoint and FaceLineMid match by position
    // since they have no id.
    const double dwell = 0.30;
    const float  moveTol = pickTol(0.25f, 0.25f);
    bool sameCandidate =
        m_hoverCandidate.kind == best.kind &&
        ((best.sourceId >= 0 && m_hoverCandidate.sourceId == best.sourceId) ||
         (best.sourceId < 0  && glm::length(m_hoverCandidate.pos - best.pos) < 1e-4f));
    if (sameCandidate &&
        glm::length(cursor - m_hoverProbePos) < moveTol) {
        if (tNow - m_hoverProbeStart >= dwell) m_charged = best;
    } else {
        m_hoverCandidate = best;
        m_hoverProbeStart = tNow;
        m_hoverProbePos = cursor;
    }
}

// Full-inference curve snap (Steve's idea): instead of landing on the bare
// nearest point of a circle/arc, land where the curve crosses a grid LINE, so
// the snap is BOTH on-curve AND grid-aligned. The grid line is chosen by the
// local tangent so the crossing is well-defined:
//   • point near top/bottom (radius ~vertical, tangent ~horizontal) → nearest
//     VERTICAL grid line (x snapped to grid, y solved on the curve)
//   • point near the sides (radius ~horizontal, tangent ~vertical)  → nearest
//     HORIZONTAL grid line
//   • ~45° (radius diagonal) → whichever of the two crossings is nearer the
//     cursor, so the 45° point on a circle stays snappable.
// Returns false if no crossing lands within `band` of the cursor.
static bool snapCurveToGrid(glm::vec2 center, float radius, glm::vec2 pos,
                            float gridStep, float band, glm::vec2& out) {
    if (radius < 1e-6f || gridStep <= 0.0f) return false;
    glm::vec2 v = pos - center;
    float dist = glm::length(v);
    if (dist < 1e-6f) return false;
    glm::vec2 rdir = v / dist; // radius dir at nearest perimeter point

    auto vCross = [&](glm::vec2& res) -> bool {       // nearest vertical grid line
        float gx = std::round(pos.x / gridStep) * gridStep;
        float dx = gx - center.x;
        if (std::abs(dx) > radius) return false;
        float dy = std::sqrt(radius * radius - dx * dx);
        res = glm::vec2(gx, center.y + (pos.y >= center.y ? dy : -dy));
        return true;
    };
    auto hCross = [&](glm::vec2& res) -> bool {       // nearest horizontal grid line
        float gy = std::round(pos.y / gridStep) * gridStep;
        float dy = gy - center.y;
        if (std::abs(dy) > radius) return false;
        float dx = std::sqrt(radius * radius - dy * dy);
        res = glm::vec2(center.x + (pos.x >= center.x ? dx : -dx), gy);
        return true;
    };

    const float diagEps = 0.18f; // |rdir.x|≈|rdir.y| ⇒ ~45° (±7° band)
    glm::vec2 cand;
    bool ok = false;
    if (std::abs(rdir.y) - std::abs(rdir.x) > diagEps) {
        ok = vCross(cand);                            // tangent ~horizontal
    } else if (std::abs(rdir.x) - std::abs(rdir.y) > diagEps) {
        ok = hCross(cand);                            // tangent ~vertical
    } else {                                          // ~45°: nearer crossing
        glm::vec2 a, b;
        bool oa = vCross(a), ob = hCross(b);
        if (oa && ob) { cand = (glm::length(a - pos) <= glm::length(b - pos)) ? a : b; ok = true; }
        else if (oa) { cand = a; ok = true; }
        else if (ob) { cand = b; ok = true; }
    }
    if (!ok || glm::length(cand - pos) > band) return false;
    out = cand;
    return true;
}

// Rim snapping predates the guide overlay and drew nothing, so landing on a
// circle looked identical to landing nowhere. Publish a guide so it reads like
// every other inference - same diamond marker as On Line, its own label.
void SketchTool::noteRimGuide(glm::vec2 at, int curveId) const {
    m_activeInferences.push_back({InferenceGuide::OnCircle, at, at, curveId});
}

glm::vec2 SketchTool::snap(glm::vec2 pos) const {
    m_snapRimId = -1;
    // Fresh inference set every snap - the renderer treats this as "what's
    // active right now".
    m_activeInferences.clear();

    // Inference-level gates (sketch toolbar Full/Reduced/Off):
    //   Reduced == the classic inference set (everything below). Full adds the
    //   hover-charged references on top. Off keeps ONLY grid snap - every point
    //   snap (endpoints, incl. loop closure onto the chain start, plus face-
    //   reference vertices) is now gated too, so "inferences off" means the
    //   cursor never jumps to geometry (Steve: closing a triangle still snapped
    //   the last vertex to the start with inferences off - that IS an inference).
    //   allowSnaps       - endpoint / midpoint / on-line / face-ref snaps.
    //   allowDirectional - perp/parallel-to-prev, angle, on-line-extension,
    //                      tangent, axis-from-point. ON for both Full & Reduced.
    //   allowCharge      - hover-to-charge references (Full only).
    // MOVING existing geometry (the Select tool dragging points / lines): only
    // the point snaps - endpoints, midpoints, centres, and the axis-aligned
    // symmetry suggestion - apply. Alignment to any other point's X / Y, on-line,
    // line extensions, rim and the directional guides are for PLACING something
    // new. In a drag they pulled the cursor with no guide drawn (Select mode drops
    // the markers), so on a busy sketch a free move felt stuck to the grid even
    // with Snap to grid off (tester list 11-14-26, item 3).
    const bool moving = (m_mode == SketchToolMode::Select);
    // ...plus ONE thing that IS useful while moving a single point: lining it up
    // with another point's X or Y (level this vertex with that one). Single-point
    // drags only (m_snapExcludePoints is set just for those), Full / Max only, on
    // a tight pixel-sized band, and the guide is drawn so you can see what grabbed.
    const bool moveAlign = moving && !m_snapExcludePoints.empty() &&
                           (m_inferenceLevel == InferenceLevel::Full ||
                            m_inferenceLevel == InferenceLevel::Max);
    const bool allowSnaps       = (m_inferenceLevel != InferenceLevel::Off);
    const bool allowDirectional = (m_inferenceLevel != InferenceLevel::Off) && !moving;
    const bool allowCharge      = (m_inferenceLevel == InferenceLevel::Full ||
                                   m_inferenceLevel == InferenceLevel::Max);

    // Point snap radius. When grid snap is ACTIVE the band is tied PURELY to
    // the grid step (0.6× < one increment), so it can never reach past a
    // neighbouring grid intersection. The old absolute 0.25 mm floor meant a
    // fine grid was swamped by it: at a 0.1 mm grid a second point placed one
    // or two steps (0.1–0.2 mm) from the first snapped straight back onto it -
    // so nothing shorter than ~0.3 mm could be drawn, and an endpoint snap
    // hijacked the cursor within 0.3 mm of any point (Steve's report). Coarse
    // grids are unaffected (gridStep·0.6 already dominated the floor above
    // ~0.42 mm). Grid OFF: the cursor is freehand, so keep an absolute band to
    // grab endpoints reliably - deliberately NOT screen-scaled here (unlike
    // the on-line band below): widening this at low zoom would start pulling
    // in other, genuinely distinct nearby points as if they were the one
    // aimed at.
    // Master snap band - endpoints, midpoints, face centres, on-line and
    // extension guides all derive from it, so the touch widening flows to all.
    const bool gridSnapOnForBand = m_snapToGridEnabled && m_gridStep > 0.0f;
    float pointSnapThreshold =
        (gridSnapOnForBand ? tolStep() * 0.6f : 0.25f) * snapScale();
    float curveSnapThreshold = pointSnapThreshold; // same band for circle/arc perimeters

    // Without a sketch only grid snap can apply.
    if (!m_sketch) {
        if (!m_snapToGridEnabled || m_gridStep <= 0.0f) return pos;
        glm::vec2 r;
        r.x = std::round(pos.x / m_gridStep) * m_gridStep;
        r.y = std::round(pos.y / m_gridStep) * m_gridStep;
        return r;
    }

    // Nearest grid point distance, used so the circle/arc PERIMETER snaps
    // below only win when they sit closer to the cursor than the grid does
    // (grid-snap on). Endpoints still win outright - only the continuous
    // curve competes. (Steve: a rectangle corner dragged near a big circle
    // was snapping to the circle's edge instead of the grid intersection.)
    const bool gridActive = m_snapToGridEnabled && m_gridStep > 0.0f;
    float gridDist = 0.0f;
    if (gridActive) {
        glm::vec2 gp(std::round(pos.x / m_gridStep) * m_gridStep,
                     std::round(pos.y / m_gridStep) * m_gridStep);
        gridDist = glm::length(pos - gp);
    }

    // ─── PHASE 1: Hard point snaps (each early-returns) ──────────────────────
    // Points are unambiguous: there's a specific target to land on, nothing
    // to combine with. Endpoint → circle/arc perimeter → midpoint → face
    // centroid, in priority order.
    // Point snaps (endpoints) are an INFERENCE: gated OFF entirely when the
    // inference level is Off, so nothing captures the cursor - including loop
    // closure onto the chain start (Steve: closing a triangle still snapped
    // the last vertex to the start with inferences off). Grid snap at the end
    // of this function is independent and still applies when enabled.
    const auto& points = m_sketch->getPoints();
    if (allowSnaps) for (const auto& pt : points) {
        // During a drag, skip the points being moved - they'd snap to
        // their own starting position and lock the drag in place.
        if (m_snapExcludePoints.count(pt.id)) continue;
        // Don't SELF-WELD the active segment: while positioning the next
        // vertex, the point just placed (m_lastPointId - the segment's start /
        // previous chain vertex) must not capture the cursor, or the endpoint
        // band welds the new point straight back onto it and you can't draw a
        // segment shorter than the band. This is grid-INDEPENDENT (the band is
        // 0.25 mm even with snap off), which is why Steve couldn't make a line
        // under ~0.25 mm with grid AND inferences both off. Loop closure welds
        // to the CHAIN start (m_chainStartPointId - a different id after the
        // first segment), so auto-close is unaffected.
        if (m_isPlacing && m_lastPointId >= 0 && pt.id == m_lastPointId) continue;
        // Glyph vertices are never snap targets - a word is hundreds of
        // points and drawing near text was impossible.
        if (pt.fromText) continue;
        if (glm::length(pos - pt.pos) < pointSnapThreshold) {
            m_activeInferences.push_back({InferenceGuide::Endpoint, pt.pos, pt.pos, pt.id});
            return pt.pos;
        }
    }
    // Face-reference points (vertices and curve samples from the host face).
    // Same endpoint inference, just sourced from the 3D geometry the sketch
    // was started on. refId of -1 since these aren't sketch points. Gated with
    // the sketch-point snaps above (inferences Off → no capture).
    if (allowSnaps) for (const auto& fp : m_sketch->getFaceReferences().points) {
        if (glm::length(pos - fp) < pointSnapThreshold) {
            m_activeInferences.push_back({InferenceGuide::Endpoint, fp, fp, -1});
            return fp;
        }
    }
    const auto& circles = m_sketch->getCircles();
    for (const auto& c : circles) {
        if (moving) break;
        const SketchPoint* center = m_sketch->getPoint(c.centerPointId);
        if (!center) continue;
        glm::vec2 v = pos - center->pos;
        float dist = glm::length(v);
        if (dist < 1e-6f) continue;
        float r = static_cast<float>(c.radius);
        if (std::abs(dist - r) < curveSnapThreshold) {
            // Off: curve perimeter never snaps (endpoint + grid only).
            if (m_inferenceLevel == InferenceLevel::Off) continue;
            // Full / Max: land where the curve crosses a grid line (on-curve
            // AND grid-aligned). Falls through to the plain perimeter point if
            // no grid crossing sits near the cursor.
            if ((m_inferenceLevel == InferenceLevel::Full ||
                 m_inferenceLevel == InferenceLevel::Max) && gridActive) {
                glm::vec2 gc;
                if (snapCurveToGrid(center->pos, r, pos, m_gridStep,
                                    std::max(curveSnapThreshold, tolStep() * 0.6f), gc))
                    { m_snapRimId = c.id; noteRimGuide(gc, c.id); return gc; }
            }
            // Reduced (and Full/Max fallback): grid wins ties - only land on the
            // bare perimeter when it's genuinely closer than the nearest grid pt.
            if (gridActive && std::abs(dist - r) >= gridDist) continue;
            m_snapRimId = c.id;
            { const glm::vec2 rp = center->pos + (v / dist) * r;
              noteRimGuide(rp, c.id); return rp; }
        }
    }
    const auto& arcs = m_sketch->getArcs();
    for (const auto& a : arcs) {
        if (moving) break;
        const SketchPoint* center = m_sketch->getPoint(a.centerPointId);
        const SketchPoint* spt   = m_sketch->getPoint(a.startPointId);
        const SketchPoint* ept   = m_sketch->getPoint(a.endPointId);
        if (!center || !spt || !ept) continue;
        glm::vec2 v = pos - center->pos;
        float dist = glm::length(v);
        if (dist < 1e-6f) continue;
        float r = static_cast<float>(a.radius);
        if (std::abs(dist - r) < curveSnapThreshold) {
            if (m_inferenceLevel == InferenceLevel::Off) continue;

            // Compute arc span so perimeter snaps are limited to the actual arc,
            // not the extended full circle. Same convention as the midpoint calc.
            const float TWO_PI = 2.0f * static_cast<float>(M_PI);
            float startA = std::atan2(spt->pos.y - center->pos.y,
                                      spt->pos.x - center->pos.x);
            float sweep  = std::atan2(ept->pos.y - center->pos.y,
                                      ept->pos.x - center->pos.x) - startA;
            while (sweep < 0.0f)    sweep += TWO_PI;
            while (sweep >= TWO_PI) sweep -= TWO_PI;
            // Skip if cursor is not within the arc's angular span.
            float cursorA = std::atan2(v.y, v.x) - startA;
            while (cursorA < 0.0f)    cursorA += TWO_PI;
            while (cursorA >= TWO_PI) cursorA -= TWO_PI;
            if (cursorA > sweep) continue;

            if ((m_inferenceLevel == InferenceLevel::Full ||
                 m_inferenceLevel == InferenceLevel::Max) && gridActive) {
                glm::vec2 gc;
                if (snapCurveToGrid(center->pos, r, pos, m_gridStep,
                                    std::max(curveSnapThreshold, tolStep() * 0.6f), gc)) {
                    // Accept grid crossing only when it lies on the arc.
                    float gcA = std::atan2(gc.y - center->pos.y,
                                           gc.x - center->pos.x) - startA;
                    while (gcA < 0.0f)    gcA += TWO_PI;
                    while (gcA >= TWO_PI) gcA -= TWO_PI;
                    if (gcA <= sweep) { m_snapRimId = a.id; noteRimGuide(gc, a.id); return gc; }
                }
                // No grid crossing on the arc - fall through to the plain
                // perimeter point so arcs behave like circles (any on-arc point
                // is reachable even when no grid line crosses the arc span).
                m_snapRimId = a.id;
                { const glm::vec2 rp = center->pos + (v / dist) * r;
                  noteRimGuide(rp, a.id); return rp; }
            }
            if (gridActive && std::abs(dist - r) >= gridDist) continue;
            m_snapRimId = a.id;
            { const glm::vec2 rp = center->pos + (v / dist) * r;
              noteRimGuide(rp, a.id); return rp; }
        }
    }
    // Face-reference circular / arc edges - continuous perimeter snapping for
    // in-plane host/neighbour circles (hole rims, fillet arcs). Mirrors the
    // sketch-circle behaviour: grid wins ties; never fires when inference is Off.
    if (m_inferenceLevel != InferenceLevel::Off && !moving) {
        const float TWO_PI = 2.0f * static_cast<float>(M_PI);
        for (const auto& fc : m_sketch->getFaceReferences().circles) {
            glm::vec2 v = pos - fc.center;
            float dist = glm::length(v);
            if (dist < 1e-6f) continue;
            if (std::abs(dist - fc.radius) >= curveSnapThreshold) continue;
            // Honour the arc's angular span (full circles have sweep == 2*PI).
            if (fc.sweep < TWO_PI - 1e-3f) {
                float a = std::atan2(v.y, v.x) - fc.startAngle;
                while (a < 0.0f)    a += TWO_PI;
                while (a >= TWO_PI) a -= TWO_PI;
                if (a > fc.sweep) continue;
            }
            if (gridActive && std::abs(dist - fc.radius) >= gridDist) continue;
            return fc.center + (v / dist) * fc.radius;
        }
    }
    // Line midpoints (matches the green dots drawn by the renderer).
    const auto& lines = m_sketch->getLines();
    for (const auto& ln : lines) {
        if (ln.fromText) continue;
        if (m_snapExcludePoints.count(ln.startPointId) ||
            m_snapExcludePoints.count(ln.endPointId)) continue;
        const SketchPoint* p1 = m_sketch->getPoint(ln.startPointId);
        const SketchPoint* p2 = m_sketch->getPoint(ln.endPointId);
        if (!p1 || !p2) continue;
        glm::vec2 mid = 0.5f * (p1->pos + p2->pos);
        if (allowSnaps && glm::length(pos - mid) < pointSnapThreshold) {
            m_activeInferences.push_back({InferenceGuide::Midpoint, mid, mid, ln.id});
            return mid;
        }
    }
    // Face-reference line midpoints.
    for (const auto& fl : m_sketch->getFaceReferences().lines) {
        glm::vec2 mid = 0.5f * (fl.first + fl.second);
        if (allowSnaps && glm::length(pos - mid) < pointSnapThreshold) {
            m_activeInferences.push_back({InferenceGuide::Midpoint, mid, mid, -1});
            return mid;
        }
    }
    // Arc midpoints.
    for (const auto& a : arcs) {
        const SketchPoint* center = m_sketch->getPoint(a.centerPointId);
        const SketchPoint* s = m_sketch->getPoint(a.startPointId);
        const SketchPoint* e = m_sketch->getPoint(a.endPointId);
        if (!center || !s || !e) continue;
        float startA = std::atan2(s->pos.y - center->pos.y, s->pos.x - center->pos.x);
        float endA = std::atan2(e->pos.y - center->pos.y, e->pos.x - center->pos.x);
        const float TWO_PI = 2.0f * static_cast<float>(M_PI);
        float sweep = endA - startA;
        while (sweep < 0.0f) sweep += TWO_PI;
        while (sweep >= TWO_PI) sweep -= TWO_PI;
        float midA = startA + sweep * 0.5f;
        glm::vec2 mid = center->pos + glm::vec2(std::cos(midA), std::sin(midA))
                                        * static_cast<float>(a.radius);
        if (allowSnaps && glm::length(pos - mid) < pointSnapThreshold) return mid;
    }
    // Centres of face-reference circles (hole rims, and the crest arcs of a
    // threaded rod's cap): the TRUE axis point. Runs before the centroid
    // snap below - on an asymmetric face (thread runout bites a chunk out
    // of a cap) the area centroid sits visibly OFF the axis, and Steve
    // hunting the cylinder centre kept landing on that shifted point.
    if (allowSnaps && m_inferenceLevel != InferenceLevel::Off) {
        for (const auto& fc : m_sketch->getFaceReferences().circles) {
            if (glm::length(pos - fc.center) < pointSnapThreshold)
                return fc.center;
        }
    }
    // The host body's TRUE centre (thread axis ∩ sketch plane, recomputed on
    // every sketch entry - new AND re-edit). It outranks the area centroid,
    // and while it exists the centroid snap is suppressed ENTIRELY: on a
    // threaded cap the centroid sits ~0.3mm off-axis, and with both points
    // live the snap flip-flopped between them ("face center vs object
    // center"), grabbing the wrong one whenever the cursor leaned its way.
    glm::vec2 trueCenter;
    const bool hasTrueCenter = m_sketch->getCenterPoint(trueCenter);
    if (allowSnaps && hasTrueCenter &&
        glm::length(pos - trueCenter) < pointSnapThreshold) {
        return trueCenter;
    }
    // Host face centroid (if sketch was started on a face) - only when no
    // true centre is known.
    glm::vec2 faceCenter;
    if (allowSnaps && !hasTrueCenter &&
        m_sketch->getSourceFaceCentroid(faceCenter) &&
        glm::length(pos - faceCenter) < pointSnapThreshold) {
        return faceCenter;
    }

    // Symmetry: snap to the MIRROR image of an existing point across a candidate
    // axis, so you can place geometry symmetric to the other side (the 4th
    // corner hole mirrors the others; an internal feature mirrors across the
    // centreline). Full / Max only - it's a richer guide, off at Reduced. Axes:
    //   • the sketch's bounding-box vertical & horizontal centrelines, and
    //   • any axis-aligned existing line (a centreline the user drew).
    // Only axis-aligned mirrors, so the snapped point keeps the source's other
    // coordinate - predictable and low-noise. Runs after the hard point snaps,
    // so landing exactly on an existing point still wins.
    if (m_inferenceLevel == InferenceLevel::Full ||
        m_inferenceLevel == InferenceLevel::Max) {
        std::vector<const SketchPoint*> pv;
        float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
        for (const auto& pt : points) {
            if (m_snapExcludePoints.count(pt.id) || pt.fromText) continue;
            pv.push_back(&pt);
            minX = std::min(minX, pt.pos.x); maxX = std::max(maxX, pt.pos.x);
            minY = std::min(minY, pt.pos.y); maxY = std::max(maxY, pt.pos.y);
        }
        // Skip pathologically large sketches (text/dense splines) - symmetry
        // inference there is rarely the intent and the scan would add up.
        if (pv.size() >= 2 && pv.size() <= 200) {
            float bestD = pointSnapThreshold;
            glm::vec2 bestPos = pos, bestSrc(0);
            int bestSrcId = -1;
            bool found = false;
            // DRAW-TIME symmetry, anchored at the LAST placed point of the
            // in-progress chain: the useful suggestions while drawing are the
            // previous point mirrored across the vertical/horizontal line
            // through the anchor (a symmetric V / arch) and its point
            // reflection through the anchor (a smooth S). The bbox-centreline
            // mirrors below can't express these - with two points they only
            // ever suggest the degenerate bbox corner.
            {
                glm::vec2 L(0), prev(0);
                int prevId = -1;
                bool haveChain = false;
                if (m_mode == SketchToolMode::Spline &&
                    m_splinePoints.size() >= 2) {
                    const SketchPoint* pL =
                        m_sketch->getPoint(m_splinePoints.back());
                    const SketchPoint* pP =
                        m_sketch->getPoint(m_splinePoints[m_splinePoints.size() - 2]);
                    if (pL && pP) {
                        L = pL->pos; prev = pP->pos;
                        prevId = pP->id; haveChain = true;
                    }
                } else if (m_mode == SketchToolMode::Line && m_isPlacing &&
                           m_lastPointId >= 0) {
                    // The chain anchor is the current segment start; the
                    // previous vertex is the other end of the newest line
                    // ending there.
                    const SketchPoint* pL = m_sketch->getPoint(m_lastPointId);
                    if (pL) {
                        const auto& lns = m_sketch->getLines();
                        for (auto it = lns.rbegin(); it != lns.rend(); ++it) {
                            int other = -1;
                            if (it->endPointId == m_lastPointId) other = it->startPointId;
                            else if (it->startPointId == m_lastPointId) other = it->endPointId;
                            if (other < 0) continue;
                            const SketchPoint* pP = m_sketch->getPoint(other);
                            if (!pP) continue;
                            L = pL->pos; prev = pP->pos;
                            prevId = pP->id; haveChain = true;
                            break;
                        }
                    }
                }
                if (haveChain) {
                    const glm::vec2 cand[3] = {
                        {2.0f * L.x - prev.x, prev.y},            // mirror across vertical through L
                        {prev.x, 2.0f * L.y - prev.y},            // mirror across horizontal through L
                        {2.0f * L.x - prev.x, 2.0f * L.y - prev.y} // point reflection through L (S)
                    };
                    for (const glm::vec2& m : cand) {
                        if (glm::length(m - prev) < 1e-4f) continue; // degenerate
                        float d = glm::length(pos - m);
                        if (d < bestD) {
                            bestD = d; bestPos = m; bestSrc = prev;
                            bestSrcId = prevId; found = true;
                        }
                    }
                }
            }
            auto tryVertical = [&](float axisX) {
                for (const SketchPoint* b : pv) {
                    if (std::abs(b->pos.x - axisX) < 1e-4f) continue; // on axis
                    glm::vec2 m(2.0f * axisX - b->pos.x, b->pos.y);
                    float d = glm::length(pos - m);
                    if (d < bestD) {
                        bestD = d; bestPos = m; bestSrc = b->pos;
                        bestSrcId = b->id; found = true;
                    }
                }
            };
            auto tryHorizontal = [&](float axisY) {
                for (const SketchPoint* b : pv) {
                    if (std::abs(b->pos.y - axisY) < 1e-4f) continue;
                    glm::vec2 m(b->pos.x, 2.0f * axisY - b->pos.y);
                    float d = glm::length(pos - m);
                    if (d < bestD) {
                        bestD = d; bestPos = m; bestSrc = b->pos;
                        bestSrcId = b->id; found = true;
                    }
                }
            };
            // Bounding-box centrelines - only with 3+ points; with two, the
            // centreline mirror is ALWAYS the degenerate bbox corner (level
            // with one point, above the other), which reads as noise.
            if (pv.size() >= 3) {
                tryVertical((minX + maxX) * 0.5f);
                tryHorizontal((minY + maxY) * 0.5f);
            }
            // Axis-aligned existing lines as mirror axes.
            for (const auto& ln : lines) {
                if (ln.fromText) continue;
                const SketchPoint* a = m_sketch->getPoint(ln.startPointId);
                const SketchPoint* b = m_sketch->getPoint(ln.endPointId);
                if (!a || !b) continue;
                if (std::abs(a->pos.x - b->pos.x) < 1e-4f) tryVertical(a->pos.x);
                else if (std::abs(a->pos.y - b->pos.y) < 1e-4f) tryHorizontal(a->pos.y);
            }
            if (found) {
                // Guide pairs the source with its mirror (a dashed line crossing
                // the axis); the label names it "Symmetry".
                m_activeInferences.push_back(
                    {InferenceGuide::Symmetry, bestSrc, bestPos, bestSrcId});
                return bestPos;
            }
        }
    }

    // ─── PHASE 2: Collect line-shaped inference candidates ───────────────────
    // Every inference whose shape is a LINE (not a point) registers itself
    // here rather than snapping immediately. The resolver in phase 3 picks
    // either the intersection of two candidates or a single projection - so
    // "perpendicular to charged point AND on edge" lands on the actual
    // crossing instead of one displacing the other.
    // (Steve's rule: two inferences should take hold at once when they
    //  line up at a desirable point.)
    struct LineCand {
        glm::vec2 anchor;          // point on the line
        glm::vec2 dir;             // unit direction
        InferenceGuide::Kind kind;
        int refId;
        glm::vec2 visFrom;         // "from" anchor for the rendered guide line
        bool isSegment;            // if true, t∈[0,segLen] required for snaps & intersections
        float segLen;
        glm::vec2 proj;            // cursor's projection onto this line
        float perpDist;            // |proj - pos|
        // Can fire as the LONE snap? Incidental axis-from-point is false -
        // sketch points + face vertices are dense and a standalone guide
        // for every drift was visual noise. Such cands still participate
        // in pair-intersection (as one half of a useful composite).
        bool standaloneAllowed;
        // False only for an on-SPLINE contact: `dir` there is just the local
        // secant of one sampled polyline segment, not the true tangent, so
        // gridAlongLine's walk-along-dir-to-hit-the-lattice drifts off the
        // real curve (the spline bends away from that straight secant) -
        // exactly the "close but not quite on it" miss this field exists to
        // avoid. Defaults true (an aggregate with a default member
        // initializer fills in unspecified trailing fields), so every OTHER
        // candidate site - real lines, face-ref edges, perpendicular/
        // parallel/tangent/axis guides - is unaffected and keeps the exact
        // walk it already relied on.
        bool exactDirection = true;
    };
    std::vector<LineCand> cands;

    // Axis-from-point guide band - same grid-relative treatment as the point
    // snap above: with grid snap on, an absolute 0.2 mm floor would fire a
    // horizontal/vertical guide off a point within 0.2 mm on a fine grid,
    // hijacking the cursor within one increment. Tie it to the grid instead.
    float axisThresh         = (gridActive ? tolStep() * 0.3f : 0.2f);
    // Moving a point: a few SCREEN pixels, never more than the band above. A band
    // in millimetres is huge when zoomed in and tiny zoomed out; pixels feel the
    // same at every zoom, and on a busy sketch a wider one is a magnet everywhere.
    if (moveAlign && m_mmPerPixel > 0.0f)
        axisThresh = std::min(axisThresh, kAlignPx * m_mmPerPixel);
    // Unlike point-to-point snapping above, this band is testing distance to
    // a CURVE, not to a small set of discrete candidate points - there's no
    // "other nearby line" to confuse it with in the way a second nearby point
    // can confuse a vertex-weld. As a flat fraction of pointSnapThreshold it
    // shrinks to sub-pixel at low zoom (e.g. on an 80 mm part viewed whole),
    // so a click that lands visually dead-on a line or spline can still miss
    // the band: no split point is registered, and the loop it was meant to
    // close never does. Floor it in screen pixels too, same shape as
    // findCoincidentPoint's weld radius (deliberate-aim tier: kWeldRadiusPx,
    // not the looser kPointingRadiusPx) - registering a point ON a curve
    // joins topology, same as welding one onto another point.
    const float onLineThresh =
        std::max(pointSnapThreshold * 0.7f,
                 std::min(kWeldRadiusPx * m_mmPerPixel, kWeldRadiusCapMm));
    const float extThresh    = pointSnapThreshold * 0.6f;
    // POSITIONAL cap on directional / charged inferences: fires-checks are
    // ANGULAR for those, so capture distance grows with segment length (3°
    // at 100 mm = 5 mm of cursor theft). An inference may only pull the
    // cursor a short distance from where the user actually is. Grid-relative
    // when snap is on (same reasoning as the point/axis bands): the old
    // absolute 1.5 mm floor let a directional guide yank the cursor ~1.5 mm -
    // 15 increments at a 0.1 mm grid - so once the (now tight) endpoint band
    // stopped grabbing, these took over and the preview wouldn't start until
    // ~1.3 mm out. Tie the pull to the grid so it can't reach past ~1.5
    // increments; coarse grids and grid-off keep the absolute cap.
    const float posCap       = (gridActive ? tolStep() * 1.5f : 1.5f);

    // On-line: cursor's perpendicular projection lands within an existing
    // sketch segment.
    if (allowSnaps && !moving) {
        for (const auto& ln : lines) {
            // fromText (SVG-import / Text-tool) segments ARE valid on-edge
            // targets: landing a point on an imported outline is how you anchor
            // new geometry to it and close an extrudable region against it
            // (Sketch::buildWires then splits the segment at the contact point,
            // so the loop-walker can route the new loop through it). They stay
            // excluded from endpoint/midpoint/symmetry snaps and every
            // directional guide, so a dense outline never spams inference - only
            // this perpendicular on-edge landing, cheap and unambiguous, fires.
            if (m_snapExcludePoints.count(ln.startPointId) ||
                m_snapExcludePoints.count(ln.endPointId)) continue;
            const SketchPoint* p1 = m_sketch->getPoint(ln.startPointId);
            const SketchPoint* p2 = m_sketch->getPoint(ln.endPointId);
            if (!p1 || !p2) continue;
            glm::vec2 ab = p2->pos - p1->pos;
            float len = glm::length(ab);
            if (len < 1e-6f) continue;
            glm::vec2 dir = ab / len;
            float t = glm::dot(pos - p1->pos, dir);
            float tClamped = glm::clamp(t, 0.0f, len);
            glm::vec2 proj = p1->pos + dir * tClamped;
            float d = glm::distance(pos, proj);
            if (d < onLineThresh) {
                cands.push_back({p1->pos, dir, InferenceGuide::OnLine, ln.id,
                                 proj, true, len, proj, d, true});
            }
        }
        // Face-ref straight edges.
        for (const auto& fl : m_sketch->getFaceReferences().lines) {
            glm::vec2 ab = fl.second - fl.first;
            float len = glm::length(ab);
            if (len < 1e-6f) continue;
            glm::vec2 dir = ab / len;
            float t = glm::dot(pos - fl.first, dir);
            float tClamped = glm::clamp(t, 0.0f, len);
            glm::vec2 proj = fl.first + dir * tClamped;
            float d = glm::distance(pos, proj);
            if (d < onLineThresh) {
                cands.push_back({fl.first, dir, InferenceGuide::OnLine, -1,
                                 proj, true, len, proj, d, true});
            }
        }
        // On-spline: cursor's projection lands anywhere along a spline curve.
        // Splines were invisible to snapping, so you couldn't anchor a line onto
        // an imported cursive stroke. Project onto the sampled curve and register
        // the hit with the LOCAL tangent so it resolves like an on-edge landing;
        // a line drawn across the region then divides it via the region splitter.
        for (const auto& sp : m_sketch->getSplines()) {
            if (sp.isConstruction || sp.controlPointIds.size() < 2) continue;
            bool excluded = false;
            for (int cpid : sp.controlPointIds)
                if (m_snapExcludePoints.count(cpid)) { excluded = true; break; }
            if (excluded) continue;
            std::vector<glm::vec2> samp = m_sketch->sampleSpline2D(sp, 24); // match buildWires
            float bestD = onLineThresh; glm::vec2 bestProj(0.0f), bestDir(1.0f, 0.0f);
            bool found = false;
            for (size_t k = 0; k + 1 < samp.size(); ++k) {
                glm::vec2 a = samp[k], b = samp[k + 1], ab = b - a;
                float len = glm::length(ab);
                if (len < 1e-6f) continue;
                glm::vec2 dir = ab / len;
                float t = glm::clamp(glm::dot(pos - a, dir), 0.0f, len);
                glm::vec2 proj = a + dir * t;
                float d = glm::distance(pos, proj);
                if (d < bestD) { bestD = d; bestProj = proj; bestDir = dir; found = true; }
            }
            if (found) {
                cands.push_back({bestProj, bestDir, InferenceGuide::OnLine, -1,
                                 bestProj, true, onLineThresh * 4.0f, bestProj, bestD, true,
                                 /*exactDirection=*/false});
            }
        }
    }

    // On-line-extension: cursor lies on the infinite line through an
    // existing segment, but OUTSIDE the segment's endpoints.
    if (allowDirectional) {
        for (const auto& ln : lines) {
            if (ln.fromText) continue;
            if (m_snapExcludePoints.count(ln.startPointId) ||
                m_snapExcludePoints.count(ln.endPointId)) continue;
            const SketchPoint* p1 = m_sketch->getPoint(ln.startPointId);
            const SketchPoint* p2 = m_sketch->getPoint(ln.endPointId);
            if (!p1 || !p2) continue;
            glm::vec2 ab = p2->pos - p1->pos;
            float len = glm::length(ab);
            if (len < 1e-6f) continue;
            glm::vec2 dir = ab / len;
            float t = glm::dot(pos - p1->pos, dir);
            if (t >= 0.0f && t <= len) continue; // in-segment handled by on-line above
            glm::vec2 proj = p1->pos + dir * t;
            float d = glm::distance(pos, proj);
            if (d < extThresh) {
                // Visual anchor: existing segment's midpoint, so the dashed
                // "extension" overlay draws the whole infinite line cleanly
                // through both the segment and the snapped cursor.
                glm::vec2 visFrom = 0.5f * (p1->pos + p2->pos);
                cands.push_back({p1->pos, dir, InferenceGuide::OnLineExtension,
                                 ln.id, visFrom, false, 0.0f, proj, d, true});
            }
        }
    }

    // Axis-from-point: each near sketch / face-ref point pushes its vertical
    // and/or horizontal guide. Multiple points contribute - cursor can be
    // near two points' axes at once and intersect them.
    // Marked standaloneAllowed=false: cursor is almost always incidentally
    // aligned with SOMEONE's coord, so a lone guide for every drift was
    // noise. They still serve as one half of a pair-intersection (the
    // "axis-from-point + perp-to-prev" composite this code originally
    // handled inline via applyDirLock).
    // Includes the chain anchor itself - drawing horizontal / vertical FROM
    // the anchor is one of the most common cases. Dragged points are
    // skipped (a guide from a point to itself is meaningless).
    // Before the FIRST point of an item there's no chain guide to pair with, so
    // a lone axis-from-point alignment would never fire - yet aligning the start
    // point to an existing vertex's X/Y is exactly what you want there. Let these
    // stand alone pre-placement (Full / Max only). During placement they stay
    // pair-only (standaloneAllowed=false) to avoid the "aligned with someone's
    // coord on every drift" noise the comment above describes.
    const bool preStartAxis =
        !m_isPlacing && (m_inferenceLevel == InferenceLevel::Full ||
                         m_inferenceLevel == InferenceLevel::Max);
    if (allowDirectional || moveAlign) {
        for (const auto& pt : m_sketch->getPoints()) {
            if (m_snapExcludePoints.count(pt.id)) continue;
            if (pt.fromText) continue;
            // Charged ref is added with bigger tolerance + standaloneAllowed
            // by the charged block below - skip here to avoid two cands for
            // the same line. Only matters when the charged ref IS this sketch
            // point; midpoint / face-ref charged kinds don't shadow this pt.
            if (allowCharge &&
                m_charged.kind == ChargedRef::Kind::SketchPoint &&
                pt.id == m_charged.sourceId) continue;
            float dX = std::abs(pos.x - pt.pos.x);
            float dY = std::abs(pos.y - pt.pos.y);
            if (dX < axisThresh) {
                glm::vec2 proj(pt.pos.x, pos.y);
                cands.push_back({pt.pos, glm::vec2(0,1), InferenceGuide::AxisVFromPoint,
                                 pt.id, pt.pos, false, 0.0f, proj, dX, preStartAxis});
            }
            if (dY < axisThresh) {
                glm::vec2 proj(pos.x, pt.pos.y);
                cands.push_back({pt.pos, glm::vec2(1,0), InferenceGuide::AxisHFromPoint,
                                 pt.id, pt.pos, false, 0.0f, proj, dY, preStartAxis});
            }
        }
        for (const auto& fp : m_sketch->getFaceReferences().points) {
            float dX = std::abs(pos.x - fp.x);
            float dY = std::abs(pos.y - fp.y);
            if (dX < axisThresh) {
                glm::vec2 proj(fp.x, pos.y);
                cands.push_back({fp, glm::vec2(0,1), InferenceGuide::AxisVFromPoint,
                                 -1, fp, false, 0.0f, proj, dX, preStartAxis});
            }
            if (dY < axisThresh) {
                glm::vec2 proj(pos.x, fp.y);
                cands.push_back({fp, glm::vec2(1,0), InferenceGuide::AxisHFromPoint,
                                 -1, fp, false, 0.0f, proj, dY, preStartAxis});
            }
        }
    }

    // Perpendicular / parallel to previous: within ~5° of perp or parallel
    // to the chain's last committed segment, anchored at the current first
    // click. Geometrically mutually exclusive - whichever is closer fires.
    glm::vec2 dirAnchor;
    const bool haveDirAnchor = directionalAnchor(dirAnchor);
    // m_hasPrevLineDir is the mode guard here: only the Line chain and the
    // spline control polygon ever set it, and setMode clears it, so an arc or
    // polygon can never inherit a previous leg from an earlier draw.
    if (allowDirectional && haveDirAnchor && m_hasPrevLineDir) {
        glm::vec2 perpDir(-m_prevLineDir.y, m_prevLineDir.x);
        glm::vec2 parDir = m_prevLineDir;
        glm::vec2 v = pos - dirAnchor;
        float len = glm::length(v);
        if (len > 1e-6f) {
            glm::vec2 perpProj = dirAnchor + perpDir * glm::dot(v, perpDir);
            glm::vec2 parProj  = dirAnchor + parDir  * glm::dot(v, parDir);
            float perpOffset = glm::distance(pos, perpProj);
            float parOffset  = glm::distance(pos, parProj);
            // Within ~5° (sin5° ≈ 0.087) of perp / parallel, OR within
            // axisThresh in absolute world units - whichever is more
            // generous at this segment length. Capped at one grid/tolerance
            // step: uncapped, 0.087*len grows without bound on a long leg,
            // and past ~17 steps of draw it was only ever checked against
            // the shared, looser posCap plateau (1.5 steps) in the resolver
            // below - so a real parallel/perpendicular intent could hold the
            // cursor captive for over a full grid square before releasing it
            // (Steve, 2026-09-26: "it shouldn't have that much sway"). The
            // guide still has real purpose at any length; it just shouldn't
            // need a wider escape than the grid you're drawing against.
            float tol = std::min(std::max(axisThresh, 0.087f * len), tolStep())
                        * angleScale();
            bool perpClose = perpOffset < tol;
            bool parClose  = parOffset  < tol;
            if (perpClose && (!parClose || perpOffset <= parOffset)) {
                cands.push_back({dirAnchor, perpDir, InferenceGuide::PerpToPrev,
                                 -1, dirAnchor, false, 0.0f, perpProj, perpOffset, true});
            } else if (parClose) {
                cands.push_back({dirAnchor, parDir, InferenceGuide::ParallelToPrev,
                                 -1, dirAnchor, false, 0.0f, parProj, parOffset, true});
            }
        }
    }

    // Tangent-to-circle / arc: cursor direction from anchor within ~3° of
    // a tangent ray to a circle/arc. The BEST-fitting curve wins - with two
    // holes near the cursor, first-match-wins latched onto whichever happened
    // to be earlier in the list rather than the one being aimed at.
    if (allowDirectional && haveDirAnchor) {
        glm::vec2 v = pos - dirAnchor;
        float len = glm::length(v);
        if (len > 0.5f) {
            float cursorAngle = std::atan2(v.y, v.x);
            const float angTol = 3.0f * static_cast<float>(M_PI) / 180.0f * angleScale();
            const float TWO_PI = 2.0f * static_cast<float>(M_PI);
            auto angDiff = [&](float a, float b) {
                float d = std::fmod(std::abs(a - b), TWO_PI);
                if (d > static_cast<float>(M_PI)) d = TWO_PI - d;
                return d;
            };
            float bestFit = angTol;
            bool  haveFit = false;
            glm::vec2 bestDir(1.0f, 0.0f);
            int   bestRef = -1;
            // Every curve kind ends up here: a candidate tangent RAY leaving
            // the anchor, keyed by how far the cursor is off it.
            auto considerRay = [&](float ang, int refId) {
                const float delta = angDiff(cursorAngle, ang);
                if (delta >= bestFit) return;
                bestFit = delta;
                bestDir = glm::vec2(std::cos(ang), std::sin(ang));
                bestRef = refId;
                haveFit = true;
            };
            // `span` non-null limits the tangency POINT to a real arc: an arc
            // is not its full circle, and a guide tangent to the phantom part
            // of the circle points at geometry that isn't there.
            struct ArcSpan { float startA; float sweep; };
            auto checkTangent = [&](glm::vec2 cpos, double cradius, int refId,
                                    const ArcSpan* span) {
                const float R = static_cast<float>(cradius);
                if (R <= 1e-6f) return;
                glm::vec2 toC = cpos - dirAnchor;
                float D = glm::length(toC);
                // Only an anchor strictly INSIDE the circle has no tangent
                // through it. ON the rim there is exactly one, and the
                // two-tangent formula degenerates cleanly onto it -
                // asin(R/D) = asin(1) = 90° off the radius, both ways. That
                // is the case people actually mean by "tangent" (start the
                // line on the circle and run it off tangentially, or carry on
                // tangentially from the end of an arc), and the old
                // `D <= R` guard threw away every one of them: it fired only
                // for an anchor standing clear of the curve. asin's argument
                // is clamped because at D == R float error can push R/D a hair
                // over 1 and hand back a NaN.
                if (D < R - 1e-3f || D < 1e-6f) return;
                float baseAngle = std::atan2(toC.y, toC.x);
                float tangentOffset = std::asin(std::min(1.0f, R / D));
                // Distance from the anchor to the point of tangency; 0 when the
                // anchor is itself on the rim.
                float tanLen = std::sqrt(std::max(0.0f, D * D - R * R));
                for (int s = 0; s < 2; ++s) {
                    const float ang = (s == 0) ? baseAngle + tangentOffset
                                               : baseAngle - tangentOffset;
                    if (span) {
                        const glm::vec2 tDir(std::cos(ang), std::sin(ang));
                        const glm::vec2 T = dirAnchor + tDir * tanLen;
                        float tA = std::atan2(T.y - cpos.y, T.x - cpos.x) - span->startA;
                        while (tA < 0.0f)     tA += TWO_PI;
                        while (tA >= TWO_PI)  tA -= TWO_PI;
                        if (tA > span->sweep + 1e-4f) continue;
                    }
                    considerRay(ang, refId);
                }
            };
            for (const auto& circle : m_sketch->getCircles()) {
                const SketchPoint* center = m_sketch->getPoint(circle.centerPointId);
                if (center) checkTangent(center->pos, circle.radius, circle.id, nullptr);
            }
            for (const auto& arc : m_sketch->getArcs()) {
                const SketchPoint* center = m_sketch->getPoint(arc.centerPointId);
                const SketchPoint* spt    = m_sketch->getPoint(arc.startPointId);
                const SketchPoint* ept    = m_sketch->getPoint(arc.endPointId);
                if (!center || !spt || !ept) continue;
                // Same CCW start→end convention as the perimeter snap above.
                ArcSpan span;
                span.startA = std::atan2(spt->pos.y - center->pos.y,
                                         spt->pos.x - center->pos.x);
                span.sweep  = std::atan2(ept->pos.y - center->pos.y,
                                         ept->pos.x - center->pos.x) - span.startA;
                while (span.sweep < 0.0f)    span.sweep += TWO_PI;
                while (span.sweep >= TWO_PI) span.sweep -= TWO_PI;
                checkTangent(center->pos, arc.radius, arc.id, &span);
            }
            // Splines. A spline has no closed-form tangent-from-a-point, but
            // the sampled polyline buildWires already uses gives one cheaply:
            // the ray anchor->P is tangent exactly where (P - anchor) turns
            // parallel to the local tangent there, i.e. where their cross
            // product changes sign. Walk the samples and interpolate onto each
            // crossing. fromText splines (SVG / Text import) are skipped for
            // the same reason every other directional guide skips them - an
            // imported outline is dense enough to spam a guide per stroke.
            for (const auto& sp : m_sketch->getSplines()) {
                if (sp.controlPointIds.size() < 2) continue;
                bool skip = false;
                for (int cpid : sp.controlPointIds) {
                    if (m_snapExcludePoints.count(cpid)) { skip = true; break; }
                    const SketchPoint* cp = m_sketch->getPoint(cpid);
                    if (cp && cp->fromText) { skip = true; break; }
                }
                if (skip) continue;
                // Coarser than the 24-per-span the on-curve snap uses: this
                // scan only needs to BRACKET the sign change, and the linear
                // interpolation onto the crossing supplies the precision.
                // Measured against control points laid on a known circle, 8
                // per span puts the guide within a small fraction of a degree
                // of the true tangent - against a 3-degree catch window - for
                // a third of the sampling work on every mouse move.
                const std::vector<glm::vec2> samp = m_sketch->sampleSpline2D(sp, 8);
                if (samp.size() < 3) continue;
                auto cross2 = [](glm::vec2 a, glm::vec2 b) {
                    return a.x * b.y - a.y * b.x;
                };
                bool havePrev = false;
                float prevF = 0.0f;
                glm::vec2 prevMid(0.0f);
                for (size_t k = 0; k + 1 < samp.size(); ++k) {
                    const glm::vec2 T = samp[k + 1] - samp[k];
                    const float tl = glm::length(T);
                    if (tl < 1e-9f) continue;
                    const glm::vec2 mid = 0.5f * (samp[k] + samp[k + 1]);
                    const glm::vec2 toP = mid - dirAnchor;
                    const float pl = glm::length(toP);
                    if (pl < 1e-6f) { havePrev = false; continue; }
                    // Normalized so the crossing test is scale-free.
                    const float f = cross2(toP, T) / (pl * tl);
                    if (havePrev && ((prevF <= 0.0f && f > 0.0f) ||
                                     (prevF >= 0.0f && f < 0.0f))) {
                        const float den = prevF - f;
                        const float t = (std::abs(den) > 1e-12f)
                                            ? glm::clamp(prevF / den, 0.0f, 1.0f)
                                            : 0.5f;
                        const glm::vec2 touch = prevMid + (mid - prevMid) * t;
                        const glm::vec2 d = touch - dirAnchor;
                        if (glm::length(d) > 1e-6f)
                            considerRay(std::atan2(d.y, d.x), sp.id);
                    }
                    prevF = f;
                    prevMid = mid;
                    havePrev = true;
                }
            }

            if (haveFit) {
                glm::vec2 tProj = dirAnchor + bestDir * len;
                float perpOffset = glm::distance(tProj, pos);
                cands.push_back({dirAnchor, bestDir, InferenceGuide::TangentToCircle,
                                 bestRef, dirAnchor, false, 0.0f,
                                 tProj, perpOffset, true});
            }
        }
    }

    // Corner bisector / corner tangent: the anchor is a VERTEX where two
    // existing segments meet. Tangency has no single answer at a corner - the
    // chain has TWO tangent directions there, one per incident segment, and
    // OnLineExtension already offers both. What a corner does define uniquely
    // are the two directions built from the pair, with a and b the unit rays
    // from the vertex to its neighbours:
    //
    //   • Bisector - norm(a + b). "The angle directly between the two lines":
    //     the miter direction a corner offset follows, and the axis anything
    //     symmetric about the corner sits on (a centred slot, a witness line
    //     down the middle of a chamfer).
    //   • Corner tangent - norm(b − a): the average of the two TRAVEL
    //     directions (in = −a, out = b), i.e. the tangent a smooth curve
    //     through the three points would carry through the vertex. Exactly
    //     perpendicular to the bisector, since (b − a)·(b + a) = |b|² − |a|²
    //     = 0 for unit vectors - so the two are one pair of guides at right
    //     angles, not two arbitrary rays.
    //
    // Each is registered as an infinite LINE through the vertex, so pointing
    // either way along it counts. Full / Max only: at Reduced the corner
    // already publishes two extension guides and these would crowd them.
    if (allowDirectional && haveDirAnchor &&
        (m_inferenceLevel == InferenceLevel::Full ||
         m_inferenceLevel == InferenceLevel::Max)) {
        glm::vec2 v = pos - dirAnchor;
        const float len = glm::length(v);
        if (len > 1e-3f) {
            // Unit rays from the anchor to every neighbour joined to it by a
            // straight segment. Position-matched rather than id-matched so
            // face-reference edges (which carry no ids) contribute the same
            // way sketch lines do - sketching on a face, the corner you
            // anchor on is usually the face's own.
            const float vtxTol = 1e-4f;
            std::vector<glm::vec2> rays;
            auto addRay = [&](glm::vec2 from, glm::vec2 to) {
                if (rays.size() >= 4) return;             // dense hub: bail below
                glm::vec2 d = to - from;
                const float l = glm::length(d);
                if (l < 1e-6f) return;
                d /= l;
                // One ray per DIRECTION: two collinear segments meeting at the
                // vertex describe the same neighbour twice.
                for (const auto& r : rays)
                    if (glm::dot(r, d) > 0.9998f) return;
                rays.push_back(d);
            };
            for (const auto& ln : lines) {
                if (ln.fromText) continue;
                if (m_snapExcludePoints.count(ln.startPointId) ||
                    m_snapExcludePoints.count(ln.endPointId)) continue;
                const SketchPoint* p1 = m_sketch->getPoint(ln.startPointId);
                const SketchPoint* p2 = m_sketch->getPoint(ln.endPointId);
                if (!p1 || !p2) continue;
                if (glm::length(p1->pos - dirAnchor) < vtxTol) addRay(dirAnchor, p2->pos);
                else if (glm::length(p2->pos - dirAnchor) < vtxTol) addRay(dirAnchor, p1->pos);
            }
            for (const auto& fl : m_sketch->getFaceReferences().lines) {
                if (glm::length(fl.first - dirAnchor) < vtxTol) addRay(dirAnchor, fl.second);
                else if (glm::length(fl.second - dirAnchor) < vtxTol) addRay(dirAnchor, fl.first);
            }
            // Two or three segments meeting is a corner; a denser hub would
            // publish a bisector for every pair, which is noise, not guidance.
            if (rays.size() >= 2 && rays.size() <= 3) {
                // A pure 3 deg window, like the tangent guide - deliberately
                // WITHOUT perp/parallel-to-prev's absolute floor. That floor
                // is a fixed distance, so as the segment shrinks it opens the
                // angular window up: at a 1 mm grid it means 5.7 deg of catch
                // on a 3 mm leg and worse below that, which is exactly the
                // "it highlights when I'm nowhere near the bisector" Steve
                // reported. An angular relationship deserves an angular
                // tolerance at every length.
                const float tol = std::sin(0.0524f * angleScale()) * len;
                auto pushAxis = [&](glm::vec2 dir, InferenceGuide::Kind kind) {
                    glm::vec2 proj = dirAnchor + dir * glm::dot(v, dir);
                    const float off = glm::distance(pos, proj);
                    if (off >= tol) return;
                    cands.push_back({dirAnchor, dir, kind, -1, dirAnchor,
                                     false, 0.0f, proj, off, true});
                };
                for (size_t i = 0; i < rays.size(); ++i) {
                    for (size_t j = i + 1; j < rays.size(); ++j) {
                        const glm::vec2 a = rays[i], b = rays[j];
                        // Degenerate pairs have no guide to give: a straight
                        // vertex (a ≈ −b) has no bisector, and a doubled-back
                        // spike (a ≈ b) has no distinct corner tangent. Both
                        // survivors are already covered by OnLineExtension.
                        const glm::vec2 bis = a + b;
                        if (glm::length(bis) > 1e-3f)
                            pushAxis(glm::normalize(bis), InferenceGuide::CornerBisector);
                        const glm::vec2 tan = b - a;
                        if (glm::length(tan) > 1e-3f)
                            pushAxis(glm::normalize(tan), InferenceGuide::CornerTangent);
                    }
                }
            }
        }
    }

    // Hover-charged reference (Full level): the dwelt-on reference projects
    // vertical, horizontal, and per-touching-line perpendicular guides AT
    // its position. Wider tolerance than incidental axis-from-point
    // (posCap, not axisThresh) - the user deliberately charged this - and
    // standaloneAllowed=true so it can be the lone snap.
    //
    // The set of "touching lines" feeding PerpToRef depends on the charged
    // kind: a sketch point scans every sketch line whose endpoint is it; a
    // sketch line midpoint has exactly one touching line (the segment
    // itself); a face vertex / face-edge midpoint use the host-face
    // references in the same way.
    if (allowCharge && haveDirAnchor && m_charged.kind != ChargedRef::Kind::None) {
        const glm::vec2 R = m_charged.pos;
        const int chargedSrc = m_charged.sourceId; // sketch refId for the V/H/perp guides
        float dxR = std::abs(pos.x - R.x);
        if (dxR < posCap) {
            glm::vec2 proj(R.x, pos.y);
            cands.push_back({R, glm::vec2(0,1), InferenceGuide::AxisVFromPoint,
                             chargedSrc, R, false, 0.0f, proj, dxR, true});
        }
        float dyR = std::abs(pos.y - R.y);
        if (dyR < posCap) {
            glm::vec2 proj(pos.x, R.y);
            cands.push_back({R, glm::vec2(1,0), InferenceGuide::AxisHFromPoint,
                             chargedSrc, R, false, 0.0f, proj, dyR, true});
        }
        // Helper: push a PerpToRef cand perpendicular to a (p1, p2) segment
        // through R, if the cursor is near that ray.
        auto pushPerp = [&](glm::vec2 p1, glm::vec2 p2) {
            glm::vec2 e = p2 - p1;
            if (glm::length(e) < 1e-6f) return;
            e = glm::normalize(e);
            glm::vec2 perp(-e.y, e.x);
            float t = glm::dot(pos - R, perp);
            glm::vec2 proj = R + perp * t;
            float d = glm::length(proj - pos);
            if (d < posCap) {
                cands.push_back({R, perp, InferenceGuide::PerpToRef,
                                 chargedSrc, R, false, 0.0f, proj, d, true});
            }
        };
        switch (m_charged.kind) {
        case ChargedRef::Kind::SketchPoint:
            for (const auto& ln : m_sketch->getLines()) {
                if (ln.fromText) continue;
                if (ln.startPointId != m_charged.sourceId &&
                    ln.endPointId   != m_charged.sourceId) continue;
                const SketchPoint* p1 = m_sketch->getPoint(ln.startPointId);
                const SketchPoint* p2 = m_sketch->getPoint(ln.endPointId);
                if (p1 && p2) pushPerp(p1->pos, p2->pos);
            }
            break;
        case ChargedRef::Kind::SketchLineMid: {
            const SketchLine* ln = nullptr;
            for (const auto& l : m_sketch->getLines()) {
                if (l.id == m_charged.sourceId) { ln = &l; break; }
            }
            if (ln) {
                const SketchPoint* p1 = m_sketch->getPoint(ln->startPointId);
                const SketchPoint* p2 = m_sketch->getPoint(ln->endPointId);
                if (p1 && p2) pushPerp(p1->pos, p2->pos);
            }
            break;
        }
        case ChargedRef::Kind::FacePoint:
            // Face edges meeting at this corner - matched by endpoint
            // position since face refs have no ids.
            for (const auto& fl : m_sketch->getFaceReferences().lines) {
                const float tol = 1e-4f;
                if (glm::length(fl.first - R) < tol ||
                    glm::length(fl.second - R) < tol) {
                    pushPerp(fl.first, fl.second);
                }
            }
            break;
        case ChargedRef::Kind::FaceLineMid:
            for (const auto& fl : m_sketch->getFaceReferences().lines) {
                glm::vec2 mid = 0.5f * (fl.first + fl.second);
                if (glm::length(mid - R) < 1e-4f) {
                    pushPerp(fl.first, fl.second);
                    break;
                }
            }
            break;
        case ChargedRef::Kind::None: break;
        }
    }

    // ─── PHASE 3: Resolve ────────────────────────────────────────────────────
    // (a) Pair intersection - if two cands intersect at a point within posCap
    //     of the cursor (and within each one's segment bounds), prefer the
    //     intersection closest to the cursor. Both guides render. This is the
    //     "perpendicular AND on edge" composite.
    // (b) Single-line projection - smallest perpDist among standaloneAllowed
    //     cands.
    // (c) Angle-snap fallback - 15° increment from the chain anchor.
    // (d) Grid snap.
    auto intersect2 = [](glm::vec2 a1, glm::vec2 d1, glm::vec2 a2, glm::vec2 d2,
                         glm::vec2& out, float& outT1, float& outT2) -> bool {
        // Cramer's on  [d1.x, -d2.x; d1.y, -d2.y] [t1; t2] = a2 - a1.
        float det = d1.y * d2.x - d1.x * d2.y;
        if (std::abs(det) < 1e-9f) return false; // parallel / coincident
        glm::vec2 dp = a2 - a1;
        outT1 = (d2.x * dp.y - d2.y * dp.x) / det;
        outT2 = (d1.x * dp.y - d1.y * dp.x) / det;
        out = a1 + d1 * outT1;
        return true;
    };

    // Snap a point ON a line constraint to the grid lattice. Picks the
    // dominant axis of the line direction (X if mostly horizontal, Y if
    // mostly vertical, X arbitrarily at 45°), rounds that coord to the
    // nearest grid step, and re-solves the other coord on the line. So
    // placements along an edge / charged guide / perp ray / angle-snap
    // land on the grid instead of wherever the cursor's perpendicular
    // foot happened to be. Skipped when grid is off or step is 0.
    // (Steve: any guide that uses an edge / face feature should still
    //  adhere to the snap grid.)
    auto gridAlongLine = [&](glm::vec2 anchor, glm::vec2 dir,
                              bool isSegment, float segLen,
                              glm::vec2 unsnapped) -> glm::vec2 {
        if (!m_snapToGridEnabled || m_gridStep <= 0.0f) return unsnapped;
        if (std::abs(dir.x) >= std::abs(dir.y) && std::abs(dir.x) > 1e-6f) {
            float snappedX = std::round(unsnapped.x / m_gridStep) * m_gridStep;
            float t = (snappedX - anchor.x) / dir.x;
            if (isSegment) t = glm::clamp(t, 0.0f, segLen);
            return anchor + dir * t;
        }
        if (std::abs(dir.y) > 1e-6f) {
            float snappedY = std::round(unsnapped.y / m_gridStep) * m_gridStep;
            float t = (snappedY - anchor.y) / dir.y;
            if (isSegment) t = glm::clamp(t, 0.0f, segLen);
            return anchor + dir * t;
        }
        return unsnapped;
    };

    // Land a guide result ON the snap lattice. With snap-to-grid on, the grid
    // is an explicit precision request, and a DIRECTIONAL guide (perpendicular
    // / parallel / axis-from-point / angle / tangent) only says which WAY to
    // go - it has no business deciding where between two grid lines you end
    // up. gridAlongLine below only rounds the guide's dominant axis and solves
    // the other one on the line, so the free coordinate came out at whatever
    // the geometry happened to give: a perpendicular off a chain landed at
    // x=9.0033 on a 0.1 mm grid, a guide pair at y=12.2012. Over a few
    // segments that reads as the grid wandering arbitrarily (Steve,
    // 2026-07-31: "I cannot draw a line on that snap grid").
    //
    // CONTACT guides are the exception and must stay exact: an OnLine landing
    // is a point ON an existing edge, which is a topological claim - buildWires
    // splits that segment at the contact point to route a loop through it, and
    // a point rounded a few microns off the edge silently stops closing the
    // region. Those keep gridAlongLine's on-the-line result.
    auto onLattice = [&](glm::vec2 p) {
        if (!m_snapToGridEnabled || m_gridStep <= 0.0f) return p;
        return glm::vec2(std::round(p.x / m_gridStep) * m_gridStep,
                         std::round(p.y / m_gridStep) * m_gridStep);
    };
    auto isContact = [](InferenceGuide::Kind k) {
        return k == InferenceGuide::OnLine;
    };
    // A guide direction and the snap lattice can only both be honoured when
    // the ray is AXIS-ALIGNED: such a ray passes through lattice points, so
    // rounding both coordinates keeps the point on it. Any other direction
    // cannot - onLattice moves the point up to half a diagonal cell OFF the
    // ray, and near the anchor that is degrees of angular error (measured on
    // a 1 mm grid: 8.4 deg on a 3 mm leg off a 70 deg corner, 3.4 deg at
    // 5 mm, decaying as 1/length). The guide still highlights, because it
    // fired on DIRECTION, so the tool claims an exact bisector / tangent and
    // then draws something visibly off it - Steve, 2026-09-03. For a
    // genuinely diagonal ray the angle IS the user's intent, so stay exactly
    // on it and let gridAlongLine put the dominant coordinate on a step.
    // (A 45 deg ray is unaffected either way: gridAlongLine already lands
    // both coordinates on the lattice there.)
    auto axisAligned = [](glm::vec2 d) {
        return std::abs(d.x) < 1e-4f || std::abs(d.y) < 1e-4f;
    };
    // An axis-from-point guide is a claim about ONE coordinate: "same X as that
    // point" / "same Y". Rounding both coordinates to the lattice kept the point
    // on the ray only when the source point itself sat on the lattice; for a
    // point drawn with grid snap off (or on another step) the result slid up to
    // half a step sideways while the guide kept saying "On Vertical Axis" - so
    // the label was true of the cursor, not of the placed point (tester,
    // 11-14-26). The anchor's coordinate stays EXACT; only the free one goes to
    // the grid.
    auto isAxisFromPoint = [](InferenceGuide::Kind k) {
        return k == InferenceGuide::AxisHFromPoint ||
               k == InferenceGuide::AxisVFromPoint;
    };
    auto latticeAlongAxis = [&](const LineCand& c, glm::vec2 p) {
        if (!m_snapToGridEnabled || m_gridStep <= 0.0f) return p;
        if (c.kind == InferenceGuide::AxisVFromPoint)
            return glm::vec2(c.anchor.x, std::round(p.y / m_gridStep) * m_gridStep);
        return glm::vec2(std::round(p.x / m_gridStep) * m_gridStep, c.anchor.y);
    };

    // Intersection cap is WIDER than the single-line posCap: each cand only
    // enters the list after passing its own perpDist tolerance, so a two-cand
    // pair is already user-deliberate (both inferences fired cleanly). The
    // intersection then sits wherever geometry puts it - for a steep edge ×
    // charged vertical, that can be a few mm off the cursor's perpendicular
    // path. With posCap (1.5 mm) we'd silently fall through to single-line
    // OnLine even though "On Line + On Vertical Axis" both showed as fired,
    // which is what Steve hit in the 18.9 mm screenshot.
    //
    // Both caps are further bounded by the DISPLACEMENT BUDGET: how far any
    // inference may move the placement from where the cursor actually is.
    // Every cap above is absolute (or grid-relative), but the damage a pull
    // does is relative to the segment being drawn - 1.5 mm off a 100 mm line
    // is nothing, 1.5 mm off a 2 mm line is the line. That asymmetry is why
    // short segments came out quantized to whatever geometry happened to sit
    // near the anchor (Steve, 2026-09-03: a 2 mm line placed fine, 1 mm and
    // 3 mm were unreachable, the only alternatives being no line at all - an
    // intersection sitting ON the anchor, so the segment collapsed - or a
    // 19 mm jump to a farther intersection still inside the 5x pair cap).
    // Capping the pull at a quarter of the extent drawn so far lets an
    // inference REFINE a placement but never REDEFINE it, and scales itself
    // out of the way: past ~6 mm of draw the absolute caps bind again, so
    // nothing changes for normal-sized geometry. Only applies once there's a
    // drawn extent to measure against - before the first click the absolute
    // caps stand alone.
    float pullBudget = 1e30f;
    if (haveDirAnchor) pullBudget = 0.25f * glm::length(pos - dirAnchor);

    const float intersectCap = std::min(posCap * 5.0f, pullBudget);
    int bestI = -1, bestJ = -1;
    glm::vec2 bestIsect = pos;
    float bestIsectD = intersectCap;
    for (size_t i = 0; i < cands.size(); ++i) {
        for (size_t j = i + 1; j < cands.size(); ++j) {
            glm::vec2 isect;
            float t1, t2;
            if (!intersect2(cands[i].anchor, cands[i].dir,
                            cands[j].anchor, cands[j].dir, isect, t1, t2)) continue;
            if (cands[i].isSegment && (t1 < 0.0f || t1 > cands[i].segLen)) continue;
            if (cands[j].isSegment && (t2 < 0.0f || t2 > cands[j].segLen)) continue;
            float d = glm::length(isect - pos);
            if (d < bestIsectD) {
                bestIsectD = d;
                bestIsect = isect;
                bestI = static_cast<int>(i);
                bestJ = static_cast<int>(j);
            }
        }
    }
    // The renderer reads g.from for the OnLine diamond marker (a point-
    // marker, not a guide-line origin), so it must follow the snap point;
    // for dashed-line kinds (axis / perp / parallel / tangent) g.from is
    // the guide's anchor end and stays at the cand's reference. (Steve:
    // the preview diamond was tracking the cursor's perpendicular foot
    // instead of the grid-aligned snap.)
    auto emitWithSnap = [&](const LineCand& c, glm::vec2 snapPos) {
        glm::vec2 from = (c.kind == InferenceGuide::OnLine) ? snapPos : c.visFrom;
        m_activeInferences.push_back({c.kind, from, snapPos, c.refId});
    };
    // "Borrowed-direction" inferences copy their angle from an existing feature
    // (a parallel/perp reference, a tangent, the line you're snapping ONTO).
    // rectifyNearAxis must NOT flatten these to the axis: a Parallel guide off a
    // line that's 3° below horizontal IS a 3° line by intent - flattening it to
    // horizontal drew the orange line while the cyan "Parallel" guide still
    // showed (a guide/result mismatch). Only the free-drag / pure-axis / angle-
    // snap paths get rectified. (axis-from-point is already exact, so it's
    // unaffected either way.)
    auto isBorrowedDir = [](InferenceGuide::Kind k) {
        return k == InferenceGuide::ParallelToPrev ||
               k == InferenceGuide::PerpToPrev ||
               k == InferenceGuide::PerpToRef ||
               k == InferenceGuide::TangentToCircle ||
               k == InferenceGuide::OnLine ||
               k == InferenceGuide::OnLineExtension ||
               k == InferenceGuide::CornerBisector ||
               k == InferenceGuide::CornerTangent;
    };
    if (bestI >= 0) {
        // A pair of purely directional guides is quantized outright - both
        // relationships are about direction, so the lattice decides position.
        // With ONE contact guide in the pair the point has to stay on that
        // edge, so quantize ALONG it instead (the directional half then holds
        // approximately, which is the right way round: the edge landing is
        // topology, the direction is a hint). Two contacts crossing is a real
        // vertex - leave it exactly where the geometry puts it.
        const bool ci = isContact(cands[bestI].kind);
        const bool cj = isContact(cands[bestJ].kind);
        const bool ai = isAxisFromPoint(cands[bestI].kind);
        const bool aj = isAxisFromPoint(cands[bestJ].kind);
        if ((ai || aj) && !(ci || cj)) {
            // Axis-from-point x anything: the crossing already satisfies both
            // claims exactly. Rounding it to the lattice would break the axis
            // one whenever the source point is off the lattice, so leave it.
        } else if (!ci && !cj) {
            // Only when BOTH rays are axis-aligned; otherwise rounding the
            // crossing breaks the very directions that defined it.
            if (axisAligned(cands[bestI].dir) && axisAligned(cands[bestJ].dir))
                bestIsect = onLattice(bestIsect);
        } else if (ci != cj && (ai || aj)) {
            // Edge landing + exact axis guide: the intersection is on the edge
            // AND exactly aligned. Walking it along the edge to the grid
            // (below) drags it off the axis - keep it.
        } else if (ci != cj) {
            const auto& con = ci ? cands[bestI] : cands[bestJ];
            // See LineCand::exactDirection: a spline contact's `dir` is only
            // a local secant, so walking the intersection along it to hit
            // the grid would drift off the true curve the same way the
            // single-candidate case below would. Leave the intersection as
            // computed rather than nudge it off the curve.
            if (con.exactDirection)
                bestIsect = gridAlongLine(con.anchor, con.dir, con.isSegment,
                                          con.segLen, bestIsect);
        }
        emitWithSnap(cands[bestI], bestIsect);
        emitWithSnap(cands[bestJ], bestIsect);
        // A pair intersection is a deliberate composite of two guides - never
        // flatten it; doing so would break BOTH relationships.
        return bestIsect;
    }

    // Edge/curve contact is a topological claim, not a hint (same reasoning
    // as isContact's use above): prefer it outright over a directional guide
    // (perp/parallel-to-prev, tangent, axis) rather than letting the two race
    // on raw perpDist. PerpToPrev/ParallelToPrev's capture band grows with
    // distance from the anchor (0.087 * len, see above) while OnLine's stays
    // a fixed weld-radius, so past ~1mm from the anchor the directional guide
    // routinely out-raced edge-following entirely - after the chain's first
    // point (the only one with no directional guide to compete with yet),
    // tracing an edge silently stopped working (Steve, 2026-09-26).
    int bestK = -1;
    float bestPerp = std::min(posCap, pullBudget);
    for (size_t i = 0; i < cands.size(); ++i) {
        if (!cands[i].standaloneAllowed || !isContact(cands[i].kind)) continue;
        if (cands[i].perpDist < bestPerp) {
            bestPerp = cands[i].perpDist;
            bestK = static_cast<int>(i);
        }
    }
    if (bestK < 0) {
        for (size_t i = 0; i < cands.size(); ++i) {
            if (!cands[i].standaloneAllowed) continue;
            if (cands[i].perpDist < bestPerp) {
                bestPerp = cands[i].perpDist;
                bestK = static_cast<int>(i);
            }
        }
    }
    if (bestK >= 0) {
        const auto& c = cands[bestK];
        // See LineCand::exactDirection: an on-spline contact's `proj` is
        // already the exact point on the true curve - walking it along the
        // local secant to hit the grid (gridAlongLine) would drift it back
        // off that curve, the same miss a straight-line contact would never
        // have (there, dir IS the true line, so the walk stays exact).
        glm::vec2 snapped = c.exactDirection
            ? gridAlongLine(c.anchor, c.dir, c.isSegment, c.segLen, c.proj)
            : c.proj;
        if (isAxisFromPoint(c.kind))
            snapped = latticeAlongAxis(c, snapped);
        else if (!isContact(c.kind) && axisAligned(c.dir))
            snapped = onLattice(snapped);
        emitWithSnap(c, snapped);
        // Preserve a borrowed direction (parallel/perp/tangent/on-line) exactly;
        // only flatten genuinely free near-axis results.
        return isBorrowedDir(c.kind) ? snapped : rectifyNearAxis(snapped);
    }

    // Angle-snap fallback: cursor direction from anchor within ~3° of a
    // configurable degree increment (Settings). Only fires when nothing above
    // did - the perp / parallel inferences are stronger semantic intents.
    if (allowDirectional && haveDirAnchor && m_angleSnapDeg > 0) {
        glm::vec2 v = pos - dirAnchor;
        float len = glm::length(v);
        if (len > 0.5f) {
            float a = std::atan2(v.y, v.x);
            const float step =
                static_cast<float>(m_angleSnapDeg) * static_cast<float>(M_PI) / 180.0f;
            float snappedA = std::round(a / step) * step;
            float angDelta = std::abs(a - snappedA);
            const float TWO_PI = 2.0f * static_cast<float>(M_PI);
            if (angDelta > static_cast<float>(M_PI))
                angDelta = TWO_PI - angDelta;
            const float angTol = 3.0f * static_cast<float>(M_PI) / 180.0f * angleScale();
            if (angDelta < angTol) {
                glm::vec2 dir(std::cos(snappedA), std::sin(snappedA));
                glm::vec2 snappedPos = dirAnchor + dir * len;
                float posOff = glm::length(snappedPos - pos);
                // Capture window: with grid snap on, never wider than half a
                // grid cell (slightly over, so the exact half-cell boundary
                // still lands on the axis grid line). Otherwise a 1-cell rise
                // over a long run sits inside the horizontal snap band and gets
                // swallowed - "I can't rise 1mm and go over any amount."
                // (Steve.) Grid off keeps the original mm-based cap.
                const float angleCap =
                    (m_snapToGridEnabled && m_gridStep > 0.0f)
                        ? m_gridStep * 0.5f + 1e-3f : posCap;
                if (posOff < angleCap) {
                    // DIAG (sticky-angle report): cursor vs snapped angle, the
                    // line length and the positional gate - so we can see why a
                    // near-axis long line refuses an in-between angle.
                    static float s_lastAngLog = -999.0f;
                    float snDeg = snappedA * 180.0f / static_cast<float>(M_PI);
                    if (std::abs(snDeg - s_lastAngLog) > 0.4f) {
                        std::fprintf(stderr,
                            "[Infer] angle-snap FIRED step=%d cursor=%.2f° "
                            "snapped=%.2f° len=%.1fmm posOff=%.2f cap=%.2f\n",
                            m_angleSnapDeg, a * 180.0f / static_cast<float>(M_PI),
                            snDeg, len, posOff, angleCap);
                        s_lastAngLog = snDeg;
                    }
                    // Grid-along-line so the ray's endpoint lands on a lattice
                    // step instead of sub-grid drift.
                    snappedPos = gridAlongLine(dirAnchor, dir, false, 0.0f,
                                               snappedPos);
                    // A 15 / 30 / 60 deg increment is a diagonal ray: same
                    // rule as the guides above, or the chosen angle comes out
                    // wrong by however far the lattice pulled it.
                    if (axisAligned(dir)) snappedPos = onLattice(snappedPos);
                    m_activeInferences.push_back(
                        {InferenceGuide::AngleSnap, dirAnchor,
                         snappedPos, -1});
                    return rectifyNearAxis(snappedPos);
                }
            }
        }
    }

    // Grid snap: always round to the nearest grid increment when enabled. A
    // fractional-threshold band sounds reasonable but at any practical zoom
    // level is sub-pixel cursor precision on BOTH axes simultaneously, so
    // the snap silently misses and the user ends up with off-grid sketches
    // when they explicitly asked for 1 mm precision. The toolbar "Snap to
    // grid" checkbox is the explicit opt-out for free-form drawing.
    if (!m_snapToGridEnabled || m_gridStep <= 0.0f) return pos;
    glm::vec2 result;
    result.x = std::round(pos.x / m_gridStep) * m_gridStep;
    result.y = std::round(pos.y / m_gridStep) * m_gridStep;
    return result;
}

// Generated geometry: a fixed model-space tolerance, never the camera. See the
// declaration for why. It is a TOLERANCE FOR FLOAT NOISE (a micron), not a radius: the
// positions asked about are computed (an offset vertex, a reflected one), so the only
// existing point they should weld to is one they land exactly on. It used to be 0.3 mm
// "because every caller used that before the interactive radius became screen-aware",
// which welded any generated point within 0.3 mm of an existing one: an offset of 0.2 mm
// came out on top of the original line, and small mirrored features snapped to their
// neighbours (#222, #216).
int SketchTool::findExactCoincidentPoint(glm::vec2 pos, int excludeId) const {
    if (!m_sketch) return -1;
    int best = -1;
    float bestD = 1e-3f;
    for (const auto& pt : m_sketch->getPoints()) {
        if (pt.id == excludeId) continue;
        if (pt.fromText) continue;
        const float d = glm::length(pos - pt.pos);
        if (d < bestD) { bestD = d; best = pt.id; }
    }
    return best;
}

int SketchTool::findCoincidentPoint(glm::vec2 pos, int excludeId) const {
    if (!m_sketch) return -1;

    // A weld radius is a SCREEN distance. As a fixed 0.3 mm it shrank with the
    // zoom - 15 px in a millimetre view but a fifth of a pixel in a metre one -
    // and welding is the ONLY thing that closes a loop into an extrudable
    // region. Grid snap hid that for years: with a stable lattice the closing
    // click lands EXACTLY on the first vertex, so a radius of nearly zero still
    // welded. Change the lattice underfoot and it stops - switching feet -> mm
    // makes the new lattice incommensurable with a vertex placed on the old one
    // (304.8-based vs 1-based), the closing click snaps elsewhere, and 0.3 mm
    // cannot bridge the gap: "I can't close out a sketch to extrude."
    //
    // Same shape as tolStep()'s screen term. The 0.3 mm floor keeps the radius
    // sane on the first frame, before the viewport has pushed a scale - but once
    // there is one it is capped in pixels too: left at 0.3 mm it was hundreds of
    // pixels at the deepest zoom, and a click ANYWHERE in the window picked the
    // nearest point (11-3-26).
    float floorMm = 0.3f;
    if (m_mmPerPixel > 0.0f) floorMm = std::min(floorMm, kPickFloorPx * m_mmPerPixel);
    const float threshold =
        std::max(floorMm, std::min(kWeldRadiusPx * m_mmPerPixel,
                                   kWeldRadiusCapMm)) * snapScale();
    // Return the NEAREST point within the radius, not the first one found. On
    // dense or small-scale geometry (e.g. an SVG imported small, whose spline
    // control points sit within the weld radius of each other) "first in range"
    // can weld an arc/line endpoint onto the wrong neighbour - the arc then
    // renders rotated off its latched endpoints with the wrong bulge. Scaling
    // the artwork up spread the points past the radius, which is why that made
    // the same operation behave; nearest makes it scale-independent.
    int best = -1;
    float bestD = threshold;
    const auto& points = m_sketch->getPoints();
    for (const auto& pt : points) {
        if (pt.id == excludeId) continue;
        if (pt.fromText) continue; // never weld user geometry onto glyphs
        float d = glm::length(pos - pt.pos);
        if (d < bestD) { bestD = d; best = pt.id; }
    }
    return best;
}

void SketchTool::handlePointTool(glm::vec2 pos) {
    if (!m_sketch) return;
    // Landing on an existing point/vertex (already what `pos` snapped to)
    // adds nothing - there's already a point there.
    if (findCoincidentPoint(pos, -1) >= 0) return;
    m_sketch->addPoint(pos);
}

void SketchTool::selectAll() {
    if (!m_sketch) return;
    m_selectedPoints.clear();
    m_selectedLines.clear();
    m_selectedCircles.clear();
    m_selectedArcs.clear();
    m_selectedSplines.clear();
    for (const auto& p : m_sketch->getPoints())  m_selectedPoints.insert(p.id);
    for (const auto& l : m_sketch->getLines())   m_selectedLines.insert(l.id);
    for (const auto& c : m_sketch->getCircles()) m_selectedCircles.insert(c.id);
    for (const auto& a : m_sketch->getArcs())    m_selectedArcs.insert(a.id);
    for (const auto& sp : m_sketch->getSplines()) m_selectedSplines.insert(sp.id);
}

int SketchTool::pickSpline(glm::vec2 pos, float tol) const {
    if (!m_sketch) return -1;
    int best = -1;
    float bestD = 0.0f;
    for (const auto& sp : m_sketch->getSplines()) {
        const std::vector<glm::vec2> pts = m_sketch->sampleSpline2D(sp, 12);
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            glm::vec2 ab = pts[i + 1] - pts[i];
            float len2 = glm::dot(ab, ab);
            float t = len2 < 1e-12f ? 0.0f
                                    : glm::clamp(glm::dot(pos - pts[i], ab) / len2, 0.0f, 1.0f);
            float d = glm::distance(pts[i] + ab * t, pos);
            if (d < tol && (best < 0 || d < bestD)) {
                best = sp.id;
                bestD = d;
            }
        }
    }
    return best;
}

void SketchTool::handleSelectTool(glm::vec2 pos) {
    if (!m_sketch) return;

    // Hit-test priority: point first, then line, then circle/arc/spline.
    // Points and line segments are usually the user's intended target; the
    // curve perimeters back them up when the click doesn't land on either.
    int nearPt = findCoincidentPoint(pos, -1);

    int nearLine = -1;
    int nearCircle = -1;
    int nearArc = -1;
    int nearSpline = -1;
    const float tol = selectTolerance(); // sketch units (wider on touch)
    if (nearPt < 0) {
        // Line segments. Lines drawn on top of one another sit at the same
        // distance from the click, so the nearest one is a coin toss that always
        // landed on whichever was created first. Among the equally-near ones a
        // construction line wins (the one more often moved or deleted), and a
        // repeat click at the same spot walks on to the next of them.
        struct LineHit { int id; float d; bool construction; };
        std::vector<LineHit> hits;
        const auto& lines = m_sketch->getLines();
        float bestD = 0.0f;
        for (const auto& l : lines) {
            const SketchPoint* a = m_sketch->getPoint(l.startPointId);
            const SketchPoint* b = m_sketch->getPoint(l.endPointId);
            if (!a || !b) continue;
            glm::vec2 ab = b->pos - a->pos;
            float len2 = glm::dot(ab, ab);
            if (len2 < 1e-12f) continue;
            float t = glm::clamp(glm::dot(pos - a->pos, ab) / len2, 0.0f, 1.0f);
            glm::vec2 proj = a->pos + ab * t;
            float d = glm::distance(proj, pos);
            if (d >= tol) continue;
            if (hits.empty() || d < bestD) bestD = d;
            hits.push_back({l.id, d, l.isConstruction});
        }
        const float tie = std::max(tol * 0.05f, 1e-4f);
        hits.erase(std::remove_if(hits.begin(), hits.end(),
                       [&](const LineHit& h) { return h.d > bestD + tie; }),
                   hits.end());
        std::stable_sort(hits.begin(), hits.end(),
                         [](const LineHit& x, const LineHit& y) {
                             return x.construction && !y.construction;
                         });
        if (!hits.empty()) {
            size_t pick = 0;
            if (hits.size() > 1 && m_lastLinePickId >= 0 &&
                glm::distance(pos, m_lastLinePickPos) < tol * 0.5f) {
                for (size_t i = 0; i < hits.size(); ++i)
                    if (hits[i].id == m_lastLinePickId) { pick = (i + 1) % hits.size(); break; }
            }
            nearLine = hits[pick].id;
            m_lastLinePickId = nearLine;
            m_lastLinePickPos = pos;
        } else {
            m_lastLinePickId = -1;
        }
        // Circle / arc perimeters - only consulted when no line landed.
        if (nearLine < 0) {
            float bestCircleD = 0.0f;
            for (const auto& c : m_sketch->getCircles()) {
                const SketchPoint* center = m_sketch->getPoint(c.centerPointId);
                if (!center) continue;
                float d = std::abs(glm::distance(pos, center->pos) -
                                   static_cast<float>(c.radius));
                if (d < tol && (nearCircle < 0 || d < bestCircleD)) {
                    nearCircle = c.id;
                    bestCircleD = d;
                }
            }
            float bestArcD = 0.0f;
            for (const auto& a : m_sketch->getArcs()) {
                if (!m_sketch->getPoint(a.centerPointId)) continue;
                // Distance to the arc itself, not the circle it was cut from:
                // an arc used to be hittable anywhere along that circle (#183).
                float d = m_sketch->distanceToArc(a, pos);
                if (d < tol && (nearArc < 0 || d < bestArcD)) {
                    nearArc = a.id;
                    bestArcD = d;
                }
            }
            // Splines only when no arc landed - arcs win the curve tier.
            if (nearArc < 0)
                nearSpline = pickSpline(pos, tol);
        }
    }

    // If the user clicked on something that's ALREADY part of the selection,
    // start a drag of the whole selection in-place (don't replace the selection).
    bool reclickedSelected =
        (nearPt    >= 0 && m_selectedPoints.count(nearPt))   ||
        (nearLine  >= 0 && m_selectedLines.count(nearLine))  ||
        (nearCircle>= 0 && m_selectedCircles.count(nearCircle)) ||
        (nearArc   >= 0 && m_selectedArcs.count(nearArc))    ||
        (nearSpline>= 0 && m_selectedSplines.count(nearSpline));

    if (!m_lastDownAddedToSel && !reclickedSelected) {
        m_selectedPoints.clear();
        m_selectedLines.clear();
        m_selectedCircles.clear();
        m_selectedArcs.clear();
        m_selectedSplines.clear();
    }

    if (nearPt >= 0) {
        m_selectedPoints.insert(nearPt);
        m_dragPointId = nearPt;
        m_isDragging = true; // multi-point drag handled in onMouseMove
        m_dragNeedsBaseline = true;
    } else if (nearLine >= 0) {
        if (m_lastDownAddedToSel) {
            // Ctrl+click on a line: toggle.
            if (m_selectedLines.count(nearLine)) m_selectedLines.erase(nearLine);
            else m_selectedLines.insert(nearLine);
        } else {
            m_selectedLines.insert(nearLine);
            m_isDragging = true; // dragging the line translates the whole selection
            m_dragNeedsBaseline = true;
        }
    } else if (nearCircle >= 0) {
        if (m_lastDownAddedToSel) {
            if (m_selectedCircles.count(nearCircle)) m_selectedCircles.erase(nearCircle);
            else m_selectedCircles.insert(nearCircle);
        } else {
            m_selectedCircles.insert(nearCircle);
        }
    } else if (nearArc >= 0) {
        if (m_lastDownAddedToSel) {
            if (m_selectedArcs.count(nearArc)) m_selectedArcs.erase(nearArc);
            else m_selectedArcs.insert(nearArc);
        } else {
            m_selectedArcs.insert(nearArc);
        }
    } else if (nearSpline >= 0) {
        if (m_lastDownAddedToSel) {
            if (m_selectedSplines.count(nearSpline)) m_selectedSplines.erase(nearSpline);
            else m_selectedSplines.insert(nearSpline);
        } else {
            m_selectedSplines.insert(nearSpline);
        }
    }
    // Empty space + no modifier: selection already cleared above.
}

void SketchTool::handleLineTool(glm::vec2 pos) {
    if (!m_isPlacing) {
        // First click: set start point
        m_firstClick = pos;
        m_isPlacing = true;
        m_clickCount = 1;

        // Check if we're snapping to an existing point
        m_chainStartPointCreated = false;
        if (m_lastPointId == -1) {
            const auto& points = m_sketch->getPoints();
            for (const auto& pt : points) {
                if (glm::length(pos - pt.pos) < 1e-4f) {
                    m_lastPointId = pt.id;
                    break;
                }
            }
            if (m_lastPointId == -1) {
                m_lastPointId = m_sketch->addPoint(pos);
                m_chainStartPointCreated = true; // brand-new, drop on Esc
            }
        }
        // Remember where the chain started - closing back onto this point
        // auto-completes the loop and ends placement (see below).
        m_chainStartPointId = m_lastPointId;
        m_lineChain.clear();
        m_lineChain.push_back(m_lastPointId);
        m_lineChainSegmentIds.clear();
    } else {
        // Second click: create line and continue chain.
        // Reject a zero-length segment - a tap/release back onto the anchor (or
        // snapped onto it) commits nothing and keeps the chain placing (#25),
        // so press-drag-release / tap-tap can't drop a degenerate line.
        const SketchPoint* anchorPt = m_sketch->getPoint(m_lastPointId);
        if (anchorPt && glm::length(pos - anchorPt->pos) < 1e-4f)
            return;
        // Reuse an existing vertex when the click lands on one - this is what
        // CLOSES a loop, by landing the last click on the chain's start.
        //
        // It used to be a hand-rolled scan at 1e-4 mm, which is exact equality
        // for any practical purpose: the loop only closed when grid snap
        // happened to place the click precisely on the start vertex. With snap
        // OFF that never happens, so no loop could be closed by clicking at
        // all; with snap ON it stopped happening the moment the lattice moved
        // under a unit switch or the zoom-scaled step, because the start vertex
        // was no longer a lattice point. Reported first as "I can't close out a
        // sketch to extrude" after switching feet -> mm, then as "I can't close
        // any sketches".
        //
        // Closing is an AIM, so it takes the interactive weld radius like every
        // other aimed click. m_lastPointId is excluded because that is the
        // anchor we are drawing FROM; welding onto it would be the degenerate
        // segment the guard above already rejects.
        const int endPointId0 = findCoincidentPoint(pos, m_lastPointId);
        int endPointId = endPointId0;

        if (endPointId == -1) {
            endPointId = m_sketch->addPoint(pos);
        }

        int newLineId = m_sketch->addLine(m_lastPointId, endPointId);
        // Constraints are entirely opt-in - no autoConstrain on creation. The
        // user applies Horizontal / Vertical / Coincident / etc. explicitly via
        // the toolbar when they want one.

        // Remember the direction of the segment we just committed - the
        // perpendicular- and parallel-to-previous inferences need it while the
        // user places the next vertex in the chain.
        const SketchPoint* spJustEnded = m_sketch->getPoint(m_lastPointId);
        const SketchPoint* epJustEnded = m_sketch->getPoint(endPointId);
        if (spJustEnded && epJustEnded) {
            glm::vec2 d = epJustEnded->pos - spJustEnded->pos;
            float dl = glm::length(d);
            if (dl > 1e-6f) {
                m_prevLineDir = d / dl;
                m_hasPrevLineDir = true;
            }
        }

        // Auto-close: if the chain has at least two committed segments and the
        // endpoint we just placed IS the chain's starting point, the loop is
        // closed - commit and end the chain so the user doesn't have to hit
        // Esc/Enter to escape line mode.
        if (m_clickCount >= 2 && endPointId == m_chainStartPointId) {
            m_isPlacing = false;
            m_clickCount = 0;
            m_lastPointId = -1;
            m_chainStartPointId = -1;
            m_hasPrevLineDir = false;
            m_activeInferences.clear();
            m_lineChain.clear();
            m_lineChainSegmentIds.clear();
            return;
        }

        // Continue chaining: the end becomes the new start
        m_lastPointId = endPointId;
        m_firstClick = pos;
        m_clickCount++;
        m_lineChain.push_back(endPointId);
        m_lineChainSegmentIds.push_back(newLineId);
    }
}

void SketchTool::handleCircleTool(glm::vec2 pos, bool exact) {
    if (!m_isPlacing) {
        // First click: set center
        m_firstClick = pos;
        m_isPlacing = true;
        m_clickCount = 1;
    } else {
        // Second click. Center mode: first click is the centre, drag is the
        // radius. TwoPoint mode: the two clicks are opposite ends of the
        // diameter, so the centre is their midpoint and the rim passes through
        // the first click.
        // Snap the radius/diameter onto the grid (same helper as the preview),
        // so a grid-enabled sketch commits clean whole-unit circles.
        //
        // NOT when the position came from a typed value. A number the user
        // typed is a stronger statement of intent than the grid, and rounding
        // it here produced a circle that disagreed with its own Radius
        // constraint: typing 7.3 on a 1mm grid built r=4.0 and then recorded
        // a Radius of 3.65 against it.
        if (m_snapToGridEnabled && !exact)
            pos = snapRadialToGrid(m_firstClick, pos);
        glm::vec2 center = (m_circleMode == CircleMode::TwoPoint)
                               ? 0.5f * (m_firstClick + pos) : m_firstClick;
        float radius = (m_circleMode == CircleMode::TwoPoint)
                           ? 0.5f * glm::length(pos - m_firstClick)
                           : glm::length(pos - m_firstClick);
        if (radius > 1e-6f) {
            // Reuse the existing point at this position if there is one
            // (this is how concentric circles share a center).
            //
            // Centre mode: the centre IS the user's first click, so the
            // interactive aim radius is right. TwoPoint mode: the centre is
            // the DERIVED midpoint of two clicks - nothing was aimed at it, and
            // welding it to a neighbour up to 6 px away would move the centre
            // while `radius` stays measured from the original midpoint, so the
            // rim would no longer pass through the clicks. Same rule the arc
            // circumcentre documents below.
            int existing = (m_circleMode == CircleMode::TwoPoint)
                             ? findExactCoincidentPoint(center, -1)
                             : findCoincidentPoint(center, -1);
            int centerId = (existing >= 0) ? existing : m_sketch->addPoint(center);
            int circleId = m_sketch->addCircle(centerId, static_cast<double>(radius));
            // Every circle carries a Radius constraint from the moment it's
            // placed - not just typed ones - so a click-drawn circle is just
            // as editable from the History panel as a typed one (previously
            // only a typed radius got this; a click-placed circle relied on
            // SketchEditOp's constraint-less fallback instead).
            Constraint rc;
            rc.id = 0;
            rc.type = ConstraintType::Radius;
            rc.entityA = circleId;
            rc.value = static_cast<double>(radius);
            rc.isSatisfied = true;
            m_sketch->addConstraint(rc);
        }

        m_isPlacing = false;
        m_clickCount = 0;
    }
}

void SketchTool::handleRectangleTool(glm::vec2 pos) {
    if (!m_isPlacing) {
        // First click: set first corner
        m_firstClick = pos;
        m_isPlacing = true;
        m_clickCount = 1;
    } else {
        // Second click. Corner mode: first click + this click are opposite
        // corners. Center mode: first click is the centre, so the opposite
        // corner is mirrored through it.
        glm::vec2 c1 = (m_rectMode == RectMode::Center)
                           ? 2.0f * m_firstClick - pos : m_firstClick;
        if (std::abs(pos.x - c1.x) > 1e-6f &&
            std::abs(pos.y - c1.y) > 1e-6f) {
            m_sketch->addRectangle(c1, pos);
        }

        m_isPlacing = false;
        m_clickCount = 0;
    }
}

float SketchTool::rimBreakBand(bool wholeSelection) const {
    // Two bands, because the two gestures mean different things (Steve): moving
    // the LINE about the circle should keep its end on the circle, while taking
    // the POINT off the circle is how you say you no longer want it there.
    //
    // So dragging a whole selection gets a generous band - the end rides round
    // the rim through any normal repositioning and only lets go if the line is
    // hauled somewhere else entirely. Dragging the point alone gets a tight one,
    // so a deliberate pull detaches immediately.
    const float tight = pickTol(0.75f, 0.5f) * snapScale();
    return wholeSelection ? std::max(tight * 8.0f, 4.0f * tolStep()) : tight;
}

// Sticky, not locked. While the drag stays near the rim the point rides it -
// that is "move the line about the circle and the ends stay on it". Once the
// drag pulls clear, the attachment is dropped silently and the point goes
// where it was put. No dialog, no constraint to delete: the user walking away
// from the rim IS the instruction.
glm::vec2 SketchTool::slideOrRelease(int pointId, glm::vec2 target,
                                    bool wholeSelection) {
    if (!m_sketch) return target;
    const SketchPoint* p = m_sketch->getPoint(pointId);
    if (!p || p->onCurveId < 0) return target;

    glm::vec2 centre(0.0f);
    float radius = 0.0f;
    bool arcLimited = false;
    float aStart = 0.0f, aSweep = 0.0f;
    bool found = false;
    for (const auto& c : m_sketch->getCircles())
        if (c.id == p->onCurveId) {
            const SketchPoint* ctr = m_sketch->getPoint(c.centerPointId);
            if (ctr) { centre = ctr->pos; radius = float(c.radius); found = true; }
            break;
        }
    if (!found)
        for (const auto& a : m_sketch->getArcs())
            if (a.id == p->onCurveId) {
                const SketchPoint* ctr = m_sketch->getPoint(a.centerPointId);
                const SketchPoint* sp  = m_sketch->getPoint(a.startPointId);
                const SketchPoint* ep  = m_sketch->getPoint(a.endPointId);
                if (ctr && sp && ep) {
                    centre = ctr->pos; radius = float(a.radius);
                    aStart = std::atan2(sp->pos.y - ctr->pos.y, sp->pos.x - ctr->pos.x);
                    float e = std::atan2(ep->pos.y - ctr->pos.y, ep->pos.x - ctr->pos.x);
                    const float TWO_PI = 2.0f * float(M_PI);
                    aSweep = e - aStart;
                    while (aSweep < 0.0f) aSweep += TWO_PI;
                    arcLimited = true; found = true;
                }
                break;
            }
    // The rim was deleted out from under it: nothing to hold on to.
    if (!found || radius < 1e-6f) { m_sketch->setPointOnCurve(pointId, -1); return target; }

    const glm::vec2 v = target - centre;
    const float dc = glm::length(v);
    if (dc < 1e-6f) return target;                 // dead centre: no rim point
    if (std::abs(dc - radius) > rimBreakBand(wholeSelection)) {  // pulled clear
        m_sketch->setPointOnCurve(pointId, -1);
        return target;
    }
    glm::vec2 onRim = centre + (v / dc) * radius;
    if (arcLimited) {
        float a = std::atan2(onRim.y - centre.y, onRim.x - centre.x) - aStart;
        const float TWO_PI = 2.0f * float(M_PI);
        while (a < 0.0f) a += TWO_PI;
        while (a >= TWO_PI) a -= TWO_PI;
        if (a > aSweep) {           // slid off the end of the sweep
            m_sketch->setPointOnCurve(pointId, -1);
            return target;
        }
    }
    return onRim;
}

glm::vec2 SketchTool::snapRadialToGrid(glm::vec2 fixed, glm::vec2 moving) const {
    if (!m_snapToGridEnabled || m_gridStep <= 0.0f) return moving;
    glm::vec2 d = moving - fixed;
    float L = glm::length(d);
    if (L < 1e-6f) return moving;
    float snapped = std::round(L / m_gridStep) * m_gridStep;
    if (snapped < m_gridStep) snapped = m_gridStep;   // never collapse to a point
    return fixed + d * (snapped / L);
}

glm::vec2 SketchTool::snapArcApex(glm::vec2 A, glm::vec2 B, glm::vec2 apex) const {
    // Snap the swept apex so the sweep lands on the nearest 15° multiple when
    // within ±5° of one (e.g. a clean 180° semicircle). The apex sits on AB's
    // perpendicular bisector at signed distance d = (L/2)·tan(θ/4) from the
    // chord midpoint. Returns the apex unchanged when not near a snap target.
    glm::vec2 C = apex;
    const float ax = A.x, ay = A.y;
    const float bx = C.x, by = C.y;       // 'b' = the apex (3rd circumcircle pt)
    const float cx = B.x, cy = B.y;       // 'c' = arc end
    const float D = 2.0f * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
    if (std::abs(D) <= 1e-10f) return apex;
    const float ux = ((ax*ax+ay*ay)*(by-cy) +
                      (bx*bx+by*by)*(cy-ay) +
                      (cx*cx+cy*cy)*(ay-by)) / D;
    const float uy = ((ax*ax+ay*ay)*(cx-bx) +
                      (bx*bx+by*by)*(ax-cx) +
                      (cx*cx+cy*cy)*(bx-ax)) / D;
    glm::vec2 ctr(ux, uy);
    const float sA = std::atan2(A.y - ctr.y, A.x - ctr.x);
    const float eA = std::atan2(B.y - ctr.y, B.x - ctr.x);
    const float mA = std::atan2(C.y - ctr.y, C.x - ctr.x);
    const float TWO_PI = 2.0f * static_cast<float>(M_PI);
    auto norm = [TWO_PI](float a){ while (a < 0) a += TWO_PI;
                                    while (a >= TWO_PI) a -= TWO_PI;
                                    return a; };
    const float ds = norm(eA - sA);
    const float dm = norm(mA - sA);
    const float sweep = (dm < ds) ? ds : (ds - TWO_PI);
    const float deg = sweep * 180.0f / static_cast<float>(M_PI);
    const float step = 15.0f;
    const float target = std::round(deg / step) * step;
    // A full turn is no target: its apex is infinitely far away, so a click in
    // line with the ends made an arc with a radius of kilometres.
    if (std::abs(target) >= 0.5f && std::abs(target) < 359.5f &&
        std::abs(deg - target) <= 7.0f) {
        glm::vec2 chord = B - A;
        float L = glm::length(chord);
        if (L > 1e-4f) {
            glm::vec2 chordDir = chord / L;
            glm::vec2 perp(-chordDir.y, chordDir.x);
            glm::vec2 M = 0.5f * (A + B);
            if (glm::dot(C - M, perp) < 0.0f) perp = -perp;  // keep cursor's side
            const float thetaAbs = std::abs(target) * static_cast<float>(M_PI) / 180.0f;
            const float d = (L * 0.5f) * std::tan(thetaAbs * 0.25f);
            return M + perp * d;
        }
    }
    return apex;
}

glm::vec2 SketchTool::arcApexSnap(glm::vec2 rawPos) const {
    if (!m_snapToGridEnabled) return rawPos;
    // Angle first, on the RAW cursor. snapArcApex returns its input unchanged
    // when the sweep isn't near a 15° multiple, so an unequal result means an
    // angle target (45/90/180/…) was hit - prefer it over the grid.
    glm::vec2 angled = snapArcApex(m_firstClick, m_secondClick, rawPos);
    if (angled != rawPos) return angled;
    return snap(rawPos);   // no clean angle nearby - fall back to the grid
}

void SketchTool::handleArcTool(glm::vec2 pos) {
    if (!m_isPlacing) {
        // First click: set start point
        m_firstClick = pos;
        m_isPlacing = true;
        m_clickCount = 1;
    } else if (m_clickCount == 1) {
        // Second click: set end point
        m_secondClick = pos;
        m_clickCount = 2;
    } else if (m_clickCount == 2) {
        // Third click: set midpoint on arc, compute center and radius
        glm::vec2 start = m_firstClick;
        glm::vec2 end = m_secondClick;
        // `pos` is already the final apex (onMouseDown ran it through
        // arcApexSnap - angle preferred over grid), the SAME value the preview
        // showed, so the placed arc's centre matches the previewed one.
        glm::vec2 mid = pos;

        // Compute the circumcenter of the three points (start, mid, end)
        // This gives us the arc center
        float ax = start.x, ay = start.y;
        float bx = mid.x, by = mid.y;
        float cx = end.x, cy = end.y;

        float D = 2.0f * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));

        if (std::abs(D) > 1e-10f) {
            float ux = ((ax * ax + ay * ay) * (by - cy) +
                        (bx * bx + by * by) * (cy - ay) +
                        (cx * cx + cy * cy) * (ay - by)) / D;
            float uy = ((ax * ax + ay * ay) * (cx - bx) +
                        (bx * bx + by * by) * (ax - cx) +
                        (cx * cx + cy * cy) * (bx - ax)) / D;

            glm::vec2 center(ux, uy);
            float radius = glm::length(start - center);

            auto reuseOrAdd = [&](glm::vec2 p) {
                int existing = findCoincidentPoint(p, -1);
                return (existing >= 0) ? existing : m_sketch->addPoint(p);
            };
            // ENDPOINTS weld - that is the point of clicking near existing
            // geometry, and both were snapped before they got here, so the weld
            // lands on the same point and moves nothing.
            int startId  = reuseOrAdd(start);
            int endId    = reuseOrAdd(end);

            // The CENTRE must not. It is a DERIVED point (the circumcentre),
            // not something the user aimed at, and welding it to whatever
            // happens to sit within 0.3mm silently breaks the invariant the
            // renderer draws with: it sweeps `arc.radius` about the centre
            // POINT between the endpoint ANGLES, so the curve only touches its
            // endpoints while |start-centre| == radius == |end-centre|. Welding
            // moved the centre and left radius computed from the old one, so
            // the arc placed itself a fraction off the ends it was anchored to
            // - "shifts over and is no longer anchored" (Steve, 2026-07-30).
            // Reuse only a point that IS the centre to within float noise,
            // which keeps concentric geometry sharing a point without ever
            // moving the arc.
            int centerId = -1;
            // `near` is a <windef.h> macro - see MoveHoleOp::classifyRimEdges.
            // This TU happens not to pull windows.h in today, so it compiles;
            // renamed anyway so an include change can't turn it into a
            // baffling MSVC syntax error later.
            if (const int nearId = findCoincidentPoint(center, -1); nearId >= 0) {
                if (const auto* np = m_sketch->getPoint(nearId))
                    if (glm::length(np->pos - center) < 1e-4f) centerId = nearId;
            }
            if (centerId < 0) centerId = m_sketch->addPoint(center);

            // Radius from the FINAL positions, not the pre-weld ones: if an
            // endpoint did move, the stored radius has to move with it or the
            // same detachment reappears from the other end.
            if (const auto* cp = m_sketch->getPoint(centerId)) {
                if (const auto* sp = m_sketch->getPoint(startId))
                    radius = glm::length(sp->pos - cp->pos);
            }

            // Store the endpoints in the order whose CCW sweep passes
            // through the user's MID click. addArc keeps only (center,
            // start, end) and everything downstream sweeps CCW start→end -
            // committing the wrong order flips the arc to the complementary
            // side ("comes out weird on first try, inverts after third
            // click... randomly" - random because it depended on which side
            // of the chord the bulge was clicked).
            auto ang = [&](glm::vec2 p) {
                float a = std::atan2(p.y - center.y, p.x - center.x);
                if (a < 0.0f) a += 2.0f * static_cast<float>(M_PI);
                return a;
            };
            float sA = ang(start), eA = ang(end), mA = ang(mid);
            float sweep = eA - sA;
            if (sweep <= 0.0f) sweep += 2.0f * static_cast<float>(M_PI);
            float rel = mA - sA;
            if (rel < 0.0f) rel += 2.0f * static_cast<float>(M_PI);
            if (rel > sweep) std::swap(startId, endId);

            m_sketch->addArc(centerId, startId, endId, static_cast<double>(radius));
        }

        m_isPlacing = false;
        m_clickCount = 0;
    }
}

void SketchTool::handleSplineTool(glm::vec2 pos) {
    if (!m_sketch) return;

    // Each click adds a control point
    int ptId = -1;

    // Check if snapping to an existing point (snap() has already pulled the
    // click exactly onto any nearby point, so an exact compare suffices)
    const auto& points = m_sketch->getPoints();
    for (const auto& pt : points) {
        if (glm::length(pos - pt.pos) < 1e-4f) {
            ptId = pt.id;
            break;
        }
    }

    // Finishing flow (this used to not exist - the spline just "kept
    // going" no matter what you clicked):
    // - clicking the FIRST control point closes the loop and commits
    // - clicking the LAST placed point again commits the open spline
    if (!m_splinePoints.empty() && ptId >= 0) {
        if (ptId == m_splinePoints.front() && m_splinePoints.size() >= 3) {
            // Close the loop: append the front id (front==back marks closed)
            // on the ALREADY-COMMITTED spline and end placement.
            if (m_activeSplineId >= 0)
                m_sketch->appendSplineControlPoint(m_activeSplineId, ptId);
            m_splinePoints.clear();
            m_activeSplineId = -1;
            m_isPlacing = false;
            m_clickCount = 0;
            return;
        }
        if (ptId == m_splinePoints.back()) {
            // Clicking the last point again ends placement - the spline has
            // been committed and growing since the 2nd point, so there is
            // nothing left to do but reset the tool.
            m_splinePoints.clear();
            m_activeSplineId = -1;
            m_isPlacing = false;
            m_clickCount = 0;
            return;
        }
    }

    if (ptId == -1) {
        ptId = m_sketch->addPoint(pos);
    }

    m_splinePoints.push_back(ptId);
    // COMMIT EARLY, GROW PER CLICK: the spline element exists from the 2nd
    // point on, so every undo snapshot holds the spline-so-far - undo then
    // shrinks it one control point at a time ("as though it was committed
    // earlier") instead of deleting the curve and stranding orphan dots.
    if (m_splinePoints.size() == 2)
        m_activeSplineId = m_sketch->addSpline(m_splinePoints);
    else if (m_splinePoints.size() > 2 && m_activeSplineId >= 0)
        m_sketch->appendSplineControlPoint(m_activeSplineId, ptId);

    if (!m_isPlacing) {
        m_firstClick = pos;
        m_isPlacing = true;
    }

    // Direction of the control leg just laid down, so the perpendicular- and
    // parallel-to-previous guides work while the NEXT control point is placed -
    // the same continuation the line chain gets. A spline's control polygon is
    // what the user is actually steering, so its last leg is the meaningful
    // "previous direction" even though the curve itself is smooth.
    if (m_splinePoints.size() >= 2) {
        const SketchPoint* a =
            m_sketch->getPoint(m_splinePoints[m_splinePoints.size() - 2]);
        const SketchPoint* b = m_sketch->getPoint(m_splinePoints.back());
        if (a && b) {
            const glm::vec2 d = b->pos - a->pos;
            const float dl = glm::length(d);
            if (dl > 1e-6f) {
                m_prevLineDir = d / dl;
                m_hasPrevLineDir = true;
            }
        }
    }

    m_clickCount = static_cast<int>(m_splinePoints.size());
    // Also finalized via onConfirm() (Enter key)
}

void SketchTool::removeLastSplinePoint() {
    if (!m_sketch || m_splinePoints.empty()) return;
    int id = m_splinePoints.back();
    m_splinePoints.pop_back();

    // Shrink the committed-and-growing spline too; below 2 points it stops
    // being a curve - remove the element entirely.
    if (m_activeSplineId >= 0) {
        if (!m_sketch->popSplineControlPoint(m_activeSplineId)) {
            m_sketch->removeElement(m_activeSplineId);
            m_activeSplineId = -1;
        }
    }

    // Only delete the sketch point if nothing references it: not this
    // spline-in-progress (duplicate snaps), not any committed element.
    bool referenced =
        std::count(m_splinePoints.begin(), m_splinePoints.end(), id) > 0;
    if (!referenced) {
        for (const auto& l : m_sketch->getLines())
            if (l.startPointId == id || l.endPointId == id) {
                referenced = true; break;
            }
        if (!referenced)
            for (const auto& c : m_sketch->getCircles())
                if (c.centerPointId == id) { referenced = true; break; }
        if (!referenced)
            for (const auto& a : m_sketch->getArcs())
                if (a.centerPointId == id || a.startPointId == id ||
                    a.endPointId == id) { referenced = true; break; }
        if (!referenced)
            for (const auto& sp : m_sketch->getSplines())
                for (int cid : sp.controlPointIds)
                    if (cid == id) { referenced = true; break; }
        if (!referenced)
            for (const auto& pg : m_sketch->getPolygons()) {
                if (pg.centerPointId == id) { referenced = true; break; }
                for (int vid : pg.vertexPointIds)
                    if (vid == id) { referenced = true; break; }
                if (referenced) break;
            }
    }
    if (!referenced) m_sketch->removeElement(id);

    m_clickCount = static_cast<int>(m_splinePoints.size());
    // The leg the perpendicular/parallel guides were following may have just
    // been removed; recompute it from what is left.
    m_hasPrevLineDir = false;
    if (m_splinePoints.size() >= 2) {
        const SketchPoint* a =
            m_sketch->getPoint(m_splinePoints[m_splinePoints.size() - 2]);
        const SketchPoint* b = m_sketch->getPoint(m_splinePoints.back());
        if (a && b) {
            const glm::vec2 d = b->pos - a->pos;
            const float dl = glm::length(d);
            if (dl > 1e-6f) { m_prevLineDir = d / dl; m_hasPrevLineDir = true; }
        }
    }
    if (m_splinePoints.empty()) m_isPlacing = false;
}

// ─── Trim tool ──────────────────────────────────────────────────────────────
//
// The trim tool removes the segment of a sketch element between its two nearest
// intersections with any other element. If the element has no intersections,
// the whole element is removed.
//
// Splines are cut like anything else: crossings are found on the sampled curve
// (other splines, lines, arcs, circles, standalone points, and the spline
// crossing itself), and what is left becomes new splines ending on the cut. A
// polygon edge is cut as the plain line it is, the polygon dissolving into
// lines first; an edge nothing crosses still removes the whole polygon.

namespace {

// Wrap angle into [0, 2π).
float wrap2Pi(float a) {
    const float TWO_PI = 2.0f * static_cast<float>(M_PI);
    while (a < 0.0f) a += TWO_PI;
    while (a >= TWO_PI) a -= TWO_PI;
    return a;
}

// Closest point on segment p1→p2 to q, returns squared distance.
float distSqPointSegment(glm::vec2 q, glm::vec2 p1, glm::vec2 p2, float* outT = nullptr) {
    glm::vec2 d = p2 - p1;
    float len2 = glm::dot(d, d);
    if (len2 < 1e-12f) {
        if (outT) *outT = 0.0f;
        glm::vec2 v = q - p1;
        return glm::dot(v, v);
    }
    float t = glm::dot(q - p1, d) / len2;
    t = std::clamp(t, 0.0f, 1.0f);
    if (outT) *outT = t;
    glm::vec2 closest = p1 + t * d;
    glm::vec2 v = q - closest;
    return glm::dot(v, v);
}

// True if angle θ falls within arc going CCW from startAngle to endAngle.
bool angleInArc(float theta, float startAngle, float endAngle) {
    float s = wrap2Pi(startAngle);
    float e = wrap2Pi(endAngle);
    float t = wrap2Pi(theta);
    if (s <= e) return t >= s - 1e-5f && t <= e + 1e-5f;
    // arc crosses 0
    return t >= s - 1e-5f || t <= e + 1e-5f;
}

struct Hit { glm::vec2 pos; float param; };

// Intersect line p1-p2 with line p3-p4. param is t along p1→p2.
void intersectLineLine(glm::vec2 p1, glm::vec2 p2, glm::vec2 p3, glm::vec2 p4,
                       std::vector<Hit>& out) {
    glm::vec2 d1 = p2 - p1;
    glm::vec2 d2 = p4 - p3;
    float denom = d1.x * d2.y - d1.y * d2.x;
    if (std::abs(denom) < 1e-10f) return; // parallel
    float t = ((p3.x - p1.x) * d2.y - (p3.y - p1.y) * d2.x) / denom;
    float u = ((p3.x - p1.x) * d1.y - (p3.y - p1.y) * d1.x) / denom;
    const float eps = 1e-4f;
    if (t < -eps || t > 1.0f + eps) return;
    if (u < -eps || u > 1.0f + eps) return;
    out.push_back({p1 + t * d1, t});
}

// Intersect line p1-p2 with circle (center, radius). param = t along the line.
void intersectLineCircle(glm::vec2 p1, glm::vec2 p2, glm::vec2 center, float radius,
                         std::vector<Hit>& out) {
    glm::vec2 d = p2 - p1;
    glm::vec2 f = p1 - center;
    float a = glm::dot(d, d);
    float b = 2.0f * glm::dot(f, d);
    float c = glm::dot(f, f) - radius * radius;
    float disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) return;
    disc = std::sqrt(disc);
    const float eps = 1e-4f;
    for (float t : { (-b - disc) / (2 * a), (-b + disc) / (2 * a) }) {
        if (t < -eps || t > 1.0f + eps) continue;
        out.push_back({p1 + t * d, t});
    }
}

// Intersect line with arc (filter line-circle by arc angle range).
void intersectLineArc(glm::vec2 p1, glm::vec2 p2, glm::vec2 center, float radius,
                      float startAngle, float endAngle, std::vector<Hit>& out) {
    std::vector<Hit> tmp;
    intersectLineCircle(p1, p2, center, radius, tmp);
    for (const auto& h : tmp) {
        glm::vec2 r = h.pos - center;
        float theta = std::atan2(r.y, r.x);
        if (angleInArc(theta, startAngle, endAngle)) out.push_back(h);
    }
}

// Intersect circle (c1,r1) with circle (c2,r2). Param = angle on circle 1.
void intersectCircleCircle(glm::vec2 c1, float r1, glm::vec2 c2, float r2,
                           std::vector<Hit>& out) {
    glm::vec2 d = c2 - c1;
    float dist = glm::length(d);
    if (dist < 1e-10f) return; // concentric
    if (dist > r1 + r2 + 1e-5f) return;
    if (dist < std::abs(r1 - r2) - 1e-5f) return;
    float a = (r1 * r1 - r2 * r2 + dist * dist) / (2.0f * dist);
    float h2 = r1 * r1 - a * a;
    float h = (h2 > 0.0f) ? std::sqrt(h2) : 0.0f;
    glm::vec2 mid = c1 + d * (a / dist);
    glm::vec2 perp(-d.y / dist, d.x / dist);
    for (int sign : { 1, -1 }) {
        glm::vec2 p = mid + perp * (h * static_cast<float>(sign));
        float theta = std::atan2(p.y - c1.y, p.x - c1.x);
        out.push_back({p, theta});
        if (h < 1e-6f) break; // tangent
    }
}

// ── Splines as polylines ────────────────────────────────────────────────────
// Trim treats a spline as its sampled curve (24 samples a span, the same density
// the pick uses). A hit's `param` is a SAMPLE COORDINATE: i + t for a point a
// fraction t along segment i of the polyline, so it converts straight back to a
// position and to "which control points lie before this cut".
constexpr int kTrimSplineSegs = 24;

// Point at sample coordinate s (clamped to the polyline).
glm::vec2 polylineAt(const std::vector<glm::vec2>& P, float s) {
    if (P.empty()) return glm::vec2(0.0f);
    if (s <= 0.0f) return P.front();
    float maxS = static_cast<float>(P.size() - 1);
    if (s >= maxS) return P.back();
    int i = static_cast<int>(s);
    float t = s - static_cast<float>(i);
    return P[i] + t * (P[i + 1] - P[i]);
}

// Nearest point on the polyline to q: its sample coordinate, and squared distance.
float polylineNearest(const std::vector<glm::vec2>& P, glm::vec2 q, float* outS) {
    float best = std::numeric_limits<float>::max();
    float bestS = 0.0f;
    for (size_t i = 0; i + 1 < P.size(); ++i) {
        float t;
        float d = distSqPointSegment(q, P[i], P[i + 1], &t);
        if (d < best) { best = d; bestS = static_cast<float>(i) + t; }
    }
    if (outS) *outS = bestS;
    return best;
}

// Segment-segment intersection; t along a0→a1, u along b0→b1, both in [0,1].
bool segSeg(glm::vec2 a0, glm::vec2 a1, glm::vec2 b0, glm::vec2 b1, float& t, float& u) {
    glm::vec2 d1 = a1 - a0;
    glm::vec2 d2 = b1 - b0;
    float denom = d1.x * d2.y - d1.y * d2.x;
    // Relative to the segment lengths, not absolute: two collinear sample runs
    // (a 2-point spline is a straight line) have a cross product that is exactly
    // 0 on x86 but ~1e-7 of rounding noise where the compiler fuses multiply-adds
    // (Apple arm64), and that noise read as a crossing at a random spot.
    if (std::abs(denom) <= 1e-6f * glm::length(d1) * glm::length(d2)) return false;
    t = ((b0.x - a0.x) * d2.y - (b0.y - a0.y) * d2.x) / denom;
    u = ((b0.x - a0.x) * d1.y - (b0.y - a0.y) * d1.x) / denom;
    const float eps = 1e-4f;
    return t >= -eps && t <= 1.0f + eps && u >= -eps && u <= 1.0f + eps;
}

struct ChunkBox { glm::vec2 lo, hi; };

// Bounding boxes over runs of kChunk segments. A traced spline can be many
// thousands of samples and Trim re-plans on every mouse move, so spline-vs-
// spline walks chunk pairs first and only descends into overlapping ones.
constexpr size_t kChunk = 16;

std::vector<ChunkBox> chunkBoxes(const std::vector<glm::vec2>& P, float pad) {
    std::vector<ChunkBox> out;
    for (size_t i = 0; i + 1 < P.size(); i += kChunk) {
        size_t last = std::min(i + kChunk, P.size() - 1);
        ChunkBox b{P[i], P[i]};
        for (size_t k = i; k <= last; ++k) {
            b.lo = glm::min(b.lo, P[k]);
            b.hi = glm::max(b.hi, P[k]);
        }
        b.lo -= glm::vec2(pad);
        b.hi += glm::vec2(pad);
        out.push_back(b);
    }
    return out;
}

bool boxesOverlap(const ChunkBox& a, const ChunkBox& b) {
    return a.lo.x <= b.hi.x && b.lo.x <= a.hi.x && a.lo.y <= b.hi.y && b.lo.y <= a.hi.y;
}

// Crossings between polylines A and B as (sampleCoordInA, sampleCoordInB).
// With `self` set, B is A: adjacent segments are skipped (they only share a
// vertex), as is the closing pair of a closed curve, and each crossing is
// reported once.
void intersectPolylines(const std::vector<glm::vec2>& A, const std::vector<glm::vec2>& B,
                        bool self, bool closed,
                        std::vector<std::pair<float, float>>& out) {
    if (A.size() < 2 || B.size() < 2) return;
    const std::vector<ChunkBox> ba = chunkBoxes(A, 1e-3f);
    const std::vector<ChunkBox> bb = self ? ba : chunkBoxes(B, 1e-3f);
    const size_t nA = A.size() - 1, nB = B.size() - 1;
    for (size_t ca = 0; ca < ba.size(); ++ca) {
        for (size_t cb = self ? ca : 0; cb < bb.size(); ++cb) {
            if (!boxesOverlap(ba[ca], bb[cb])) continue;
            size_t i0 = ca * kChunk, i1 = std::min(i0 + kChunk, nA);
            size_t j0 = cb * kChunk, j1 = std::min(j0 + kChunk, nB);
            for (size_t i = i0; i < i1; ++i) {
                for (size_t j = j0; j < j1; ++j) {
                    if (self) {
                        if (j < i + 2) continue;
                        if (closed && i == 0 && j == nA - 1) continue;
                    }
                    float t, u;
                    if (!segSeg(A[i], A[i + 1], B[j], B[j + 1], t, u)) continue;
                    out.emplace_back(static_cast<float>(i) + t, static_cast<float>(j) + u);
                }
            }
        }
    }
}

} // anonymous

// Returns elementId of the picked element, or -1 if none within threshold.
// Sets pickType to one of "line","circle","arc","spline","polygon".
static int pickSketchElement(const Sketch& sketch, glm::vec2 pos, float threshold,
                             std::string& pickType) {
    float bestDistSq = threshold * threshold;
    int bestId = -1;
    pickType.clear();

    // A polygon's edges are real SketchLine entries (Sketch::addPolygon),
    // also present in sketch.getLines(). Skip them in the Lines loop below so
    // a click on a polygon edge is only ever claimed by the Polygons loop -
    // without this, both loops compute the identical distance for the same
    // edge and the Lines loop (running first) always wins the tie.
    std::unordered_set<int> polygonLineIds;
    for (const auto& po : sketch.getPolygons())
        for (int lid : po.lineIds) polygonLineIds.insert(lid);

    // Lines
    for (const auto& ln : sketch.getLines()) {
        if (polygonLineIds.count(ln.id)) continue;
        const SketchPoint* a = sketch.getPoint(ln.startPointId);
        const SketchPoint* b = sketch.getPoint(ln.endPointId);
        if (!a || !b) continue;
        float dsq = distSqPointSegment(pos, a->pos, b->pos);
        if (dsq < bestDistSq) { bestDistSq = dsq; bestId = ln.id; pickType = "line"; }
    }
    // Circles
    for (const auto& ci : sketch.getCircles()) {
        const SketchPoint* c = sketch.getPoint(ci.centerPointId);
        if (!c) continue;
        float d = glm::length(pos - c->pos);
        float dsq = (d - static_cast<float>(ci.radius)) * (d - static_cast<float>(ci.radius));
        if (dsq < bestDistSq) { bestDistSq = dsq; bestId = ci.id; pickType = "circle"; }
    }
    // Arcs
    for (const auto& ar : sketch.getArcs()) {
        const SketchPoint* c = sketch.getPoint(ar.centerPointId);
        const SketchPoint* s = sketch.getPoint(ar.startPointId);
        const SketchPoint* e = sketch.getPoint(ar.endPointId);
        if (!c || !s || !e) continue;
        glm::vec2 r = pos - c->pos;
        float distC = glm::length(r);
        float perimeterDist = std::abs(distC - static_cast<float>(ar.radius));
        float theta = std::atan2(r.y, r.x);
        float startA = std::atan2(s->pos.y - c->pos.y, s->pos.x - c->pos.x);
        float endA = std::atan2(e->pos.y - c->pos.y, e->pos.x - c->pos.x);
        if (angleInArc(theta, startA, endA)) {
            float dsq = perimeterDist * perimeterDist;
            if (dsq < bestDistSq) { bestDistSq = dsq; bestId = ar.id; pickType = "arc"; }
        }
    }
    // Splines: walk the densified curve so a click on the visible green stroke
    // picks the spline, not just clicks landing on a control-point square.
    // (Steve: couldn't trim/delete a spline by clicking on the curve - old
    // picker only checked proximity to control points, so clicking between
    // them missed entirely.)
    for (const auto& sp : sketch.getSplines()) {
        std::vector<glm::vec2> samp = sketch.sampleSpline2D(sp, 24);
        for (size_t i = 0; i + 1 < samp.size(); ++i) {
            float dsq = distSqPointSegment(pos, samp[i], samp[i + 1]);
            if (dsq < bestDistSq) {
                bestDistSq = dsq; bestId = sp.id; pickType = "spline";
            }
        }
    }
    // Polygons: walk the edges between consecutive vertices (closed loop) so a
    // click on a polygon side picks it, not only clicks at the vertex squares.
    for (const auto& po : sketch.getPolygons()) {
        const auto& ids = po.vertexPointIds;
        size_t n = ids.size();
        for (size_t i = 0; i < n; ++i) {
            const SketchPoint* a = sketch.getPoint(ids[i]);
            const SketchPoint* b = sketch.getPoint(ids[(i + 1) % n]);
            if (!a || !b) continue;
            float dsq = distSqPointSegment(pos, a->pos, b->pos);
            if (dsq < bestDistSq) {
                bestDistSq = dsq; bestId = po.id; pickType = "polygon";
            }
        }
    }
    return bestId;
}

// Collect intersection points + parameters along a given line element.
// `threshold` is the same model-space pick radius the trim click itself used
// (see handleTrimTool) - it's how a standalone SketchPoint sitting on the
// line, below, decides whether it's actually ON the line or just nearby.
static void collectLineIntersections(const Sketch& sketch, const SketchLine& target,
                                     float threshold, std::vector<Hit>& out) {
    const SketchPoint* a = sketch.getPoint(target.startPointId);
    const SketchPoint* b = sketch.getPoint(target.endPointId);
    if (!a || !b) return;
    glm::vec2 p1 = a->pos, p2 = b->pos;

    for (const auto& ln : sketch.getLines()) {
        if (ln.id == target.id) continue;
        const SketchPoint* c = sketch.getPoint(ln.startPointId);
        const SketchPoint* d = sketch.getPoint(ln.endPointId);
        if (!c || !d) continue;
        intersectLineLine(p1, p2, c->pos, d->pos, out);
    }
    for (const auto& ci : sketch.getCircles()) {
        const SketchPoint* c = sketch.getPoint(ci.centerPointId);
        if (!c) continue;
        intersectLineCircle(p1, p2, c->pos, static_cast<float>(ci.radius), out);
    }
    for (const auto& ar : sketch.getArcs()) {
        const SketchPoint* c = sketch.getPoint(ar.centerPointId);
        const SketchPoint* s = sketch.getPoint(ar.startPointId);
        const SketchPoint* e = sketch.getPoint(ar.endPointId);
        if (!c || !s || !e) continue;
        float startA = std::atan2(s->pos.y - c->pos.y, s->pos.x - c->pos.x);
        float endA = std::atan2(e->pos.y - c->pos.y, e->pos.x - c->pos.x);
        intersectLineArc(p1, p2, c->pos, static_cast<float>(ar.radius), startA, endA, out);
    }
    for (const auto& sp : sketch.getSplines()) {
        const std::vector<glm::vec2> samp = sketch.sampleSpline2D(sp, kTrimSplineSegs);
        for (size_t i = 0; i + 1 < samp.size(); ++i)
            intersectLineLine(p1, p2, samp[i], samp[i + 1], out);
    }
    // A point isn't a curve, so it can never register a geometric
    // intersection the way another line/circle/arc does above - but a point
    // sitting on this line (e.g. placed there with the Point tool) is exactly
    // what a user means by "trim boundary here". Only its own two endpoints
    // are excluded; every other sketch point within pick range of the
    // segment's INTERIOR (not clamped onto an endpoint) counts.
    const float thresholdSq = threshold * threshold;
    for (const auto& pt : sketch.getPoints()) {
        if (pt.id == target.startPointId || pt.id == target.endPointId) continue;
        if (pt.fromText) continue;
        float t;
        float dsq = distSqPointSegment(pt.pos, p1, p2, &t);
        if (dsq < thresholdSq && t > 1e-3f && t < 1.0f - 1e-3f)
            out.push_back({pt.pos, t});
    }
}

// Collect intersection angles around a circle element (parameters are angles in [0,2π)).
// `threshold` is the same model-space pick radius the trim click used (see
// collectLineIntersections above for why: a standalone point on the rim is a
// trim boundary too, even though it's not a curve and so intersects nothing).
static void collectCircleIntersections(const Sketch& sketch, glm::vec2 center, float radius,
                                       int skipId, float threshold, std::vector<Hit>& out) {
    for (const auto& ln : sketch.getLines()) {
        if (ln.id == skipId) continue;
        const SketchPoint* a = sketch.getPoint(ln.startPointId);
        const SketchPoint* b = sketch.getPoint(ln.endPointId);
        if (!a || !b) continue;
        std::vector<Hit> tmp;
        intersectLineCircle(a->pos, b->pos, center, radius, tmp);
        for (auto& h : tmp) {
            float theta = std::atan2(h.pos.y - center.y, h.pos.x - center.x);
            out.push_back({h.pos, wrap2Pi(theta)});
        }
    }
    for (const auto& ci : sketch.getCircles()) {
        if (ci.id == skipId) continue;
        const SketchPoint* c = sketch.getPoint(ci.centerPointId);
        if (!c) continue;
        std::vector<Hit> tmp;
        intersectCircleCircle(center, radius, c->pos, static_cast<float>(ci.radius), tmp);
        for (auto& h : tmp) out.push_back({h.pos, wrap2Pi(h.param)});
    }
    for (const auto& ar : sketch.getArcs()) {
        if (ar.id == skipId) continue;
        const SketchPoint* c = sketch.getPoint(ar.centerPointId);
        const SketchPoint* s = sketch.getPoint(ar.startPointId);
        const SketchPoint* e = sketch.getPoint(ar.endPointId);
        if (!c || !s || !e) continue;
        std::vector<Hit> tmp;
        intersectCircleCircle(center, radius, c->pos, static_cast<float>(ar.radius), tmp);
        float startA = std::atan2(s->pos.y - c->pos.y, s->pos.x - c->pos.x);
        float endA = std::atan2(e->pos.y - c->pos.y, e->pos.x - c->pos.x);
        for (auto& h : tmp) {
            glm::vec2 r = h.pos - c->pos;
            float thetaOnOther = std::atan2(r.y, r.x);
            if (!angleInArc(thetaOnOther, startA, endA)) continue;
            float theta = std::atan2(h.pos.y - center.y, h.pos.x - center.x);
            out.push_back({h.pos, wrap2Pi(theta)});
        }
    }
    for (const auto& sp : sketch.getSplines()) {
        const std::vector<glm::vec2> samp = sketch.sampleSpline2D(sp, kTrimSplineSegs);
        for (size_t i = 0; i + 1 < samp.size(); ++i) {
            std::vector<Hit> tmp;
            intersectLineCircle(samp[i], samp[i + 1], center, radius, tmp);
            for (auto& h : tmp) {
                float theta = std::atan2(h.pos.y - center.y, h.pos.x - center.x);
                out.push_back({h.pos, wrap2Pi(theta)});
            }
        }
    }
    // Standalone points sitting on this rim - see comment above. A target
    // arc's own start/end points land here too (they ARE on its rim by
    // construction), but that's harmless: the caller's bounds math already
    // discards hits within `threshold` of its own 0/total sweep angle.
    const float thresholdSq = threshold * threshold;
    for (const auto& pt : sketch.getPoints()) {
        if (pt.fromText) continue;
        float d = glm::length(pt.pos - center);
        float rimDist = d - radius;
        if (rimDist * rimDist < thresholdSq) {
            float theta = std::atan2(pt.pos.y - center.y, pt.pos.x - center.x);
            out.push_back({pt.pos, wrap2Pi(theta)});
        }
    }
}

// Every place something else crosses (or touches) spline `target`, as sample
// coordinates along `samp` (the spline's own sampled polyline). Includes other
// splines, the spline crossing ITSELF (a loop), and standalone points on it.
static void collectSplineIntersections(const Sketch& sketch, const SketchSpline& target,
                                       const std::vector<glm::vec2>& samp, bool closed,
                                       float threshold, std::vector<float>& out) {
    for (const auto& ln : sketch.getLines()) {
        const SketchPoint* c = sketch.getPoint(ln.startPointId);
        const SketchPoint* d = sketch.getPoint(ln.endPointId);
        if (!c || !d) continue;
        for (size_t i = 0; i + 1 < samp.size(); ++i) {
            float t, u;
            if (segSeg(samp[i], samp[i + 1], c->pos, d->pos, t, u))
                out.push_back(static_cast<float>(i) + t);
        }
    }
    for (const auto& ci : sketch.getCircles()) {
        const SketchPoint* c = sketch.getPoint(ci.centerPointId);
        if (!c) continue;
        for (size_t i = 0; i + 1 < samp.size(); ++i) {
            std::vector<Hit> tmp;
            intersectLineCircle(samp[i], samp[i + 1], c->pos, static_cast<float>(ci.radius), tmp);
            for (const auto& h : tmp) out.push_back(static_cast<float>(i) + h.param);
        }
    }
    for (const auto& ar : sketch.getArcs()) {
        const SketchPoint* c = sketch.getPoint(ar.centerPointId);
        const SketchPoint* s = sketch.getPoint(ar.startPointId);
        const SketchPoint* e = sketch.getPoint(ar.endPointId);
        if (!c || !s || !e) continue;
        float startA = std::atan2(s->pos.y - c->pos.y, s->pos.x - c->pos.x);
        float endA = std::atan2(e->pos.y - c->pos.y, e->pos.x - c->pos.x);
        for (size_t i = 0; i + 1 < samp.size(); ++i) {
            std::vector<Hit> tmp;
            intersectLineArc(samp[i], samp[i + 1], c->pos, static_cast<float>(ar.radius),
                             startA, endA, tmp);
            for (const auto& h : tmp) out.push_back(static_cast<float>(i) + h.param);
        }
    }
    std::vector<std::pair<float, float>> xs;
    for (const auto& sp : sketch.getSplines()) {
        if (sp.id == target.id) {
            intersectPolylines(samp, samp, true, closed, xs);
            for (const auto& x : xs) { out.push_back(x.first); out.push_back(x.second); }
        } else {
            intersectPolylines(samp, sketch.sampleSpline2D(sp, kTrimSplineSegs), false, false, xs);
            for (const auto& x : xs) out.push_back(x.first);
        }
        xs.clear();
    }
    // A standalone point on the curve (Point tool, or another element's end
    // landing mid-spline) is a boundary too - same rule as for lines.
    std::unordered_set<int> own(target.controlPointIds.begin(), target.controlPointIds.end());
    const std::vector<ChunkBox> boxes = chunkBoxes(samp, threshold);
    const float thresholdSq = threshold * threshold;
    for (const auto& pt : sketch.getPoints()) {
        if (pt.fromText || own.count(pt.id)) continue;
        bool near = false;
        for (const auto& b : boxes)
            if (pt.pos.x >= b.lo.x && pt.pos.x <= b.hi.x &&
                pt.pos.y >= b.lo.y && pt.pos.y <= b.hi.y) { near = true; break; }
        if (!near) continue;
        float s;
        if (polylineNearest(samp, pt.pos, &s) < thresholdSq) out.push_back(s);
    }
}

namespace {

// Plan for a single trim click: what to delete, plus the data needed to
// regenerate the surviving sub-segments. Computed by planTrim() without any
// mutation so that both the hover preview and the actual click use the same
// geometric decision.
struct TrimAction {
    enum class Kind { None, FullDelete, Line, Circle, Arc, Spline };

    Kind kind = Kind::None;
    int targetId = -1;

    // Trimming one edge of a polygon: the polygon is dissolved into its plain
    // lines first (targetId is then that edge's line). -1 otherwise.
    int explodePolygonId = -1;

    // Line
    glm::vec2 lineP1{0}, lineP2{0};
    int lineKillIndex = -1;
    std::vector<float> lineBounds;

    // Circle (whole circle being cut into arcs)
    glm::vec2 circCenter{0};
    float circRadius = 0.0f;
    int circCenterPointId = -1;
    int circKillIndex = -1;
    std::vector<float> circAngles; // CCW-sorted intersection angles in [0, 2π)

    // Arc (existing arc being cut into sub-arcs)
    glm::vec2 arcCenter{0};
    float arcRadius = 0.0f;
    float arcStartA = 0.0f;
    int arcCenterPointId = -1;
    int arcKillIndex = -1;
    std::vector<float> arcBounds; // CCW distances from arcStartA: [0, d1, ..., totalArc]

    // Spline: each surviving piece is a run of control points. id >= 0 is an
    // existing sketch point (kept so constraints on it survive); -1 is a new
    // cut point to be created at `pos` (or welded to what is already there).
    struct SplineCtrl { int id = -1; glm::vec2 pos{0}; };
    std::vector<std::vector<SplineCtrl>> splinePieces;
    std::vector<glm::vec2> splineKillPoly; // the stretch being removed (preview)

    bool valid() const { return kind != Kind::None; }
};

// Cut a line at everything crossing it and pick the stretch under `pos`.
// False when there is nothing to cut at (the caller deletes the whole thing).
bool planLineTrim(const Sketch& sketch, const SketchLine& line, glm::vec2 pos,
                  float threshold, TrimAction& action) {
    const SketchPoint* a = sketch.getPoint(line.startPointId);
    const SketchPoint* b = sketch.getPoint(line.endPointId);
    if (!a || !b) return false;
    action.lineP1 = a->pos;
    action.lineP2 = b->pos;

    std::vector<Hit> hits;
    collectLineIntersections(sketch, line, threshold, hits);
    if (hits.empty()) return false;

    std::sort(hits.begin(), hits.end(),
              [](const Hit& x, const Hit& y) { return x.param < y.param; });
    std::vector<Hit> uniq;
    for (const auto& h : hits) {
        if (uniq.empty() || std::abs(h.param - uniq.back().param) > 1e-3f) uniq.push_back(h);
    }

    std::vector<float> bounds;
    bounds.push_back(0.0f);
    for (const auto& h : uniq) {
        if (h.param > 1e-3f && h.param < 1.0f - 1e-3f) bounds.push_back(h.param);
    }
    bounds.push_back(1.0f);
    if (bounds.size() <= 2) return false;

    float tClick;
    distSqPointSegment(pos, action.lineP1, action.lineP2, &tClick);

    int killIndex = -1;
    for (int i = 0; i + 1 < static_cast<int>(bounds.size()); ++i) {
        if (tClick >= bounds[i] - 1e-3f && tClick <= bounds[i + 1] + 1e-3f) {
            killIndex = i; break;
        }
    }
    if (killIndex < 0) return false;

    action.kind = TrimAction::Kind::Line;
    action.lineBounds = std::move(bounds);
    action.lineKillIndex = killIndex;
    return true;
}

// Cut a spline at everything crossing it and remove the stretch under `pos`.
// What is left of it becomes one or two new splines through the same control
// points, ending exactly on the cut. False when nothing crosses it (the caller
// deletes it whole).
//
// A spline through control points is rebuilt from its points, so a survivor
// is the original curve only to within the curve's own tangent behaviour: its
// outer control points are unchanged and the cut lies on the old curve, but the
// last span before a cut is re-fitted rather than clipped.
bool planSplineTrim(const Sketch& sketch, const SketchSpline& spl, glm::vec2 pos,
                    float threshold, TrimAction& action) {
    std::vector<int> cidx, cids;
    const std::vector<glm::vec2> samp = sketch.sampleSpline2D(spl, kTrimSplineSegs, &cidx, &cids);
    if (samp.size() < 3 || cids.size() < 2) return false;
    const bool closed = spl.controlPointIds.size() > 2 &&
                        spl.controlPointIds.front() == spl.controlPointIds.back();
    const float maxS = static_cast<float>(samp.size() - 1);
    const float eps = 0.02f; // sample units; a cut this close to an end is the end

    std::vector<float> raw;
    collectSplineIntersections(sketch, spl, samp, closed, threshold, raw);
    std::vector<float> cuts;
    for (float v : raw) {
        if (closed) {
            if (v >= maxS - eps) v = 0.0f; // the seam: same point as sample 0
            cuts.push_back(v);
        } else if (v > eps && v < maxS - eps) {
            cuts.push_back(v);
        }
    }
    std::sort(cuts.begin(), cuts.end());
    std::vector<float> h;
    for (float v : cuts) if (h.empty() || v - h.back() > eps) h.push_back(v);
    if (closed && h.size() > 1 && h.front() + maxS - h.back() <= eps) h.pop_back();
    const int k = static_cast<int>(h.size());
    if (closed ? k < 2 : k < 1) return false;

    float sc;
    polylineNearest(samp, pos, &sc);

    // Stretches [lo,hi] in unwrapped sample coordinates (hi > lo; closed ones
    // may run past maxS). kill = the one under the cursor.
    struct Span { float lo, hi; };
    std::vector<Span> spans;
    int kill = -1;
    if (closed) {
        for (int i = 0; i < k; ++i) {
            float lo = h[i], hi = h[(i + 1) % k];
            if (hi <= lo) hi += maxS;
            spans.push_back({lo, hi});
            float c = sc < lo ? sc + maxS : sc;
            if (kill < 0 && c >= lo && c <= hi) kill = i;
        }
    } else {
        std::vector<float> bounds{0.0f};
        for (float v : h) bounds.push_back(v);
        bounds.push_back(maxS);
        for (size_t i = 0; i + 1 < bounds.size(); ++i) {
            spans.push_back({bounds[i], bounds[i + 1]});
            if (kill < 0 && sc >= bounds[i] && sc <= bounds[i + 1]) kill = static_cast<int>(i);
        }
    }
    if (kill < 0) return false;

    auto at = [&](float s) {
        if (closed && s > maxS) s -= maxS;
        return polylineAt(samp, s);
    };
    const int nCtrl = static_cast<int>(closed ? cids.size() - 1 : cids.size());

    bool pinCutShape = spl.isC2;
    if (!pinCutShape) {
        for (const auto& c : sketch.getConstraints()) {
            if ((c.type == ConstraintType::Tangent || c.type == ConstraintType::G2) &&
                c.entityA == spl.id) { pinCutShape = true; break; }
        }
    }

    // The survivor running from sample coordinate lo to hi: the cut points at
    // its ends (or the spline's own end points when it runs to one) and every
    // control point strictly between. For global C2 / conditioned splines, add
    // extra on-curve pin points near each cut end so the shape holds.
    auto makePiece = [&](float lo, float hi) {
        std::vector<TrimAction::SplineCtrl> piece;
        std::vector<float> us;
        auto push = [&](int pid, float u) {
            glm::vec2 p = at(u);
            if (!piece.empty() && glm::length(piece.back().pos - p) < 1e-3f) return;
            piece.push_back({pid, p});
            us.push_back(u);
        };
        push(!closed && lo <= 0.0f ? cids.front() : -1, lo);
        for (int m = 0; m < (closed ? 2 : 1); ++m) {
            for (int c = 0; c < nCtrl; ++c) {
                float u = static_cast<float>(cidx[c]) + static_cast<float>(m) * maxS;
                if (u > lo + eps && u < hi - eps) push(cids[c], u);
            }
        }
        push(!closed && hi >= maxS ? cids.back() : -1, hi);
        if (pinCutShape) {
            auto pinCutEnd = [&](int cutIndex) {
                const int nb = cutIndex == 0 ? 1 : static_cast<int>(piece.size()) - 2;
                if (nb < 0 || nb == cutIndex) return;
                const float uCut = us[cutIndex], uNb = us[nb];
                const float len = std::abs(uCut - uNb);
                if (len <= eps) return;
                const float ts[2] = {1.0f / 3.0f, 2.0f / 3.0f};
                const int nT = len > maxS / 3.0f ? 2 : 1;
                int ins = cutIndex == 0 ? 1 : cutIndex;
                for (int i = 0; i < nT; ++i) {
                    const int k = (cutIndex == 0) ? i : (nT - 1 - i);
                    const float s = nT == 2 ? ts[k] : 0.5f;
                    const float u = uCut + (uNb - uCut) * s;
                    const glm::vec2 p = at(u);
                    if (glm::length(piece[ins - 1].pos - p) < 1e-3f) continue;
                    if (ins < static_cast<int>(piece.size()) &&
                        glm::length(piece[ins].pos - p) < 1e-3f) continue;
                    piece.insert(piece.begin() + ins, {-1, p});
                    us.insert(us.begin() + ins, u);
                    ++ins;
                }
            };
            if (!piece.empty() && piece.front().id < 0) pinCutEnd(0);
            if (piece.size() > 1 && piece.back().id < 0)
                pinCutEnd(static_cast<int>(piece.size()) - 1);
        }
        return piece;
    };

    if (closed) {
        // Removing one stretch of a loop leaves the rest as one open curve.
        const Span& ks = spans[kill];
        float lo = ks.hi, hi = ks.lo + maxS;
        if (hi > lo) {
            auto piece = makePiece(lo, hi);
            if (piece.size() >= 2) action.splinePieces.push_back(std::move(piece));
        }
    } else {
        for (int i = 0; i < static_cast<int>(spans.size()); ++i) {
            if (i == kill) continue;
            auto piece = makePiece(spans[i].lo, spans[i].hi);
            if (piece.size() >= 2) action.splinePieces.push_back(std::move(piece));
        }
    }

    // Preview: the stretch that goes.
    const Span& ks = spans[kill];
    action.splineKillPoly.push_back(at(ks.lo));
    for (int m = 0; m < (closed ? 2 : 1); ++m) {
        for (size_t i = 0; i < samp.size(); ++i) {
            float u = static_cast<float>(i) + static_cast<float>(m) * maxS;
            if (u > ks.lo && u < ks.hi) action.splineKillPoly.push_back(samp[i]);
        }
    }
    action.splineKillPoly.push_back(at(ks.hi));

    action.kind = TrimAction::Kind::Spline;
    return true;
}

TrimAction planTrim(const Sketch& sketch, glm::vec2 pos, float threshold) {
    TrimAction action;
    std::string pickType;
    int id = pickSketchElement(sketch, pos, threshold, pickType);
    if (id < 0) return action;
    action.targetId = id;

    if (pickType == "spline") {
        const SketchSpline* spl = nullptr;
        for (const auto& sp : sketch.getSplines()) if (sp.id == id) { spl = &sp; break; }
        if (!spl || !planSplineTrim(sketch, *spl, pos, threshold, action))
            action.kind = TrimAction::Kind::FullDelete;
        return action;
    }

    if (pickType == "polygon") {
        // A polygon's edges are plain lines under the hood. Cut the edge under
        // the cursor between its crossings like any line, dissolving the
        // polygon first (apply). An edge nothing crosses has nothing to cut
        // at, so - as for any uncrossed element - the whole polygon goes.
        action.kind = TrimAction::Kind::FullDelete;
        const SketchPolygon* poly = nullptr;
        for (const auto& po : sketch.getPolygons()) if (po.id == id) { poly = &po; break; }
        if (!poly) return action;
        const SketchLine* edge = nullptr;
        float best = std::numeric_limits<float>::max();
        for (int lid : poly->lineIds) {
            for (const auto& l : sketch.getLines()) {
                if (l.id != lid) continue;
                const SketchPoint* a = sketch.getPoint(l.startPointId);
                const SketchPoint* b = sketch.getPoint(l.endPointId);
                if (!a || !b) break;
                float d = distSqPointSegment(pos, a->pos, b->pos);
                if (d < best) { best = d; edge = &l; }
                break;
            }
        }
        if (!edge) return action;
        TrimAction cut;
        cut.targetId = edge->id;
        if (planLineTrim(sketch, *edge, pos, threshold, cut)) {
            cut.explodePolygonId = poly->id;
            return cut;
        }
        return action;
    }

    if (pickType == "line") {
        const SketchLine* line = nullptr;
        for (const auto& l : sketch.getLines()) if (l.id == id) { line = &l; break; }
        if (!line) return action;
        if (!planLineTrim(sketch, *line, pos, threshold, action))
            action.kind = TrimAction::Kind::FullDelete;
        return action;
    }

    if (pickType == "circle") {
        const SketchCircle* circ = nullptr;
        for (const auto& c : sketch.getCircles()) if (c.id == id) { circ = &c; break; }
        if (!circ) return action;
        const SketchPoint* cp = sketch.getPoint(circ->centerPointId);
        if (!cp) return action;
        action.circCenter = cp->pos;
        action.circRadius = static_cast<float>(circ->radius);
        action.circCenterPointId = circ->centerPointId;

        std::vector<Hit> hits;
        collectCircleIntersections(sketch, action.circCenter, action.circRadius, id, threshold, hits);
        if (hits.empty()) { action.kind = TrimAction::Kind::FullDelete; return action; }

        std::sort(hits.begin(), hits.end(),
                  [](const Hit& x, const Hit& y) { return x.param < y.param; });
        std::vector<float> angles;
        for (const auto& h : hits) {
            if (angles.empty() || std::abs(h.param - angles.back()) > 1e-3f) angles.push_back(h.param);
        }

        glm::vec2 r = pos - action.circCenter;
        float thetaClick = wrap2Pi(std::atan2(r.y, r.x));
        int n = static_cast<int>(angles.size());
        int killIndex = -1;
        for (int i = 0; i < n; ++i) {
            float a = angles[i];
            float b = angles[(i + 1) % n];
            if (angleInArc(thetaClick, a, b)) { killIndex = i; break; }
        }
        if (killIndex < 0) { action.kind = TrimAction::Kind::FullDelete; return action; }

        action.kind = TrimAction::Kind::Circle;
        action.circAngles = std::move(angles);
        action.circKillIndex = killIndex;
        return action;
    }

    if (pickType == "arc") {
        const SketchArc* arc = nullptr;
        for (const auto& a : sketch.getArcs()) if (a.id == id) { arc = &a; break; }
        if (!arc) return action;
        const SketchPoint* cp = sketch.getPoint(arc->centerPointId);
        const SketchPoint* sp = sketch.getPoint(arc->startPointId);
        const SketchPoint* ep = sketch.getPoint(arc->endPointId);
        if (!cp || !sp || !ep) return action;
        action.arcCenter = cp->pos;
        action.arcRadius = static_cast<float>(arc->radius);
        action.arcStartA = std::atan2(sp->pos.y - cp->pos.y, sp->pos.x - cp->pos.x);
        action.arcCenterPointId = arc->centerPointId;
        float endA = std::atan2(ep->pos.y - cp->pos.y, ep->pos.x - cp->pos.x);
        float totalCCW = wrap2Pi(endA - action.arcStartA);

        std::vector<Hit> hits;
        collectCircleIntersections(sketch, action.arcCenter, action.arcRadius, id, threshold, hits);
        std::vector<float> inRangeD; // CCW distances of in-range intersections
        for (const auto& h : hits) {
            float d = wrap2Pi(h.param - action.arcStartA);
            if (d > 1e-3f && d < totalCCW - 1e-3f) inRangeD.push_back(d);
        }
        if (inRangeD.empty()) { action.kind = TrimAction::Kind::FullDelete; return action; }

        std::sort(inRangeD.begin(), inRangeD.end());
        std::vector<float> bounds;
        bounds.push_back(0.0f);
        for (float d : inRangeD) {
            if (bounds.empty() || std::abs(d - bounds.back()) > 1e-3f) bounds.push_back(d);
        }
        bounds.push_back(totalCCW);

        glm::vec2 r = pos - action.arcCenter;
        float dClick = wrap2Pi(std::atan2(r.y, r.x) - action.arcStartA);
        int killIndex = -1;
        for (int i = 0; i + 1 < static_cast<int>(bounds.size()); ++i) {
            if (dClick >= bounds[i] - 1e-3f && dClick <= bounds[i + 1] + 1e-3f) {
                killIndex = i; break;
            }
        }
        if (killIndex < 0) { action.kind = TrimAction::Kind::FullDelete; return action; }

        action.kind = TrimAction::Kind::Arc;
        action.arcBounds = std::move(bounds);
        action.arcKillIndex = killIndex;
        return action;
    }

    return action;
}

// Densify the segment that would be removed into 2D sketch-space points.
// For FullDelete the entire element is densified (so the renderer can highlight it).
void densifyTrimPreview(const Sketch& sketch, const TrimAction& a, std::vector<glm::vec2>& out) {
    out.clear();
    if (a.kind == TrimAction::Kind::FullDelete) {
        for (const auto& l : sketch.getLines()) if (l.id == a.targetId) {
            const SketchPoint* p1 = sketch.getPoint(l.startPointId);
            const SketchPoint* p2 = sketch.getPoint(l.endPointId);
            if (p1 && p2) { out.push_back(p1->pos); out.push_back(p2->pos); }
            return;
        }
        for (const auto& c : sketch.getCircles()) if (c.id == a.targetId) {
            const SketchPoint* cp = sketch.getPoint(c.centerPointId);
            if (!cp) return;
            float r = static_cast<float>(c.radius);
            const int samples = 64;
            for (int i = 0; i <= samples; ++i) {
                float t = 2.0f * static_cast<float>(M_PI) * i / samples;
                out.push_back(cp->pos + glm::vec2(std::cos(t), std::sin(t)) * r);
            }
            return;
        }
        for (const auto& ar : sketch.getArcs()) if (ar.id == a.targetId) {
            const SketchPoint* cp = sketch.getPoint(ar.centerPointId);
            const SketchPoint* sp = sketch.getPoint(ar.startPointId);
            const SketchPoint* ep = sketch.getPoint(ar.endPointId);
            if (!cp || !sp || !ep) return;
            float r = static_cast<float>(ar.radius);
            float startA = std::atan2(sp->pos.y - cp->pos.y, sp->pos.x - cp->pos.x);
            float endA = std::atan2(ep->pos.y - cp->pos.y, ep->pos.x - cp->pos.x);
            float total = wrap2Pi(endA - startA);
            const int samples = 32;
            for (int i = 0; i <= samples; ++i) {
                float t = total * i / samples;
                float th = startA + t;
                out.push_back(cp->pos + glm::vec2(std::cos(th), std::sin(th)) * r);
            }
            return;
        }
        for (const auto& spl : sketch.getSplines()) if (spl.id == a.targetId) {
            out = sketch.sampleSpline2D(spl, 12);
            return;
        }
        for (const auto& po : sketch.getPolygons()) if (po.id == a.targetId) {
            for (int pid : po.vertexPointIds) {
                const SketchPoint* p = sketch.getPoint(pid);
                if (p) out.push_back(p->pos);
            }
            if (!out.empty()) out.push_back(out.front());
            return;
        }
        return;
    }
    switch (a.kind) {
        case TrimAction::Kind::None: return;
        case TrimAction::Kind::FullDelete: return; // handled above
        case TrimAction::Kind::Spline:
            out = a.splineKillPoly;
            return;
        case TrimAction::Kind::Line: {
            float t0 = a.lineBounds[a.lineKillIndex];
            float t1 = a.lineBounds[a.lineKillIndex + 1];
            out.push_back(a.lineP1 + t0 * (a.lineP2 - a.lineP1));
            out.push_back(a.lineP1 + t1 * (a.lineP2 - a.lineP1));
            return;
        }
        case TrimAction::Kind::Circle: {
            int n = static_cast<int>(a.circAngles.size());
            float a0 = a.circAngles[a.circKillIndex];
            float a1 = a.circAngles[(a.circKillIndex + 1) % n];
            float sweep = wrap2Pi(a1 - a0);
            const int samples = 32;
            for (int i = 0; i <= samples; ++i) {
                float t = static_cast<float>(i) / samples;
                float th = a0 + sweep * t;
                out.push_back(a.circCenter +
                              glm::vec2(std::cos(th), std::sin(th)) * a.circRadius);
            }
            return;
        }
        case TrimAction::Kind::Arc: {
            float d0 = a.arcBounds[a.arcKillIndex];
            float d1 = a.arcBounds[a.arcKillIndex + 1];
            const int samples = 32;
            for (int i = 0; i <= samples; ++i) {
                float t = static_cast<float>(i) / samples;
                float th = a.arcStartA + d0 + (d1 - d0) * t;
                out.push_back(a.arcCenter +
                              glm::vec2(std::cos(th), std::sin(th)) * a.arcRadius);
            }
            return;
        }
    }
}

// Reuse an existing sketch point if one already sits within `tol` of `pos`,
// otherwise add a new one. Critical for trim: new sub-segments must share their
// endpoint IDs with the adjacent geometry (the other element that defined the
// intersection point), otherwise buildWires() can't stitch them into a closed
// loop and buildRegions() never sees a manifold region for push/pull.
int findOrAddPoint(Sketch& sketch, glm::vec2 pos, float tol = 1e-2f) {
    for (const auto& p : sketch.getPoints()) {
        if (glm::length(pos - p.pos) < tol) return p.id;
    }
    return sketch.addPoint(pos);
}

void applyTrim(Sketch& sketch, const TrimAction& a) {
    if (a.kind == TrimAction::Kind::None) return;

    // What is left of a construction line, circle, arc or spline after a trim
    // is still construction: trimming one back to a boundary must not turn the
    // remainder into real geometry that suddenly shapes the profile.
    const bool cons = sketch.isConstructionElement(a.targetId);

    if (a.kind == TrimAction::Kind::FullDelete) {
        sketch.removeElement(a.targetId);
        return;
    }

    if (a.kind == TrimAction::Kind::Spline) {
        sketch.removeElement(a.targetId);
        for (const auto& piece : a.splinePieces) {
            std::vector<int> ids;
            for (const auto& c : piece) {
                int pid = (c.id >= 0 && sketch.getPoint(c.id)) ? c.id : findOrAddPoint(sketch, c.pos);
                if (ids.empty() || ids.back() != pid) ids.push_back(pid);
            }
            if (ids.size() >= 2) {
                const int ns = sketch.addSpline(ids);
                if (cons) sketch.setElementConstruction(ns, true);
            }
        }
        return;
    }

    if (a.kind == TrimAction::Kind::Line) {
        // One edge of a polygon: dissolve the polygon so the edge is a plain
        // line (removing it would otherwise take the whole polygon with it).
        if (a.explodePolygonId >= 0) sketch.explodePolygon(a.explodePolygonId);
        sketch.removeElement(a.targetId);
        for (int i = 0; i + 1 < static_cast<int>(a.lineBounds.size()); ++i) {
            if (i == a.lineKillIndex) continue;
            glm::vec2 sp = a.lineP1 + a.lineBounds[i] * (a.lineP2 - a.lineP1);
            glm::vec2 ep = a.lineP1 + a.lineBounds[i + 1] * (a.lineP2 - a.lineP1);
            int sid = findOrAddPoint(sketch, sp);
            int eid = findOrAddPoint(sketch, ep);
            const int nl = sketch.addLine(sid, eid);
            if (cons) sketch.setElementConstruction(nl, true);
        }
        return;
    }

    if (a.kind == TrimAction::Kind::Circle) {
        sketch.removeElement(a.targetId);
        int centerId = sketch.getPoint(a.circCenterPointId) ? a.circCenterPointId
                                                            : findOrAddPoint(sketch, a.circCenter);
        int n = static_cast<int>(a.circAngles.size());
        for (int i = 0; i < n; ++i) {
            if (i == a.circKillIndex) continue;
            float a0 = a.circAngles[i];
            float a1 = a.circAngles[(i + 1) % n];
            glm::vec2 sp = a.circCenter + glm::vec2(std::cos(a0), std::sin(a0)) * a.circRadius;
            glm::vec2 ep = a.circCenter + glm::vec2(std::cos(a1), std::sin(a1)) * a.circRadius;
            int sid = findOrAddPoint(sketch, sp);
            int eid = findOrAddPoint(sketch, ep);
            const int na = sketch.addArc(centerId, sid, eid, static_cast<double>(a.circRadius));
            if (cons) sketch.setElementConstruction(na, true);
        }
        return;
    }

    if (a.kind == TrimAction::Kind::Arc) {
        sketch.removeElement(a.targetId);
        int centerId = sketch.getPoint(a.arcCenterPointId) ? a.arcCenterPointId
                                                           : findOrAddPoint(sketch, a.arcCenter);
        for (int i = 0; i + 1 < static_cast<int>(a.arcBounds.size()); ++i) {
            if (i == a.arcKillIndex) continue;
            float angA = a.arcStartA + a.arcBounds[i];
            float angB = a.arcStartA + a.arcBounds[i + 1];
            glm::vec2 sp = a.arcCenter + glm::vec2(std::cos(angA), std::sin(angA)) * a.arcRadius;
            glm::vec2 ep = a.arcCenter + glm::vec2(std::cos(angB), std::sin(angB)) * a.arcRadius;
            int sid = findOrAddPoint(sketch, sp);
            int eid = findOrAddPoint(sketch, ep);
            const int na = sketch.addArc(centerId, sid, eid, static_cast<double>(a.arcRadius));
            if (cons) sketch.setElementConstruction(na, true);
        }
        return;
    }
}

} // anonymous

void SketchTool::handleTrimTool(glm::vec2 pos) {
    if (!m_sketch) return;
    float threshold = pickTol(0.5f, 0.3f);
    TrimAction a = planTrim(*m_sketch, pos, threshold);
    if (!a.valid()) return;
    applyTrim(*m_sketch, a);
    // Trimming away a whole element (or an end segment) strands the original
    // endpoints - sweep them up so no orphan vertices remain.
    m_sketch->pruneOrphanPoints();
    m_trimHoverPoints.clear(); // stale after mutation; recomputed on next move
}

void SketchTool::computeTrimHover(glm::vec2 pos) {
    m_trimHoverPoints.clear();
    if (!m_sketch) return;
    float threshold = pickTol(0.5f, 0.3f);
    TrimAction a = planTrim(*m_sketch, pos, threshold);
    if (a.valid()) densifyTrimPreview(*m_sketch, a, m_trimHoverPoints);
}

void SketchTool::polygonResolve(glm::vec2 centre, glm::vec2 cursor, float& circumRadius,
                                float& rotationRad) const {
    const glm::vec2 delta = cursor - centre;
    circumRadius = glm::length(delta);
    rotationRad = (circumRadius > 1e-6f) ? std::atan2(delta.y, delta.x) : 0.0f;
    const PolygonSpec& sp = m_polygonSpec;
    // Inscribed: the cursor marks the middle of a SIDE (where the inscribed
    // circle touches), not a corner, so it is the grid-snapped point and the
    // inscribed radius is the round number. The corner circle is then
    // radius / cos(pi / sides), half a side's angle round from the cursor.
    if (sp.inscribed && circumRadius > 1e-6f) {
        const double half = M_PI / std::max(m_polygonSides, 3);
        circumRadius = static_cast<float>(circumRadius / std::cos(half));
        rotationRad -= static_cast<float>(half);
    }
    if (sp.hasSize && sp.size > 0.0) {
        const double radius = sp.diameter ? sp.size * 0.5 : sp.size;
        // The inscribed circle touches the sides: its radius is the corner
        // radius times cos(pi / sides).
        const double k = sp.inscribed ? std::cos(M_PI / std::max(m_polygonSides, 3)) : 1.0;
        circumRadius = static_cast<float>(radius / k);
    }
    if (sp.hasAngle) rotationRad = static_cast<float>(sp.angleDeg * M_PI / 180.0);
}

double SketchTool::polygonSizeFor(double circumRadius) const {
    const double k = m_polygonSpec.inscribed ? std::cos(M_PI / std::max(m_polygonSides, 3)) : 1.0;
    return circumRadius * k * (m_polygonSpec.diameter ? 2.0 : 1.0);
}

bool SketchTool::typedSizeIsZero() const {
    if (!m_isPlacing) return false;
    const ShapeSpec& sp = m_shapeSpec;
    switch (m_mode) {
        case SketchToolMode::Polygon:   return m_polygonSpec.hasSize && m_polygonSpec.size <= 0.0;
        case SketchToolMode::Line:      return sp.hasLen && sp.len <= 0.0;
        case SketchToolMode::Circle:    return sp.hasLen && sp.len <= 0.0;
        case SketchToolMode::Rectangle: return (sp.hasW && sp.w <= 0.0) || (sp.hasH && sp.h <= 0.0);
        case SketchToolMode::Arc:
            if (m_clickCount == 1) return sp.hasLen && sp.len <= 0.0;
            // A radius of 0 is no arc; a sweep of 0 is already clamped to 0.1.
            return m_clickCount == 2 && m_arcDimMode == ArcDimMode::Radius &&
                   sp.hasApex && sp.apex <= 0.0;
        default: return false;
    }
}

bool SketchTool::commitPolygonNow() {
    if (m_mode != SketchToolMode::Polygon || !m_isPlacing || !m_sketch) return false;
    if (typedSizeIsZero()) { m_shapeRejection = "Size must be greater than 0."; return false; }
    const size_t before = m_sketch->getPolygons().size();
    handlePolygonTool(m_currentPos);
    return m_sketch->getPolygons().size() > before;
}

namespace {
constexpr double kDeg2Rad = M_PI / 180.0;
}

glm::vec2 SketchTool::shapeResolve(glm::vec2 cursor) const {
    const ShapeSpec& sp = m_shapeSpec;
    if (!m_isPlacing || !sp.any()) return cursor;
    const glm::vec2 anchor = m_firstClick;
    const glm::vec2 d = cursor - anchor;
    const double curLen = glm::length(d);
    const double curAng = (curLen > 1e-9) ? std::atan2(d.y, d.x) : 0.0;
    switch (m_mode) {
        case SketchToolMode::Line: {
            const double L = sp.hasLen ? sp.len : curLen;
            const double a = sp.hasAngle ? sp.angleDeg * kDeg2Rad : curAng;
            if (!sp.hasLen && !sp.hasAngle) return cursor;
            return anchor + glm::vec2(static_cast<float>(std::cos(a) * L),
                                      static_cast<float>(std::sin(a) * L));
        }
        case SketchToolMode::Circle: {
            if (!sp.hasLen) return cursor;
            // Centre mode: the rim is a radius from the click. Two-point mode:
            // the click is one end of a diameter, so the far end is a diameter
            // away. The typed value is a radius or a diameter per the switch.
            const double radius = m_circleDiameter ? sp.len * 0.5 : sp.len;
            const double reach = (m_circleMode == CircleMode::TwoPoint) ? radius * 2.0 : radius;
            return anchor + glm::vec2(static_cast<float>(std::cos(curAng) * reach),
                                      static_cast<float>(std::sin(curAng) * reach));
        }
        case SketchToolMode::Rectangle: {
            glm::vec2 c[4];
            return rectResolve(cursor, c) ? c[2] : cursor;
        }
        case SketchToolMode::Arc: {
            if (m_clickCount == 1) {
                if (!sp.hasLen) return cursor;
                return anchor + glm::vec2(static_cast<float>(std::cos(curAng) * sp.len),
                                          static_cast<float>(std::sin(curAng) * sp.len));
            }
            if (m_clickCount != 2 || !sp.hasApex) return cursor;
            const glm::vec2 A = m_firstClick, B = m_secondClick;
            const glm::vec2 chord = B - A;
            const float L = glm::length(chord);
            if (L < 1e-4f) return cursor;
            const glm::vec2 chordDir = chord / L;
            glm::vec2 perp(-chordDir.y, chordDir.x);
            const glm::vec2 M = 0.5f * (A + B);
            if (glm::dot(cursor - M, perp) < 0.0f) perp = -perp;
            // The same relations applyDimension uses, so typing a value in the
            // panel and typing it in the old popup land on the same arc.
            float dist = 0.0f;
            if (m_arcDimMode == ArcDimMode::Sweep) {
                const float deg = glm::clamp(static_cast<float>(sp.apex), 0.1f, 359.9f);
                dist = (L * 0.5f) * std::tan(deg * static_cast<float>(M_PI) / 180.0f * 0.25f);
            } else {
                // Under half the chord no arc exists; clamp to the semicircle
                // rather than refuse, so the preview never vanishes mid-typing.
                const float half = L * 0.5f;
                const float R = std::max(static_cast<float>(sp.apex), half);
                dist = R - std::sqrt(std::max(0.0f, R * R - half * half));
            }
            return M + perp * dist;
        }
        default:
            return cursor;
    }
}

bool SketchTool::rectResolve(glm::vec2 cursor, glm::vec2 out[4]) const {
    if (m_mode != SketchToolMode::Rectangle || !m_isPlacing) return false;
    const ShapeSpec& sp = m_shapeSpec;
    const glm::vec2 anchor = m_firstClick;
    const bool center = (m_rectMode == RectMode::Center);
    if (!sp.hasAngle && !sp.hasW && !sp.hasH) {
        // The classic axis-aligned rectangle straight from the cursor.
        const glm::vec2 c0 = center ? 2.0f * anchor - cursor : anchor;
        out[0] = c0;
        out[1] = glm::vec2(cursor.x, c0.y);
        out[2] = cursor;
        out[3] = glm::vec2(c0.x, cursor.y);
        return true;
    }
    const double th = sp.hasAngle ? sp.angleDeg * kDeg2Rad : 0.0;
    const glm::vec2 u(static_cast<float>(std::cos(th)), static_cast<float>(std::sin(th)));
    const glm::vec2 v(-u.y, u.x);
    const glm::vec2 d = cursor - anchor;
    // In centre mode the cursor is a CORNER, half the side from the centre.
    const float k = center ? 2.0f : 1.0f;
    const float wm = glm::dot(d, u) * k, hm = glm::dot(d, v) * k;
    const float sw = (wm < 0.0f) ? -1.0f : 1.0f, sh = (hm < 0.0f) ? -1.0f : 1.0f;
    const float W = sw * static_cast<float>(sp.hasW ? sp.w : std::fabs(wm));
    const float H = sh * static_cast<float>(sp.hasH ? sp.h : std::fabs(hm));
    const glm::vec2 c0 = center ? anchor - (u * W + v * H) * 0.5f : anchor;
    out[0] = c0;
    out[1] = c0 + u * W;
    out[2] = c0 + u * W + v * H;
    out[3] = c0 + v * H;
    return true;
}

SketchTool::ShapeNow SketchTool::shapeMeasure() const {
    ShapeNow n;
    if (!m_isPlacing) return n;
    const glm::vec2 d = m_currentPos - m_firstClick;
    const double L = glm::length(d);
    n.len = L;
    n.angleDeg = (L > 1e-9) ? std::atan2(d.y, d.x) / kDeg2Rad : 0.0;
    if (n.angleDeg < 0.0) n.angleDeg += 360.0;
    if (m_mode == SketchToolMode::Circle) {
        const double reach = (m_circleMode == CircleMode::TwoPoint) ? L * 0.5 : L;   // radius
        n.len = m_circleDiameter ? reach * 2.0 : reach;
    } else if (m_mode == SketchToolMode::Rectangle) {
        // Measured on the SAME frame the spec would place it in, minus the typed
        // fields, so a field still following the cursor shows what it would do.
        const double th = m_shapeSpec.hasAngle ? m_shapeSpec.angleDeg * kDeg2Rad : 0.0;
        const glm::vec2 u(static_cast<float>(std::cos(th)), static_cast<float>(std::sin(th)));
        const glm::vec2 v(-u.y, u.x);
        const double k = (m_rectMode == RectMode::Center) ? 2.0 : 1.0;
        n.w = std::fabs(glm::dot(d, u)) * k;
        n.h = std::fabs(glm::dot(d, v)) * k;
        n.angleDeg = m_shapeSpec.hasAngle ? m_shapeSpec.angleDeg : 0.0;
    } else if (m_mode == SketchToolMode::Arc && m_clickCount == 2) {
        const glm::vec2 A = m_firstClick, B = m_secondClick;
        const glm::vec2 chord = B - A;
        const double cl = glm::length(chord);
        n.len = cl;
        if (cl > 1e-6) {
            glm::vec2 perp(-chord.y / static_cast<float>(cl), chord.x / static_cast<float>(cl));
            const glm::vec2 M = 0.5f * (A + B);
            const double sag = std::fabs(glm::dot(m_currentPos - M, perp));
            // Sweep from the sagitta: tan(theta / 4) = sag / (chord / 2).
            const double sweepDeg = 4.0 * std::atan2(sag, cl * 0.5) / kDeg2Rad;
            const double R = (sag > 1e-9) ? ((cl * cl) / 4.0 + sag * sag) / (2.0 * sag) : 0.0;
            n.apex = (m_arcDimMode == ArcDimMode::Sweep) ? sweepDeg : R;
        }
    }
    return n;
}

void SketchTool::addLineDistanceConstraint(int aId, int bId, double value) {
    if (!m_sketch) return;
    // One Distance constraint per segment: drop any prior one on this pair so
    // repeated refinements don't stack duplicates.
    for (const auto& c : m_sketch->getConstraints())
        if (c.type == ConstraintType::Distance &&
            ((c.entityA == aId && c.entityB == bId) ||
             (c.entityA == bId && c.entityB == aId)))
            m_sketch->removeConstraint(c.id);
    Constraint c;
    c.id = 0;
    c.type = ConstraintType::Distance;
    c.entityA = aId;
    c.entityB = bId;
    c.value = value;
    c.isSatisfied = true;
    m_sketch->addConstraint(c);
}

bool SketchTool::commitTypedShape(glm::vec2 cursor) {
    if (!m_sketch || !m_isPlacing || !m_shapeSpec.any()) return false;
    NewElementGuard newElements(*this, m_sketch);
    const ShapeSpec sp = m_shapeSpec;
    const glm::vec2 end = shapeResolve(cursor);
    switch (m_mode) {
        case SketchToolMode::Line: {
            const size_t before = m_sketch->getLines().size();
            handleLineTool(end);
            if (sp.hasLen && m_sketch->getLines().size() > before) {
                const auto& l = m_sketch->getLines().back();
                addLineDistanceConstraint(l.startPointId, l.endPointId, sp.len);
            }
            // Each segment of a chain is typed afresh.
            m_shapeSpec.hasLen = m_shapeSpec.hasAngle = false;
            return true;
        }
        case SketchToolMode::Circle:
            // A typed size is exact: no grid rounding (see handleCircleTool).
            handleCircleTool(end, /*exact=*/sp.hasLen);
            clearShapeSpec();
            return true;
        case SketchToolMode::Rectangle: {
            glm::vec2 c[4];
            if (!rectResolve(cursor, c)) return false;
            const double th = sp.hasAngle ? sp.angleDeg * kDeg2Rad : 0.0;
            // A quarter-turn is still axis-aligned: keep the horizontal /
            // vertical constraints that a click-drawn rectangle carries.
            const bool axis = std::fabs(std::sin(th)) < 1e-6 || std::fabs(std::cos(th)) < 1e-6;
            const float side0 = glm::length(c[1] - c[0]), side1 = glm::length(c[3] - c[0]);
            if (side0 > 1e-6f && side1 > 1e-6f) {
                if (axis) m_sketch->addRectangle(c[0], c[2]);
                else      m_sketch->addRotatedRectangle(c);
            }
            m_isPlacing = false;
            m_clickCount = 0;
            clearShapeSpec();
            return true;
        }
        case SketchToolMode::Arc: {
            if (m_clickCount == 1) {
                handleArcTool(end);
                // The chord is placed; its typed length is spent, the apex value
                // (if any) is for the next step.
                m_shapeSpec.hasLen = false;
                return true;
            }
            if (m_clickCount == 2) {
                handleArcTool(end);
                clearShapeSpec();
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

bool SketchTool::commitShapeNow() {
    if (!m_isPlacing || !m_sketch) return false;
    switch (m_mode) {
        case SketchToolMode::Line:
        case SketchToolMode::Circle:
        case SketchToolMode::Rectangle:
        case SketchToolMode::Arc:
            break;
        default:
            return false;
    }
    if (typedSizeIsZero()) { m_shapeRejection = "Size must be greater than 0."; return false; }
    if (m_shapeSpec.any()) return commitTypedShape(m_currentPos);
    // Nothing typed: Place = a click at the cursor, exactly as before.
    NewElementGuard newElements(*this, m_sketch);
    switch (m_mode) {
        case SketchToolMode::Line:      handleLineTool(m_currentPos); break;
        case SketchToolMode::Circle:    handleCircleTool(m_currentPos); break;
        case SketchToolMode::Rectangle: handleRectangleTool(m_currentPos); break;
        case SketchToolMode::Arc:       handleArcTool(m_currentPos); break;
        default: break;
    }
    return true;
}

void SketchTool::handlePolygonTool(glm::vec2 pos) {
    if (!m_isPlacing) {
        // First click: set center
        m_firstClick = pos;
        m_isPlacing = true;
        m_clickCount = 1;
    } else {
        // Second click: set radius + rotation and create polygon. Cursor
        // direction from center defines vertex 0's angle, so the first
        // vertex lands exactly under the (grid-snapped) cursor - same
        // "corner snaps to grid" behaviour the user gets with circles.
        // A size / angle typed in the panel wins over the cursor.
        float radius = 0.0f, rotationF = 0.0f;
        polygonResolve(m_firstClick, pos, radius, rotationF);
        glm::vec2 delta = pos - m_firstClick;
        if (radius > 1e-6f) {
            int existing = findCoincidentPoint(m_firstClick, -1);
            int centerId = (existing >= 0) ? existing : m_sketch->addPoint(m_firstClick);
            double rotation = rotationF;
            // Diagnostic for the "first polygon comes out scrambled in the
            // wrong place" dogfood bug - logs what the tool THINKS it is
            // committing so the discrepancy point is identifiable.
            std::fprintf(stderr, "[Polygon] commit: center=(%.3f, %.3f) "
                                 "reusedPt=%d r=%.3f rot=%.1fdeg sides=%d "
                                 "clickPos=(%.3f, %.3f)\n",
                         m_firstClick.x, m_firstClick.y, existing,
                         radius, rotation * 180.0 / M_PI, m_polygonSides,
                         pos.x, pos.y);
            m_sketch->addPolygon(centerId, static_cast<double>(radius),
                                 m_polygonSides, rotation);
        }

        m_isPlacing = false;
        m_clickCount = 0;
        // Typed values belong to the polygon just placed; the next one starts
        // from the cursor again (the radius/diameter and circum/inscribed
        // choices stay).
        m_polygonSpec.hasSize = false;
        m_polygonSpec.hasAngle = false;
    }
}

void SketchTool::handleTextTool(glm::vec2 pos) {
    // The click/anchor is the box CENTER (matches the preview + the SVG tool),
    // so shift the baseline-left origin generate() expects by the rotated centre
    // of the measured text box. The tool stays active, so several labels can be
    // stamped in a row.
    const glm::vec2 center = (m_textPrevMin + m_textPrevMax) * 0.5f;
    const float ang = glm::radians(static_cast<float>(m_textAngle));
    const float ca = std::cos(ang), sa = std::sin(ang);
    const glm::vec2 rc(center.x * ca - center.y * sa,
                       center.x * sa + center.y * ca);
    const glm::vec2 anchorPos = pos - rc;
    size_t p0 = m_sketch->getPoints().size();
    size_t l0 = m_sketch->getLines().size();
    int loops = TextSketch::generate(m_sketch, m_textString, m_textFontPath,
                                     anchorPos, m_textHeight,
                                     static_cast<float>(m_textAngle));
    if (loops <= 0) {
        std::fprintf(stderr, "[Text] nothing placed (font='%s')\n",
                     m_textFontPath.c_str());
        return;
    }
    recordStamp(p0, l0);
}

void SketchTool::handleAirfoilTool(glm::vec2 pos) {
    // Single-click stamp like Text/SVG, but the click is the LEADING EDGE, not
    // a bounding-box centre: that is the datum a wing's chord and twist are
    // measured from, so stations stacked for a loft line up on it.
    if (m_airfoil.empty()) return;
    const size_t p0 = m_sketch->getPoints().size();
    const size_t l0 = m_sketch->getLines().size();
    const size_t s0 = m_sketch->getSplines().size();
    if (AirfoilImport::place(m_sketch, m_airfoil, pos, m_airfoilChord,
                             static_cast<float>(m_textAngle),
                             m_airfoilAnchor) > 0) {
        recordStamp(p0, l0, s0);
    }
}

void SketchTool::handleSvgTool(glm::vec2 pos) {
    // Same single-click stamp as Text; the click point is the artwork's
    // bounding-box centre.
    size_t p0 = m_sketch->getPoints().size();
    size_t l0 = m_sketch->getLines().size();
    const float hMm = m_svgLockAspect ? -1.0f : m_svgHeight;
    if (SvgImport::place(m_sketch, m_svgPaths, pos, m_svgWidth,
                         static_cast<float>(m_textAngle),
                         hMm, m_svgMirrorX, m_svgMirrorY) > 0) {
        recordStamp(p0, l0);
    }
}

void SketchTool::recordStamp(size_t pointsBefore, size_t linesBefore,
                             size_t splinesBefore) {
    std::vector<int> ids;
    const auto& lns = m_sketch->getLines();
    const auto& pts = m_sketch->getPoints();
    const auto& spl = m_sketch->getSplines();
    // Splines are captured too: a stamp that lays down curves (an airfoil
    // section is two of them) would otherwise leave them behind when the
    // placement is undone, and only its stray points would disappear.
    // The default sentinel means "this stamp made no splines" -- Text and SVG
    // emit line loops only, and must not sweep up pre-existing curves.
    if (splinesBefore != static_cast<size_t>(-1))
        for (size_t i = splinesBefore; i < spl.size(); ++i) ids.push_back(spl[i].id);
    for (size_t i = linesBefore; i < lns.size(); ++i) ids.push_back(lns[i].id);
    for (size_t i = pointsBefore; i < pts.size(); ++i) ids.push_back(pts[i].id);
    if (!ids.empty()) m_stampStack.push_back(std::move(ids)); // push, don't overwrite
}

void SketchTool::commitStamp() {
    if (!m_sketch) return;
    // Stamp at the positioned anchor (m_currentPos). Driven by the touch "Place"
    // button; desktop stamps directly on click via onMouseDown.
    if (m_mode == SketchToolMode::Text)     handleTextTool(m_currentPos);
    else if (m_mode == SketchToolMode::Svg) handleSvgTool(m_currentPos);
    else if (m_mode == SketchToolMode::Airfoil) handleAirfoilTool(m_currentPos);
}

// --- Interactive Mirror ----------------------------------------------------

bool SketchTool::beginMirror() {
    if (!m_sketch) return false;
    m_mirrorPoints.clear();  m_mirrorLines.clear(); m_mirrorCircles.clear();
    m_mirrorArcs.clear();    m_mirrorSplines.clear();

    m_mirrorFromSelection = hasElementSelection();
    if (m_mirrorFromSelection) {
        m_mirrorPoints  = m_selectedPoints;
        m_mirrorLines   = m_selectedLines;
        m_mirrorCircles = m_selectedCircles;
        m_mirrorArcs    = m_selectedArcs;
        m_mirrorSplines = m_selectedSplines;
    } else {
        for (const auto& p : m_sketch->getPoints())  m_mirrorPoints.insert(p.id);
        for (const auto& l : m_sketch->getLines())   m_mirrorLines.insert(l.id);
        for (const auto& c : m_sketch->getCircles()) m_mirrorCircles.insert(c.id);
        for (const auto& a : m_sketch->getArcs())    m_mirrorArcs.insert(a.id);
        for (const auto& s : m_sketch->getSplines()) m_mirrorSplines.insert(s.id);
    }
    if (m_mirrorPoints.empty() && m_mirrorLines.empty() && m_mirrorCircles.empty() &&
        m_mirrorArcs.empty() && m_mirrorSplines.empty())
        return false;

    // Seed the line at the centroid of every involved vertex.
    glm::vec2 c{0.0f}; int n = 0;
    auto addPt = [&](int id) { if (auto* p = m_sketch->getPoint(id)) { c += p->pos; ++n; } };
    for (int id : m_mirrorPoints) addPt(id);
    for (int id : m_mirrorLines)
        for (const auto& l : m_sketch->getLines()) if (l.id == id) { addPt(l.startPointId); addPt(l.endPointId); break; }
    for (int id : m_mirrorCircles)
        for (const auto& cc : m_sketch->getCircles()) if (cc.id == id) { addPt(cc.centerPointId); break; }
    for (int id : m_mirrorArcs)
        for (const auto& aa : m_sketch->getArcs()) if (aa.id == id) { addPt(aa.startPointId); addPt(aa.endPointId); break; }
    for (int id : m_mirrorSplines)
        for (const auto& sp : m_sketch->getSplines()) if (sp.id == id) { for (int cp : sp.controlPointIds) addPt(cp); break; }
    glm::vec2 anchor = (n > 0) ? c / static_cast<float>(n) : glm::vec2(0.0f);

    setMode(SketchToolMode::Mirror); // clears the live selection; sources captured above
    m_mirrorAnchor = anchor;
    m_mirrorAngleRad = static_cast<float>(M_PI) * 0.5f; // vertical line
    m_mirrorActive = true;
    return true;
}

void SketchTool::cancelMirror() {
    m_mirrorActive = false;
    m_mirrorPoints.clear(); m_mirrorLines.clear(); m_mirrorCircles.clear();
    m_mirrorArcs.clear();   m_mirrorSplines.clear();
}

void SketchTool::abortMirror() {
    const bool restore = m_mirrorFromSelection;
    std::set<int> pts = m_mirrorPoints, lines = m_mirrorLines, circles = m_mirrorCircles,
                  arcs = m_mirrorArcs, splines = m_mirrorSplines;
    cancelMirror();
    m_mirrorFromSelection = false;
    setMode(SketchToolMode::Select);
    if (!restore || !m_sketch) return;
    // Only ids that still exist - the sketch may have changed under the tool.
    auto keep = [](std::set<int>& ids, auto exists) {
        for (auto it = ids.begin(); it != ids.end();)
            it = exists(*it) ? std::next(it) : ids.erase(it);
    };
    auto inList = [](const auto& list) {
        return [&list](int id) {
            for (const auto& e : list) if (e.id == id) return true;
            return false;
        };
    };
    keep(pts,     [this](int id) { return m_sketch->getPoint(id) != nullptr; });
    keep(lines,   inList(m_sketch->getLines()));
    keep(circles, inList(m_sketch->getCircles()));
    keep(arcs,    inList(m_sketch->getArcs()));
    keep(splines, inList(m_sketch->getSplines()));
    setSelectionFull(pts, lines, circles, arcs, splines);
}

glm::vec2 SketchTool::mirrorReflect(glm::vec2 p) const {
    glm::vec2 d(std::cos(m_mirrorAngleRad), std::sin(m_mirrorAngleRad)); // line dir
    glm::vec2 nrm(-d.y, d.x);                                            // line normal
    glm::vec2 to = p - m_mirrorAnchor;
    return m_mirrorAnchor + d * glm::dot(to, d) - nrm * glm::dot(to, nrm);
}

void SketchTool::getMirrorPreview(std::vector<std::vector<glm::vec2>>& polylines,
                                  std::vector<glm::vec2>& points) const {
    polylines.clear();
    points.clear();
    if (!m_sketch || !m_mirrorActive) return;
    auto R = [&](glm::vec2 p) { return mirrorReflect(p); };

    // Track which vertices are consumed by a curve so lone points stay sparse.
    std::set<int> referenced;
    for (int id : m_mirrorLines)
        for (const auto& l : m_sketch->getLines()) if (l.id == id) {
            const SketchPoint* a = m_sketch->getPoint(l.startPointId);
            const SketchPoint* b = m_sketch->getPoint(l.endPointId);
            if (a && b) polylines.push_back({R(a->pos), R(b->pos)});
            referenced.insert(l.startPointId); referenced.insert(l.endPointId);
            break;
        }
    for (int id : m_mirrorCircles)
        for (const auto& c : m_sketch->getCircles()) if (c.id == id) {
            const SketchPoint* ctr = m_sketch->getPoint(c.centerPointId);
            if (ctr) {
                std::vector<glm::vec2> loop;
                const int N = 48;
                for (int i = 0; i <= N; ++i) {
                    float t = 2.0f * static_cast<float>(M_PI) * i / N;
                    loop.push_back(R(ctr->pos + glm::vec2(std::cos(t), std::sin(t)) *
                                              static_cast<float>(c.radius)));
                }
                polylines.push_back(std::move(loop));
            }
            referenced.insert(c.centerPointId);
            break;
        }
    for (int id : m_mirrorArcs)
        for (const auto& a : m_sketch->getArcs()) if (a.id == id) {
            const SketchPoint* ctr = m_sketch->getPoint(a.centerPointId);
            const SketchPoint* sp  = m_sketch->getPoint(a.startPointId);
            const SketchPoint* ep  = m_sketch->getPoint(a.endPointId);
            if (ctr && sp && ep) {
                float a0 = std::atan2(sp->pos.y - ctr->pos.y, sp->pos.x - ctr->pos.x);
                float a1 = std::atan2(ep->pos.y - ctr->pos.y, ep->pos.x - ctr->pos.x);
                // Sweep CCW from a0 to a1 (the minor arc convention addArc uses).
                while (a1 < a0) a1 += 2.0f * static_cast<float>(M_PI);
                std::vector<glm::vec2> poly;
                const int N = 32;
                for (int i = 0; i <= N; ++i) {
                    float t = a0 + (a1 - a0) * i / N;
                    poly.push_back(R(ctr->pos + glm::vec2(std::cos(t), std::sin(t)) *
                                             static_cast<float>(a.radius)));
                }
                polylines.push_back(std::move(poly));
            }
            referenced.insert(a.startPointId); referenced.insert(a.endPointId);
            referenced.insert(a.centerPointId);
            break;
        }
    for (int id : m_mirrorSplines)
        for (const auto& sp : m_sketch->getSplines()) if (sp.id == id) {
            std::vector<glm::vec2> poly;
            for (glm::vec2 q : m_sketch->sampleSpline2D(sp, 16)) poly.push_back(R(q));
            if (poly.size() >= 2) polylines.push_back(std::move(poly));
            for (int cp : sp.controlPointIds) referenced.insert(cp);
            break;
        }
    // Lone vertices (not part of any mirrored curve).
    for (int id : m_mirrorPoints)
        if (!referenced.count(id))
            if (const SketchPoint* p = m_sketch->getPoint(id)) points.push_back(R(p->pos));
}

void SketchTool::commitMirror(std::set<int>& outPoints, std::set<int>& outLines) {
    if (!m_sketch || !m_mirrorActive) return;
    std::unordered_map<int, int> remap;
    auto remapPt = [&](int oldId) -> int {
        auto it = remap.find(oldId);
        if (it != remap.end()) return it->second;
        const SketchPoint* p = m_sketch->getPoint(oldId);
        if (!p) return -1;
        glm::vec2 np = mirrorReflect(p->pos);
        // Weld a reflected vertex onto an existing coincident one (a point on
        // the mirror line maps to itself) - same as the one-shot mirror did.
        // EXACT, not the interactive radius: a reflected vertex is generated,
        // so which existing point it welds to must not depend on the zoom.
        int existing = findExactCoincidentPoint(np, -1);
        int nid = (existing >= 0) ? existing : m_sketch->addPoint(np);
        remap[oldId] = nid;
        return nid;
    };
    for (int id : m_mirrorPoints) { int nid = remapPt(id); if (nid >= 0) outPoints.insert(nid); }
    for (int lid : m_mirrorLines)
        for (const auto& l : m_sketch->getLines()) if (l.id == lid) {
            int s = remapPt(l.startPointId), e = remapPt(l.endPointId);
            if (s >= 0 && e >= 0 && s != e) {
                // Read before addLine: it can reallocate the vector `l` lives in.
                const bool cons = l.isConstruction;
                int nl = m_sketch->addLine(s, e);
                m_sketch->setElementOrigin(nl, lid);
                if (cons) m_sketch->setElementConstruction(nl, true);
                outLines.insert(nl); outPoints.insert(s); outPoints.insert(e);
            }
            break;
        }
    for (int cid : m_mirrorCircles)
        for (const auto& c : m_sketch->getCircles()) if (c.id == cid) {
            int ctr = remapPt(c.centerPointId);
            if (ctr >= 0) {
                const bool cons = c.isConstruction;
                const int nc = m_sketch->addCircle(ctr, c.radius);
                m_sketch->setElementOrigin(nc, cid);
                if (cons) m_sketch->setElementConstruction(nc, true);
                outPoints.insert(ctr);
            }
            break;
        }
    for (int aid : m_mirrorArcs)
        for (const auto& a : m_sketch->getArcs()) if (a.id == aid) {
            int ctr = remapPt(a.centerPointId);
            int s = remapPt(a.startPointId), e = remapPt(a.endPointId);
            // Reflection reverses winding - swap start/end so the rebuilt arc
            // keeps the same swept (minor) span on the mirrored side.
            if (ctr >= 0 && s >= 0 && e >= 0) {
                const bool cons = a.isConstruction;
                const int na = m_sketch->addArc(ctr, e, s, a.radius);
                m_sketch->setElementOrigin(na, aid);
                if (cons) m_sketch->setElementConstruction(na, true);
                outPoints.insert(s); outPoints.insert(e); outPoints.insert(ctr);
            }
            break;
        }
    for (int sid : m_mirrorSplines)
        for (const auto& sp : m_sketch->getSplines()) if (sp.id == sid) {
            std::vector<int> cps;
            for (int cp : sp.controlPointIds) { int n2 = remapPt(cp); if (n2 >= 0) cps.push_back(n2); }
            if (cps.size() >= 2) {
                const bool cons = sp.isConstruction;
                const int ns = m_sketch->addSpline(cps);
                m_sketch->setElementOrigin(ns, sid);
                if (cons) m_sketch->setElementConstruction(ns, true);
            }
            for (int n2 : cps) outPoints.insert(n2);
            break;
        }
    // A polygon mirrored whole is still a polygon (same sides and size), so the
    // reflection edits like the original instead of being plain lines.
    const std::set<int> mirroredLines(m_mirrorLines.begin(), m_mirrorLines.end());
    m_sketch->copyPolygonRecords(m_sketch->polygonsMadeOf(mirroredLines),
                                 [&](int id) { return remapPt(id); });
}

// --- Offset tool ----------------------------------------------------------

void SketchTool::updateOffsetHover(glm::vec2 pos) {
    m_offsetChainHover.clear();
    if (!m_sketch) return;
    if (m_offsetSuppressHover) {
        if (glm::length(pos - m_offsetCommitPos) < pickTol(2.0f, 1.0f))
            return;
        m_offsetSuppressHover = false;
    }
    // Same catch range Trim picks with, so the two hover the same way.
    const float threshold = pickTol(0.5f, 0.3f);
    OffsetChain ch = walkOffsetChain(*m_sketch, pos, threshold, offsetOnly());
    if (ch.valid()) densifyChain(ch, m_offsetChainHover);
}

void SketchTool::updateOffsetDistance(glm::vec2 pos) {
    if (!m_offsetChain.valid()) return;
    m_offsetDistance = signedDistanceToChain(m_offsetChain, pos);
    recomputeOffsetPreview();
}

void SketchTool::recomputeOffsetPreview() {
    m_offsetPreview.clear();
    m_offsetResult = OffsetResult{};
    m_offsetExtraRes.assign(m_offsetExtra.size(), OffsetResult{});
    if (!m_offsetChain.valid() || std::abs(m_offsetDistance) < 1e-6f) return;
    m_offsetResult = offsetChain(m_offsetChain, m_offsetDistance, m_offsetCorners);
    pruneOffset(m_offsetResult, m_offsetChain, m_offsetDistance);
    // densifySegs REPLACES its output, so each chain goes through its own buffer
    // and is appended - handing it m_offsetPreview each time left only the LAST
    // chain on screen while the commit still made all of them (#186).
    auto addPreview = [&](const OffsetResult& r) {
        std::vector<std::vector<glm::vec2>> runs;
        densifySegs(r.segs, runs);
        m_offsetPreview.insert(m_offsetPreview.end(), runs.begin(), runs.end());
    };
    if (m_offsetResult.valid) addPreview(m_offsetResult);
    for (size_t i = 0; i < m_offsetExtra.size(); ++i) {
        const float d = m_offsetDistance * m_offsetExtraSign[i];
        m_offsetExtraRes[i] = offsetChain(m_offsetExtra[i], d, m_offsetCorners);
        pruneOffset(m_offsetExtraRes[i], m_offsetExtra[i], d);
        if (m_offsetExtraRes[i].valid) addPreview(m_offsetExtraRes[i]);
    }
}

namespace {
// +1 counter-clockwise, -1 clockwise (open chains: +1).
float chainWinding(const OffsetChain& ch) {
    if (!ch.closed) return 1.0f;
    std::vector<std::vector<glm::vec2>> polys;
    densifyChain(ch, polys);
    double a = 0.0;
    for (const auto& p : polys)
        for (size_t i = 0; i < p.size(); ++i) {
            const glm::vec2 u = p[i], v = p[(i + 1) % p.size()];
            a += static_cast<double>(u.x) * v.y - static_cast<double>(v.x) * u.y;
        }
    return a >= 0.0 ? 1.0f : -1.0f;
}

// Which way an OPEN chain runs, end to end (drawing direction is arbitrary).
glm::vec2 chainSpan(const OffsetChain& ch) {
    if (ch.segs.empty()) return glm::vec2(0.0f);
    return ch.segs.back().at(1.0f) - ch.segs.front().at(0.0f);
}

// +1 / -1: does `other` offset to the same side as `primary` for the same signed
// distance? Closed loops keep "outward stays outward" (their winding). Open runs
// are offset to the RIGHT of travel, and the direction each was drawn in is
// arbitrary - two parallel lines drawn in opposite directions would otherwise
// move apart from each other - so they follow the primary's side in space: same
// sign when they run the same way along it, flipped when they run against it.
float sameSideSign(const OffsetChain& primary, const OffsetChain& other) {
    if (primary.closed && other.closed) return chainWinding(other) * chainWinding(primary);
    if (!primary.closed && !other.closed)
        return glm::dot(chainSpan(other), chainSpan(primary)) < 0.0f ? -1.0f : 1.0f;
    return chainWinding(other) * chainWinding(primary);
}
} // namespace

// The elements selected when Offset was chosen become the chain(s) to offset.
// Each separate connected run (elements touching end to end) is one chain; the
// first drives the distance, the rest follow it. Returns false when nothing in
// the selection can be offset (the tool then waits for a click as before).
bool SketchTool::beginOffsetFromSelection() {
    if (!m_sketch || m_offsetOnly.empty()) return false;
    const float threshold = pickTol(0.5f, 0.3f);
    std::vector<OffsetChain> chains;
    std::set<int> covered;
    auto probe = [&](glm::vec2 q) {
        OffsetChain ch = walkOffsetChain(*m_sketch, q, threshold, offsetOnly());
        if (!ch.valid()) return;
        for (const auto& s : ch.segs) covered.insert(s.sourceId);
        chains.push_back(std::move(ch));
    };
    for (int id : m_offsetOnly) {
        if (covered.count(id)) continue;
        // A point guaranteed to sit ON the element.
        if (const SketchLine* l = [&]() -> const SketchLine* {
                for (const auto& e : m_sketch->getLines()) if (e.id == id) return &e;
                return nullptr; }()) {
            const SketchPoint* a = m_sketch->getPoint(l->startPointId);
            const SketchPoint* b = m_sketch->getPoint(l->endPointId);
            if (a && b) probe(0.5f * (a->pos + b->pos));
        } else if (const SketchCircle* c = [&]() -> const SketchCircle* {
                for (const auto& e : m_sketch->getCircles()) if (e.id == id) return &e;
                return nullptr; }()) {
            if (const SketchPoint* p = m_sketch->getPoint(c->centerPointId))
                probe(p->pos + glm::vec2(static_cast<float>(c->radius), 0.0f));
        } else if (const SketchArc* ar = [&]() -> const SketchArc* {
                for (const auto& e : m_sketch->getArcs()) if (e.id == id) return &e;
                return nullptr; }()) {
            const SketchPoint* ct = m_sketch->getPoint(ar->centerPointId);
            const SketchPoint* s = m_sketch->getPoint(ar->startPointId);
            const SketchPoint* e = m_sketch->getPoint(ar->endPointId);
            if (ct && s && e) {
                float a0 = std::atan2(s->pos.y - ct->pos.y, s->pos.x - ct->pos.x);
                float a1 = std::atan2(e->pos.y - ct->pos.y, e->pos.x - ct->pos.x);
                while (a1 <= a0) a1 += 2.0f * 3.14159265f;
                const float am = 0.5f * (a0 + a1);
                probe(ct->pos + glm::vec2(std::cos(am), std::sin(am)) * static_cast<float>(ar->radius));
            }
        } else if (const SketchSpline* sp = [&]() -> const SketchSpline* {
                for (const auto& e : m_sketch->getSplines()) if (e.id == id) return &e;
                return nullptr; }()) {
            const auto poly = m_sketch->sampleSpline2D(*sp, 6);
            if (!poly.empty()) probe(poly[poly.size() / 2]);
        }
    }
    if (chains.empty()) return false;
    m_offsetChain = std::move(chains.front());
    m_offsetExtra.assign(std::make_move_iterator(chains.begin() + 1), std::make_move_iterator(chains.end()));
    m_offsetExtraSign.clear();
    for (const auto& ch : m_offsetExtra)
        m_offsetExtraSign.push_back(sameSideSign(m_offsetChain, ch));
    m_offsetExtraRes.assign(m_offsetExtra.size(), OffsetResult{});
    m_offsetChainHover.clear();
    m_offsetPhase = OffsetPhase::Distance;
    m_offsetLocked = false;
    m_offsetDistance = 0.0f;
    m_offsetResult = OffsetResult{};
    m_offsetPreview.clear();
    m_isPlacing = true;   // the host's two-step Escape applies, as after a click-pick
    return true;
}

void SketchTool::setOffsetDistance(float d) {
    m_offsetDistance = d;
    recomputeOffsetPreview();
}

// --- Reference tool -------------------------------------------------------

namespace {
constexpr float kRefTwoPi = 6.28318530717958647692f;

float wrapPositive(float a) {
    while (a < 0.0f) a += kRefTwoPi;
    while (a >= kRefTwoPi) a -= kRefTwoPi;
    return a;
}

// Polyline along a reference circle / arc, for the hover highlight.
std::vector<glm::vec2> refCirclePoly(const Sketch::FaceReference::Circle& c) {
    const int n = std::max(16, static_cast<int>(std::ceil(std::abs(c.sweep) / kRefTwoPi * 64.0f)));
    std::vector<glm::vec2> poly;
    poly.reserve(static_cast<size_t>(n) + 1);
    for (int i = 0; i <= n; ++i) {
        const float t = c.startAngle + c.sweep * (static_cast<float>(i) / n);
        poly.push_back(c.center + glm::vec2(std::cos(t), std::sin(t)) * c.radius);
    }
    return poly;
}
} // namespace

SketchTool::RefPick SketchTool::pickReference(glm::vec2 pos) const {
    RefPick best;
    if (!m_sketch) return best;
    const auto& refs = m_sketch->getFaceReferences();
    const float tol = pickTol(0.5f, 0.5f) * snapScale();
    float bestD = tol;

    for (size_t i = 0; i < refs.lines.size(); ++i) {
        const glm::vec2 a = refs.lines[i].first, b = refs.lines[i].second;
        const glm::vec2 ab = b - a;
        const float len2 = glm::dot(ab, ab);
        if (len2 < 1e-12f) continue;
        const float t = glm::clamp(glm::dot(pos - a, ab) / len2, 0.0f, 1.0f);
        const float d = glm::distance(a + ab * t, pos);
        if (d < bestD) { bestD = d; best = {1, i}; }
    }
    for (size_t i = 0; i < refs.circles.size(); ++i) {
        const auto& c = refs.circles[i];
        const glm::vec2 r = pos - c.center;
        const float d = std::abs(glm::length(r) - c.radius);
        if (d >= bestD) continue;
        if (c.sweep < kRefTwoPi - 1e-3f) {
            // An arc: only its own span counts, not the rest of its circle.
            const float rel = wrapPositive(std::atan2(r.y, r.x) - c.startAngle);
            if (rel > c.sweep) continue;
        }
        bestD = d; best = {2, i};
    }
    for (size_t i = 0; i < refs.splines.size(); ++i) {
        const auto& poly = refs.splines[i].poly;
        for (size_t k = 0; k + 1 < poly.size(); ++k) {
            const glm::vec2 a = poly[k], ab = poly[k + 1] - poly[k];
            const float len2 = glm::dot(ab, ab);
            if (len2 < 1e-12f) continue;
            const float t = glm::clamp(glm::dot(pos - a, ab) / len2, 0.0f, 1.0f);
            const float d = glm::distance(a + ab * t, pos);
            if (d < bestD) { bestD = d; best = {4, i}; }
        }
    }
    if (best.kind == 0) {
        // Standalone points (another sketch's loose points) only when no line
        // or curve is under the cursor.
        float pd = tol * 0.8f;
        for (size_t i = 0; i < refs.points.size(); ++i) {
            const float d = glm::distance(refs.points[i], pos);
            if (d < pd) { pd = d; best = {3, i}; }
        }
    }
    return best;
}

void SketchTool::updateReferenceHover(glm::vec2 pos) {
    m_refHover.clear();
    if (!m_sketch) return;
    const auto& refs = m_sketch->getFaceReferences();
    const RefPick p = pickReference(pos);
    if (p.kind == 1) {
        m_refHover.push_back({refs.lines[p.idx].first, refs.lines[p.idx].second});
    } else if (p.kind == 2) {
        m_refHover.push_back(refCirclePoly(refs.circles[p.idx]));
    } else if (p.kind == 4) {
        m_refHover.push_back(refs.splines[p.idx].poly);
    } else if (p.kind == 3) {
        const glm::vec2 q = refs.points[p.idx];
        const float h = pickTol(0.3f, 0.3f) * snapScale();
        m_refHover.push_back({q + glm::vec2(-h, 0), q + glm::vec2(h, 0)});
        m_refHover.push_back({q + glm::vec2(0, -h), q + glm::vec2(0, h)});
    }
}

// The corner (a vertex where exactly two lines meet) nearest the cursor, within
// the pick radius; -1 if none.
int SketchTool::pickCornerPoint(glm::vec2 pos) const {
    if (!m_sketch) return -1;
    const float tol = pickTol(0.3f, 0.3f);
    int best = -1;
    float bestD = tol;
    for (const auto& pt : m_sketch->getPoints()) {
        if (pt.fromText) continue;
        const float d = glm::length(pos - pt.pos);
        if (d < bestD && m_sketch->isRoundableCorner(pt.id)) { bestD = d; best = pt.id; }
    }
    return best;
}

void SketchTool::handleCornerTool(glm::vec2 pos) {
    if (!m_sketch) return;
    m_cornerRejection = nullptr;
    const int pid = pickCornerPoint(pos);
    if (pid < 0) return;   // empty space: nothing to say
    if (!m_sketch->roundCorner(pid, m_cornerSize, m_cornerChamfer)) {
        m_cornerRejection = m_cornerChamfer
            ? "Too big for this corner - the bevel has to fit on the shorter line."
            : "Too big for this corner - the arc has to fit on the shorter line.";
        return;
    }
    m_cornerHover = -1;
}

void SketchTool::handleReferenceTool(glm::vec2 pos) {
    if (!m_sketch) return;
    const RefPick p = pickReference(pos);
    if (p.kind == 0) return;
    const auto refs = m_sketch->getFaceReferences();   // copy: adding geometry never touches it, but be safe

    // The point to use at `q`: an existing coincident sketch point, else a new one.
    auto pointAt = [&](glm::vec2 q) {
        int id = findExactCoincidentPoint(q, -1);
        return id >= 0 ? id : m_sketch->addPoint(q);
    };
    auto lineExists = [&](int a, int b) {
        for (const auto& l : m_sketch->getLines())
            if ((l.startPointId == a && l.endPointId == b) ||
                (l.startPointId == b && l.endPointId == a)) return true;
        return false;
    };
    auto addLineAt = [&](glm::vec2 a, glm::vec2 b) {
        const int ia = pointAt(a), ib = pointAt(b);
        if (ia == ib || lineExists(ia, ib)) return;
        m_sketch->addLine(ia, ib);
    };
    auto arcEnds = [](const Sketch::FaceReference::Circle& c) {
        const float ea = c.startAngle + c.sweep;
        return std::make_pair(
            c.center + glm::vec2(std::cos(c.startAngle), std::sin(c.startAngle)) * c.radius,
            c.center + glm::vec2(std::cos(ea), std::sin(ea)) * c.radius);
    };
    auto addCircleRef = [&](const Sketch::FaceReference::Circle& c) {
        const int ctr = pointAt(c.center);
        if (c.sweep >= kRefTwoPi - 1e-3f) {
            for (const auto& e : m_sketch->getCircles())
                if (e.centerPointId == ctr && std::abs(e.radius - c.radius) < 1e-4) return;
            m_sketch->addCircle(ctr, c.radius);
        } else {
            const auto [s, e] = arcEnds(c);
            const int is = pointAt(s), ie = pointAt(e);
            for (const auto& ar : m_sketch->getArcs())
                if (ar.centerPointId == ctr && ((ar.startPointId == is && ar.endPointId == ie) ||
                                                (ar.startPointId == ie && ar.endPointId == is))) return;
            m_sketch->addArc(ctr, is, ie, c.radius);
        }
    };
    auto addSplineRef = [&](const Sketch::FaceReference::Spline& sp) {
        std::vector<int> ids;
        for (glm::vec2 q : sp.control) {
            const int id = pointAt(q);
            if (ids.empty() || ids.back() != id) ids.push_back(id);
        }
        if (ids.size() >= 2) m_sketch->addSpline(ids);
    };

    // Ctrl: take the whole connected run the picked curve belongs to - lines,
    // arcs and splines joined end to end (a pipe wall is a line AND an arc, so a
    // lines-only walk stopped at the first corner). Nodes: 0 line, 1 arc, 2 spline.
    if (m_lastDownAddedToSel && p.kind != 3) {
        struct Node { int type; size_t idx; glm::vec2 a, b; };
        std::vector<Node> nodes;
        int seed = -1;
        for (size_t i = 0; i < refs.lines.size(); ++i) {
            if (p.kind == 1 && p.idx == i) seed = static_cast<int>(nodes.size());
            nodes.push_back({0, i, refs.lines[i].first, refs.lines[i].second});
        }
        for (size_t i = 0; i < refs.circles.size(); ++i) {
            if (refs.circles[i].sweep >= kRefTwoPi - 1e-3f) {
                if (p.kind == 2 && p.idx == i) seed = -2;   // a full circle is its own run
                continue;
            }
            if (p.kind == 2 && p.idx == i) seed = static_cast<int>(nodes.size());
            const auto [s, e] = arcEnds(refs.circles[i]);
            nodes.push_back({1, i, s, e});
        }
        for (size_t i = 0; i < refs.splines.size(); ++i) {
            if (p.kind == 4 && p.idx == i) seed = static_cast<int>(nodes.size());
            nodes.push_back({2, i, refs.splines[i].poly.front(), refs.splines[i].poly.back()});
        }
        if (seed >= 0) {
            const float eps = 1e-3f;
            std::vector<bool> used(nodes.size(), false);
            std::vector<size_t> run{static_cast<size_t>(seed)};
            used[static_cast<size_t>(seed)] = true;
            for (size_t k = 0; k < run.size(); ++k) {
                const Node A = nodes[run[k]];
                for (size_t i = 0; i < nodes.size(); ++i) {
                    if (used[i]) continue;
                    const Node& B = nodes[i];
                    if (glm::distance(A.a, B.a) < eps || glm::distance(A.a, B.b) < eps ||
                        glm::distance(A.b, B.a) < eps || glm::distance(A.b, B.b) < eps) {
                        used[i] = true; run.push_back(i);
                    }
                }
            }
            for (size_t n : run) {
                const Node& nd = nodes[n];
                if (nd.type == 0) addLineAt(refs.lines[nd.idx].first, refs.lines[nd.idx].second);
                else if (nd.type == 1) addCircleRef(refs.circles[nd.idx]);
                else addSplineRef(refs.splines[nd.idx]);
            }
            m_refHover.clear();
            return;
        }
    }

    if (p.kind == 1)      addLineAt(refs.lines[p.idx].first, refs.lines[p.idx].second);
    else if (p.kind == 2) addCircleRef(refs.circles[p.idx]);
    else if (p.kind == 4) addSplineRef(refs.splines[p.idx]);
    else                  pointAt(refs.points[p.idx]);
    m_refHover.clear();
}

void SketchTool::handleOffsetTool(glm::vec2 pos) {
    if (!m_sketch) return;

    if (m_offsetPhase == OffsetPhase::Pick) {
        const float threshold = pickTol(0.5f, 0.3f);
        OffsetChain ch = walkOffsetChain(*m_sketch, pos, threshold, offsetOnly());
        if (!ch.valid()) return; // missed, or landed on something unofferable
        m_offsetChain = std::move(ch);
        m_offsetChainHover.clear();
        m_offsetPhase = OffsetPhase::Distance;
        m_offsetLocked = false;
        m_offsetDistance = 0.0f;
        m_offsetResult = OffsetResult{};
        m_offsetPreview.clear();
        // Marks a placement in progress so the host's two-step Escape applies.
        m_isPlacing = true;
        return;
    }

    // Distance phase: the click asks for the commit, it does not perform it -
    // the app wraps commitOffset in recordSketchMutation for one undo step.
    // Locked (typed value, or a tap already fixed it): the pointer does not
    // move the distance. A mouse click then commits what is shown; a touch tap
    // is ignored (it is the Offset button that commits, Follow cursor that
    // frees it again).
    if (m_offsetLocked) {
        if (!m_offsetTapLocks && m_offsetResult.valid) m_offsetCommitRequested = true;
        return;
    }
    updateOffsetDistance(snap(pos));
    if (!m_offsetResult.valid) return;
    if (m_offsetTapLocks) m_offsetLocked = true;
    else                  m_offsetCommitRequested = true;
}

void SketchTool::commitOffset(std::set<int>& outPoints, std::set<int>& outElements) {
    m_offsetCommitRequested = false;
    if (!m_sketch || !m_offsetResult.valid) return;
    m_offsetOnly.clear(); // the selection was for this one; the next pick is free
    // EXACT: offset endpoints are generated, so committing the same preview
    // must give the same connectivity at any zoom.
    auto weld = [this](glm::vec2 p) { return findExactCoincidentPoint(p, -1); };
    applyOffset(*m_sketch, m_offsetResult, weld, outPoints, outElements,
                // "Draw as construction" on = flip each element's type.
                m_constructionDraw);
    for (const auto& r : m_offsetExtraRes)
        if (r.valid) applyOffset(*m_sketch, r, weld, outPoints, outElements, m_constructionDraw);
    // Back to Pick, tool still active: offsetting several chains in a row is
    // the normal way to use this (Trim likewise stays active after a click).
    const glm::vec2 where = m_currentPos;
    cancelOffset();
    // The cursor is still sitting on the geometry we just made, so the
    // Pick-phase hover would light it up immediately - the orange ghost turns
    // cyan ON THE SPOT and the whole commit reads as "nothing happened" (it is
    // exactly what it looked like in testing). Stay quiet until the cursor
    // actually moves off what was just created.
    m_offsetSuppressHover = true;
    m_offsetCommitPos = where;
}

void SketchTool::cancelOffset() {
    m_offsetPhase = OffsetPhase::Pick;
    m_offsetChain = OffsetChain{};
    m_offsetResult = OffsetResult{};
    m_offsetExtra.clear();
    m_offsetExtraRes.clear();
    m_offsetExtraSign.clear();
    m_offsetLocked = false;
    m_offsetDistance = 0.0f;
    m_offsetCommitRequested = false;
    m_offsetChainHover.clear();
    m_offsetPreview.clear();
    m_offsetSuppressHover = false;
    if (m_mode == SketchToolMode::Offset) m_isPlacing = false;
}

void SketchTool::undoLastStamp() {
    if (!m_sketch || m_stampStack.empty()) return;
    // Pop ONE stamp off the top - repeated calls walk back to the original.
    const std::vector<int>& ids = m_stampStack.back();
    m_sketch->removeElements(ids);
    std::fprintf(stderr, "[Stamp] removed last placement (%zu elements, %zu stamp(s) left)\n",
                 ids.size(), m_stampStack.size() - 1);
    m_stampStack.pop_back();
}

// --- Dimension tool ---------------------------------------------------

DimPick SketchTool::hitTestDimEntity(glm::vec2 pos) const {
    DimPick out;
    if (!m_sketch) return out;
    int nearPt = findCoincidentPoint(pos, -1);
    if (nearPt >= 0) {
        // Text glyph geometry is not dimensionable - fall through and let a
        // real line/circle/arc at this position win instead (a fromText hit
        // must not abort the whole hit test).
        const SketchPoint* p = m_sketch->getPoint(nearPt);
        if (p && !p->fromText) {
            // A circle / arc CENTRE resolves to its circle, not the bare
            // point: dimensioning to a lone centre almost always means the
            // circle (diameter, or a gap to another circle). Picking the
            // point would instead make a centre-to-centre distance, which is
            // rarely what's wanted and blocks the rim-gap dim.
            for (const auto& c : m_sketch->getCircles())
                if (c.centerPointId == nearPt) return {DimEntityKind::Circle, c.id};
            for (const auto& a : m_sketch->getArcs())
                if (a.centerPointId == nearPt) return {DimEntityKind::Arc, a.id};
            return {DimEntityKind::Point, nearPt};
        }
    }
    const float tol = pickTol(0.5f, 0.5f) * snapScale();
    // Lines (segment distance), skipping fromText - same math as handleSelectTool.
    float bestD = 0.0f; int bestLine = -1;
    for (const auto& l : m_sketch->getLines()) {
        if (l.fromText) continue;
        const SketchPoint* a = m_sketch->getPoint(l.startPointId);
        const SketchPoint* b = m_sketch->getPoint(l.endPointId);
        if (!a || !b) continue;
        glm::vec2 ab = b->pos - a->pos;
        float len2 = glm::dot(ab, ab);
        if (len2 < 1e-12f) continue;
        float t = glm::clamp(glm::dot(pos - a->pos, ab) / len2, 0.0f, 1.0f);
        float d = glm::distance(a->pos + ab * t, pos);
        if (d < tol && (bestLine < 0 || d < bestD)) { bestLine = l.id; bestD = d; }
    }
    if (bestLine >= 0) return {DimEntityKind::Line, bestLine};
    // Circle then arc perimeters - same as handleSelectTool.
    float bestCd = 0.0f; int bestCircle = -1;
    for (const auto& c : m_sketch->getCircles()) {
        const SketchPoint* ctr = m_sketch->getPoint(c.centerPointId);
        if (!ctr) continue;
        float d = std::abs(glm::distance(pos, ctr->pos) - static_cast<float>(c.radius));
        if (d < tol && (bestCircle < 0 || d < bestCd)) { bestCircle = c.id; bestCd = d; }
    }
    if (bestCircle >= 0) return {DimEntityKind::Circle, bestCircle};
    float bestAd = 0.0f; int bestArc = -1;
    for (const auto& a : m_sketch->getArcs()) {
        if (!m_sketch->getPoint(a.centerPointId)) continue;
        float d = m_sketch->distanceToArc(a, pos);
        if (d < tol && (bestArc < 0 || d < bestAd)) { bestArc = a.id; bestAd = d; }
    }
    if (bestArc >= 0) return {DimEntityKind::Arc, bestArc};
    return out;
}

void SketchTool::handleDimensionTool(glm::vec2 pos) {
    if (!m_sketch) return;
    m_currentPos = pos;
    switch (m_dimPhase) {
        case DimPhase::PickFirst: {
            DimPick hit = hitTestDimEntity(pos);
            if (hit.kind == DimEntityKind::None) return;
            hit.pos = pos; // click-aware gap anchoring - see DimPick::pos
            m_dimPickA = hit;
            if (hit.kind == DimEntityKind::Line ||
                hit.kind == DimEntityKind::Circle ||
                hit.kind == DimEntityKind::Arc)
                // Tentative single-entity dim (line length / circle diameter),
                // but stay open for a second pick: a second circle/arc turns
                // this into a centre-to-centre distance, a second line into a
                // distance/angle. Empty space commits the tentative dim.
                m_dimPending = resolveDimension(*m_sketch, hit, DimPick{});
            else
                m_dimPending = PendingDimension{}; // lone point: no dim yet
            m_dimPhase = DimPhase::PickSecondOrPlace;
            return;
        }
        case DimPhase::PickSecondOrPlace: {
            DimPick hit = hitTestDimEntity(pos);
            hit.pos = pos; // click-aware gap anchoring - see DimPick::pos
            if (hit.kind != DimEntityKind::None) {
                if (hit.kind == m_dimPickA.kind && hit.id == m_dimPickA.id) {
                    // Re-clicking the already-picked entity is a confirmation
                    // gesture, not a re-pick: commit the tentative single-
                    // entity dim with its label AT this click - the same rule
                    // as an empty-space click. Hand-testing showed users
                    // clicking the line itself to place its length dim and
                    // getting only the easy-to-miss rejection toast, so the
                    // dim never landed where they pointed. A lone point has
                    // no tentative dim, so it still gets the toast.
                    if (m_dimPending.valid) {
                        m_dimLabelPos = pos; m_dimLabelPlaced = true;
                        m_dimReady = true;
                        return;
                    }
                    m_dimRejectReason = "Same entity - pick a different one.";
                    return;
                }
                PendingDimension pair =
                    resolveDimension(*m_sketch, m_dimPickA, hit, m_dimForceAngle);
                // Onshape-style commit: the pair resolves and the dimension
                // appears on this same click with an auto-placed label - no
                // third click to position it. Dragging the committed label
                // stores an explicit offset instead.
                if (pair.valid) {
                    m_dimPending = pair;
                    m_dimLabelPlaced = false;
                    m_dimReady = true;
                    return;
                }
                // Invalid combo: picks unchanged, but say why rather than
                // letting the click look like a miss.
                m_dimRejectReason =
                    (m_dimPickA.kind == DimEntityKind::Line && hit.kind == DimEntityKind::Line)
                        ? "These lines can't be dimensioned to each other "
                          "(they are collinear)."
                        : "That pair can't be dimensioned.";
                return;
            }
            // Empty space commits the tentative single-entity dim (line
            // length / circle diameter) and places its label AT the click
            // point - the user-locked placement rule for single dims ("exactly
            // where I clicked"). Pair commits keep auto-placement (zero
            // offset); dragging a committed label stores a real offset.
            if (m_dimPending.valid) {
                m_dimLabelPos = pos; m_dimLabelPlaced = true; m_dimReady = true;
                return;
            }
            // Lone point + empty space: nothing to measure yet.
            m_dimRejectReason = "A single point has no dimension - "
                                "pick a second entity.";
            return;
        }
    }
}

void SketchTool::clearDimState() {
    m_dimPhase = DimPhase::PickFirst;
    m_dimPickA = DimPick{};
    m_dimPending = PendingDimension{};
    m_dimReady = false;
    m_dimLabelPlaced = false;
}

PendingDimension SketchTool::resolveDimension(const Sketch& sk, DimPick a, DimPick b,
                                                     bool forceAngle) {
    PendingDimension out;
    auto lineById = [&sk](int id) -> const SketchLine* {
        for (const auto& l : sk.getLines()) if (l.id == id) return &l;
        return nullptr;
    };
    auto lineEnds = [&sk, &lineById](int id, glm::vec2& s, glm::vec2& e) {
        const SketchLine* l = lineById(id);
        if (!l) return false;
        const SketchPoint* sp = sk.getPoint(l->startPointId);
        const SketchPoint* ep = sk.getPoint(l->endPointId);
        if (!sp || !ep) return false;
        s = sp->pos; e = ep->pos;
        return true;
    };
    auto perpDist = [](glm::vec2 p, glm::vec2 s, glm::vec2 e) -> double {
        glm::vec2 d = e - s;
        float len = glm::length(d);
        if (len < 1e-10f) return -1.0;
        glm::vec2 r = p - s;
        return std::abs(static_cast<double>(d.x) * r.y -
                        static_cast<double>(d.y) * r.x) / len;
    };
    // Centre point id of a picked circle or arc (both store centerPointId).
    auto centerPointId = [&sk](DimPick pk) -> int {
        if (pk.kind == DimEntityKind::Circle)
            for (const auto& c : sk.getCircles())
                if (c.id == pk.id) return c.centerPointId;
        if (pk.kind == DimEntityKind::Arc)
            for (const auto& a : sk.getArcs())
                if (a.id == pk.id) return a.centerPointId;
        return -1;
    };

    // Single-entity dims.
    if (b.kind == DimEntityKind::None) {
        if (a.kind == DimEntityKind::Circle) {
            for (const auto& c : sk.getCircles())
                if (c.id == a.id) { out = {ConstraintType::Radius, a.id, -1, c.radius, true}; break; }
            return out;
        }
        if (a.kind == DimEntityKind::Arc) {
            for (const auto& ar : sk.getArcs())
                if (ar.id == a.id) { out = {ConstraintType::Radius, a.id, -1, ar.radius, true}; break; }
            return out;
        }
        if (a.kind == DimEntityKind::Line) {
            const SketchLine* l = lineById(a.id);
            glm::vec2 s, e;
            if (l && lineEnds(a.id, s, e))
                out = {ConstraintType::Distance, l->startPointId, l->endPointId,
                       static_cast<double>(glm::distance(s, e)), true};
            return out;
        }
        return out; // lone point: invalid
    }

    auto isCurve = [](DimEntityKind k) {
        return k == DimEntityKind::Circle || k == DimEntityKind::Arc;
    };
    auto radiusOf = [&sk](DimPick pk) -> double {
        if (pk.kind == DimEntityKind::Circle)
            for (const auto& c : sk.getCircles())
                if (c.id == pk.id) return c.radius;
        if (pk.kind == DimEntityKind::Arc)
            for (const auto& a : sk.getArcs())
                if (a.id == pk.id) return a.radius;
        return -1.0;
    };
    // Two circles/arcs → rim-to-rim gap (centre distance minus both radii),
    // the clearance a machinist reads between the two circle edges - NOT the
    // centre distance. entityA/entityB stay the circle ids so the solver can
    // recompute the gap as radii change.
    if (isCurve(a.kind) && isCurve(b.kind)) {
        int ca = centerPointId(a), cb = centerPointId(b);
        const SketchPoint* pa = sk.getPoint(ca);
        const SketchPoint* pb = sk.getPoint(cb);
        double rA = radiusOf(a), rB = radiusOf(b);
        if (pa && pb && ca != cb && rA >= 0.0 && rB >= 0.0)
            out = {ConstraintType::CircleGap, a.id, b.id,
                   static_cast<double>(glm::distance(pa->pos, pb->pos)) - rA - rB,
                   true};
        return out;
    }

    // A circle/arc paired with a line or a point dimensions from its CENTRE.
    // hitTestDimEntity deliberately resolves a centre-point click to the
    // circle itself (so the rim-gap dim stays reachable), which left the
    // centre unpickable and made hole-centre-to-edge - the most common
    // dimension on a machining drawing - impossible to create at all.
    // Substituting the centre point here recovers it without a modifier key,
    // so it works the same on touch.
    if (isCurve(a.kind) && (b.kind == DimEntityKind::Line ||
                            b.kind == DimEntityKind::Point)) {
        int ca = centerPointId(a);
        if (ca < 0) return out;
        a = {DimEntityKind::Point, ca};
    } else if (isCurve(b.kind) && (a.kind == DimEntityKind::Line ||
                                   a.kind == DimEntityKind::Point)) {
        int cb = centerPointId(b);
        if (cb < 0) return out;
        b = {DimEntityKind::Point, cb};
    }

    // Normalize point-first for the mixed pair.
    if (a.kind == DimEntityKind::Line && b.kind == DimEntityKind::Point) std::swap(a, b);

    if (a.kind == DimEntityKind::Point && b.kind == DimEntityKind::Point) {
        const SketchPoint* pa = sk.getPoint(a.id);
        const SketchPoint* pb = sk.getPoint(b.id);
        if (pa && pb)
            out = {ConstraintType::Distance, a.id, b.id,
                   static_cast<double>(glm::distance(pa->pos, pb->pos)), true};
        return out;
    }
    if (a.kind == DimEntityKind::Point && b.kind == DimEntityKind::Line) {
        const SketchPoint* p = sk.getPoint(a.id);
        glm::vec2 s, e;
        if (p && lineEnds(b.id, s, e)) {
            // Reject a point that IS an endpoint of the target line: the
            // perpendicular distance is then 0 by construction, so a
            // DistancePointLine constraint pinned at 0 has no direction to
            // correct along - applyCorrection's ~value/2 nudge on the point
            // and the line's endpoints cancels itself out every iteration
            // and flings the other endpoint outward instead of converging.
            const SketchLine* bl = lineById(b.id);
            if (bl && (a.id == bl->startPointId || a.id == bl->endPointId)) return out;
            double d = perpDist(p->pos, s, e);
            if (d >= 0.0) out = {ConstraintType::DistancePointLine, a.id, b.id, d, true};
        }
        return out;
    }
    if (a.kind == DimEntityKind::Line && b.kind == DimEntityKind::Line) {
        glm::vec2 as, ae, bs, be;
        if (!lineEnds(a.id, as, ae) || !lineEnds(b.id, bs, be)) return out;
        glm::vec2 da = ae - as, db = be - bs;
        // Representation-noise scale: the solver's own tolerance floor
        // grows with coordinate size (4*FLT_EPSILON*extent over every
        // point - see SketchSolver.cpp). A fixed 1e-10f lets micrometre
        // slivers through at large coordinates, where float representation
        // error dominates their direction and any dimension derived from
        // them is garbage. Scaled to the same floor the guard rejects
        // anything whose direction the data cannot hold (~0.5 nm at extent
        // 1 mm, ~0.25 um at 500 mm) - far below real geometry.
        double extent = 1.0;
        for (const auto& pt : sk.getPoints())
            extent = std::max({extent, static_cast<double>(std::fabs(pt.pos.x)),
                               static_cast<double>(std::fabs(pt.pos.y))});
        const double noise = 4.0 * std::numeric_limits<float>::epsilon() * extent;
        if (glm::length(da) < static_cast<float>(std::max(1e-10, noise)) ||
            glm::length(db) < static_cast<float>(std::max(1e-10, noise)))
            return out;
        // Signed angle of B relative to A, wrapped to [-π, π] - same
        // convention as the solver's Angle error term.
        double ang = std::atan2(db.y, db.x) - std::atan2(da.y, da.x);
        while (ang >  M_PI) ang -= 2.0 * M_PI;
        while (ang < -M_PI) ang += 2.0 * M_PI;
        double folded = std::min(std::abs(ang), M_PI - std::abs(ang));
        // --- contact rule (see SketchTool.h) --------------------------------
        // An angle dimension needs a corner to draw at. The lines TOUCH when
        // they share an endpoint id, or when their carriers cross on (or
        // within 25% of) either segment - the same window dimAngleArcGeometry's
        // tier-2 vertex uses, so every Angle result below has a real anchored
        // wedge to render. Lines that never meet within that window get the
        // gap distance instead: an angle between rails that never touch has
        // no corner, and "dimension these two lines" reads as the distance
        // between them.
        const SketchLine* la = lineById(a.id);
        const SketchLine* lb = lineById(b.id);
        if (!la || !lb) return out;
        bool touching =
            (lb->startPointId == la->startPointId || lb->startPointId == la->endPointId ||
             lb->endPointId == la->startPointId || lb->endPointId == la->endPointId);
        if (!touching) {
            const float denom = da.x * db.y - da.y * db.x;
            if (std::fabs(denom) > 1e-9f) {
                constexpr float kExtFrac = 0.25f; // match the wedge geometry
                const glm::vec2 r = bs - as;
                const float tA = (r.x * db.y - r.y * db.x) / denom;
                const float tB = (r.x * da.y - r.y * da.x) / denom;
                touching = (tA >= -kExtFrac && tA <= 1.0f + kExtFrac &&
                            tB >= -kExtFrac && tB <= 1.0f + kExtFrac);
            }
        }

        if (touching) {
            // Corner kink: dimension the signed angle. Carriers that read as
            // parallel within numerical noise AND share contact are a
            // collinear chain continuation - a "distance between these lines"
            // dim is ill-defined (gap ~0) and the angle is 0/180 deg. Reject
            // the pair. A slight kink above the exact tier no longer lands
            // here: it dimensions as an angle instead of this dead end.
            if (folded <= kDimParallelExactTolRad ||
                linesConstrainedParallel(sk, a.id, b.id))
                return out;
            out = {ConstraintType::Angle, a.id, b.id, ang, true};
            return out;
        }

        // Separated pair. Shift forces the directional angle even here - the
        // marker then falls back to the wedge geometry's phantom-vertex
        // tier, the documented cost of asking for an angle between lines
        // that never meet.
        if (forceAngle) {
            out = {ConstraintType::Angle, a.id, b.id, ang, true};
            return out;
        }

        // Default: the gap distance. Pinned to one of the SECOND line's
        // endpoints measured to the FIRST line (the first pick stays the
        // reference). Endpoint choice matters visually: in chained sketches
        // (rectangles) an endpoint is a shared corner and its perpendicular
        // foot can land outside the first segment, hanging the label off to
        // the side over unrelated geometry. Prefer the endpoint whose foot
        // falls INSIDE the first segment, and skip endpoints the first line
        // owns (zero-distance pick in disguise). On score ties the end
        // nearest the second click wins - at EVERY tilt, parallel pairs
        // included. A constant gap reads the same everywhere, so for those
        // the click only decides WHICH end anchors ("measure from below
        // where my cursor is"); a re-pick landing near the other end stays
        // dedup-stable through applyPendingDimension's same-carrier match.
        // No click info (programmatic resolves, tests) keeps the historic
        // first-candidate pin. The distance path also covers pairs the user
        // CONSTRAINED parallel: the solver's tolerance scales with sketch
        // extent, so at large coordinates a Parallel-constrained pair can
        // sit above the exact tier on residual jitter alone - the constraint
        // is explicit intent, and the gap stands either way.
        int bestPt = -1;
        double bestScore = -1.0;
        float bestClickD = 0.0f;
        const int candIds[2] = {lb->startPointId, lb->endPointId};
        const glm::vec2 candPos[2] = {bs, be};
        const bool hasClick = (b.pos.x != 0.0f || b.pos.y != 0.0f);
        for (int i = 0; i < 2; ++i) {
            if (candIds[i] == la->startPointId || candIds[i] == la->endPointId)
                continue;
            float t = glm::dot(candPos[i] - as, da) / glm::dot(da, da);
            // Score: distance of the foot parameter from the segment
            // interior - 0 while inside [0,1], grows outside. Lower wins.
            double outside = (t < 0.0f) ? -t : (t > 1.0f ? t - 1.0f : 0.0);
            const float clickD = hasClick ? glm::distance(candPos[i], b.pos) : 0.0f;
            if (bestPt < 0 || outside < bestScore ||
                (outside == bestScore && clickD < bestClickD)) {
                bestPt = i;
                bestScore = outside;
                bestClickD = clickD;
            }
        }
        if (bestPt < 0) return out; // both endpoints belong to line A
        double d = perpDist(candPos[bestPt], as, ae);
        // d≈0 means the lines are collinear (chained polyline segments):
        // a zero-distance dim is meaningless and destabilises the solver.
        // The threshold scales with extent like the length guard above:
        // chains joined by Coincident rather than a shared point id land
        // here too, and post-solve jitter leaves them a gap of tens of
        // microns at large coordinates - representation noise, not a
        // real gap worth dimensioning. The fixed 1e-6 stays as the floor
        // so small sketches keep today's exact behaviour.
        if (d >= static_cast<float>(std::max(1e-6, noise)))
            // station carries the FIRST pick's click on the carrier line so
            // the commit can anchor the label - and thus the whole drawn
            // dimension line - at the click station instead of an end or
            // the middle. Zero = no click info: auto placement, as before.
            out = {ConstraintType::DistancePointLine, candIds[bestPt], a.id, d,
                   true, a.pos};
        return out;
    }
    return out; // circle/arc pairs and circle+point: out of scope
}

bool SketchTool::linesParallelWithinDimTol(const Sketch& sk, int lineIdA, int lineIdB) {
    auto lineEnds = [&sk](int id, glm::vec2& s, glm::vec2& e) {
        for (const auto& l : sk.getLines()) {
            if (l.id != id) continue;
            const SketchPoint* sp = sk.getPoint(l.startPointId);
            const SketchPoint* ep = sk.getPoint(l.endPointId);
            if (!sp || !ep) return false;
            s = sp->pos; e = ep->pos;
            return true;
        }
        return false;
    };
    glm::vec2 as, ae, bs, be;
    if (!lineEnds(lineIdA, as, ae) || !lineEnds(lineIdB, bs, be)) return false;
    glm::vec2 da = ae - as, db = be - bs;
    if (glm::length(da) < 1e-10f || glm::length(db) < 1e-10f) return false;
    // Same signed-angle-then-fold test as resolveDimension's line-line
    // branch, at its OUTER tier: the dedup question here is "do these read
    // as parallel", not "is the gap unambiguous" - the inner-tier split
    // only matters for choosing what dimension to create.
    double ang = std::atan2(db.y, db.x) - std::atan2(da.y, da.x);
    while (ang >  M_PI) ang -= 2.0 * M_PI;
    while (ang < -M_PI) ang += 2.0 * M_PI;
    double folded = std::min(std::abs(ang), M_PI - std::abs(ang));
    return folded <= kDimParallelTolRad;
}

bool SketchTool::linesConstrainedParallel(const Sketch& sk, int lineIdA, int lineIdB) {
    for (const auto& c : sk.getConstraints()) {
        if (c.type == ConstraintType::Parallel &&
            ((c.entityA == lineIdA && c.entityB == lineIdB) ||
             (c.entityA == lineIdB && c.entityB == lineIdA)))
            return true;
    }
    // Both lines axis-aligned on the SAME axis pins both directions without
    // any constraint naming the pair: Horizontal+Horizontal or Vertical+
    // Vertical are parallel by construction. (entityA is the line id for
    // both types - see SketchSolver's computeError.)
    bool hA = false, hB = false, vA = false, vB = false;
    for (const auto& c : sk.getConstraints()) {
        if (c.type == ConstraintType::Horizontal) {
            if (c.entityA == lineIdA) hA = true;
            else if (c.entityA == lineIdB) hB = true;
        } else if (c.type == ConstraintType::Vertical) {
            if (c.entityA == lineIdA) vA = true;
            else if (c.entityA == lineIdB) vB = true;
        }
    }
    return (hA && hB) || (vA && vB);
}

} // namespace materializr
