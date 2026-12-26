#include "app/UserAxes.h"
#include "ui/LengthField.h"
#include "core/Units.h"
#include "AlignOp.h"
#include <BRepBuilderAPI_Transform.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <imgui.h>
#include "../ui/NumField.h"
#include "../i18n.h"
#include "../i18n.h"

AlignOp::AlignOp() = default;

void AlignOp::setBodyId(int id) {
    m_bodyId = id;
}

void AlignOp::setSourcePoint(const gp_Pnt& pt) {
    m_source = pt;
}

void AlignOp::setTargetPoint(const gp_Pnt& pt) {
    m_target = pt;
}

bool AlignOp::execute(Document& doc) {
    // Emptied BEFORE any early return: a step can fail and stay enabled, and
    // a later rollback calls its undo() - an old record would then write an
    // old shape into a body this run never touched.
    m_record.clear();
    if (m_bodyId < 0) {
        return false;
    }

    try {
        m_record.willChange(doc, m_bodyId);

        // Compute translation vector from source to target
        gp_Vec translation(m_source, m_target);

        gp_Trsf trsf;
        trsf.SetTranslation(translation);

        BRepBuilderAPI_Transform transform(m_record.before, trsf, true);
        transform.Build();
        if (!transform.IsDone()) {
            return false;
        }

        doc.updateBody(m_bodyId, transform.Shape());
        m_record.changed();
        return true;
    } catch (...) {
        return false;
    }
}

bool AlignOp::undo(Document& doc) {
    try {
        // What THIS run did, not what the panel shows now: an unapplied body
        // change must not redirect the undo at another body. True even with
        // nothing to undo - false would stop History::undo mid-chain.
        m_record.undo(doc);
        return true;
    } catch (...) {
        return false;
    }
}

// Transactional edit-state rollback (see Operation::snapshotEditState): a
// doomed replay's execute() may have written the record before failing.
void AlignOp::snapshotEditState() {
    m_editSnap.record = m_record;
    m_editSnap.valid  = true;
}

void AlignOp::restoreEditState() {
    // The snapshot stays: a drag takes one and restores after every refused
    // frame, so restore copies and never consumes it (SplitBodyOp does the
    // same).
    if (!m_editSnap.valid) return;
    m_record = m_editSnap.record;
}

std::string AlignOp::description() const {
    return "Align body " + std::to_string(m_bodyId) + " from " +
           materializr::fmtVec3(m_source.X(), materializr::userYFromWorldZ(m_source.Z()), m_source.Y()) +
           " to " +
           materializr::fmtVec3(m_target.X(), materializr::userYFromWorldZ(m_target.Z()), m_target.Y());
}

void AlignOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Align"));
    ImGui::Separator();

    materializr::inputNumberInt("Body ID", &m_bodyId);

    double sx = m_source.X(), sy = m_source.Y(), sz = m_source.Z();
    double tx = m_target.X(), ty = m_target.Y(), tz = m_target.Z();

    ImGui::Text("%s", materializr::tr("Source Point"));
    if (materializr::lengthField(materializr::tr("Src X"), &sx) ||
        materializr::lengthField(materializr::tr("Src Y"), &sy) ||
        materializr::lengthField(materializr::tr("Src Z"), &sz)) {
        m_source.SetCoord(sx, sy, sz);
    }

    ImGui::Text("%s", materializr::tr("Target Point"));
    if (materializr::lengthField(materializr::tr("Tgt X"), &tx) ||
        materializr::lengthField(materializr::tr("Tgt Y"), &ty) ||
        materializr::lengthField(materializr::tr("Tgt Z"), &tz)) {
        m_target.SetCoord(tx, ty, tz);
    }

    // Show the computed translation
    double dx = tx - sx, dy = ty - sy, dz = tz - sz;
    ImGui::Text(materializr::tr("Translation: (%.3f, %.3f, %.3f)"), dx, materializr::userYFromWorldZ(dz), dy);
}

OperationDiff AlignOp::captureDiff() const {
    // What THIS run changed - not what the settings say now (see BodyRecord.h).
    return m_record.diff();
}

std::string AlignOp::serializeParams() const {
    char buf[220];
    std::snprintf(buf, sizeof(buf),
                  "body=%d;sx=%.9g;sy=%.9g;sz=%.9g;tx=%.9g;ty=%.9g;tz=%.9g",
                  m_bodyId, m_source.X(), m_source.Y(), m_source.Z(),
                  m_target.X(), m_target.Y(), m_target.Z());
    return buf;
}

bool AlignOp::deserializeParams(const std::string& blob) {
    double sx=0, sy=0, sz=0, tx=0, ty=0, tz=0;
    bool any = false;
    size_t pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        std::string key = blob.substr(pos, eq - pos);
        double d = std::atof(blob.substr(eq + 1, end - eq - 1).c_str());
        if      (key == "body") { m_bodyId = static_cast<int>(d); any = true; }
        else if (key == "sx") { sx = d; any = true; }
        else if (key == "sy") { sy = d; any = true; }
        else if (key == "sz") { sz = d; any = true; }
        else if (key == "tx") { tx = d; any = true; }
        else if (key == "ty") { ty = d; any = true; }
        else if (key == "tz") { tz = d; any = true; }
        pos = end + 1;
    }
    m_source = gp_Pnt(sx, sy, sz);
    m_target = gp_Pnt(tx, ty, tz);
    return any;
}

bool AlignOp::rehydrateFromReload(const ReloadState& state, Document&) {
    if (m_bodyId < 0) return false;
    TopoDS_Shape reloadBefore;
    for (const auto& [id, shp] : state.modifiedBefore)
        if (id == m_bodyId) { reloadBefore = shp; break; }
    if (reloadBefore.IsNull()) return false;

    // A reloaded step is a run the file already holds: fill the record from
    // the body ReloadState carried, so undo()/captureDiff() answer for IT
    // whatever the panel does to the settings afterwards. The refusal above
    // returned early and left the record as it was.
    if (state.stepIsOff) m_record.clear();
    else m_record.reloadedChange(m_bodyId, reloadBefore);
    return true;
}
