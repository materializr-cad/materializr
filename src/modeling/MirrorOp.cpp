#include "MirrorOp.h"
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <gp_Trsf.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pnt.hxx>
#include <gp_Dir.hxx>
#include <imgui.h>
#include "../i18n.h"
#include <utility>
#include <vector>

MirrorOp::MirrorOp() = default;

void MirrorOp::setBody(int id) {
    m_bodyId = id;
}

void MirrorOp::setPlane(MirrorPlane p) {
    m_plane = p;
}

void MirrorOp::setCustomPlane(const gp_Ax2& ax) {
    m_customPlane = ax;
}

void MirrorOp::setKeepOriginal(bool keep) {
    m_keepOriginal = keep;
}

gp_Ax2 MirrorOp::getMirrorAxis() const {
    gp_Pnt origin(0, 0, 0);
    switch (m_plane) {
        case MirrorPlane::XY:
            return gp_Ax2(origin, gp_Dir(0, 0, 1)); // normal along Z
        case MirrorPlane::XZ:
            return gp_Ax2(origin, gp_Dir(0, 1, 0)); // normal along Y
        case MirrorPlane::YZ:
            return gp_Ax2(origin, gp_Dir(1, 0, 0)); // normal along X
        case MirrorPlane::Custom:
            return m_customPlane;
    }
    return gp_Ax2(origin, gp_Dir(1, 0, 0));
}

bool MirrorOp::execute(Document& doc) {
    // Emptied BEFORE any early return: a step can fail and stay enabled, and
    // a later rollback calls its undo() - an old record would then write an
    // old shape into a body this run never touched.
    m_record.clear();
    if (m_bodyId < 0) {
        return false;
    }

    try {
        if (!m_keepOriginal) m_record.willChange(doc, m_bodyId);
        const TopoDS_Shape prevShape = doc.getBody(m_bodyId);

        // Create mirror transformation
        gp_Trsf trsf;
        trsf.SetMirror(getMirrorAxis());

        BRepBuilderAPI_Transform transform(prevShape, trsf, true);
        transform.Build();
        if (!transform.IsDone()) {
            return false;
        }

        TopoDS_Shape mirroredShape = transform.Shape();

        if (m_keepOriginal) {
            // Reuse prior id on redo to preserve folder/colour/etc. via the
            // Document tombstone restore.
            doc.addOrPutBody(m_mirroredBodyId, mirroredShape, "Mirror");
            m_record.madeBody(m_mirroredBodyId);
        } else {
            // Replace the original body with the mirrored version
            doc.updateBody(m_bodyId, mirroredShape);
            m_record.changed();
            m_mirroredBodyId = -1;
        }

        return true;
    } catch (...) {
        return false;
    }
}

bool MirrorOp::undo(Document& doc) {
    try {
        // What THIS run did, not what the panel shows now: an unapplied flag
        // change must not redirect the undo at another body. True even with
        // nothing to undo - a refused-or-never-run step is done. The mirrored
        // id stays set so a redo's addOrPutBody picks up the tombstone.
        m_record.undo(doc);
        return true;
    } catch (...) {
        return false;
    }
}

std::string MirrorOp::description() const {
    std::string planeStr;
    switch (m_plane) {
        case MirrorPlane::XY: planeStr = "XY"; break;
        case MirrorPlane::XZ: planeStr = "XZ"; break;
        case MirrorPlane::YZ: planeStr = "YZ"; break;
        case MirrorPlane::Custom: planeStr = "Custom"; break;
    }
    return "Mirror across " + planeStr + (m_keepOriginal ? " (keep original)" : "");
}

void MirrorOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Mirror"));
    ImGui::Separator();

    const char* planeItems[] = { "XY", "XZ", "YZ", "Custom" };
    int planeIndex = static_cast<int>(m_plane);
    if (ImGui::Combo(materializr::tr("Mirror Plane"), &planeIndex, planeItems, 4)) {
        m_plane = static_cast<MirrorPlane>(planeIndex);
    }

    ImGui::Checkbox(materializr::tr("Keep Original"), &m_keepOriginal);

    ImGui::Text(materializr::tr("Body ID: %d"), m_bodyId);

    if (m_mirroredBodyId >= 0) {
        ImGui::Text(materializr::tr("Mirrored body ID: %d"), m_mirroredBodyId);
    }
}

