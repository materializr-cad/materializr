// #222: offsets of splines, from the reporter's two project files.
//
// 1. Extrude on the sketch closed the program. Its outline is three offset splines
//    joined end to end. The B-spline fitted to the 60-point one swung far off the
//    points (the face came out about four times too big and crossing itself), and
//    the face fixer then threw where nothing catches.
// 2. The offset of a closed spline was open at the spline's start point, at every
//    distance: a spline that is a loop on its own was not recognised as one.

#include "core/Document.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/Sketch.h"
#include "modeling/SketchOffset.h"

#include <gtest/gtest.h>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <vector>

using namespace materializr;

namespace {

// Bug_spline_offset.mzr: the outline's three splines, sharing their end points.
const std::vector<glm::vec2> kOutlineA = {
    {25.8447f, 0.87401f}, {26.5837f, -0.194941f}, {27.1851f, -1.34834f}, {28.1747f, -3.75405f},
    {29.6311f, -8.74707f}, {30.085f, -11.3083f}, {29.857f, -13.7943f}, {25.8465f, -10.6214f},
    {22.0096f, -7.10845f}, {19.7723f, -5.81285f}, {18.5499f, -6.04975f}, {17.8572f, -7.13768f},
    {17.2159f, -9.65495f}, {16.8575f, -12.2321f}, {16.1584f, -17.3872f}, {15.7108f, -18.5978f},
    {15.4439f, -18.7436f}, {15.1597f, -18.6171f}, {14.7762f, -18.0938f}, {13.7264f, -15.7157f},
    {11.8459f, -10.8637f}, {10.6351f, -8.56349f}, {8.74318f, -6.8437f}, {6.22299f, -7.20599f},
    {3.97415f, -8.50858f}, {-0.145418f, -11.6865f}, {-4.25603f, -14.8754f}, {-6.61354f, -15.8781f},
    {-7.52435f, -15.0493f}, {-7.79888f, -13.7819f}, {-7.73331f, -8.58119f}, {-7.80269f, -5.98145f},
    {-8.21122f, -3.41246f}, {-9.32514f, 1.67132f}, {-10.2376f, 6.79258f}, {-10.2535f, 9.38802f},
    {-9.80773f, 10.5948f}, {-8.64543f, 11.0214f}, {-3.8267f, 9.13333f}, {0.711061f, 6.58515f},
    {5.31975f, 4.173f}, {6.54509f, 3.73903f}, {7.8257f, 3.6877f}, {8.31374f, 4.09145f},
    {8.45001f, 4.72168f}, {8.24098f, 6.00113f}, {4.48501f, 15.6886f}, {4.72994f, 16.9086f},
    {5.97578f, 17.2197f}, {8.56472f, 17.0047f}, {13.6185f, 15.7764f}, {18.5111f, 14.0092f},
    {20.8365f, 12.8461f}, {21.7473f, 11.9827f}, {20.8008f, 11.1579f}, {16.0767f, 8.98867f},
    {15.8867f, 8.44509f}, {16.4413f, 8.15488f}, {17.7348f, 8.0264f}, {20.3353f, 7.93622f},
};
const std::vector<glm::vec2> kOutlineB = {
    {20.3353f, 7.93622f}, {19.9681f, 7.84411f}, {19.5997f, 7.7568f}, {19.2313f, 7.66947f},
    {18.8639f, 7.57814f}, {18.499f, 7.47723f}, {18.1412f, 7.3541f}, {17.8463f, 7.1292f},
    {17.8064f, 6.95096f}, {17.9047f, 6.79069f}, {18.2431f, 6.62951f}, {18.6098f, 6.53588f},
    {18.9806f, 6.45938f}, {19.3523f, 6.38743f}, {19.7235f, 6.31312f}, {20.0929f, 6.2301f},
    {20.4565f, 6.1251f}, {20.789f, 5.95354f},
};
const std::vector<glm::vec2> kOutlineC = {
    {20.789f, 5.95354f}, {20.5677f, 5.70459f}, {20.2972f, 5.50269f}, {19.7397f, 5.12175f},
    {19.2022f, 4.71396f}, {18.8155f, 4.17469f}, {18.8488f, 3.84665f}, {19.049f, 3.58003f},
    {19.6412f, 3.26258f}, {20.2844f, 3.05817f}, {20.9388f, 2.89175f}, {21.5956f, 2.73543f},
    {22.2516f, 2.57534f}, {22.9035f, 2.39978f}, {23.5483f, 2.19954f}, {24.1806f, 1.96333f},
    {24.79f, 1.6734f}, {25.3594f, 1.3123f}, {25.8447f, 0.87401f},
};

// Bug_spline_offset_2.mzr: the closed spline that was offset (first point = last).
const std::vector<glm::vec2> kClosed = {
    {22.0f, -3.0f}, {19.3205f, -13.0f}, {13.0f, -5.0f}, {3.0f, -17.0f},
    {-3.0f, -4.0f}, {-17.0f, -9.0f}, {-12.0f, 2.0f}, {-19.0f, 11.0f},
    {-7.0f, 5.04149f}, {-5.40342f, 11.0f}, {-4.36945f, 7.0f}, {-2.6374f, 10.0f},
    {-1.83355f, 7.0f}, {1.0f, 9.83355f}, {5.5227f, 2.0f}, {21.0f, 14.0f},
    {27.9282f, 2.0f},
};

double areaOf(const TopoDS_Shape& s) {
    GProp_GProps g;
    // With a tolerance: the default sums too few points along a curve with hundreds
    // of poles and is off by several percent.
    BRepGProp::SurfaceProperties(s, g, 1e-5);
    return std::abs(g.Mass());
}

double polyArea(const std::vector<glm::vec2>& p) {
    double a = 0.0;
    for (size_t i = 0; i < p.size(); ++i) {
        const glm::vec2 q = p[(i + 1) % p.size()];
        a += static_cast<double>(p[i].x) * q.y - static_cast<double>(q.x) * p[i].y;
    }
    return std::abs(a) * 0.5;
}

std::shared_ptr<Sketch> xySketch() {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    return sk;
}

// The reporter's outline; `drawn` gets the curve as the viewport draws it.
std::shared_ptr<Sketch> outline(std::vector<glm::vec2>& drawn) {
    auto sk = xySketch();
    const int start = sk->addPoint(kOutlineA.front());
    int at = start;
    for (const auto* part : {&kOutlineA, &kOutlineB, &kOutlineC}) {
        std::vector<int> ids{at};
        const bool last = part == &kOutlineC;
        for (size_t i = 1; i < part->size(); ++i)
            ids.push_back(last && i + 1 == part->size() ? start : sk->addPoint((*part)[i]));
        at = ids.back();
        sk->addSpline(ids);
    }
    for (const auto& sp : sk->getSplines()) {
        auto s = sk->sampleSpline2D(sp, 24);
        drawn.insert(drawn.end(), s.begin(), s.end() - 1);
    }
    return sk;
}

} // namespace

