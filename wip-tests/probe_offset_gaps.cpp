// #186 example 3: offset of curvy splines leaves gaps that move with the distance.
// MZR_PROJ=1.8.0b6_b859_offset_2.mzr
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include "modeling/SketchOffset.h"
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
using namespace materializr;
TEST(ProbeOffsetGaps, Run) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    auto sk = doc.getSketch(doc.getAllSketchIds().front());
    std::printf("splines=%zu\n", sk->getSplines().size());
    std::set<int> covered;
    for (const auto& sp : sk->getSplines()) {
        if (covered.count(sp.id)) continue;
        const auto poly = sk->sampleSpline2D(sp, 6);
        OffsetChain ch = walkOffsetChain(*sk, poly[poly.size() / 2], 0.5f);
        if (!ch.valid()) { std::printf("spline %d: no chain\n", sp.id); continue; }
        for (auto& s : ch.segs) covered.insert(s.sourceId);
        std::printf("chain from spline %d: segs=%zu closed=%d ids:", sp.id, ch.segs.size(), (int)ch.closed);
        for (auto& s : ch.segs) std::printf(" %d", s.sourceId);
        std::printf("\n");
        for (float d : {-6.f,-5.f,-4.f,-3.f,-2.f,-1.f,1.f,2.f,3.f,4.f,5.f,6.f}) {
            OffsetResult res = offsetChain(ch, d, OffsetCorners::Round);
            const size_t rawSegs = res.segs.size();
            pruneOffset(res, ch, d);
            std::vector<std::vector<glm::vec2>> runs;
            densifySegs(res.segs, runs);
            std::printf("  d=%+.0f raw=%zu pruned valid=%d segs=%zu runs=%zu closed=%d\n", d, rawSegs, (int)res.valid, res.segs.size(), runs.size(), (int)res.closed);
            if (runs.size() > 1) for (auto& sg : res.segs) std::printf("     seg kind=%d p0=(%.3f,%.3f) p1=(%.3f,%.3f) len=%.3f npts=%zu\n", (int)sg.kind, sg.p0.x, sg.p0.y, sg.p1.x, sg.p1.y, sg.length(), sg.pts.size());
        }
    }
}
