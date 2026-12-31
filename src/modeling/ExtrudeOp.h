#pragma once
#include <functional>
#include "../core/Operation.h"
#include "../core/Document.h"
#include "BodyRecord.h"
#include "GenerationLedger.h"
#include "FaceLineage.h"
#include "SketchScope.h"
#include <TopoDS_Shape.hxx>
#include <gp_Ax3.hxx>
#include <string>

enum class ExtrudeMode { NewBody, Union, Subtract, Intersect };
enum class ExtrudeDirection { Normal, Symmetric, Custom };

class ExtrudeOp : public OperationOf<ExtrudeOp> {
public:
    ExtrudeOp();
    ~ExtrudeOp() override = default;

    // Parameters
    void setProfile(const TopoDS_Shape& wire); // closed wire/face to extrude
    void setDistance(double distance);
    void setDirection(ExtrudeDirection dir);
    void setMode(ExtrudeMode mode);
    void setTargetBody(int bodyId); // for boolean modes
    void setDraftAngle(double degrees);
    // Remember the source sketch so we can rebuild the profile if the sketch
    // is later edited (constraint value change → cascade). -1 means "not from
    // a sketch" (e.g., a face-driven extrude) - those won't cascade.
    void setSketchSource(int sketchId) { m_sketchId = sketchId; }
    // Whole sketch or specific contours (SketchScope.h). Decides which contours
    // drawn after this extrude it takes on when the sketch is edited.
    void setSketchScope(SketchScope s) { m_scope = s; }
    SketchScope getSketchScope() const { return m_scope; }

    // Extrude-mode switch applied on the next execute() so History::editStep
    // undoes the previous run in its old mode first (NiCAD e5d952d).
    void requestModeChange(ExtrudeMode mode, int targetBody) {
        m_pendingMode = static_cast<int>(mode);
        m_pendingTarget = targetBody;
    }

    // Getters
    double getDistance() const { return m_distance; }
    ExtrudeDirection getDirection() const { return m_direction; }
    ExtrudeMode getMode() const { return m_mode; }
    int getTargetBody() const { return m_targetBodyId; }
    double getDraftAngle() const { return m_draftAngle; }
    int getSketchId() const { return m_sketchId; }

    // Re-derive m_profile from the current state of the source sketch, then
    // return true so the caller can re-execute() against the new wires.
    // Returns false if there's no source sketch, the sketch is gone, or the
    // current sketch has no closed profile to build a face from.
    // `adoptNewRegions`: also extrude contours drawn in the sketch since this
    // extrude was made (see m_knownPts). Only the sketch-edit cascade asks, and
    // only for the sketch's latest feature; a reload never does.
    //
    // A Contours-scoped extrude adopts only contours that are COPIES of the ones
    // it used, and may do so whichever feature of the sketch it is; `isLatest`
    // (the sketch's most recent feature) is what lets a Whole-scoped one take
    // everything. `adoptNewRegions` is the master switch either way.
    bool rebuildProfileFromSketch(Document& doc, bool adoptNewRegions = false,
                                  bool isLatest = true);

    // Operation interface
    bool execute(Document& doc) override;
    bool undo(Document& doc) override;
    std::string name() const override { return "Extrude"; }
    std::string description() const override;
    void renderProperties() override;
    std::string typeId() const override { return "extrude"; }
    OperationDiff captureDiff() const override;
    std::vector<int> plannedBodyIds() const override {
        if (m_mode != ExtrudeMode::NewBody && m_targetBodyId >= 0)
            return {m_targetBodyId};
        return {};
    }
    std::string serializeParams() const override;
    // The project file may additionally carry the outline of the last
    // successful execute as the fp/fpf records, so a reload skips the
    // recovery boolean entirely; live steps keep reading serializeParams().
    std::string serializeForSave() const override;
    bool deserializeParams(const std::string& blob) override;
    bool rehydrateFromReload(const ReloadState& state, Document& doc) override;
    bool savesSettingsOfLastRun() const override { return true; }
    void snapshotEditState() override;
    void restoreEditState() override;