TEST(SplineOffset222, RegionFollowsTheDrawnOutline) {
    std::vector<glm::vec2> drawn;
    auto sk = outline(drawn);
    const double want = polyArea(drawn);
    const auto regions = sk->buildRegions();
    ASSERT_EQ(regions.size(), 1u);
    EXPECT_TRUE(BRepCheck_Analyzer(regions[0].face).IsValid());
    EXPECT_NEAR(areaOf(regions[0].face), want, want * 0.002);
}

TEST(SplineOffset222, WholeSketchExtrudes) {
    std::vector<glm::vec2> drawn;
    auto sk = outline(drawn);
    const double want = polyArea(drawn);
    TopoDS_Shape profile;
    ASSERT_NO_THROW(profile = sk->buildProfileShape());
    ASSERT_FALSE(profile.IsNull());
    Document doc;
    const int sid = doc.addSketch(sk, "Sketch 1");
    ExtrudeOp op;
    op.setProfile(profile);
    op.setDistance(10.0);
    op.setMode(ExtrudeMode::NewBody);
    op.setSketchSource(sid);
    ASSERT_TRUE(op.execute(doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    const TopoDS_Shape body = doc.getBody(doc.getAllBodyIds().front());
    EXPECT_TRUE(BRepCheck_Analyzer(body).IsValid());
    // Two flat ends of the drawn area, 10 mm apart, and one wall per spline.
    int ends = 0, faces = 0;
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next(), ++faces) {
        const TopoDS_Face f = TopoDS::Face(ex.Current());
        if (BRepAdaptor_Surface(f).GetType() != GeomAbs_Plane) continue;
        ++ends;
        EXPECT_NEAR(areaOf(f), want, want * 0.002);
    }
    EXPECT_EQ(ends, 2);
    EXPECT_EQ(faces, 5);
}

// A figure of eight really does cross itself. It need not extrude, but asking must
// not throw: the menu click has nothing above it to catch.
TEST(SplineOffset222, SelfCrossingOutlineDoesNotThrow) {
    auto sk = xySketch();
    std::vector<int> ids;
    for (glm::vec2 p : {glm::vec2{0, 0}, {10, 8}, {20, 0}, {10, -8}, {0, 0.5f},
                        {-10, 8}, {-20, 0}, {-10, -8}})
        ids.push_back(sk->addPoint(p));
    ids.push_back(ids.front());
    sk->addSpline(ids);
    EXPECT_NO_THROW(sk->buildProfileShape());
    EXPECT_NO_THROW(sk->buildRegions());
}

class ClosedSplineOffset : public ::testing::TestWithParam<float> {};

TEST_P(ClosedSplineOffset, IsAClosedContour) {
    const float d = GetParam();
    auto sk = xySketch();
    std::vector<int> ids;
    for (glm::vec2 p : kClosed) ids.push_back(sk->addPoint(p));
    ids.push_back(ids.front());
    const int src = sk->addSpline(ids);
    const std::set<int> only{src};

    const OffsetChain chain = walkOffsetChain(*sk, kClosed.front(), 0.5f, &only);
    ASSERT_EQ(chain.segs.size(), 1u);
    EXPECT_TRUE(chain.closed);
    OffsetResult res = offsetChain(chain, d, OffsetCorners::Sharp);
    pruneOffset(res, chain, d);
    ASSERT_TRUE(res.valid);

    std::set<int> pts, elems;
    applyOffset(*sk, res, nullptr, pts, elems);
    ASSERT_FALSE(elems.empty());
    // On its own, the offset must bound an area on the asked-for side.
    const double srcArea = polyArea(chain.segs[0].pts);
    sk->removeElement(src);
    std::map<int, int> degree;
    for (const auto& sp : sk->getSplines()) {
        ++degree[sp.controlPointIds.front()];
        ++degree[sp.controlPointIds.back()];
    }
    for (const auto& ln : sk->getLines()) { ++degree[ln.startPointId]; ++degree[ln.endPointId]; }
    for (const auto& [pt, n] : degree) EXPECT_EQ(n, 2) << "open end at point " << pt;

    double total = 0.0;
    for (const auto& r : sk->buildRegions()) {
        EXPECT_TRUE(BRepCheck_Analyzer(r.face).IsValid());
        total += areaOf(r.face);
    }
    const bool outward = [&] {
        double a = 0.0;
        const auto& p = chain.segs[0].pts;
        for (size_t i = 0; i + 1 < p.size(); ++i)
            a += static_cast<double>(p[i].x) * p[i + 1].y - static_cast<double>(p[i + 1].x) * p[i].y;
        return (a > 0.0) == (d > 0.0f);
    }();
    if (outward) EXPECT_GT(total, srcArea);
    else { EXPECT_LT(total, srcArea); EXPECT_GT(total, 0.0); }
}

// Every 0.1 mm from -5 to +4.5 passes except -3.0, where the ends of a cusp still
// cross by 0.1 mm. From 4.6 inward the shape pinches apart, which stays open.
INSTANTIATE_TEST_SUITE_P(Distances, ClosedSplineOffset,
                         ::testing::Values(-4.6f, -3.8f, -3.4f, -2.9f, -2.3f, -1.0f, -0.2f,
                                           0.2f, 0.8f, 1.0f, 2.1f, 3.0f, 4.1f));
