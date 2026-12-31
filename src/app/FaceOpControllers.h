#pragma once
#include "InteractiveOpController.h"
#include "CylindricalPick.h"
#include "MoveFaceState.h"
#include "MoveFaceDispatch.h"
#include "MoveFacePreview.h"

// Global scope, like the other modeling ops - forward-declared for
// configureFaceOp's signature so this header stays cheap to include.
class MoveFaceOp;
#include <TopoDS_Face.hxx>
#include <gp_Trsf.hxx>
#include <TopoDS_Shape.hxx>
#include <glm/glm.hpp>
#include <vector>
#include <cmath>

namespace materializr {

// ─── Shell ───────────────────────────────────────────────────────────────────
// Hollow a body; thickness in the popup. Every picked face is opened, and with
// none picked the body is hollowed into a sealed void. While the panel is open,
// each face clicked in the viewport is added to the openings (see syncOpenings).
class ShellController : public InteractiveOpController {
protected:
    const char* title() const override { return "Shell"; }
    int onBegin(const IopContext& ctx) override;
    std::unique_ptr<Operation> buildOp(const IopContext& ctx) override;
    bool previewOffThread() const override { return true; }
    void panelBody(const IopContext& ctx, bool& changed) override;
    void onCleanup() override;
    float panelWidth() const override { return 300.0f; }
    bool wantsSelectionClicks() const override { return true; }
    std::string previewKeySalt() const override {
        return ";openings=" + std::to_string(m_openingsRev);
    }
    // The drag previews on a worker, but the commit re-runs the offset on the
    // main thread: 2761 ms on a 300-hole plate, with no window and no way
    // out. Once the preview has proved slow enough to go off-thread, run the
    // commit between frames, where ShellOp's progress range keeps the window
    // painting and Cancel aborts the offset.
    //
    // Never on a threaded body: the main loop applies landed thread re-cuts
    // before it runs the deferred task, so one can land between the commit
    // frame and the push and change the body underneath it.
    bool wantsDeferredCommit(const IopContext& ctx) const override;

private:
    // Fold newly selected faces into the opening set (additive - see the
    // definition). Returns true when the set grew, so the preview must re-run.
    bool syncOpenings(const IopContext& ctx);

    std::vector<TopoDS_Face> m_faces;     // faces to open; empty = sealed hollow
    std::vector<TopoDS_Face> m_lastSel;   // selected faces on this body at the last sync
    int m_openingsRev = 0;                // bumps whenever m_faces changes; see previewKeySalt
    float m_thickness = 1.0f;
    char m_inputBuf[32] = "1.0";
    bool m_inputFocus = true;
};

// ─── Draft (TaperOp) ─────────────────────────────────────────────────────────
// Tilt the picked face(s) by an angle about a fixed neutral plane - OCCT's
// BRepOffsetAPI_DraftAngle, the moulding-draft operation. Named "Taper"
// internally (class, ToolAction, typeId) because the on-disk key is "taper";
// only the user-facing wording is "Draft", which is what the manufacturing
// world calls it and what stops it reading as a weaker Rotate.
class TaperController : public InteractiveOpController {
protected:
    const char* title() const override { return "Draft"; }
    int onBegin(const IopContext& ctx) override;
    std::unique_ptr<Operation> buildOp(const IopContext& ctx) override;
    bool previewOffThread() const override { return true; }
    void panelBody(const IopContext& ctx, bool& changed) override;
    void onCleanup() override;

private:
    bool resolveFrame(const IopContext& ctx, glm::vec3& dirOut,
                      glm::vec3& neutralOut) const;