OperationDiff MirrorOp::captureDiff() const {
    // What THIS run changed - not what the settings say now (see BodyRecord.h).
    return m_record.diff();
}

std::string MirrorOp::serializeParams() const {
    const gp_Ax3 a(m_customPlane);
    char buf[380];
    std::snprintf(buf, sizeof(buf),
                  "body=%d;mirrored=%d;keep=%d;plane=%d;"
                  "ox=%.9g;oy=%.9g;oz=%.9g;nx=%.9g;ny=%.9g;nz=%.9g;"
                  "xx=%.9g;xy=%.9g;xz=%.9g",
                  m_bodyId, m_mirroredBodyId, m_keepOriginal ? 1 : 0,
                  static_cast<int>(m_plane),
                  a.Location().X(), a.Location().Y(), a.Location().Z(),
                  a.Direction().X(), a.Direction().Y(), a.Direction().Z(),
                  a.XDirection().X(), a.XDirection().Y(), a.XDirection().Z());
    return buf;
}

bool MirrorOp::deserializeParams(const std::string& blob) {
    double v[9] = {0, 0, 0, 0, 0, 1, 1, 0, 0};
    bool any = false;
    int plane = -1;
    size_t pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        std::string key = blob.substr(pos, eq - pos);
        double d = std::atof(blob.substr(eq + 1, end - eq - 1).c_str());
        if      (key == "body")     { m_bodyId = static_cast<int>(d); any = true; }
        else if (key == "mirrored") { m_mirroredBodyId = static_cast<int>(d); any = true; }
        else if (key == "keep")     { m_keepOriginal = d != 0; any = true; }
        else if (key == "plane")    { plane = static_cast<int>(d); any = true; }
        else if (key == "ox") v[0] = d; else if (key == "oy") v[1] = d;
        else if (key == "oz") v[2] = d; else if (key == "nx") v[3] = d;
        else if (key == "ny") v[4] = d; else if (key == "nz") v[5] = d;
        else if (key == "xx") v[6] = d; else if (key == "xy") v[7] = d;
        else if (key == "xz") v[8] = d;
        pos = end + 1;
    }
    try {
        m_customPlane = gp_Ax2(gp_Pnt(v[0], v[1], v[2]),
                               gp_Dir(v[3], v[4], v[5]),
                               gp_Dir(v[6], v[7], v[8]));
    } catch (...) {}
    // Files up to 1.8.1-beta.2 do not name the plane. What they hold is the last
    // plane of its own the step had, even when it was changed to one of the three
    // through the origin afterwards (findPlaneOfOldFile).
    m_planeIsAGuess = false;
    m_planeUnknown = plane < 0 || plane > static_cast<int>(MirrorPlane::Custom);
    if (m_planeUnknown) {
        const bool own = v[0] != 0 || v[1] != 0 || v[2] != 0 ||
                         v[3] != 0 || v[4] != 0 || v[5] != 1;
        m_plane = own ? MirrorPlane::Custom : MirrorPlane::YZ;
    } else {
        m_plane = static_cast<MirrorPlane>(plane);
    }
    return any;
}

