// Writes the three projects of the speed test (docs/speed-test.md): the same kind
// of part in three sizes, so one script and one set of numbers fit all of them.
// Everything is drawn here, so the files can be shared and made again.
//
//   make_speed_projects <folder> [size]     write speed-small/medium/large.mzr
//   make_speed_projects --check <file>...   reload each file like the app does and
//                                           time the edits of the script
//
// The part: a plate with a grid of holes (many faces, many contours in one sketch),
// a field of bosses and pockets (a long history of booleans, fillets and chamfers),
// one pad with the fillet that the script edits, and threads on the last bosses. A second
// sketch, "Drag test", belongs to no body: dragging in it times the sketcher alone.

#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/ChamferOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"
#include "modeling/ThreadOp.h"
#include "modeling/TopoName.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRep_Tool.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

struct Size {
    const char* name;
    int holesX, holesY;   // the grid of holes in the plate sketch
    int bosses, pockets;  // three steps per boss, one per pocket
    int threads;          // bosses that carry a thread
    int cells;            // of the drag sketch, six entities each
};
constexpr Size kSizes[] = {
    {"small", 6, 4, 2, 2, 1, 8},
    {"medium", 10, 7, 6, 6, 1, 40},
    {"large", 14, 11, 12, 12, 2, 160},
};

constexpr double kThickness = 8.0, kHolePitch = 8.0, kHoleRadius = 2.5;
constexpr double kCell = 20.0;   // one boss or pocket
constexpr double kBossRadius = 5.0, kBossHeight = 10.0;

using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

[[noreturn]] void fail(const std::string& what) {
    std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    std::exit(1);
}

int faceCount(const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_FACE, m);
    return m.Extent();
}

std::vector<TopoDS_Edge> edgesWhere(const TopoDS_Shape& s,
                                    const std::function<bool(const BRepAdaptor_Curve&)>& pick) {
    std::vector<TopoDS_Edge> out;
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(m(i));
        if (BRep_Tool::Degenerated(e)) continue;
        if (pick(BRepAdaptor_Curve(e))) out.push_back(e);
    }
    return out;
}

// The full circle of radius r around (x, y) at height z.
std::vector<TopoDS_Edge> rim(const TopoDS_Shape& s, double x, double y, double z, double r) {
    return edgesWhere(s, [=](const BRepAdaptor_Curve& c) {
        if (c.GetType() != GeomAbs_Circle) return false;
        const gp_Pnt o = c.Circle().Location();
        return o.Distance(gp_Pnt(x, y, z)) < 1e-4 && std::abs(c.Circle().Radius() - r) < 1e-4;
    });
}

// The straight upright edges at the four corners of a box, from z0 to z1.
std::vector<TopoDS_Edge> corners(const TopoDS_Shape& s, double x0, double y0, double x1,
                                 double y1, double z0, double z1) {
    auto same = [](double a, double b) { return std::abs(a - b) < 1e-4; };
    return edgesWhere(s, [=](const BRepAdaptor_Curve& c) {
        if (c.GetType() != GeomAbs_Line) return false;
        const gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
        return same(a.X(), b.X()) && same(a.Y(), b.Y()) && (same(a.X(), x0) || same(a.X(), x1)) &&
               (same(a.Y(), y0) || same(a.Y(), y1)) && same(std::min(a.Z(), b.Z()), z0) &&
               same(std::max(a.Z(), b.Z()), z1);
    });
}

class Maker {
public:
    explicit Maker(const Size& s) : m_size(s) {
        const double grid = s.holesX * kHolePitch;
        m_width = std::max(120.0, std::ceil((grid + kHolePitch) / kCell) * kCell);
        m_perRow = static_cast<int>(m_width / kCell);
        m_fieldY = s.holesY * kHolePitch + kHolePitch;
        // The pad takes the two cells after the last boss and pocket.
        const int rows = (s.bosses + s.pockets + 2 + m_perRow) / m_perRow;
        m_depth = m_fieldY + rows * kCell;
    }

