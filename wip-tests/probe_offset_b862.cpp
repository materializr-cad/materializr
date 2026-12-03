// #182 round 4: Iron47 b862 Offset files. Sweep every chain (spline / line) over a wide distance range.
// MZR_PROJ=<file> [MZR_MAX=30] [MZR_STEP=0.1]
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include "modeling/SketchOffset.h"
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <tuple>
#include <algorithm>
using namespace materializr;
TEST(ProbeOffsetB862, Sweep) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    float mx = std::getenv("MZR_MAX") ? std::atof(std::getenv("MZR_MAX")) : 30.f;
    float st = std::getenv("MZR_STEP") ? std::atof(std::getenv("MZR_STEP")) : 0.1f;
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    auto sk = doc.getSketch(doc.getAllSketchIds().front());
    std::printf("lines=%zu splines=%zu polys=%zu arcs=%zu circles=%zu\n", sk->getLines().size(), sk->getSplines().size(), sk->getPolygons().size(), sk->getArcs().size(), sk->getCircles().size());
    std::set<int> covered;
    std::vector<std::pair<std::string, glm::vec2>> seeds;
    for (const auto& sp : sk->getSplines()) { auto poly = sk->sampleSpline2D(sp, 6); seeds.push_back({"spline" + std::to_string(sp.id), poly[poly.size() / 2]}); }
    for (const auto& l : sk->getLines()) { auto a = sk->getPoint(l.startPointId)->pos, b = sk->getPoint(l.endPointId)->pos; seeds.push_back({"line" + std::to_string(l.id), (a + b) * 0.5f}); }
    for (const auto& [name, seed] : seeds) {
        OffsetChain ch = walkOffsetChain(*sk, seed, 0.5f);
        if (!ch.valid()) { std::printf("%s: no chain\n", name.c_str()); continue; }
        bool dup = false;
        for (auto& s : ch.segs) if (covered.count(s.sourceId)) dup = true;
        if (dup) continue;
        for (auto& s : ch.segs) covered.insert(s.sourceId);
        std::printf("chain %s: segs=%zu closed=%d\n", name.c_str(), ch.segs.size(), (int)ch.closed);
        int bad = 0;
        std::vector<std::tuple<float,int,size_t,float>> hits;
        for (float d = -mx; d <= mx; d += st) {
            if (std::fabs(d) < 0.01f) continue;
            for (OffsetCorners oc : {OffsetCorners::Round, OffsetCorners::Sharp}) {
                OffsetResult res = offsetChain(ch, d, oc);
                pruneOffset(res, ch, d);
                if (!res.valid) continue;
                std::vector<std::vector<glm::vec2>> runs;
                densifySegs(res.segs, runs);
                if (runs.size() > 1) {
                    float mxg = 0; for (size_t i = 0; i + 1 < runs.size(); ++i) mxg = std::max(mxg, glm::length(runs[i].back()-runs[i+1].front()));
                    hits.push_back({d, (int)oc, runs.size(), mxg});
                }
            }
        }
        bad = (int)hits.size();
        // intervals of d (per corner mode)
        for (int oc = 0; oc < 2; ++oc) {
            float lo = 0, hi = 0, gmax = 0; bool open = false; float prev = 0;
            for (auto& [d, c, n, g] : hits) {
                if (c != oc) continue;
                if (open && d - prev > st * 1.5f) { std::printf("  corners=%d gaps for d in [%.2f, %.2f] (max gap %.3f)\n", oc, lo, hi, gmax); open = false; }
                if (!open) { lo = d; gmax = 0; open = true; }
                hi = d; prev = d; gmax = std::max(gmax, g);
            }
            if (open) std::printf("  corners=%d gaps for d in [%.2f, %.2f] (max gap %.3f)\n", oc, lo, hi, gmax);
        }
        if (!bad) std::printf("  clean\n");
    }
}