    // The body this op minted (NewBody mode), or -1. Survives undo so a redo
    // - and the interactive preview's undo/re-execute cycle - reuses the same
    // id instead of minting a new one every frame.
    int createdBodyId() const { return m_createdBodyId; }

protected:
    // The commit's progress reporter as a sink for the boolean's time box, or
    // empty when none is set (headless, preview worker, history replay).
    std::function<bool(float, const char*)> progressSink() {
        if (!m_progress) return {};
        return [this](float f, const char* l) { return reportProgress(f, l); };
    }

    TopoDS_Shape m_profile;
    // The sketch plane frame the present m_profile lies on. Set together
    // with m_profile wherever the profile is built from the sketch.
    gp_Ax3 m_profileFrame;
    bool m_hasProfileFrame = false;
    // m_profile came through setProfile and no rebuild has replaced it since.
    // m_pickRebuilt is then the same area as a rebuild makes it, once a join or a
    // cut has asked for it. m_profile itself stays the pick: a step changed back
    // to New Body must sweep that. Neither is saved.
    bool m_profileIsPicked = false;
    TopoDS_Shape m_pickRebuilt;
    // What this run sweeps: m_profile, or m_pickRebuilt for a join or a cut.
    TopoDS_Shape profileToSweep(Document& doc);
    double m_distance = 10.0;
    ExtrudeDirection m_direction = ExtrudeDirection::Normal;
    ExtrudeMode m_mode = ExtrudeMode::NewBody;
    int m_targetBodyId = -1;
    double m_draftAngle = 0.0;
    int m_pendingMode = -1;
    int m_pendingTarget = -1;
    int m_savedCreatedId = -1;