    std::vector<TopoDS_Face> m_faces;
    float m_angle = 10.0f;     // degrees
    int   m_axisIdx = 0;       // 0=Auto, 1=X, 2=Y, 3=Z (user convention)
    bool  m_flipBase = false;
};

// ─── Project Sketch ──────────────────────────────────────────────────────────
// ─── Remove Face (defeature) ─────────────────────────────────────────────────
// Remove the picked face(s) and heal the surrounding faces back together -
// e.g. take a baked fillet/chamfer back to a sharp edge so it can be re-applied,
// or clean an unwanted round/hole off an imported part.
class DefeatureController : public InteractiveOpController {
protected:
    const char* title() const override { return "Remove Feature"; }
    int onBegin(const IopContext& ctx) override;
    std::unique_ptr<Operation> buildOp(const IopContext& ctx) override;
    // Closing the gap can take the kernel ten seconds and more, on a small part
    // too, and nothing tells beforehand.
    bool previewOffThread() const override { return true; }
    bool previewStartsOffThread() const override { return true; }
    // As Shell: between frames with a progress window, but never on a threaded body.
    bool wantsDeferredCommit(const IopContext& ctx) const override;
    void panelBody(const IopContext& ctx, bool& changed) override;
    void onCleanup() override;
    float panelWidth() const override { return 280.0f; }

private:
    std::vector<TopoDS_Face> m_faces;
    bool m_heal = true;
};

// ─── Offset Face (ported from NiCAD 2947801) ─────────────────────────────────
class OffsetFaceController : public InteractiveOpController {
protected:
    const char* title() const override { return "Offset Face"; }
    int onBegin(const IopContext& ctx) override;
    std::unique_ptr<Operation> buildOp(const IopContext& ctx) override;
    bool previewOffThread() const override { return true; }
    void panelBody(const IopContext& ctx, bool& changed) override;
    void onCleanup() override;
    float panelWidth() const override { return 280.0f; }
    bool wantsViewportInput() const override { return true; }
    void onViewportInput(const IopViewport& vp, const IopContext& ctx) override;
    void drawOverlay(const IopOverlay& ov) const override;

private:
    std::vector<TopoDS_Face> m_faces;
    float m_distance = 0.0f;
    bool  m_removeBlends = true;
    char  m_inputBuf[32] = "0";
    bool  m_inputFocus = true;
    glm::vec3 m_origin{0.0f};
    glm::vec3 m_normal{0.0f, 0.0f, 1.0f};
    bool m_hasHandle = false;
    bool m_dragging = false;
};

// ─── Project Sketch ──────────────────────────────────────────────────────────
// Project a sketch onto the picked face along the sketch normal, then
// engrave or emboss the projected regions - text wrapped onto a cylinder.
class ProjectSketchController : public InteractiveOpController {
protected:
    const char* title() const override { return "Projection"; }
    int onBegin(const IopContext& ctx) override;
    std::unique_ptr<Operation> buildOp(const IopContext& ctx) override;
    void panelBody(const IopContext& ctx, bool& changed) override;
    void onCleanup() override;
    float panelWidth() const override { return 300.0f; }
    bool wantsLivePreview(const IopContext& ctx) const override;

    // Past this many projected regions the live preview is dropped (the
    // per-change boolean would freeze the UI); Confirm still applies it. Set
    // low deliberately - it got slow around ~30 regions on high-end hardware,
    // so weaker machines need the cutoff earlier.
    static constexpr int kPreviewRegionCap = 20;

private:
    int effectiveRegionCount(const IopContext& ctx) const;
    TopoDS_Face m_face;
    std::vector<int> m_sketchIds;   // combo choices, built at begin
    int  m_sketchPick = 0;          // index into m_sketchIds
    std::vector<int> m_regionFilter; // region subset from selection; empty = all
    float m_depth = 1.0f;
    int   m_mode = 0;               // 0=Engrave, 1=Emboss
    bool  m_mirror = false;         // false = as drawn, true = mirrored
    bool  m_faceIsCylinder = false; // the radial-walls option only exists then
    bool  m_radial = true;          // walls along the radius (cylinder faces)
    int   m_cycleMode = 0;          // 0=all, 1=loops only, 2=islands only
};

// ─── Scale Face ──────────────────────────────────────────────────────────────
// Pinch/flare the body toward a scaled copy of a planar END face. Carries
// the 2D gizmo frame the viewport draws and drags (red U / blue V arrows).
class ScaleFaceController : public InteractiveOpController {
protected:
    const char* title() const override { return "Scale Face"; }
    // The gizmo frame used to be public (center/axisU/halfU/dragAxis/…) purely
    // so Application_Viewport could run the hit-test and drag from outside.
    // Both now live here, so the frame is private again.
    bool wantsViewportInput() const override { return true; }
    void onViewportInput(const IopViewport& vp, const IopContext& ctx) override;
    void drawOverlay(const IopOverlay& ov) const override;
    int onBegin(const IopContext& ctx) override;
    std::unique_ptr<Operation> buildOp(const IopContext& ctx) override;
    bool previewOffThread() const override { return true; }
    void panelBody(const IopContext& ctx, bool& changed) override;
    void onCleanup() override;

private:
    // Drag delta (percent) onto one axis; respects the Uniform link.
    void applyHandleDrag(int axis, float dPct, const IopContext& ctx);
    // Scale ceiling, one place. 200% both ways now that growing unions the
    // frustum on instead of intersecting it (ScaleFaceOp::execute).
    float maxPct() const { return 200.0f; }

