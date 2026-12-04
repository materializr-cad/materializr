#pragma once
// Shape clean-up applied just before a body is written to STEP (issue #227).
//
// A Sweep round a bend leaves a SURFACE OF REVOLUTION face at the elbow. OCCT's STEP
// writer emits it faithfully, but reading the file back recomputes the face's trim
// from the edges and picks the wrong angular window on the periodic surface: a 90
// degree elbow came back as 270 degrees, so the elbow's volume was lost and the
// reporter's CAD showed part of the body missing. The STL export was unaffected
// because it tessellates the original.
//
// Those faces are converted to B-spline surfaces, which carry no periodic window to
// get wrong and round-trip exactly (same area and volume). Only bodies that actually
// hold such a face are touched, so cylinders, cones, spheres, planes and the rest
// are written as the analytic surfaces they are.
#include <BRepAdaptor_Surface.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <ShapeCustom.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shape.hxx>

namespace materializr {

inline bool hasRevolutionFace(const TopoDS_Shape& s) {
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
        BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
        if (a.GetType() == GeomAbs_SurfaceOfRevolution) return true;
    }
    return false;
}

inline TopoDS_Shape stepSafeShape(const TopoDS_Shape& s) {
    if (s.IsNull() || !hasRevolutionFace(s)) return s;
    try {
        TopoDS_Shape c = ShapeCustom::ConvertToBSpline(s, /*extrusion=*/false,
                                                       /*revolution=*/true,
                                                       /*offset=*/false, /*plane=*/false);
        if (!c.IsNull()) return c;
    } catch (const Standard_Failure&) {}
    return s;
}

} // namespace materializr
