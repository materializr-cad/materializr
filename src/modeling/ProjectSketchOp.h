#pragma once
#include <glm/glm.hpp>
#include "../core/Operation.h"
#include "../core/Document.h"
#include "TopoName.h"
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax3.hxx>
#include <memory>
#include <string>
#include <vector>

// Project a sketch onto a body face along the sketch-plane normal, then
// ENGRAVE (cut in) or EMBOSS (raise out) the projected regions to a depth -
// the "wrap a logo onto a cylinder" operation. Each region's wires are
// projected onto the target face (BRepProj_Projection), rebuilt as a face on
// that surface, and swept along the projection direction into a stamp tool
// whose cap follows the curvature exactly. Depth is measured along the
// projection direction (a stamp pressed straight in), not along the local
// surface normal.
// The smallest depth Projection takes (#251), shared by the panel and execute().
// It is a float because the panel's depth is: 0.01f widened to double is
// 0.0099999998, so execute() compares against this same float, not a 0.01 double.
constexpr float kMinProjectDepthMm = 0.01f;

namespace materializr { class Sketch; }

class ProjectSketchOp : public OperationOf<ProjectSketchOp> {
public:
    enum class Mode { Engrave = 0, Emboss = 1 };

    ProjectSketchOp();

    void setBody(int id);
    void setTargetFace(const TopoDS_Face& f);
    void setSketchId(int id);
    void setRegionFilter(std::vector<int> indices); // empty = all regions
    // Same, with each region's representative point (parallel to `indices`), so
    // the filter keeps selecting the same regions when region numbering changes
    // (see Sketch::regionAtAnchor). Without points only the indices are used.
    void setRegionFilter(std::vector<int> indices, std::vector<glm::vec2> anchors);
    void setDepth(double d);
    void setMode(Mode m);
    // Flip the projected shape left-to-right about its own centre line (as seen
    // looking along the sketch normal). Off = project as drawn.
    void setMirror(bool m) { m_mirror = m; }
    bool getMirror() const { return m_mirror; }
    // On a CYLINDER face: cut/raise with walls that run along the radius (the mark
    // keeps square edges however far round the wall it sits) rather than straight
    // along the sketch's normal. Ignored on other faces. Off = the original stamp,
    // which is what files saved before this option hold.
    void setRadial(bool r) { m_radial = r; }
    bool getRadial() const { return m_radial; }

    int    getBodyId() const { return m_bodyId; }
    int    getSketchId() const { return m_sketchId; }
    double getDepth()  const { return m_depth; }
    Mode   getMode()   const { return m_mode; }

    bool execute(Document& doc) override;
    bool undo(Document& doc) override;
    std::string name() const override { return "Projection"; }
    std::string description() const override;
    void renderProperties() override;
    std::string typeId() const override { return "project_sketch"; }
    OperationDiff captureDiff() const override;
    std::vector<int> plannedBodyIds() const override { return {m_bodyId}; }
    std::string serializeParams() const override;
    bool deserializeParams(const std::string& blob) override;
    bool rehydrateFromReload(const ReloadState& state, Document& doc) override;

    // The sketch changed: take it over for the next run, as an extrude rebuilds its outline.
    bool rebuildFromSketch(Document& doc);

private:
    int m_bodyId = -1;
    int m_sketchId = -1;
    TopoDS_Face m_targetFace;       // live face ref (fresh ops)
    std::vector<int> m_faceIndices; // SubShapeIndex ordinals (reloaded ops)
    // Topological name for the target face (see MoveFaceOp): minted on the
    // first execute, resolved when the handle goes stale because an upstream
    // edit rebuilt/moved the face - a stale handle stamps at the OLD plane.
    materializr::topo::Ref m_targetRef;
    TopoDS_Shape m_targetOf;   // the body the target is a face of, once run
    gp_Ax3 m_targetSeenFrom;   // where the sketch lay then
    bool m_haveSeenFrom = false;
    void sawTarget(const materializr::Sketch& sketch);
    std::vector<int> m_regionFilter; // region indices; empty = all
    std::vector<glm::vec2> m_regionAnchors; // parallel to m_regionFilter, or empty (legacy)
    double m_depth = 1.0;
    Mode m_mode = Mode::Engrave;
    bool m_mirror = false;
    bool m_radial = false;
    TopoDS_Shape m_previousShape;   // for undo
    // The sketch as the last run read it, as an extrude keeps its outline.
    std::shared_ptr<materializr::Sketch> m_builtFrom;
    // After a reopen that is only a guess: the sketch of now. It can have been changed since,
    // even cleared and used for another engraving. The body from before and after the step
    // tells which drawing it was; asked when it first matters, see settleDrawing().
    struct AsSaved {
        TopoDS_Shape before, after;
        double depth = 0.0;
        Mode mode = Mode::Engrave;
        bool mirror = false, radial = false;
    };
    AsSaved m_asSaved;
    void settleDrawing(const materializr::Sketch& asAtThisStep);
};
