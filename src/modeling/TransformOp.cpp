#include "app/UserAxes.h"
#include <type_traits>
#include "ui/LengthField.h"
#include "core/Units.h"
#include "TransformOp.h"
#include "SketchRide.h"
#include "Mate.h"
#include "Sketch.h"
#include "MeshFreeGTransform.h"
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBuilderAPI_ModifyShape.hxx>
#include <gp_Trsf.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Mat.hxx>
#include <gp_XYZ.hxx>
#include <gp_Vec.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pnt.hxx>
#include <gp_Dir.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <BRep_Tool.hxx>
#include <imgui.h>
#include <cmath>
#include <sstream>
#include <cstdio>
#include <cstdlib>
#include "../ui/NumField.h"
#include "../i18n.h"
#include "../i18n.h"
#include "../i18n.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

TransformOp::TransformOp() = default;

void TransformOp::setBodyId(int id) {
    m_bodyId = id;
}

void TransformOp::setType(TransformType type) {
    m_type = type;
}

void TransformOp::setTranslation(double dx, double dy, double dz) {
    m_dx = dx;
    m_dy = dy;
    m_dz = dz;
}

void TransformOp::setRotation(double ax, double ay, double az, double angleDeg) {
    m_ax = ax;
    m_ay = ay;
    m_az = az;
    m_angle = angleDeg;
}

void TransformOp::setScale(double factor) {
    m_scale = factor;
    m_nonUniform = false;
}

void TransformOp::setScaleXYZ(double sx, double sy, double sz) {
    m_sx = sx;
    m_sy = sy;
    m_sz = sz;
    m_nonUniform = true;
}

void TransformOp::setCenter(double cx, double cy, double cz) {
    m_cx = cx;
    m_cy = cy;
    m_cz = cz;
}

