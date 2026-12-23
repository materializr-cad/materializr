#pragma once
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>

namespace materializr {

// The space a thread cut works in, probes included: a solid cylinder around
// the thread's axis. `axis` sits at v = 0; the span is [vLo, vHi] along it.
struct ThreadZone {
    gp_Ax2 axis;
    double radius = 0.0;
    double vLo = 0.0;
    double vHi = 0.0;
};

// Carries a finished thread over to an edited body without cutting it again.
//
// `plain` is the body the thread was cut into, `threaded` what came out, and
// `edited` the plain body after some edit (a fillet added further away). When
// the edit stays clear of `zone`, the threaded faces are still right, so they
// are sewn into `edited` in place of the ones they were cut from.
//
// Returns a null shape whenever that is not certain; the caller then cuts the
// thread as usual. Faces are matched by geometry: booleans and fillets hand
// back new objects even for faces they leave alone.
TopoDS_Shape reuseThread(const TopoDS_Shape& plain, const TopoDS_Shape& threaded,
                         const TopoDS_Shape& edited, const ThreadZone& zone);

} // namespace materializr
