#pragma once
#include "../core/Operation.h"
#include "../core/Document.h"
#include "BodyRecord.h"
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Dir.hxx>
#include <string>
namespace materializr { class Sketch; }

enum class RevolveMode { NewBody, Union, Subtract, Intersect };

class RevolveOp : public OperationOf<RevolveOp> {
public:
    RevolveOp();
    ~RevolveOp() override = default;

    // Parameters
    void setProfile(const TopoDS_Shape& profile);
    void setAxis(const gp_Ax1& axis);
    void setAngle(double degrees); // 0-360
    void setMode(RevolveMode mode);
    void setTargetBody(int bodyId);
    // Remember the source sketch so the profile can be re-derived on project
    // reload and by the cascade-on-sketch-edit. -1 = not from a sketch.
    void setSketchSource(int sketchId) { m_sketchId = sketchId; }
    int getSketchId() const { return m_sketchId; }

    // Re-derive m_profile from the source sketch's first closed region -
    // exactly what the Revolve popup used at creation time. Returns false if
    // there's no source sketch, it's gone, or it has no closed region.
    bool rebuildProfileFromSketch(Document& doc);
    // The profile a sketch lathes as: every SOLID region (a ring's hole stays a
    // hole; a contour drawn inside that hole is solid again), as one face or a
    // compound of faces. Null when the sketch has no closed region. Shared by
    // the Lathe popup and the reload re-derivation so both pick the same set.
    static TopoDS_Shape profileFromSketch(const materializr::Sketch& sk);

    // Getters
    double getAngle() const { return m_angle; }
    RevolveMode getMode() const { return m_mode; }
    int getTargetBody() const { return m_targetBodyId; }

    // Operation interface
    bool execute(Document& doc) override;
    bool undo(Document& doc) override;
    std::string name() const override { return "Lathe"; }
    std::string description() const override;
    void renderProperties() override;
    // typeId stays "revolve" so existing project files still load.
    std::string typeId() const override { return "revolve"; }
    OperationDiff captureDiff() const override;
    std::string serializeParams() const override;
    bool deserializeParams(const std::string& blob) override;
    bool rehydrateFromReload(const ReloadState& state, Document& doc) override;
    bool savesSettingsOfLastRun() const override { return true; }
    void snapshotEditState() override;
    void restoreEditState() override;

private:
    TopoDS_Shape m_profile;
    int m_sketchId = -1; // source sketch for profile re-derivation
    // The plane the sketch lay on when the axis was where it is now. A sketch that is moved
    // (by itself, or with the body it drives) takes the axis along: without it the profile
    // went away from an axis that stayed, and moving a lathe part made it larger.
    gp_Pln m_frame;
    bool m_haveFrame = false;
    void carryAxis(const gp_Pln& sketchPlane);
    gp_Ax1 m_axis = gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0));
    double m_angle = 360.0;
    RevolveMode m_mode = RevolveMode::NewBody;
    int m_targetBodyId = -1;

    // For undo: what the LAST run did, so undo()/captureDiff() never read
    // the settings the History panel has rewritten (see BodyRecord.h). The
    // id to reuse on redo stays outside the record; undo leaves it set so a
    // redo's addOrPutBody reuses it.
    int m_createdBodyId = -1;
    BodyRecord m_record;
    // The last boolean needed the fuzzy retry: try fuzzy first next time (see
    // robustBoolean in RevolveOp.cpp). Not serialized - relearned on reload.
    bool m_preferFuzzy = false;

    // Transactional edit-state rollback (see Operation::snapshotEditState):
    // execute() overwrites the record and the id; both go back here when a
    // replay is rolled back.
    struct EditSnap {
        BodyRecord record;
        int createdBodyId = -1;
        bool valid = false;
    };
    EditSnap m_editSnap;

    // Axis direction components for UI editing
    double m_axisDirX = 0.0;
    double m_axisDirY = 1.0;
    double m_axisDirZ = 0.0;
    double m_axisOriginX = 0.0;
    double m_axisOriginY = 0.0;
    double m_axisOriginZ = 0.0;
};
