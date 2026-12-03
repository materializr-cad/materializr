// #182 round 3: Iron47's b861 spline gaps + triangle offset.
// MZR_PROJ=<file> MZR_KIND=spline|tri
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include "modeling/SketchOffset.h"
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace materializr;
static void dump(const char* tag, const OffsetResult& res) {
    std::vector<std::vector<glm::vec2>> runs;
    densifySegs(const_cast<std::vector<OffsetSeg>&>(res.segs), runs);
    std::printf("  %s valid=%d segs=%zu runs=%zu closed=%d\n", tag, (int)res.valid, res.segs.size(), runs.size(), (int)res.closed);
}
TEST(ProbeOffsetB861, Run) {
    const char* path = std::getenv("MZR_PROJ");
    const char* kind = std::getenv("MZR_KIND");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    auto sk = doc.getSketch(doc.getAllSketchIds().front());
    std::printf("lines=%zu splines=%zu polys=%zu\n", sk->getLines().size(), sk->getSplines().size(), sk->getPolygons().size());
    if (kind && !std::strcmp(kind, "tri")) {
        // chain through the triangle: pick midpoint of line 6 (-9,15.5885)-(-9,-15.5885) => (-9,0)
        OffsetChain ch = walkOffsetChain(*sk, glm::vec2(-9.f, 0.f), 0.5f);
        std::printf("chain valid=%d segs=%zu closed=%d\n", (int)ch.valid(), ch.segs.size(), (int)ch.closed);
        for (OffsetCorners oc : {OffsetCorners::Sharp, OffsetCorners::Round})
        for (float d : {-12.f,-8.f,-3.f, 3.f, 8.f, 20.f, 42.07f, -42.07f, 60.f}) {
            OffsetResult res = offsetChain(ch, d, oc);
            size_t raw = res.segs.size();
            pruneOffset(res, ch, d);
            std::printf("corners=%d d=%+.2f raw=%zu\n", (int)oc, d, raw);
            dump("pruned", res);
            for (auto& sg : res.segs) std::printf("     kind=%d p0=(%.2f,%.2f) p1=(%.2f,%.2f)\n", (int)sg.kind, sg.p0.x, sg.p0.y, sg.p1.x, sg.p1.y);
        }
        return;
    }
    if (const char* ds = std::getenv("MZR_D")) {
        auto sp = sk->getSplines().front();
        const auto poly = sk->sampleSpline2D(sp, 6);
        OffsetChain ch = walkOffsetChain(*sk, poly[poly.size() / 2], 0.5f);
        float d = std::atof(ds);
        OffsetResult res = offsetChain(ch, d, OffsetCorners::Round);
        std::printf("RAW segs=%zu\n", res.segs.size());
        for (auto& sg : res.segs) std::printf("  kind=%d p0=(%.3f,%.3f) p1=(%.3f,%.3f) npts=%zu\n", (int)sg.kind, sg.p0.x, sg.p0.y, sg.p1.x, sg.p1.y, sg.pts.size());
        {
            const auto& P = res.segs[0].pts;
            auto distI = [&](size_t i){ return distanceToChain(ch, P[i]); };
            std::printf("raw gap-region samples (x in 22..27):\n");
            for (size_t i = 0; i < P.size(); i += 4) if (P[i].x > 22.5f && P[i].x < 27.f) std::printf("   i=%zu (%.3f,%.3f) dist=%.3f\n", i, P[i].x, P[i].y, distI(i));
            for (size_t i = 0; i + 1 < P.size(); ++i)
                for (size_t j = i + 2; j + 1 < P.size(); ++j) {
                    glm::vec2 r = P[i+1]-P[i], q = P[j+1]-P[j];
                    float den = r.x*q.y - r.y*q.x; if (std::fabs(den) < 1e-12f) continue;
                    glm::vec2 w = P[j]-P[i];
                    float ua = (w.x*q.y - w.y*q.x)/den, ub = (w.x*r.y - w.y*r.x)/den;
                    if (ua<0||ua>1||ub<0||ub>1) continue;
                    glm::vec2 X = P[i] + r*ua;
                    if (X.x > 22.f && X.x < 27.f) std::printf("CROSS i=%zu j=%zu at (%.3f,%.3f)\n", i, j, X.x, X.y);
                }
        }
        pruneOffset(res, ch, d);
        std::printf("PRUNED segs=%zu\n", res.segs.size());
        for (auto& sg : res.segs) std::printf("  kind=%d p0=(%.3f,%.3f) p1=(%.3f,%.3f) npts=%zu len=%.3f\n", (int)sg.kind, sg.p0.x, sg.p0.y, sg.p1.x, sg.p1.y, sg.pts.size(), sg.length());
        return;
    }
    std::set<int> covered;
    for (const auto& sp : sk->getSplines()) {
        if (covered.count(sp.id)) continue;
        const auto poly = sk->sampleSpline2D(sp, 6);
        OffsetChain ch = walkOffsetChain(*sk, poly[poly.size() / 2], 0.5f);
        if (!ch.valid()) { std::printf("spline %d: no chain\n", sp.id); continue; }
        for (auto& s : ch.segs) covered.insert(s.sourceId);
        std::printf("chain from spline %d: segs=%zu closed=%d\n", sp.id, ch.segs.size(), (int)ch.closed);
        for (float d = -8.f; d <= 8.f; d += 0.25f) {
            if (std::fabs(d) < 0.01f) continue;
            for (OffsetCorners oc : {OffsetCorners::Round, OffsetCorners::Sharp}) {
                OffsetResult res = offsetChain(ch, d, oc);
                if (std::getenv("MZR_RAW") && oc == OffsetCorners::Round && std::fabs(d - std::atof(std::getenv("MZR_RAW"))) < 0.01f) {
                    std::printf("  RAW d segs=%zu\n", res.segs.size());
                    for (auto& sg : res.segs) std::printf("    kind=%d p0=(%.4f,%.4f) p1=(%.4f,%.4f) npts=%zu\n", (int)sg.kind, sg.p0.x, sg.p0.y, sg.p1.x, sg.p1.y, sg.pts.size());
                    pruneOffset(res, ch, d);
                    std::printf("  PRUNED segs=%zu\n", res.segs.size());
                    for (auto& sg : res.segs) std::printf("    kind=%d p0=(%.4f,%.4f) p1=(%.4f,%.4f) npts=%zu end=(%.4f,%.4f) start=(%.4f,%.4f)\n", (int)sg.kind, sg.p0.x, sg.p0.y, sg.p1.x, sg.p1.y, sg.pts.size(), sg.at(1.f).x, sg.at(1.f).y, sg.at(0.f).x, sg.at(0.f).y);
                    continue;
                }
                pruneOffset(res, ch, d);
                std::vector<std::vector<glm::vec2>> runs;
                densifySegs(res.segs, runs);
                if (runs.size() > 1) {
                    std::printf("  d=%+.2f corners=%d GAP runs=%zu\n", d, (int)oc, runs.size());
                    for (size_t i = 0; i + 1 < runs.size(); ++i)
                        std::printf("      gap between (%.3f,%.3f) and (%.3f,%.3f)\n", runs[i].back().x, runs[i].back().y, runs[i+1].front().x, runs[i+1].front().y);
                }
            }
        }
    }
}