TEST(ProbeOffsetB862, Detail) {
    const char* path = std::getenv("MZR_PROJ");
    const char* sid = std::getenv("MZR_SPLINE");
    const char* ds = std::getenv("MZR_D");
    if (!path || !sid || !ds) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    auto sk = doc.getSketch(doc.getAllSketchIds().front());
    const SketchSpline* sp = nullptr;
    for (const auto& s : sk->getSplines()) if (s.id == std::atoi(sid)) sp = &s;
    ASSERT_TRUE(sp);
    auto poly = sk->sampleSpline2D(*sp, 6);
    OffsetChain ch = walkOffsetChain(*sk, poly[poly.size() / 2], 0.5f);
    float d = std::atof(ds);
    OffsetCorners oc = std::getenv("MZR_SHARP") ? OffsetCorners::Sharp : OffsetCorners::Round;
    std::printf("chain segs=%zu closed=%d\n", ch.segs.size(), (int)ch.closed);
    for (auto& s : ch.segs) std::printf("  src kind=%d p0=(%.3f,%.3f) p1=(%.3f,%.3f) npts=%zu\n", (int)s.kind, s.p0.x, s.p0.y, s.p1.x, s.p1.y, s.pts.size());
    OffsetResult res = offsetChain(ch, d, oc);
    std::printf("RAW segs=%zu\n", res.segs.size());
    for (auto& s : res.segs) std::printf("  kind=%d p0=(%.3f,%.3f) p1=(%.3f,%.3f) npts=%zu\n", (int)s.kind, s.p0.x, s.p0.y, s.p1.x, s.p1.y, s.pts.size());
    pruneOffset(res, ch, d);
    std::printf("PRUNED segs=%zu valid=%d\n", res.segs.size(), (int)res.valid);
    for (auto& s : res.segs) std::printf("  kind=%d p0=(%.3f,%.3f) p1=(%.3f,%.3f) npts=%zu\n", (int)s.kind, s.p0.x, s.p0.y, s.p1.x, s.p1.y, s.pts.size());
}

TEST(ProbeOffsetB862, Window) {
    const char* path = std::getenv("MZR_PROJ"); const char* sid = std::getenv("MZR_SPLINE"); const char* ds = std::getenv("MZR_D");
    const char* wx = std::getenv("MZR_WX"); const char* wy = std::getenv("MZR_WY");
    if (!path || !sid || !ds || !wx || !wy) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    auto sk = doc.getSketch(doc.getAllSketchIds().front());
    const SketchSpline* sp = nullptr;
    for (const auto& s : sk->getSplines()) if (s.id == std::atoi(sid)) sp = &s;
    ASSERT_TRUE(sp);
    auto poly = sk->sampleSpline2D(*sp, 6);
    OffsetChain ch = walkOffsetChain(*sk, poly[poly.size() / 2], 0.5f);
    float d = std::atof(ds);
    OffsetResult res = offsetChain(ch, d, OffsetCorners::Round);
    glm::vec2 W(std::atof(wx), std::atof(wy));
    float rad = std::getenv("MZR_WR") ? std::atof(std::getenv("MZR_WR")) : 1.5f;
    size_t seg = 0; const auto& P = res.segs[seg].pts;
    size_t last = 1000000;
    for (size_t i = 0; i < P.size(); ++i) {
        if (glm::length(P[i] - W) > rad) continue;
        float dist = distanceToChain(ch, P[i]);
        std::printf("  i=%zu (%.4f,%.4f) dist=%.4f%s\n", i, P[i].x, P[i].y, std::fabs(dist), std::fabs(dist) < std::fabs(d) - std::max(0.02f, 0.01f*std::fabs(d)) ? "  <BAND" : "");
        last = i;
    }
    for (size_t i = 0; i + 1 < P.size(); ++i)
        for (size_t j = i + 2; j + 1 < P.size(); ++j) {
            glm::vec2 r = P[i+1]-P[i], q = P[j+1]-P[j];
            float den = r.x*q.y - r.y*q.x; if (std::fabs(den) < 1e-12f) continue;
            glm::vec2 w = P[j]-P[i];
            float ua = (w.x*q.y - w.y*q.x)/den, ub = (w.x*r.y - w.y*r.x)/den;
            if (ua<0||ua>1||ub<0||ub>1) continue;
            glm::vec2 X = P[i] + r*ua;
            if (glm::length(X - W) < rad * 3) std::printf("CROSS i=%zu j=%zu at (%.4f,%.4f)\n", i, j, X.x, X.y);
        }
    (void)last;
}

