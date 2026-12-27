#include "ui/LengthField.h"
#include "RevolveOp.h"
#include "Sketch.h"
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <cstdio>
#include <cstdlib>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <TopoDS.hxx>
#include <imgui.h>
#include <cmath>
#include "../ui/NumField.h"
#include "../i18n.h"
#include "../i18n.h"
#include "../i18n.h"
#include "BoolArgs.h"
#include "../core/OpProgress.h"
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <vector>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

RevolveOp::RevolveOp() = default;

namespace {

// A boolean result worth committing: valid, with at least one solid of real
// volume. A Subtract whose tool runs within a hair of the body's own faces (a
// cavity profile traced from the sketch that already hollows the body) comes
// back "done" with a zero-volume or invalid shell, and committing that wiped
// the body - and every hole downstream - out of the model.
bool usableResult(const TopoDS_Shape& s) {
    if (s.IsNull() || !TopExp_Explorer(s, TopAbs_SOLID).More()) return false;
    try {
        if (!BRepCheck_Analyzer(s).IsValid()) return false;
        GProp_GProps gp;
        BRepGProp::VolumeProperties(s, gp);
        return gp.Mass() > 1e-6;
    } catch (...) { return false; }
}

// Run `op` on (body, tool); if the exact result is unusable, retry once with a
// fuzzy tolerance so near-coincident faces are treated as coincident. Returns
// a null shape when neither run gives a usable result.
//
// `preferFuzzy` is the op's memory of the last run: a tool that needed the
// fuzzy pass once (it hugs the body's own faces) almost always needs it again,
// and the failing exact pass is the slow one - 2.5 s of a 4 s lathe on a
// traced cavity - so every rebuild after the first goes fuzzy-first. If fuzzy
// stops working (the geometry moved apart) the exact pass runs and the flag
// clears.
//
// `progress` (may be null) lets the kernel poll for a cancel mid-boolean - the
// in-sketch cascade budget uses it; a cancelled run is never retried.
TopoDS_Shape robustBoolean(BRepAlgoAPI_BooleanOperation& op, const TopoDS_Shape& body,
                           const TopoDS_Shape& tool,
                           const Handle(materializr::OpProgressBridge)& progress,
                           bool& preferFuzzy) {
    auto range = [&]() {
        return progress.IsNull() ? Message_ProgressRange() : progress->Start();
    };
    auto run = [&](double fuzzy) -> TopoDS_Shape {
        op.SetFuzzyValue(fuzzy);
        op.Build(range());
        if (!progress.IsNull() && progress->cancelled()) return TopoDS_Shape();
        return op.IsDone() && usableResult(op.Shape()) ? op.Shape() : TopoDS_Shape();
    };
    auto cancelled = [&]() { return !progress.IsNull() && progress->cancelled(); };
    materializr::setBooleanShapes(op, body, tool);
    op.SetRunParallel(Standard_True);
    const double kFuzzy = 1.0e-2;
    TopoDS_Shape r = run(preferFuzzy ? kFuzzy : 0.0);
    if (!r.IsNull() || cancelled()) return r;
    r = run(preferFuzzy ? 0.0 : kFuzzy);
    if (!r.IsNull()) {
        preferFuzzy = !preferFuzzy;
        if (preferFuzzy)
            std::fprintf(stderr, "[Lathe] exact boolean unusable; fuzzy (0.01 mm) result kept\n");
        return r;
    }
    if (!cancelled())
        std::fprintf(stderr, "[Lathe] boolean result invalid or empty - step refused\n");
    return TopoDS_Shape();
}

} // namespace

void RevolveOp::setProfile(const TopoDS_Shape& profile) {
    m_profile = profile;
}

void RevolveOp::setAxis(const gp_Ax1& axis) {
    m_axis = axis;
    m_axisOriginX = axis.Location().X();
    m_axisOriginY = axis.Location().Y();
    m_axisOriginZ = axis.Location().Z();
    m_axisDirX = axis.Direction().X();
    m_axisDirY = axis.Direction().Y();
    m_axisDirZ = axis.Direction().Z();
}