    void make(const std::string& path) {
        plate();
        std::vector<glm::dvec2> bosses;
        int cell = 0;
        for (int i = 0; i < std::max(m_size.bosses, m_size.pockets); ++i) {
            if (i < m_size.bosses) bosses.push_back(boss(cell++, i + 1));
            if (i < m_size.pockets) pocket(cell++, i + 1);
        }
        pad(cell);
        padFillet();   // before the threads: the app always keeps those last
        for (int i = 0; i < m_size.threads; ++i) thread(bosses[bosses.size() - 1 - i]);
        dragSketch();
        save(path);
    }

private:
    std::shared_ptr<Sketch> sketchAt(double z, bool down = false) {
        auto sk = std::make_shared<Sketch>();
        // Facing down, x stays x and y turns around; see plate().
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, z), gp_Dir(0, 0, down ? -1 : 1), gp_Dir(1, 0, 0))));
        return sk;
    }

    void push(std::unique_ptr<Operation> op) {
        const std::string what = op->name();
        const auto t = Clock::now();
        if (!m_hist.pushOperation(std::move(op), m_doc))
            fail(what + " at step " + std::to_string(m_hist.stepCount() + 1));
        const double ms = msSince(t);
        if (ms > 5000.0) std::printf("    step %d %s: %.0f ms\n", m_hist.stepCount(), what.c_str(), ms);
    }

    void extrude(std::shared_ptr<Sketch> sk, const std::string& name, double distance,
                 ExtrudeMode mode) {
        // Only the widest region: the plate and not the discs of its holes.
        TopoDS_Face face;
        size_t holes = 0;
        for (const auto& r : sk->buildRegions())
            if (face.IsNull() || r.holeWires.size() > holes) { face = r.face; holes = r.holeWires.size(); }
        if (face.IsNull()) fail("no region in " + name);
        const int sid = m_doc.addSketch(sk, name);
        m_doc.setSketchVisible(sid, false);
        auto op = std::make_unique<ExtrudeOp>();
        op->setProfile(face);
        op->setDistance(distance);
        op->setMode(mode);
        if (mode != ExtrudeMode::NewBody) op->setTargetBody(m_body);
        op->setSketchSource(sid);
        op->setSketchScope(SketchScope::Contours);
        push(std::move(op));
    }

    void fillet(const std::vector<TopoDS_Edge>& edges, size_t expect, double radius) {
        if (edges.size() != expect) fail("fillet found " + std::to_string(edges.size()) + " edges");
        auto op = std::make_unique<FilletOp>();
        op->setBody(m_body);
        op->setEdges(edges);
        op->setRadius(radius);
        push(std::move(op));
    }

    TopoDS_Shape body() { return m_doc.getBody(m_body); }
    glm::dvec2 cellCentre(int cell) const {
        return {(cell % m_perRow + 0.5) * kCell, m_fieldY + (cell / m_perRow + 0.5) * kCell};
    }

    // Drawn on the top face and pulled DOWN, so a new thickness moves only the
    // bottom and every later step can follow.
    void plate() {
        auto sk = sketchAt(0.0, /*down=*/true);
        sk->addRectangle({0, 0}, {m_width, -m_depth});
        const double x0 = (m_width - (m_size.holesX - 1) * kHolePitch) / 2;
        for (int j = 0; j < m_size.holesY; ++j)
            for (int i = 0; i < m_size.holesX; ++i)
                sk->addCircle(sk->addPoint({x0 + i * kHolePitch, -(j + 1) * kHolePitch}), kHoleRadius);
        extrude(sk, "Plate", kThickness, ExtrudeMode::NewBody);
        m_body = m_doc.getAllBodyIds().front();
        m_doc.setBodyName(m_body, "Plate");
        fillet(corners(body(), 0, 0, m_width, m_depth, -kThickness, 0), 4, 5.0);
    }

    glm::dvec2 boss(int cell, int n) {
        const glm::dvec2 c = cellCentre(cell);
        auto sk = sketchAt(0.0);
        sk->addCircle(sk->addPoint(c), kBossRadius);
        extrude(sk, "Boss " + std::to_string(n), kBossHeight, ExtrudeMode::Union);
        fillet(rim(body(), c.x, c.y, 0, kBossRadius), 1, 1.5);
        auto op = std::make_unique<ChamferOp>();
        op->setBody(m_body);
        op->setEdges(rim(body(), c.x, c.y, kBossHeight, kBossRadius));
        op->setDistance(1.0);
        push(std::move(op));
        return c;
    }

    void pocket(int cell, int n) {
        const glm::dvec2 c = cellCentre(cell);
        auto sk = sketchAt(0.0);
        sk->addRectangle(c - glm::dvec2(6, 4), c + glm::dvec2(6, 4));
        extrude(sk, "Pocket " + std::to_string(n), -3.0, ExtrudeMode::Subtract);
    }

    void pad(int cell) {
        // Two free cells beside each other: go to the next row when this one is full.
        if (cell % m_perRow == m_perRow - 1) ++cell;
        m_pad = cellCentre(cell) + glm::dvec2(kCell / 2, 0);
        auto sk = sketchAt(0.0);
        sk->addRectangle(m_pad - glm::dvec2(14, 7), m_pad + glm::dvec2(14, 7));
        extrude(sk, "Pad", 10.0, ExtrudeMode::Union);
    }

    void padFillet() {
        fillet(corners(body(), m_pad.x - 14, m_pad.y - 7, m_pad.x + 14, m_pad.y + 7, 0, 10), 4, 2.0);
    }

    // M10 coarse with the values the Thread window offers, on the plain part of the boss.
    void thread(glm::dvec2 c) {
        const TopoDS_Shape b = body();
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(b, TopAbs_FACE, faces);
        TopoDS_Face shaft;
        double z0 = 0, z1 = 0;
        for (int i = 1; i <= faces.Extent(); ++i) {
            const BRepAdaptor_Surface s(TopoDS::Face(faces(i)));
            if (s.GetType() != GeomAbs_Cylinder) continue;
            const gp_Cylinder cyl = s.Cylinder();
            const gp_Pnt o = cyl.Location();
            if (std::hypot(o.X() - c.x, o.Y() - c.y) > 1e-4 || std::abs(cyl.Radius() - kBossRadius) > 1e-4)
                continue;
            const double a = s.Value(0, s.FirstVParameter()).Z(), e = s.Value(0, s.LastVParameter()).Z();
            shaft = TopoDS::Face(faces(i));
            z0 = std::min(a, e);
            z1 = std::max(a, e);
        }
        if (shaft.IsNull()) fail("no shaft to thread");
        topo::Context ctx;
        ctx.doc = &m_doc;
        ctx.shape = b;
        ctx.type = TopAbs_FACE;
        auto op = std::make_unique<ThreadOp>();
        op->setBody(m_body);
        op->setAxis(gp_Ax2(gp_Pnt(c.x, c.y, z0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
        op->setRadius(kBossRadius);
        op->setLength(z1 - z0);
        op->setPitch(1.5);
        op->setDepth(0.6134 * 1.5);
        op->setTargetFaceRef(topo::mint(shaft, ctx));
        push(std::move(op));
    }

    // Beside the plate: a big square to grab, then cells of a square with level and
    // upright sides, a circle and a curve. The solver sees all of them on every move.
    void dragSketch() {
        auto sk = sketchAt(0.0);
        const double x0 = m_width + 30.0;
        sk->addRectangle({x0, 0}, {x0 + 40, 40});
        const int perRow = m_size.cells <= 8 ? 4 : m_size.cells <= 40 ? 8 : 16;
        for (int i = 0; i < m_size.cells; ++i) {
            const double x = x0 + (i % perRow) * 12.0, y = 60.0 + (i / perRow) * 12.0;
            sk->addRectangle({x, y}, {x + 8, y + 8});
            sk->addCircle(sk->addPoint({x + 4, y + 4}), 2.0);
            sk->addSpline({sk->addPoint({x + 1, y + 9.5}), sk->addPoint({x + 3, y + 11}),
                           sk->addPoint({x + 5, y + 9}), sk->addPoint({x + 7, y + 10.5})});
        }
        m_entities = sk->getLines().size() + sk->getCircles().size() + sk->getSplines().size();
        m_doc.addSketch(sk, "Drag test");
    }

    void save(const std::string& path) {
        // The app's own way to a file: walk the steps back and note what each changed.
        ProjectHistory h;
        h.present = true;
        std::map<int, TopoDS_Shape> cur;
        for (int id : m_doc.getAllBodyIds()) cur[id] = m_doc.getBody(id);
        h.steps.resize(m_hist.stepCount());
        for (int i = m_hist.stepCount() - 1; i >= 0; --i) {
            const Operation* op = m_hist.getStep(i);
            ProjectHistoryStep& st = h.steps[i];
            st.typeId = op->typeId();
            st.name = op->name();
            st.description = op->description();
            st.params = op->serializeForSave();
            st.timestampUnix = 1798070400 + i * 60;   // fixed, so two runs give the same file
            const OperationDiff d = op->captureDiff();
            for (const auto& [id, before] : d.modifiedBefore) {
                st.changed.push_back({id, cur[id]});
                cur[id] = before;
            }
            for (int id : d.created) {
                st.changed.push_back({id, cur[id]});
                cur.erase(id);
            }
        }
        if (!cur.empty()) fail("a body without a history step");
        if (!BRepCheck_Analyzer(body()).IsValid()) fail("the body is not valid");
        const auto r = ProjectIO::save(path, m_doc, &h);
        if (!r.success) fail(r.errorMessage);
        std::printf("  %s: %d steps, %d faces, %zu holes in one sketch, %zu entities in the drag sketch\n",
                    path.c_str(), m_hist.stepCount(), faceCount(body()),
                    static_cast<size_t>(m_size.holesX * m_size.holesY), m_entities);
    }

    Size m_size;
    Document m_doc;
    History m_hist;
    int m_body = -1, m_perRow = 0;
    double m_width = 0, m_depth = 0, m_fieldY = 0;
    glm::dvec2 m_pad{};
    size_t m_entities = 0;
};

// Reload like Application::rebuildHistoryFromProject: a step that cannot be rebuilt
// from its parameters would open frozen, and its edit would time nothing.
void check(const std::string& path) {
    Document doc;
    History hist;
    ProjectHistory file;
    auto t = Clock::now();
    const auto r = ProjectIO::load(path, doc, &file);
    if (!r.success) fail(r.errorMessage);
    const double read = msSince(t);
    t = Clock::now();
    std::map<int, TopoDS_Shape> running;
    for (const auto& st : file.steps) {
        Operation::ReloadState rs;
        for (const auto& [id, shape] : st.changed) {
            if (running.count(id)) {
                rs.modifiedBefore.push_back({id, running[id]});
                rs.modifiedAfter.push_back({id, shape});
            } else {
                rs.created.push_back(id);
                rs.createdAfter.push_back({id, shape});
            }
            running[id] = shape;
        }
        auto op = OperationFactory::create(st.typeId);
        if (!op || !op->deserializeParams(st.params) || !op->rehydrateFromReload(rs, doc))
            fail(st.name + " does not reload as an editable step");
        hist.pushExecuted(std::move(op), doc);
    }
    std::printf("%s\n  read %.0f ms, history %.0f ms, %d steps\n", path.c_str(), read, msSince(t),
                hist.stepCount());

    const int body = doc.getAllBodyIds().front();
    auto edit = [&](const char* what, int step, const std::function<void(Operation&)>& change) {
        change(*const_cast<Operation*>(hist.getStep(step)));
        const auto t0 = Clock::now();
        if (!hist.editStep(step, doc, /*transactional=*/true)) fail(std::string(what) + " was refused");
        const double took = msSince(t0);
        if (!BRepCheck_Analyzer(doc.getBody(body)).IsValid()) fail(std::string(what) + " broke the body");
        std::printf("  %s: %.0f ms, %d faces\n", what, took, faceCount(doc.getBody(body)));
    };
    // The edits of the script, in its order.
    auto lastOf = [&](const char* type) {
        int i = hist.stepCount() - 1;
        while (i > 0 && hist.getStep(i)->typeId() != type) --i;
        return i;
    };
    edit("last fillet 2 to 3 mm", lastOf("fillet"),
         [](Operation& o) { dynamic_cast<FilletOp&>(o).setRadius(3.0); });
    edit("thickness 8 to 10 mm", 0, [](Operation& o) { dynamic_cast<ExtrudeOp&>(o).setDistance(10.0); });
    edit("last thread, pitch 1.5 to 2 mm", lastOf("thread"),
         [](Operation& o) { dynamic_cast<ThreadOp&>(o).setPitch(2.0); });
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc >= 3 && !std::strcmp(argv[1], "--check")) {
        for (int i = 2; i < argc; ++i) check(argv[i]);
        return 0;
    }
    if (argc != 2 && argc != 3) {
        std::fprintf(stderr, "usage: %s <folder> [small|medium|large] | --check <file>...\n", argv[0]);
        return 2;
    }
    for (const Size& s : kSizes) {
        if (argc == 3 && std::strcmp(argv[2], s.name)) continue;
        const auto t = Clock::now();
        Maker(s).make(std::string(argv[1]) + "/speed-" + s.name + ".mzr");
        std::printf("  made in %.1f s\n", msSince(t) / 1000);
    }
    return 0;
}
