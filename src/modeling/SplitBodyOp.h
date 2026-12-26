#pragma once
#include "../core/Operation.h"
#include "../core/Document.h"
#include <TopoDS_Shape.hxx>
#include <gp_Pln.hxx>
#include <string>

class SplitBodyOp : public OperationOf<SplitBodyOp> {
public:
    SplitBodyOp();
    ~SplitBodyOp() override = default;

    // Parameters
    void setBody(int id);
    void setSplitPlane(const gp_Pln& plane);

    // Getters
    int getBodyId() const { return m_bodyId; }
    int getSecondBodyId() const { return m_secondBodyId; }

    // Operation interface
    bool execute(Document& doc) override;
    bool undo(Document& doc) override;
    std::string name() const override { return "Split Body"; }
    std::string description() const override;
    void renderProperties() override;
    std::string typeId() const override { return "split_body"; }
    // Reload support (full history replay): every step must come back as a
    // real editable op, never a frozen ReplayOp.
    std::string serializeParams() const override;
    bool deserializeParams(const std::string& blob) override;
    bool rehydrateFromReload(const ReloadState& state, Document& doc) override;
    OperationDiff captureDiff() const override;
    std::vector<int> plannedBodyIds() const override { return {m_bodyId}; }
    void snapshotEditState() override;
    void restoreEditState() override;

private:
    int m_bodyId = -1;
    gp_Pln m_splitPlane;
    TopoDS_Shape m_previousShape;
    int m_secondBodyId = -1;   // kept across undo, so the same body comes back
    // The side of the plane that m_bodyId keeps: 1 is along the normal, -1
    // against it, 0 is not known yet (before the first run).
    int m_keptSide = 0;

    // Transactional edit-state rollback (see Operation::snapshotEditState, #257).
    struct EditSnap {
        TopoDS_Shape previousShape;
        int secondBodyId = -1;
        bool valid = false;
    };
    EditSnap m_editSnap;
};