void RevolveOp::carryAxis(const gp_Pln& sketchPlane) {
    if (m_haveFrame) {
        const gp_Ax3 &from = m_frame.Position(), &to = sketchPlane.Position();
        const bool same = from.Location().Distance(to.Location()) < 1e-9 &&
                          from.Direction().IsEqual(to.Direction(), 1e-12) &&
                          from.XDirection().IsEqual(to.XDirection(), 1e-12);
        const gp_XYZ dir(m_axisDirX, m_axisDirY, m_axisDirZ);
        if (!same && dir.Modulus() > 1e-10) {
            gp_Trsf moved;
            moved.SetDisplacement(from, to);
            setAxis(gp_Ax1(gp_Pnt(m_axisOriginX, m_axisOriginY, m_axisOriginZ), gp_Dir(dir))
                        .Transformed(moved));
        }
    }
    m_frame = sketchPlane;
    m_haveFrame = true;
}

void RevolveOp::setAngle(double degrees) {
    m_angle = degrees;
}

void RevolveOp::setMode(RevolveMode mode) {
    m_mode = mode;
}

void RevolveOp::setTargetBody(int bodyId) {
    m_targetBodyId = bodyId;
}

bool RevolveOp::execute(Document& doc) {
    // Emptied BEFORE any early return: a step can fail and stay enabled, and
    // a later rollback calls its undo() - an old record would then write an
    // old shape into a body this run never touched.
    m_record.clear();
    if (m_profile.IsNull()) {
        return false;
    }
    if (!m_haveFrame)
        if (const auto sketch = doc.getSketch(m_sketchId)) carryAxis(sketch->getPlane());

    try {
        // Convert degrees to radians
        double angleRad = m_angle * M_PI / 180.0;

        // Reconstruct axis from current UI values
        gp_Pnt origin(m_axisOriginX, m_axisOriginY, m_axisOriginZ);
        double mag = std::sqrt(m_axisDirX * m_axisDirX +
                               m_axisDirY * m_axisDirY +
                               m_axisDirZ * m_axisDirZ);
        if (mag < 1e-10) {
            return false;
        }
        gp_Dir dir(m_axisDirX, m_axisDirY, m_axisDirZ);
        m_axis = gp_Ax1(origin, dir);

        TopoDS_Shape revolvedShape;
        Handle(materializr::OpProgressBridge) progress;
        if (m_progress)
            progress = new materializr::OpProgressBridge(
                [this](float f, const char* l) { return reportProgress(f, l); },
                materializr::tr("Lathe"));

        if (std::abs(m_angle - 360.0) < 1e-6) {
            // Full revolution
            BRepPrimAPI_MakeRevol revol(m_profile, m_axis);
            revol.Build();
            if (!revol.IsDone()) {
                return false;
            }
            revolvedShape = revol.Shape();
        } else {
            // Partial revolution
            BRepPrimAPI_MakeRevol revol(m_profile, m_axis, angleRad);
            revol.Build();
            if (!revol.IsDone()) {
                return false;
            }
            revolvedShape = revol.Shape();
        }

        // Apply boolean mode
        switch (m_mode) {
            case RevolveMode::NewBody: {
                // Reuse prior id on redo so folder/colour/etc. survive
                // through undo+redo via Document's tombstone restore.
                doc.addOrPutBody(m_createdBodyId, revolvedShape, "Lathe");
                m_record.madeBody(m_createdBodyId);
                break;
            }
            case RevolveMode::Union: {
                if (m_targetBodyId < 0) {
                    return false;
                }
                m_record.willChange(doc, m_targetBodyId);
                BRepAlgoAPI_Fuse fuse;
                TopoDS_Shape result = robustBoolean(fuse, m_record.before, revolvedShape, progress,
                                                    m_preferFuzzy);
                if (result.IsNull()) {
                    return false;
                }
                doc.updateBody(m_targetBodyId, result);
                m_record.changed();
                m_createdBodyId = -1;
                break;
            }
            case RevolveMode::Subtract: {
                if (m_targetBodyId < 0) {
                    return false;
                }
                m_record.willChange(doc, m_targetBodyId);
                BRepAlgoAPI_Cut cut;
                TopoDS_Shape result = robustBoolean(cut, m_record.before, revolvedShape, progress,
                                                    m_preferFuzzy);
                if (result.IsNull()) {
                    return false;
                }
                doc.updateBody(m_targetBodyId, result);
                m_record.changed();
                m_createdBodyId = -1;
                break;
            }
            case RevolveMode::Intersect: {
                if (m_targetBodyId < 0) {
                    return false;
                }
                m_record.willChange(doc, m_targetBodyId);
                BRepAlgoAPI_Common common;
                TopoDS_Shape result = robustBoolean(common, m_record.before, revolvedShape, progress,
                                                    m_preferFuzzy);
                if (result.IsNull()) {
                    return false;
                }
                doc.updateBody(m_targetBodyId, result);
                m_record.changed();
                m_createdBodyId = -1;
                break;
            }
        }

        return true;
    } catch (...) {
        return false;
    }
}