TEST(ProbeOffsetB862, Triangles) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    auto sk = doc.getSketch(doc.getAllSketchIds().front());
    std::set<int> covered;
    for (const auto& l : sk->getLines()) {
        auto a = sk->getPoint(l.startPointId)->pos, b = sk->getPoint(l.endPointId)->pos;
        OffsetChain ch = walkOffsetChain(*sk, (a + b) * 0.5f, 0.5f);
        if (!ch.valid()) continue;
        bool dup = false; for (auto& s : ch.segs) if (covered.count(s.sourceId)) dup = true;
        if (dup) continue; for (auto& s : ch.segs) covered.insert(s.sourceId);
        std::printf("chain from line %d segs=%zu closed=%d\n", l.id, ch.segs.size(), (int)ch.closed);
        for (auto& s : ch.segs) std::printf("   (%.3f,%.3f)->(%.3f,%.3f)\n", s.p0.x, s.p0.y, s.p1.x, s.p1.y);
        // inradius
        std::vector<std::vector<glm::vec2>> runs; auto segsCopy = ch.segs; densifySegs(segsCopy, runs);
        auto P = runs[0]; double area = 0, per = 0;
        for (size_t i = 0; i + 1 < P.size(); ++i) { area += (double)P[i].x*P[i+1].y - (double)P[i+1].x*P[i].y; per += glm::length(P[i+1]-P[i]); }
        double inr = std::fabs(area) / per;
        std::printf("  inradius ~ %.3f\n", inr);
        int bad = 0;
        for (float d = -80.f; d <= 80.f && bad < 25; d += 0.05f) {
            if (std::fabs(d) < 0.01f) continue;
            for (OffsetCorners oc : {OffsetCorners::Sharp, OffsetCorners::Round}) {
                OffsetResult res = offsetChain(ch, d, oc);
                pruneOffset(res, ch, d);
                // which side is inside? use signed distance of centroid
                glm::vec2 cen(0); for (auto& q : P) cen += q; cen /= (float)P.size();
                bool inward = (distanceToChain(ch, cen) * d) < 0;
                float expectValid = (!inward) || (std::fabs(d) < inr - 0.02);
                std::vector<std::vector<glm::vec2>> rr; auto sc = res.segs; if (res.valid) densifySegs(sc, rr);
                double maxerr = 0; size_t np = 0;
                for (auto& run : rr) for (auto& q : run) { maxerr = std::max(maxerr, (double)std::fabs(std::fabs(distanceToChain(ch, q)) - std::fabs(d))); ++np; }
                bool anomaly = false; const char* why = "";
                if (res.valid && !expectValid && std::fabs(d) > inr + 0.02) { anomaly = true; why = "valid but should be too large"; }
                if (!res.valid && expectValid) { anomaly = true; why = "invalid but should be fine"; }
                if (res.valid && maxerr > 0.02) { anomaly = true; why = "points off the offset distance"; }
                if (res.valid && rr.size() != 1) { anomaly = true; why = "not one run"; }
                if (anomaly) { ++bad; std::printf("  ANOMALY d=%+.2f corners=%d inward=%d valid=%d runs=%zu maxerr=%.3f segs=%zu : %s\n", d, (int)oc, (int)inward, (int)res.valid, rr.size(), maxerr, res.segs.size(), why); }
            }
        }
        if (!bad) std::printf("  no anomalies\n");
    }
}

TEST(ProbeOffsetB862, TriDetail) {
    const char* path = std::getenv("MZR_PROJ"); const char* ds = std::getenv("MZR_D");
    if (!path || !ds) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    auto sk = doc.getSketch(doc.getAllSketchIds().front());
    const auto& l = sk->getLines().front();
    auto a = sk->getPoint(l.startPointId)->pos, b = sk->getPoint(l.endPointId)->pos;
    OffsetChain ch = walkOffsetChain(*sk, (a + b) * 0.5f, 0.5f);
    float d = std::atof(ds);
    OffsetCorners oc = std::getenv("MZR_SHARP") ? OffsetCorners::Sharp : OffsetCorners::Round;
    OffsetResult res = offsetChain(ch, d, oc);
    std::printf("RAW closed=%d\n", (int)res.closed);
    for (auto& s : res.segs) std::printf("  kind=%d p0=(%.3f,%.3f) p1=(%.3f,%.3f) c=(%.3f,%.3f) r=%.3f a0=%.3f sweep=%.3f\n", (int)s.kind, s.p0.x, s.p0.y, s.p1.x, s.p1.y, s.c.x, s.c.y, s.r, s.a0, s.sweep);
    pruneOffset(res, ch, d);
    std::printf("PRUNED valid=%d closed=%d\n", (int)res.valid, (int)res.closed);
    for (auto& s : res.segs) std::printf("  kind=%d p0=(%.3f,%.3f) p1=(%.3f,%.3f) c=(%.3f,%.3f) r=%.3f a0=%.3f sweep=%.3f\n", (int)s.kind, s.p0.x, s.p0.y, s.p1.x, s.p1.y, s.c.x, s.c.y, s.r, s.a0, s.sweep);
    std::vector<std::vector<glm::vec2>> rr; auto sc = res.segs; densifySegs(sc, rr);
    for (auto& run : rr) for (size_t i = 0; i < run.size(); i += std::max<size_t>(1, run.size() / 24)) std::printf("   pt (%.3f,%.3f) dist=%.3f\n", run[i].x, run[i].y, distanceToChain(ch, run[i]));
}
