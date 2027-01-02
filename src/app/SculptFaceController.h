#pragma once

#include "InteractiveOpController.h"
#include "../modeling/NurbsSculpt.h"
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <vector>

namespace materializr {

// Interactive NURBS control-point face sculpting ("Sculpt" / "Sculpt Face"):
// builds a variable-density U x V control grid over a picked face, draws the
// control cage in the viewport, attaches a Move gizmo oriented to the face's
// average local frame (U, V, normal) to selected points, supports Shift+click
// multi-select, soft falloff, G0/G1 perimeter lock or neighbor-following
// unlocked perimeter, and an optional Zebra-stripe reflection check.
class SculptFaceController : public InteractiveOpController {
public:
    bool wantsViewportInput() const override { return true; }
    void onViewportInput(const IopViewport& vp, const IopContext& ctx) override;
    void drawOverlay(const IopOverlay& ov) const override;
    void drawGizmos3D(const IopGizmo3D& g) const override;

    bool zebraEnabled() const { return active() && m_zebra; }

protected:
    const char* title() const override { return "Sculpt Face"; }
    float panelWidth() const override { return 275.0f; }
    int onBegin(const IopContext& ctx) override;
    std::unique_ptr<Operation> buildOp(const IopContext& ctx) override;
    void panelBody(const IopContext& ctx, bool& changed) override;
    void onCleanup() override;

private:
    glm::vec3 gizmoOrigin() const;
    void selectDefaultPoint();
    void pruneLockedSelection();

    TopoDS_Shape m_origBody;
    TopoDS_Face m_face;
    bool m_origWasSolid = false;

    sculpt::GridState m_grid;
    int m_uCount = 5;
    int m_vCount = 5;
    sculpt::PerimeterMode m_perimeter = sculpt::PerimeterMode::FixedEdgeG0;
    float m_softFalloffPct = 0.0f;   // 0..100% -> [0..0.85] UV radius
    bool m_zebra = false;

    std::vector<int> m_selected;
    int m_hoverIdx = -1;
    int m_hoverAxis = -1;
    int m_dragAxis = -1;
    float m_dragAccum = 0.0f;
    float m_rawDragAccum = 0.0f;
    bool m_orientChecked = false;
};

} // namespace materializr