bool RevolveOp::undo(Document& doc) {
    try {
        // What THIS run did, not what the panel shows now: an unapplied mode
        // or target change must not redirect the undo at another body. True
        // even with nothing to undo - a refused-or-never-run step is done.
        m_record.undo(doc);
        return true;
    } catch (...) {
        return false;
    }
}

TopoDS_Shape RevolveOp::profileFromSketch(const materializr::Sketch& sk) {
    auto regions = sk.buildRegions();
    const size_t n = regions.size();

    // A region's nesting depth: how many other regions it is the hole-fill of.
    // Region R fills a hole of Q when R's outer boundary IS one of Q's hole
    // wires (same box). Even depth = solid, odd = the hole itself. Two
    // separate contours both sit at depth 0, so both lathe; a ring's hole disc
    // is depth 1 and is skipped, exactly as when only the outermost region was
    // taken.
    auto box = [](const TopoDS_Shape& w, double v[6]) {
        Bnd_Box bb; BRepBndLib::Add(w, bb);
        if (bb.IsVoid()) return false;
        bb.Get(v[0], v[1], v[2], v[3], v[4], v[5]);
        return true;
    };
    auto sameBox = [&](const TopoDS_Shape& a, const TopoDS_Shape& b) {
        double x[6], y[6];
        if (!box(a, x) || !box(b, y)) return false;
        for (int i = 0; i < 6; ++i)
            if (std::abs(x[i] - y[i]) > 1e-4) return false;
        return true;
    };
    // Only what the user drew: a sketch on a body face also carries the host
    // face's leftover, which would otherwise swallow the drawn contour as its hole.
    // (Only for such sketches - drawnRegions() also misses a contour that shares
    // an edge with another one, which is real geometry to lathe.)
    std::vector<bool> inSet(n, true);
    if (!sk.getSourceFace().IsNull()) {
        const std::vector<int> drawn = sk.drawnRegions(regions);
        if (!drawn.empty()) {
            std::fill(inSet.begin(), inSet.end(), false);
            for (int i : drawn) if (i >= 0 && static_cast<size_t>(i) < n) inSet[static_cast<size_t>(i)] = true;
        }
    }
    std::vector<int> parent(n, -1);
    for (size_t r = 0; r < n; ++r) {
        if (!inSet[r] || regions[r].face.IsNull() || regions[r].outerWire.IsNull()) continue;
        for (size_t q = 0; q < n && parent[r] < 0; ++q) {
            if (q == r || !inSet[q]) continue;
            for (const auto& h : regions[q].holeWires)
                if (sameBox(regions[r].outerWire, h)) { parent[r] = static_cast<int>(q); break; }
        }
    }
    BRep_Builder bld;
    TopoDS_Compound comp;
    bld.MakeCompound(comp);
    int count = 0;
    TopoDS_Shape only;
    for (size_t r = 0; r < n; ++r) {
        if (!inSet[r] || regions[r].face.IsNull() || regions[r].outerWire.IsNull()) continue;
        int depth = 0;
        for (int q = parent[r]; q >= 0 && depth < 64; q = parent[static_cast<size_t>(q)]) ++depth;
        if (depth % 2 != 0) continue;
        bld.Add(comp, regions[r].face);
        only = regions[r].face;
        ++count;
    }
    if (count == 0) return TopoDS_Shape();
    return count == 1 ? only : TopoDS_Shape(comp);
}