namespace {

// Centre and extent of a body, to tell a mirrored twin.
struct Place {
    gp_Pnt centre, lo, hi;
    bool ok = false;
};

Place placeOf(const TopoDS_Shape& s) {
    Place p;
    try {
        GProp_GProps g;
        BRepGProp::VolumeProperties(s, g);
        Bnd_Box b;
        BRepBndLib::AddOptimal(s, b, Standard_False, Standard_False);
        if (b.IsVoid()) return p;
        p.centre = g.CentreOfMass();
        p.lo = b.CornerMin();
        p.hi = b.CornerMax();
        p.ok = true;
    } catch (...) {}
    return p;
}

bool isTwin(const TopoDS_Shape& source, const Place& twin, const gp_Ax2& mirror) {
    gp_Trsf t;
    t.SetMirror(mirror);
    const Place p = placeOf(BRepBuilderAPI_Transform(source, t, true).Shape());
    if (!p.ok) return false;
    const double tol = 1e-3 + 1e-5 * twin.lo.Distance(twin.hi);
    return p.centre.Distance(twin.centre) < tol && p.lo.Distance(twin.lo) < tol &&
           p.hi.Distance(twin.hi) < tol;
}

} // namespace

// An old file: take the plane that turns the source body, as it was at this
// step, into the saved result. The line the step had in the History panel goes
// first where several planes fit, and decides alone for a step that is off and
// has no result. A line that says YZ tells nothing: an old version that had
// reopened the project wrote that for every mirror.
void MirrorOp::findPlaneOfOldFile(const ReloadState& state) {
    if (!m_planeUnknown) return;
    m_planeUnknown = false;

    std::vector<MirrorPlane> order;
    const std::pair<const char*, MirrorPlane> names[] = {
        {"Mirror across XY", MirrorPlane::XY}, {"Mirror across XZ", MirrorPlane::XZ},
        {"Mirror across Custom", MirrorPlane::Custom}};
    for (const auto& [line, plane] : names)
        if (state.description.rfind(line, 0) == 0) order.push_back(plane);
    const bool named = !order.empty();
    order.insert(order.end(), {m_plane, MirrorPlane::YZ, MirrorPlane::XY, MirrorPlane::XZ});

    TopoDS_Shape source, result;
    for (const auto& [id, shp] : state.bodiesBefore)  if (id == m_bodyId) source = shp;
    for (const auto& [id, shp] : state.modifiedAfter) if (id == m_bodyId) result = shp;
    if (result.IsNull() && !state.createdAfter.empty())
        result = state.createdAfter.front().second;
    if (!source.IsNull() && !result.IsNull()) {
        const Place twin = placeOf(result);
        for (MirrorPlane p : order) {
            m_plane = p;
            if (twin.ok && isTwin(source, twin, getMirrorAxis())) return;
        }
    }
    m_plane = order.front();
    m_planeIsAGuess = !named || !result.IsNull();
}

bool MirrorOp::rehydrateFromReload(const ReloadState& state, Document& doc) {
    if (m_bodyId < 0) return false;
    findPlaneOfOldFile(state);
    m_record.clear();
    if (state.stepIsOff) return true;
    // What the saved step DID decides the record, not Keep Original: that flag
    // can have been changed in the panel without Apply before the save.
    for (const auto& [id, shp] : state.modifiedBefore)
        if (id == m_bodyId && !shp.IsNull()) {
            m_record.reloadedChange(id, shp);
            return true;
        }
    if (!m_keepOriginal) return false;   // in-place mirror needs the before shape
    if (m_mirroredBodyId < 0 && !state.created.empty())
        m_mirroredBodyId = state.created.front();
    if (m_mirroredBodyId >= 0) m_record.madeBody(m_mirroredBodyId);
    return true;   // source body is live; execute() re-mirrors it
}

// Transactional edit-state rollback (see Operation::snapshotEditState): a
// doomed replay's execute() empties the record at its start - it and the redo
// id go back here.
void MirrorOp::snapshotEditState() {
    m_editSnap.record = m_record;
    m_editSnap.mirroredBodyId = m_mirroredBodyId;
    m_editSnap.valid = true;
}

void MirrorOp::restoreEditState() {
    // The snapshot stays: a drag takes one and restores after every refused
    // frame, so restore copies and never consumes it (SplitBodyOp does the
    // same).
    if (!m_editSnap.valid) return;
    m_record = m_editSnap.record;
    m_mirroredBodyId = m_editSnap.mirroredBodyId;
}