    // For undo: what the LAST run did, so undo()/captureDiff() never read
    // the settings the History panel has rewritten (see BodyRecord.h). The
    // id to reuse on redo stays outside the record; undo leaves it set so a
    // redo's addOrPutBody reuses it.
    int m_createdBodyId = -1;
    BodyRecord m_record;
    // Face lineage through the boolean modes: the target's ancestry must
    // survive an extrude-cut/union or every downstream lineage consumer
    // (chamfer/fillet edge pairs) goes blind past this step. Ledger feeds
    // the gen naming scheme; the record's faceIds is restored by undo
    // (partial replay never re-runs the upstream minters); m_mintedIds keeps
    // the completion ids STABLE across re-executes.
    materializr::topo::GenerationLedger m_boolLedger;
    std::vector<int> m_mintedIds;
    // Optional: id of the sketch this extrude was built from. Used by the
    // cascade-on-sketch-edit path to re-derive m_profile and re-execute.
    int m_sketchId = -1;
    // WHICH regions of that sketch this extrude used (#53): one point INSIDE
    // each picked region, in sketch-2D. rebuildProfileFromSketch selects only
    // regions containing these - without them it takes EVERY region of the
    // sketch's current state, which breaks replay for the normal
    // draw/extrude/draw-more-in-the-same-sketch workflow (four extrudes all
    // re-deriving the same final compound). Captured at execute; persisted
    // (regions=); derived from the saved body's footprint for old files.
    std::vector<std::pair<double,double>> m_regionPts;
    // Points inside EVERY drawn region of the sketch when this extrude was made
    // (Sketch::drawnRegionSamples) - the used ones and the ones left out. A
    // region of the current sketch holding none of them was drawn afterwards.
    // Persisted (known=); absent in older files, which then never adopt.
    std::vector<std::pair<double,double>> m_knownPts;
    SketchScope m_scope = SketchScope::Whole;
    // Contours scope only: the Sketch::faceRootSignature of each contour this
    // extrude used, taken when it was made. A contour drawn later is adopted when
    // its signature equals one of these (it is a copy of a used one). Persisted.
    std::vector<std::vector<int>> m_usedSigs;
    // Transient: the sketch elements around each contour this extrude uses
    // (Sketch::faceElements), as of the last time every recorded point was inside one.
    // Finds a contour again that was moved off its points. Empty when two contours of
    // the sketch have the same elements around them.
    std::vector<std::vector<int>> m_outlineElements;
    // The same for every contour that held one of m_knownPts, used or not. One that was
    // moved off its point is not one drawn since.
    std::vector<std::vector<int>> m_knownElements;
    void rememberElements(const materializr::Sketch& sketch,
                          const std::vector<TopoDS_Face>& all,
                          const std::vector<TopoDS_Face>& used);
    // The faces of `all` that have those elements around them, or lie where the saved
    // outline does. Empty unless there is exactly one for each.
    std::vector<TopoDS_Face> findMovedOutline(const materializr::Sketch& sketch,
                                              const std::vector<TopoDS_Face>& all,
                                              const TopoDS_Shape& saved) const;
    // When recorded points lie outside all contours: finds the contours again and takes
    // the points (and the saved outline) along. False when there is nothing to do or the
    // contours are gone.
    bool followMovedContours(const materializr::Sketch& sketch, const TopoDS_Shape& drawn);
    // Transient (rebuilt on every load): the saved body's footprint faces,
    // translated onto the sketch plane. Used as the profile when the
    // recorded regions no longer exist in the sketch's current state (the
    // user later deleted/moved that geometry) - historically correct, and
    // never the catastrophic every-region fallback (#53).
    TopoDS_Shape m_recoveredProfile;
    // The sketch plane's frame the saved footprint was laid on (it is translated onto the
    // plane at recovery). A sketch that is later MOVED carries its extrude with it, but
    // this profile is geometry, not sketch regions, so it stayed where it was and the
    // body did not follow - everything built on it then failed and was switched off
    // after Move Sketch on a reopened project (#185). The footprint is carried by the
    // sketch's motion since this frame. Saved (fpf=) so the next load still knows.
    gp_Ax3 m_recoveredFrame;
    bool m_hasRecoveredFrame = false;
    TopoDS_Shape recoveredOnSketch(const gp_Pln& now) const;
    // The boolean-mode footprint recovery has run (or a save recorded its
    // outcome), so a reload must not pay for the cut again.
    bool m_recoveryTried = false;
    // The last rebuildProfileFromSketch found regions that cover the same area
    // in the same place as their recovered outline.
    bool m_matchedOutline = false;
    // That was so when the step was loaded: sketch and body agreed, so a later
    // difference is an edit to follow. Not saved; every load decides again.
    bool m_sketchAgreedOnLoad = false;

    // Outline of the last SUCCESSFUL execute: the profile that was swept and
    // the sketch plane frame it lies on. Written by every save (fp/fpf)
    // so a reload skips the recovery boolean outright. Cleared by a NewBody
    // success or by a boolean success whose profile is not storable; left
    // untouched when an execute fails.
    struct ExecutedOutline { TopoDS_Shape shape; gp_Ax3 frame; };
    ExecutedOutline m_executed;

    // True when `profile`, on m_profileFrame, can stand as the saved outline: a
    // sketch-sourced profile on a known frame, with region points, whose
    // every face is planar and agrees with the frame plane.
    bool profileStorable(const TopoDS_Shape& profile) const;

    // Transactional edit-state rollback (see Operation::snapshotEditState):
    // a doomed replay's execute() may have overwritten the outline record.
    struct EditSnap {
        ExecutedOutline executed;
        BodyRecord record;
        int createdBodyId = -1;
        int savedCreatedId = -1;
        ExtrudeMode mode = ExtrudeMode::NewBody;
        int targetBodyId = -1;
        std::vector<int> mintedIds;
        bool valid = false;
    };
    EditSnap m_editSnap;

    // serializeParams()/serializeForSave() share this; fromExecuted picks the
    // fp/fpf source (the last successful outline vs. the recovered footprint).
    std::string serializeStepText(bool fromExecuted) const;
};