bool RevolveOp::rebuildProfileFromSketch(Document& doc) {
    if (m_sketchId < 0) return false;
    auto sk = doc.getSketch(m_sketchId);
    if (!sk) return false;
    TopoDS_Shape prof = profileFromSketch(*sk);
    if (prof.IsNull()) return false;
    m_profile = prof;
    carryAxis(sk->getPlane());
    return true;
}

OperationDiff RevolveOp::captureDiff() const {
    // What THIS run changed - not what the settings say now (see BodyRecord.h).
    return m_record.diff();
}

std::string RevolveOp::serializeParams() const {
    // Profile geometry is re-derived from the source sketch on reload; the
    // axis is geometric (origin + direction), so it serialises directly.
    char buf[640];
    std::snprintf(buf, sizeof(buf),
        "sketch=%d;angle=%.6f;mode=%d;target=%d;"
        "ox=%.12g;oy=%.12g;oz=%.12g;dx=%.12g;dy=%.12g;dz=%.12g",
        m_sketchId, m_angle, static_cast<int>(m_mode), m_targetBodyId,
        m_axisOriginX, m_axisOriginY, m_axisOriginZ,
        m_axisDirX, m_axisDirY, m_axisDirZ);
    std::string blob = buf;
    if (m_haveFrame) {
        const gp_Ax3& f = m_frame.Position();
        std::snprintf(buf, sizeof(buf), ";frame=%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g",
                      f.Location().X(), f.Location().Y(), f.Location().Z(),
                      f.Direction().X(), f.Direction().Y(), f.Direction().Z(),
                      f.XDirection().X(), f.XDirection().Y(), f.XDirection().Z());
        blob += buf;
    }
    return blob;
}

bool RevolveOp::deserializeParams(const std::string& blob) {
    bool any = false;
    size_t pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        std::string key = blob.substr(pos, eq - pos);
        std::string val = blob.substr(eq + 1, end - eq - 1);
        double d = std::atof(val.c_str());
        int    i = std::atoi(val.c_str());
        if      (key == "sketch") { m_sketchId = i; any = true; }
        else if (key == "angle")  { m_angle = d; any = true; }
        else if (key == "mode")   { m_mode = static_cast<RevolveMode>(i); any = true; }
        else if (key == "target") { m_targetBodyId = i; any = true; }
        else if (key == "ox")     { m_axisOriginX = d; any = true; }
        else if (key == "oy")     { m_axisOriginY = d; any = true; }
        else if (key == "oz")     { m_axisOriginZ = d; any = true; }
        else if (key == "dx")     { m_axisDirX = d; any = true; }
        else if (key == "dy")     { m_axisDirY = d; any = true; }
        else if (key == "dz")     { m_axisDirZ = d; any = true; }
        else if (key == "frame") {
            double v[9];
            if (std::sscanf(val.c_str(), "%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf", &v[0], &v[1], &v[2],
                            &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]) == 9) {
                try {
                    m_frame = gp_Pln(gp_Ax3(gp_Pnt(v[0], v[1], v[2]), gp_Dir(v[3], v[4], v[5]),
                                            gp_Dir(v[6], v[7], v[8])));
                    m_haveFrame = true;
                } catch (...) {}   // damaged: as a file without it
            }
        }
        pos = end + 1;
    }
    // execute() reconstructs m_axis from the component doubles, so no gp_Ax1
    // rebuild is needed here.
    return any;
}