    TopoDS_Face m_face;
    float m_pctU = 30.0f;
    float m_pctV = 30.0f;
    bool  m_uniform = true;
    float m_len = 10.0f;
    float m_lenMax = 100.0f;
    // No mode member any more: the panel always re-slopes the existing walls
    // and the percentage decides shrink vs grow. ScaleFaceOp still HAS both
    // modes so saved projects that recorded Extend replay exactly as before.

    glm::vec3 m_center{0.0f};
    glm::vec3 m_axisU{1.0f, 0.0f, 0.0f};
    glm::vec3 m_axisV{0.0f, 0.0f, 1.0f};
    float m_halfU = 10.0f;
    float m_halfV = 10.0f;
    int   m_dragAxis = -1;
};

// ─── Resize Cylindrical (Edit Diameter) ──────────────────────────────────────
// Retarget a closed cylindrical face's diameter, or one circular END of it -
// editing a single end turns the cylinder into a cone, which is how funnels
// get made. Resolves its own target from the selection via
// detectCylindricalPick, so nothing has to hand it geometry.
class ResizeCylindricalController : public InteractiveOpController {
protected:
    const char* title() const override { return "Edit Diameter"; }
    int onBegin(const IopContext& ctx) override;
    std::unique_ptr<Operation> buildOp(const IopContext& ctx) override;
    void panelBody(const IopContext& ctx, bool& changed) override;
    void onCleanup() override;
    // A threaded body would re-run the ring boolean against the thread's
    // helicoid faces on every keystroke. Skip the live preview there and let
    // the base apply it once on Confirm; History reflows it beneath the Thread
    // step and the thread re-cuts in the background at the new radius.
    bool wantsLivePreview(const IopContext& ctx) const override;
    // ...but the commit stays INLINE. Deferring it moved the push out from
    // under the thread-reflow hook, which is the shape of the partially
    // re-cut thread Steve hit (a seam where only some turns took the new
    // diameter). The old code pushed synchronously; so does this.
    bool wantsDeferredCommit(const IopContext&) const override { return false; }

private:
    // True while editing BOTH ends (a face pick) - one field drives both.
    bool both() const { return m_pick.editBottom && m_pick.editTop; }
    // Has the user asked for a size different from what was picked? Distinct
    // from previewOk(): an unchanged value builds no op, which is not an error.
    bool changedFromOriginal() const {
        const double b = m_pick.editBottom ? m_newBottomDiameter * 0.5 : m_pick.bottomR;
        const double t = m_pick.editTop    ? m_newTopDiameter    * 0.5 : m_pick.topR;
        return std::abs(b - m_pick.bottomR) > 1e-5 ||
               std::abs(t - m_pick.topR)    > 1e-5;
    }

    CylindricalPick m_pick;
    double m_newBottomDiameter = 0.0;
    double m_newTopDiameter    = 0.0;
    char   m_botBuf[32] = "0.0";
    char   m_topBuf[32] = "0.0";
    bool   m_inputFocus = true;
    bool   m_deferred   = false;   // threaded body: no live preview
};

// ─── Move Face ───────────────────────────────────────────────────────────────
// Slide / tilt+twist / scale a face, with the body re-shaping to follow, plus
// the hole sub-modes (Slide, Tilt, EdgeMove) that reuse the same gizmo.
//
// MIGRATION IN PROGRESS (slice 2 of 3). The controller owns the state now;
// Application still holds a reference to it under its old name and still runs
// the lifecycle. That keeps ~520 existing references compiling while the logic
// moves across, instead of a single unreviewable jump. Slice 3 moves the gizmo
// draw + drag into drawOverlay/onViewportInput and drops the reference.
class MoveFaceController : public InteractiveOpController {
public:
    MoveFaceState& st() { return m_st; }
    const MoveFaceState& st() const { return m_st; }

    // The op-specific entry points (two ways in: a picked face, or a hole
    // recognised from its rim edges). begin() itself stays unused - this
    // controller predates the base's snapshot-preview model and keeps its
    // own lifecycle; the base-virtual overrides below route the GENERIC
    // call sites (Esc/Enter chains, single-flight) into it.
    void beginMoveFace(const IopContext& ctx, FaceXform kind);
    bool beginMoveHoleFromEdges(const IopContext& ctx);
    void updateMoveFace(const IopContext& ctx);
    void commitMoveFace(const IopContext& ctx);
    void cancelMoveFace(const IopContext& ctx);
    void moveFaceSlideSketches(const IopContext& ctx, const glm::vec3& v);

