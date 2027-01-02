#pragma once

#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <Geom_BSplineSurface.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace materializr {
namespace sculpt {

enum class PerimeterMode : int {
    FixedEdgeG0  = 0,  // outer 1 ring locked (watertight, sharp crease allowed)
    SmoothEdgeG1 = 1,  // outer 2 rings locked (watertight, tangent blend)
    Unlocked     = 2   // perimeter moves freely (pulls adjacent faces on solids)
};

// State of a NURBS control-point grid over one picked face.
struct GridState {
    int uCount = 5;    // [2..50]
    int vCount = 5;    // [2..50]
    PerimeterMode perimeter = PerimeterMode::FixedEdgeG0;

    // UV bounds of the original face.
    double uMin = 0.0, uMax = 1.0;
    double vMin = 0.0, vMax = 1.0;

    // Greville parameters in [0, 1] for each U and V pole.
    std::vector<double> grevilleU;
    std::vector<double> grevilleV;

    // Base resting positions S_orig(g_i, g_j) in row-major index = i * vCount + j.
    std::vector<gp_Pnt> basePoints;
    // Current 3D displacements applied to each pole (same indexing).
    std::vector<gp_Vec> deltas;
    // Locked flags per pole (1 = locked, 0 = movable).
    std::vector<uint8_t> locked;

    // Face's average local frame (columns: X = avg U, Y = V, Z = avg outward normal).
    glm::mat3 localFrame{1.0f};
    bool isTrimmed = false;

    int index(int i, int j) const { return i * vCount + j; }
    int count() const { return uCount * vCount; }
    gp_Pnt currentPoint(int idx) const {
        return basePoints[idx].Translated(deltas[idx]);
    }
    bool isLocked(int idx) const {
        return idx < 0 || idx >= static_cast<int>(locked.size()) || locked[idx] != 0;
    }
    bool hasAnyDelta() const;
};

struct ApplyResult {
    TopoDS_Shape shape;
    bool ok = false;
    bool openedShell = false;   // true if a solid became an open shell
    std::string message;
};

// Initialize a variable-density control grid directly onto `face` (works on
// flat, cylindrical, and curved BSpline/Loft faces alike).
bool initGrid(const TopoDS_Shape& body, const TopoDS_Face& face,
              int uCount, int vCount, PerimeterMode mode, GridState& out);

// Recompute which poles are locked after changing PerimeterMode (and clamp
// any locked poles' deltas back to zero).
void updateLockMask(const TopoDS_Shape& body, const TopoDS_Face& face,
                    GridState& state);

// Change U/V grid density while preserving the current sculpted shape.
bool resampleGrid(const TopoDS_Shape& body, const TopoDS_Face& face,
                  int newUCount, int newVCount, GridState& state);

// Apply a 3D world-space drag delta to `selectedIndices`, optionally blending
// smoothly onto nearby unlocked poles within `softFalloff` (normalized UV
// radius in [0, 1]; 0 = selected poles only). Locked poles never move.
void applyDragDelta(GridState& state, const std::vector<int>& selectedIndices,
                    const gp_Vec& delta, float softFalloff);

// Build the edited shape (single face, shell, or watertight solid with
// neighbor deformation when perimeter is Unlocked).
ApplyResult applySculpt(const TopoDS_Shape& body, const TopoDS_Face& face,
                        const GridState& state);

// Compute the face's average local orthonormal frame:
// col 0 = avg U tangent, col 1 = V tangent, col 2 = avg outward normal.
glm::mat3 computeFaceFrame(const TopoDS_Face& face);

// Build the B-spline displacement surface over [uMin, uMax] x [vMin, vMax].
Handle(Geom_BSplineSurface) buildDeltaSurface(const GridState& state);

} // namespace sculpt
} // namespace materializr