bool RevolveOp::rehydrateFromReload(const ReloadState& state, Document& doc) {
    if (m_sketchId < 0) return false;
    if (!rebuildProfileFromSketch(doc)) return false;

    // The target's shape before this step, in a local: written to the record
    // only at the end, once every refusal below has passed.
    TopoDS_Shape reloadBefore;

    if (m_mode == RevolveMode::NewBody) {
        if (state.created.empty() && !state.stepIsOff) return false;
        if (!state.created.empty()) m_createdBodyId = state.created.front();
    } else {
        for (const auto& [id, shp] : state.modifiedBefore) {
            if (id == m_targetBodyId) { reloadBefore = shp; break; }
        }
        if (reloadBefore.IsNull()) return false;
    }

    // A reloaded step is a run the file already holds: fill the record from
    // the bodies ReloadState carried, so undo()/captureDiff() answer for IT
    // whatever the panel does to the settings afterwards. Every refusal
    // above returned early and left the record as it was.
    if (state.stepIsOff) m_record.clear();
    else if (m_mode == RevolveMode::NewBody) m_record.madeBody(m_createdBodyId);
    else m_record.reloadedChange(m_targetBodyId, reloadBefore);
    return true;
}

std::string RevolveOp::description() const {
    std::string desc = "Lathe " + std::to_string(static_cast<int>(m_angle)) + " deg";
    switch (m_mode) {
        case RevolveMode::NewBody:   desc += " (New Body)"; break;
        case RevolveMode::Union:     desc += " (Union)"; break;
        case RevolveMode::Subtract:  desc += " (Subtract)"; break;
        case RevolveMode::Intersect: desc += " (Intersect)"; break;
    }
    return desc;
}

void RevolveOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Lathe"));
    ImGui::Separator();

    materializr::inputNumber(materializr::tr("Angle (deg)"), &m_angle, 1.0, 10.0, "%.1f");
    if (m_angle < 0.0) m_angle = 0.0;
    if (m_angle > 360.0) m_angle = 360.0;

    ImGui::Separator();
    ImGui::Text("%s", materializr::tr("Axis Origin"));
    materializr::lengthField(materializr::tr("Origin X"), &m_axisOriginX);
    materializr::lengthField(materializr::tr("Origin Y"), &m_axisOriginY);
    materializr::lengthField(materializr::tr("Origin Z"), &m_axisOriginZ);

    ImGui::Separator();
    ImGui::Text("%s", materializr::tr("Axis Direction"));
    materializr::inputNumber(materializr::tr("Dir X"), &m_axisDirX, 0.1, 1.0, "%g");
    materializr::inputNumber(materializr::tr("Dir Y"), &m_axisDirY, 0.1, 1.0, "%g");
    materializr::inputNumber(materializr::tr("Dir Z"), &m_axisDirZ, 0.1, 1.0, "%g");

    ImGui::Separator();
    const char* modeItems[] = { "New Body", "Union", "Subtract", "Intersect" };
    int modeIndex = static_cast<int>(m_mode);
    if (ImGui::Combo(materializr::tr("Mode"), &modeIndex, modeItems, 4)) {
        m_mode = static_cast<RevolveMode>(modeIndex);
    }

    if (m_mode != RevolveMode::NewBody) {
        materializr::inputNumberInt("Target Body ID", &m_targetBodyId);
    }
}

// Transactional edit-state rollback (see Operation::snapshotEditState): a
// doomed replay's execute() empties the record at its start - it and the redo
// id go back here.
void RevolveOp::snapshotEditState() {
    m_editSnap.record = m_record;
    m_editSnap.createdBodyId = m_createdBodyId;
    m_editSnap.valid = true;
}

void RevolveOp::restoreEditState() {
    // The snapshot stays: a drag takes one and restores after every refused
    // frame, so restore copies and never consumes it (SplitBodyOp does the
    // same).
    if (!m_editSnap.valid) return;
    m_record = m_editSnap.record;
    m_createdBodyId = m_editSnap.createdBodyId;
}