bool TransformOp::execute(Document& doc) {
    // Emptied BEFORE any early return: a step can fail and stay enabled, and
    // a later rollback calls its undo() - an old record would then write an
    // old shape into a body this run never touched.
    m_record.clear();
    // A body placed by a mate has its position owned by the mate solve. A
    // direct transform here would be silently undone the next time the solver
    // runs, which reads as the app ignoring the user, so refuse it and let the
    // caller offer the mate's offset instead. Operation carries no error
    // string; ops signal refusal by returning false.
    // Not during replay: this same op may have been recorded before the mate
    // existed, and refusing it there marks the step failed and loses the
    // geometry it applied.
    if (!doc.isReplaying() && materializr::bodyIsMatePlaced(doc, m_bodyId)) return false;

    if (m_bodyId < 0) {
        return false;
    }

    try {
        // Shape and input face lineage, for undo: updateBody wipes the
        // lineage, and a partial replay never re-runs the op that minted it.
        m_record.willChange(doc, m_bodyId);
        // Same for sketch planes anchored to this body - they follow the
        // host face/body through Translate / Rotate so sketches drawn on it
        // stay registered to "where they were drawn" even after a move.
        // Scale is deliberately skipped: it changes physical dimensions, which
        // a dimension-driven sketch shouldn't silently absorb. Effectively the
        // sketch detaches on Scale.
        // Link model (2026-06): a body move no longer AUTO-drags its source
        // sketch (that auto-propagation caused the edit-after-move double-
        // transform). Instead the gizmo commit explicitly lists the sketches that
        // should ride along - a unison move (body + its driving sketch moved
        // together). Capture their current planes so the apply loop below
        // transforms them by the same rigid trsf, and undo restores them. This
        // keeps the unison move a single atomic op: the sketch always follows.
        m_previousSketchPlanes.clear();
        for (int sid : m_followSketchIds)
            if (auto sk = doc.getSketch(sid))
                m_previousSketchPlanes.push_back({sid, sk->getPlane()});

        // De-link any sketches this body-only move broke from the body. Capture
        // their prior detached state once so undo can restore the link.
        if (!m_detachSketchIds.empty() && !m_haveDetachBefore) {
            for (int sid : m_detachSketchIds)
                if (auto sk = doc.getSketch(sid))
                    m_detachBefore.push_back({sid, sk->isDetachedFromBody()});
            m_haveDetachBefore = true;
        }
        // De-link together with the move, so a refused run leaves the link alone:
        // undo() does nothing for a run that is not in the document.
        auto commit = [&](const TopoDS_Shape& moved) {
            doc.updateBody(m_bodyId, moved);
            m_record.changed();
            for (int sid : m_detachSketchIds)
                if (auto sk = doc.getSketch(sid)) sk->setDetachedFromBody(true);
        };

        // Reloaded legacy step: apply the reconstructed rigid transform straight
        // to the LIVE body so any upstream edit (a fillet on this body) survives.
        // Rigid/affine move: carry face lineage 1:1 through the transform
        // (the builder maps each input face to its moved twin). Used by every
        // build path below - without it a transform severs the ancestry chain
        // a downstream fillet/chamfer resolves its edges through.
        auto carryFaceIds = [&](const auto& tf) {
            if (m_record.faceIds.empty()) return;
            materializr::topo::FaceIdMap moved;
            for (auto& e : m_record.faceIds) {
                try {
                    TopoDS_Shape nf = tf.ModifiedShape(e.face);
                    if (!nf.IsNull()) moved.push_back({nf, e.ids});
                } catch (...) {}
            }
            doc.setBodyFaceIds(m_bodyId, std::move(moved));
        };

        if (m_useRawTrsf) {
            BRepBuilderAPI_Transform tf(m_record.before, m_rawTrsf, true);
            tf.Build();
            if (!tf.IsDone()) return false;
            commit(tf.Shape());
            carryFaceIds(tf);
            for (const auto& [sid, prevPln] : m_previousSketchPlanes) {
                auto sk = doc.getSketch(sid);
                if (sk) sk->setPlane(prevPln.Transformed(m_rawTrsf));
                doc.moveCascadeSketchOverride(sid, m_rawTrsf);
            }
            return true;
        }

        gp_Pnt center(m_cx, m_cy, m_cz);

        // Non-uniform scale needs a general transform (gp_Trsf can't); scale each
        // axis about the centre with gp_GTrsf (translation keeps the centre fixed).
        // The Scale panel and gizmo always arrive here through setScaleXYZ,
        // Uniform ticked or not. Equal factors are an exact gp_Trsf scale: the
        // gp_Trsf branch below keeps analytic surfaces and skips the NURBS
        // rebuild entirely.
        const bool scaleXYZ = (m_type == TransformType::Scale && m_nonUniform);
        const bool uniformXYZ = scaleXYZ &&
            std::abs(m_sx - m_sy) < 1e-9 && std::abs(m_sx - m_sz) < 1e-9;
        if (scaleXYZ && !uniformXYZ) {
            gp_GTrsf gt;
            gt.SetVectorialPart(gp_Mat(m_sx, 0, 0, 0, m_sy, 0, 0, 0, m_sz));
            gt.SetTranslationPart(gp_XYZ(m_cx - m_sx * m_cx,
                                         m_cy - m_sy * m_cy,
                                         m_cz - m_sz * m_cz));
            materializr::MeshFreeGTransform gtf(m_record.before, gt);
            if (!gtf.IsDone()) return false;
            commit(gtf.Shape());
            carryFaceIds(gtf);
            return true;
        }

        gp_Trsf trsf;
        switch (m_type) {
            case TransformType::Translate: {
                trsf.SetTranslation(gp_Vec(m_dx, m_dy, m_dz));
                break;
            }
            case TransformType::Rotate: {
                double angleRad = m_angle * M_PI / 180.0;
                gp_Ax1 axis(center, gp_Dir(m_ax, m_ay, m_az));
                trsf.SetRotation(axis, angleRad);
                break;
            }
            case TransformType::Scale: {
                trsf.SetScale(center, uniformXYZ ? m_sx : m_scale);
                break;
            }
        }

        BRepBuilderAPI_Transform transform(m_record.before, trsf, true);
        transform.Build();
        if (!transform.IsDone()) {
            return false;
        }

        commit(transform.Shape());
        carryFaceIds(transform);

        // Propagate the SAME gp_Trsf to every sketch anchored to this body
        // so the sketch's plane (and therefore its 2D coordinate frame)
        // stays glued to the body's face. The sketch's own 2D points are
        // already in plane-local coordinates, so transforming just the
        // plane is enough to keep the world-space sketch geometry aligned.
        // (Not for a panel/gizmo scale routed here as uniformXYZ: that path
        // never moved sketches when it ran through GTransform, keep it so.)
        if (!uniformXYZ)
        for (const auto& [sid, prevPln] : m_previousSketchPlanes) {
            auto sk = doc.getSketch(sid);
            if (!sk) continue;
            gp_Pln newPln = prevPln; // copy
            newPln.Transform(trsf);
            sk->setPlane(newPln);
            doc.moveCascadeSketchOverride(sid, trsf);
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool TransformOp::rigidMotion(gp_Trsf& out) const {
    if (m_useRawTrsf) {
        out = m_rawTrsf;
        return std::abs(out.ScaleFactor() - 1.0) < 1e-6;
    }
    if (m_type == TransformType::Translate) {
        out.SetTranslation(gp_Vec(m_dx, m_dy, m_dz));
        return true;
    }
    if (m_type != TransformType::Rotate || gp_XYZ(m_ax, m_ay, m_az).Modulus() < 1e-9) return false;
    out.SetRotation(gp_Ax1(gp_Pnt(m_cx, m_cy, m_cz), gp_Dir(m_ax, m_ay, m_az)), m_angle * M_PI / 180.0);
    return true;
}

bool TransformOp::undo(Document& doc) {
    try {
        // What THIS run did, not what the panel shows now: an unapplied body
        // change must not redirect the undo at another body. True even with
        // nothing to undo - false would stop History::undo mid-chain.
        const bool hadRun = m_record.applied;
        m_record.undo(doc);
        if (!hadRun) return true;

        // Restore the sketch planes we snapshotted in execute(). Even if
        // some sketches have been removed since, we just skip the missing
        // ones - restoration is best-effort.
        for (const auto& [sid, prevPln] : m_previousSketchPlanes) {
            auto sk = doc.getSketch(sid);
            if (sk) sk->setPlane(prevPln);
        }
        // Re-link sketches this move had de-linked.
        for (const auto& [sid, wasDetached] : m_detachBefore)
            if (auto sk = doc.getSketch(sid)) sk->setDetachedFromBody(wasDetached);
        return true;
    } catch (...) {
        return false;
    }
}

// Transactional edit-state rollback (see Operation::snapshotEditState): a
// doomed replay's execute() may have written the record before failing.
void TransformOp::snapshotEditState() {
    m_editSnap.record              = m_record;
    m_editSnap.previousSketchPlanes = m_previousSketchPlanes;
    m_editSnap.detachBefore        = m_detachBefore;
    m_editSnap.haveDetachBefore    = m_haveDetachBefore;
    m_editSnap.valid               = true;
}

void TransformOp::restoreEditState() {
    // The snapshot stays: a drag takes one and restores after every refused
    // frame, so restore copies and never consumes it (SplitBodyOp does the
    // same).
    if (!m_editSnap.valid) return;
    m_record               = m_editSnap.record;
    m_previousSketchPlanes = m_editSnap.previousSketchPlanes;
    m_detachBefore         = m_editSnap.detachBefore;
    m_haveDetachBefore     = m_editSnap.haveDetachBefore;
}

std::string TransformOp::description() const {
    switch (m_type) {
        case TransformType::Translate:
            // Shown in the user's axes (app/UserAxes.h), like the Move/Rotate dialogs.
            return "Translate " + materializr::fmtVec3(m_dx, materializr::userYFromWorldZ(m_dz), m_dy);
        case TransformType::Rotate:
            return "Rotate " + std::to_string(m_angle) + " deg around (" +
                   std::to_string(m_ax) + ", " + std::to_string(materializr::userYFromWorldZ(m_az)) + ", " +
                   std::to_string(m_ay) + ")";
        case TransformType::Scale: {
            // The panel and gizmo set per-axis factors, never m_scale.
            char buf[96];
            if (!m_nonUniform)
                std::snprintf(buf, sizeof(buf), "Scale %.4g%%", m_scale * 100.0);
            else if (std::abs(m_sx - m_sy) < 1e-9 && std::abs(m_sx - m_sz) < 1e-9)
                std::snprintf(buf, sizeof(buf), "Scale %.4g%%", m_sx * 100.0);
            else
                std::snprintf(buf, sizeof(buf), "Scale (%.4g%%, %.4g%%, %.4g%%)",
                              m_sx * 100.0, m_sy * 100.0, m_sz * 100.0);
            return buf;
        }
    }
    return "Transform";
}

void TransformOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Transform"));
    ImGui::Separator();

    const char* typeItems[] = { "Translate", "Rotate", "Scale" };
    int typeIndex = static_cast<int>(m_type);
    if (ImGui::Combo(materializr::tr("Type"), &typeIndex, typeItems, 3)) {
        m_type = static_cast<TransformType>(typeIndex);
    }

    materializr::inputNumberInt("Body ID", &m_bodyId);

    switch (m_type) {
        case TransformType::Translate:
            // User axes (app/UserAxes.h): user Y = world -Z, user Z = world Y.
            materializr::lengthField("X", &m_dx);
            {
                auto userY = static_cast<std::decay_t<decltype(m_dz)>>(materializr::userYFromWorldZ(m_dz));
                if (materializr::lengthField("Y", &userY)) m_dz = -userY;
            }
            materializr::lengthField("Z", &m_dy);
            break;
        case TransformType::Rotate:
            materializr::inputNumber(materializr::tr("Axis X"), &m_ax, 0.1, 1.0, "%g");
            {
                auto userY = static_cast<std::decay_t<decltype(m_az)>>(materializr::userYFromWorldZ(m_az));
                if (materializr::inputNumber(materializr::tr("Axis Y"), &userY, 0.1, 1.0, "%g")) m_az = -userY;
            }
            materializr::inputNumber(materializr::tr("Axis Z"), &m_ay, 0.1, 1.0, "%g");
            materializr::inputNumber(materializr::tr("Angle (deg)"), &m_angle, 1.0, 15.0, "%.1f");
            break;
        case TransformType::Scale:
            materializr::inputNumber(materializr::tr("Scale Factor"), &m_scale, 0.1, 0.5, "%g");
            break;
    }
}

OperationDiff TransformOp::captureDiff() const {
    // What THIS run changed - not what the settings say now (see BodyRecord.h).
    return m_record.diff();
}

std::string TransformOp::serializeParams() const {
    char buf[320];
    if (m_useRawTrsf) {
        std::snprintf(buf, sizeof(buf),
            "body=%d;raw=%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g",
            m_bodyId,
            m_rawTrsf.Value(1,1), m_rawTrsf.Value(1,2), m_rawTrsf.Value(1,3), m_rawTrsf.Value(1,4),
            m_rawTrsf.Value(2,1), m_rawTrsf.Value(2,2), m_rawTrsf.Value(2,3), m_rawTrsf.Value(2,4),
            m_rawTrsf.Value(3,1), m_rawTrsf.Value(3,2), m_rawTrsf.Value(3,3), m_rawTrsf.Value(3,4));
        return buf;
    }
    std::snprintf(buf, sizeof(buf),
        "body=%d;type=%d;dx=%.9g;dy=%.9g;dz=%.9g;ax=%.9g;ay=%.9g;az=%.9g;angle=%.9g;"
        "scale=%.9g;sx=%.9g;sy=%.9g;sz=%.9g;nu=%d;cx=%.9g;cy=%.9g;cz=%.9g",
        m_bodyId, static_cast<int>(m_type), m_dx, m_dy, m_dz, m_ax, m_ay, m_az, m_angle,
        m_scale, m_sx, m_sy, m_sz, m_nonUniform ? 1 : 0, m_cx, m_cy, m_cz);
    std::string blob = buf;
    // The sketches that rode along and the links this move cut. Without them an undo
    // after a reopen left the sketches at the new place, and the steps built from them
    // looked for their outline there (see SketchesAtStep).
    if (!m_previousSketchPlanes.empty())
        blob += ";ride=" + materializr::sketchPlanesText(m_previousSketchPlanes);
    if (!m_detachSketchIds.empty()) {
        blob += ";cut=";
        for (size_t i = 0; i < m_detachSketchIds.size(); ++i) {
            bool was = false;
            for (const auto& [sid, before] : m_detachBefore)
                if (sid == m_detachSketchIds[i]) was = before;
            blob += (i ? " " : "") + std::to_string(m_detachSketchIds[i]) + (was ? " 1" : " 0");
        }
    }
    return blob;
}

bool TransformOp::deserializeParams(const std::string& blob) {
    bool any = false;
    size_t pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        std::string k = blob.substr(pos, eq - pos);
        std::string v = blob.substr(eq + 1, end - eq - 1);
        auto d = [&]{ return std::atof(v.c_str()); };
        if      (k == "body")  { m_bodyId = std::atoi(v.c_str()); any = true; }
        else if (k == "type")  { int t = std::atoi(v.c_str());
                                 if (t >= 0 && t <= 2) m_type = static_cast<TransformType>(t); any = true; }
        else if (k == "ride")  {
            m_filePlanes = materializr::parseSketchPlanes(v);
            m_followSketchIds.clear();
            for (const auto& ride : m_filePlanes) m_followSketchIds.push_back(ride.first);
        }
        else if (k == "cut")   {
            m_detachSketchIds.clear();
            m_fileDetachBefore.clear();
            std::istringstream in(v);
            int sid = -1, was = 0;
            while (in >> sid >> was) {
                m_detachSketchIds.push_back(sid);
                m_fileDetachBefore.push_back({sid, was != 0});
            }
        }
        else if (k == "dx")    { m_dx = d(); any = true; }
        else if (k == "dy")    { m_dy = d(); any = true; }
        else if (k == "dz")    { m_dz = d(); any = true; }
        else if (k == "ax")    { m_ax = d(); any = true; }
        else if (k == "ay")    { m_ay = d(); any = true; }
        else if (k == "az")    { m_az = d(); any = true; }
        else if (k == "angle") { m_angle = d(); any = true; }
        else if (k == "scale") { m_scale = d(); any = true; }
        else if (k == "sx")    { m_sx = d(); any = true; }
        else if (k == "sy")    { m_sy = d(); any = true; }
        else if (k == "sz")    { m_sz = d(); any = true; }
        else if (k == "nu")    { m_nonUniform = std::atoi(v.c_str()) != 0; any = true; }
        else if (k == "cx")    { m_cx = d(); any = true; }
        else if (k == "cy")    { m_cy = d(); any = true; }
        else if (k == "cz")    { m_cz = d(); any = true; }
        else if (k == "raw")   {
            double m[12] = {0}; int n = 0; size_t p = 0;
            while (n < 12 && p < v.size()) {
                size_t c = v.find(',', p);
                if (c == std::string::npos) c = v.size();
                m[n++] = std::atof(v.substr(p, c - p).c_str());
                p = c + 1;
            }
            if (n == 12) {
                m_rawTrsf.SetValues(m[0],m[1],m[2],m[3], m[4],m[5],m[6],m[7], m[8],m[9],m[10],m[11]);
                m_useRawTrsf = true; any = true;
            }
        }
        pos = end + 1;
    }
    return any;
}

bool TransformOp::rehydrateFromReload(const ReloadState& state, Document& /*doc*/) {
    if (m_bodyId < 0) return false;
    TopoDS_Shape reloadBefore;
    for (const auto& [id, shp] : state.modifiedBefore)
        if (id == m_bodyId) { reloadBefore = shp; break; }
    if (reloadBefore.IsNull()) return false;

    // A reloaded step is a run the file already holds: fill the record from
    // the body ReloadState carried, so undo()/captureDiff() answer for IT
    // whatever the panel does to the settings afterwards. The refusals above
    // returned early and left the record as it was.
    if (state.stepIsOff) m_record.clear();
    else {
        m_record.reloadedChange(m_bodyId, reloadBefore);
        m_previousSketchPlanes = m_filePlanes;
        m_detachBefore = m_fileDetachBefore;
        m_haveDetachBefore = !m_detachBefore.empty();
    }
    return true;
}

bool TransformOp::rigidTrsfBetween(const TopoDS_Shape& before,
                                   const TopoDS_Shape& after, gp_Trsf& out) {
    if (before.IsNull() || after.IsNull()) return false;
    TopTools_IndexedMapOfShape vb, va;
    TopExp::MapShapes(before, TopAbs_VERTEX, vb);
    TopExp::MapShapes(after,  TopAbs_VERTEX, va);
    const int n = vb.Extent();
    if (n < 3 || va.Extent() != n) return false;  // not congruent / too few points
    auto Pb = [&](int i){ return BRep_Tool::Pnt(TopoDS::Vertex(vb.FindKey(i))); };
    auto Pa = [&](int i){ return BRep_Tool::Pnt(TopoDS::Vertex(va.FindKey(i))); };

    // Three vertices that form a non-degenerate triangle in `before`.
    gp_Pnt b0 = Pb(1), a0 = Pa(1);
    int i1 = -1;
    for (int i = 2; i <= n; ++i) if (Pb(i).Distance(b0) > 1e-6) { i1 = i; break; }
    if (i1 < 0) return false;
    gp_Pnt b1 = Pb(i1), a1 = Pa(i1);
    gp_Vec v01(b0, b1);
    int i2 = -1;
    for (int i = 2; i <= n; ++i) {
        if (i == i1) continue;
        gp_Vec v0i(b0, Pb(i));
        if (v01.Crossed(v0i).Magnitude() > 1e-6) { i2 = i; break; }
    }
    if (i2 < 0) return false;
    gp_Pnt b2 = Pb(i2), a2 = Pa(i2);

    auto frame = [](const gp_Pnt& o, const gp_Pnt& x, const gp_Pnt& y) {
        gp_Vec vx(o, x), vy(o, y), vz = vx.Crossed(vy);
        return gp_Ax3(o, gp_Dir(vz), gp_Dir(vx));
    };
    try {
        out.SetDisplacement(frame(b0, b1, b2), frame(a0, a1, a2));
    } catch (...) { return false; }

    // Verify it actually maps before→after (rejects non-rigid changes / scale).
    if (b0.Transformed(out).Distance(a0) > 1e-3) return false;
    if (b1.Transformed(out).Distance(a1) > 1e-3) return false;
    if (b2.Transformed(out).Distance(a2) > 1e-3) return false;
    return true;
}