    void update(const IopContext& ctx) override { updateMoveFace(ctx); }
    void commit(const IopContext& ctx) override { commitMoveFace(ctx); }
    void cancel(const IopContext& ctx) override { cancelMoveFace(ctx); }
    void pollPreview(const IopContext& ctx) override;
    bool previewPending() const override;
    // The panel is NOT scaffold-shaped: the banner + value wells anchor to
    // the viewport window, so renderViewport calls renderMoveFacePanel where
    // that window is current. The scaffold hook stays silent.
    void renderPanel(const IopContext&) override {}
    void renderMoveFacePanel(const IopContext& ctx, float uiScale);
    bool wantsViewportInput() const override { return true; }

    // Gesture maths - pure functions of the state, so they moved first.
    bool faceXformNontrivial() const;
    glm::mat3 faceRotTotal() const;
    void bakeFaceRotationDrag();          // fold a released ring drag in
    void configureFaceOp(MoveFaceOp& op) const;
    // True when the current gesture is one the local rebuild can express: the
    // Local box is ticked and this is a tilt (not a twist, slide or scale).
    bool localTweakApplies() const;
    // The gesture as one rigid transform, for FaceTweakOp.
    gp_Trsf faceTweakTrsf() const;
    // Run the local rebuild against the snapshot. Returns false (and leaves the
    // body on its snapshot) when the engine refuses, recording why in the state
    // so the panel can say it.
    bool applyLocalTweak(const IopContext& ctx);

    // The face gizmo (slice 3). Checks its own active flag - this controller
    // isn't in m_iops yet, so Application_Viewport calls it unconditionally.
    void drawGizmos3D(const IopGizmo3D& g) const override;
    // The drag (slice 4): ring/arrow latch on drag start, then slide / ring
    // sweep / twist / scale tracking. Rebuild is deferred to release - only
    // the ghost silhouette (drawOverlay below) moves mid-drag.
    void onViewportInput(const IopViewport& vp, const IopContext& ctx) override;
    // Ghost silhouette: each moving face loop as a yellow outline under the
    // current gesture transform.
    void drawOverlay(const IopOverlay& ov) const override;

protected:
    const char* title() const override { return "Move Face"; }
    int onBegin(const IopContext&) override { return -1; }  // slice 2: not yet
    std::unique_ptr<Operation> buildOp(const IopContext&) override {
        return nullptr;
    }
    void panelBody(const IopContext&, bool&) override {}

private:
    MoveFaceState m_st;

    // Off-thread preview for the general (Translate/Rotate/Scale/Twist)
    // path. Unlike PushPull/Shell this starts async on the FIRST call of a
    // gesture, not after measuring one slow inline frame: the cost here is
    // already known (movefaceop-freeze memory) to reach multiple seconds
    // well before "many holes" fixtures elsewhere in this project, so even
    // one inline hit is worth avoiding. At most ONE worker is ever
    // computing, checked via BOTH AsyncJob::running() (the tracked job)
    // AND AsyncJob::abandonedCount() (a parked job not yet finished -
    // round 4 finding 2: abandon() doesn't stop a thread, so a second
    // launch right after abandoning one would run concurrently with it).
    // m_mfPendingJob is a FULLY PREPARED job frozen at the moment of a real
    // trigger call, waiting for the worker to free up - never a bare flag
    // (round 4 finding 1: re-reading m_st at drain time would pick up
    // mid-drag drift the trigger never committed to).
    // beginMoveFace()/commitMoveFace()/cancelMoveFace() all reset every
    // field here.
    PreviewDispatch<MoveFaceKey> m_mfDispatch;
    AsyncJob<MoveFacePreviewResult> m_mfJob;
    std::unique_ptr<MoveFacePreviewJob> m_mfPendingJob;
    MoveFaceKey m_mfPendingKey;

    // The last off-thread preview that landed and was applied to the live
    // document, plus what it was computed from - offered to the commit op in
    // commitMoveFace(), which re-checks both itself before adopting (see
    // Operation::canAdopt). Cleared in beginMoveFace() and in
    // commitMoveFace() so a landed shape from one gesture can never leak
    // into the next one.
    TopoDS_Shape m_landedShape;
    TopoDS_Shape m_landedBase;
    std::string m_landedPreviewKey;

    MoveFaceKey currentMoveFaceKey() const;
    void launchMoveFacePreviewIfWanted(const IopContext& ctx);
};

} // namespace materializr
