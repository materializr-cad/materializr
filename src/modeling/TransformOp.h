#pragma once
#include "../core/Operation.h"
#include "../core/Document.h"
#include "BodyRecord.h"
#include "FaceLineage.h"
#include <TopoDS_Shape.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

enum class TransformType { Translate, Rotate, Scale };

class TransformOp : public OperationOf<TransformOp> {
public:
    TransformOp();
    ~TransformOp() override = default;

    // Parameters
    void setBodyId(int id);
    void setType(TransformType type);
    void setTranslation(double dx, double dy, double dz);
    void setRotation(double ax, double ay, double az, double angleDeg);
    void setScale(double factor);                       // uniform
    void setScaleXYZ(double sx, double sy, double sz);  // per-axis (non-uniform)
    // Centre for Rotate/Scale (default world origin). Gizmo transforms use the
    // body's bounding-box centre so it rotates/scales in place.
    void setCenter(double cx, double cy, double cz);

    // Sketches to de-link when this body moves on its own (link model): moving a
    // body without its driving sketch breaks the parametric link. Bundled here so
    // one undo reverts both the move and the de-link. The flag itself persists in
    // the sketch block; this only restores it for in-session undo.
    void addDetachSketch(int sketchId) { m_detachSketchIds.push_back(sketchId); }

    // Sketches that move RIGIDLY WITH this body (a unison move: the user selected
    // the body and its driving sketch and moved them together). Applying the same
    // transform to the sketch's plane in this one op keeps it a single, atomic
    // undo/redo step - the sketch always follows the body.
    void addFollowSketch(int sketchId) { m_followSketchIds.push_back(sketchId); }
    // The sketches that rode along, on the planes they had before this step (as the file has them).
    const std::vector<std::pair<int, gp_Pln>>& sketchPlanesInFile() const { return m_filePlanes; }
    const std::vector<int>& detachedSketches() const { return m_detachSketchIds; }
    // For a step from a file that does not have them (SketchesAtStep works them out).
    void setRiddenSketches(const std::vector<std::pair<int, gp_Pln>>& before) {
        m_followSketchIds.clear();
        for (const auto& ride : before) m_followSketchIds.push_back(ride.first);
        m_previousSketchPlanes = m_filePlanes = before;
    }
    // A move or a turn, not a scale.
    bool rigidMotion(gp_Trsf& out) const;
    // This move takes the sketch along; `out` is what it does to it.
    bool carriesSketch(int sketchId, gp_Trsf& out) const {
        return std::find(m_followSketchIds.begin(), m_followSketchIds.end(), sketchId) !=
                   m_followSketchIds.end() && rigidMotion(out);
    }

    // Getters
    int getBodyId() const { return m_bodyId; }
    TransformType getType() const { return m_type; }

    // Operation interface
    bool execute(Document& doc) override;
    bool undo(Document& doc) override;
    std::string name() const override { return "Transform"; }
    std::string description() const override;
    void renderProperties() override;
    std::string typeId() const override { return "transform"; }
    OperationDiff captureDiff() const override;
    // A transform references its body by id and is a pure gp_Trsf, so it reloads
    // as a real, editable op that re-applies to the LIVE body - otherwise a
    // baked transform re-slams its stale result over any edit made to an
    // upstream step (e.g. a fillet on the same body). New files serialise the
    // typed params; legacy files (no blob) reconstruct the rigid transform from
    // the step's before/after snapshots via rigidTrsfBetween().
    std::string serializeParams() const override;
    bool deserializeParams(const std::string& blob) override;
    bool rehydrateFromReload(const ReloadState& state, Document& doc) override;
    bool savesSettingsOfLastRun() const override { return true; }
    void snapshotEditState() override;
    void restoreEditState() override;
    // Recover the rigid (translate/rotate) transform mapping `before` onto
    // `after` (congruent shapes). Returns false if not recoverable (degenerate
    // vertices, or a non-rigid change such as scale).
    static bool rigidTrsfBetween(const TopoDS_Shape& before,
                                 const TopoDS_Shape& after, gp_Trsf& out);

private:
    bool m_useRawTrsf = false;  // reloaded legacy step: apply m_rawTrsf directly
    gp_Trsf m_rawTrsf;
    int m_bodyId = -1;
    TransformType m_type = TransformType::Translate;
    double m_dx = 0, m_dy = 0, m_dz = 0;
    double m_ax = 0, m_ay = 1, m_az = 0, m_angle = 0;
    double m_scale = 1.0;
    double m_sx = 1.0, m_sy = 1.0, m_sz = 1.0; // per-axis scale
    bool m_nonUniform = false;
    double m_cx = 0, m_cy = 0, m_cz = 0;       // centre for rotate/scale
    // For undo: what the LAST run did, so undo()/captureDiff() never read
    // the settings the History panel has rewritten (see BodyRecord.h).
    BodyRecord m_record;
    // Sketches anchored to this body (sourceBodyId == m_bodyId) get the same
    // transform applied to their plane so the sketch follows the host face
    // when the body moves. Cached previous planes for undo restoration.
    std::vector<std::pair<int, gp_Pln>> m_previousSketchPlanes;
    // Link model: sketches de-linked by this body-only move, with their prior
    // detached state captured on first execute for undo.
    std::vector<int> m_detachSketchIds;
    std::vector<std::pair<int, bool>> m_detachBefore;
    bool m_haveDetachBefore = false;
    // Sketches that ride along rigidly with the body (unison move).
    std::vector<int> m_followSketchIds;
    // From the file: taken over by rehydrateFromReload when the step is on.
    std::vector<std::pair<int, gp_Pln>> m_filePlanes;
    std::vector<std::pair<int, bool>> m_fileDetachBefore;

    // Transactional edit-state rollback (see Operation::snapshotEditState):
    // the record and everything undo() restores alongside it.
    struct EditSnap {
        BodyRecord record;
        std::vector<std::pair<int, gp_Pln>> previousSketchPlanes;
        std::vector<std::pair<int, bool>> detachBefore;
        bool haveDetachBefore = false;
        bool valid = false;
    };
    EditSnap m_editSnap;
};
