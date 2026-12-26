#pragma once
#include "../core/Operation.h"
#include "../core/Document.h"
#include "BodyRecord.h"
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <string>

enum class MirrorPlane { XY, XZ, YZ, Custom };

class MirrorOp : public OperationOf<MirrorOp> {
public:
    MirrorOp();
    ~MirrorOp() override = default;

    // Parameters
    void setBody(int id);
    void setPlane(MirrorPlane p);
    void setCustomPlane(const gp_Ax2& ax);
    void setKeepOriginal(bool keep);

    // Getters
    int getBodyId() const { return m_bodyId; }
    MirrorPlane getPlane() const { return m_plane; }
    bool getKeepOriginal() const { return m_keepOriginal; }
    int getMirroredBodyId() const { return m_mirroredBodyId; }
    // Read from an older file that neither names the plane nor lets it be found.
    bool planeIsAGuess() const { return m_planeIsAGuess; }

    // Operation interface
    bool execute(Document& doc) override;
    bool undo(Document& doc) override;
    std::string name() const override { return "Mirror"; }
    std::string description() const override;
    void renderProperties() override;
    std::string typeId() const override { return "mirror"; }
    // Reload support (full history replay): every step must come back as a
    // real editable op, never a frozen ReplayOp.
    std::string serializeParams() const override;
    bool deserializeParams(const std::string& blob) override;
    bool rehydrateFromReload(const ReloadState& state, Document& doc) override;
    bool savesSettingsOfLastRun() const override { return true; }
    OperationDiff captureDiff() const override;
    void snapshotEditState() override;
    void restoreEditState() override;

private:
    gp_Ax2 getMirrorAxis() const;
    void findPlaneOfOldFile(const ReloadState& state);

    int m_bodyId = -1;
    MirrorPlane m_plane = MirrorPlane::YZ;
    bool m_planeUnknown = false;   // read from a file that does not name the plane
    bool m_planeIsAGuess = false;
    gp_Ax2 m_customPlane;
    bool m_keepOriginal = true;
    // For undo: what the LAST run did, so undo()/captureDiff() never read
    // the settings the History panel has rewritten (see BodyRecord.h). The
    // id to reuse on redo stays outside the record; undo leaves it set so a
    // redo's addOrPutBody reuses it.
    int m_mirroredBodyId = -1;
    BodyRecord m_record;

    // Transactional edit-state rollback (see Operation::snapshotEditState):
    // execute() overwrites the record and the id; both go back here when a
    // replay is rolled back.
    struct EditSnap {
        BodyRecord record;
        int mirroredBodyId = -1;
        bool valid = false;
    };
    EditSnap m_editSnap;
};
