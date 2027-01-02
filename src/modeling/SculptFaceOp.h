#pragma once

#include "../core/Operation.h"
#include "../core/Document.h"
#include "NurbsSculpt.h"
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Vec.hxx>
#include <string>
#include <vector>

class SculptFaceOp : public OperationOf<SculptFaceOp> {
public:
    SculptFaceOp() = default;

    void setBody(int id) { m_bodyId = id; }
    void setFace(const TopoDS_Face& face) { m_face = face; }
    void setGrid(int uCount, int vCount, materializr::sculpt::PerimeterMode mode,
                 const std::vector<gp_Vec>& deltas);

    int bodyId() const { return m_bodyId; }
    int uCount() const { return m_uCount; }
    int vCount() const { return m_vCount; }
    materializr::sculpt::PerimeterMode perimeterMode() const { return m_perimeter; }
    bool lastOpenedShell() const { return m_lastOpenedShell; }
    const std::string& lastMessage() const { return m_lastMessage; }

    bool execute(Document& doc) override;
    bool undo(Document& doc) override;
    std::string name() const override { return "Sculpt Face"; }
    std::string description() const override;
    void renderProperties() override;
    std::string typeId() const override { return "sculpt_face"; }
    OperationDiff captureDiff() const override;
    std::vector<int> plannedBodyIds() const override { return {m_bodyId}; }
    std::string serializeParams() const override;
    bool deserializeParams(const std::string& blob) override;
    bool rehydrateFromReload(const ReloadState& state, Document& doc) override;

private:
    int m_bodyId = -1;
    TopoDS_Face m_face;
    int m_faceIndex = -1;
    int m_uCount = 5;
    int m_vCount = 5;
    materializr::sculpt::PerimeterMode m_perimeter =
        materializr::sculpt::PerimeterMode::FixedEdgeG0;
    std::vector<gp_Vec> m_deltas;
    TopoDS_Shape m_previousShape;
    bool m_lastOpenedShell = false;
    std::string m_lastMessage;
};
