#include "SculptFaceOp.h"
#include "SubShapeIndex.h"
#include "../i18n.h"

#include <TopoDS.hxx>
#include <imgui.h>
#include <cstdio>
#include <cstdlib>

void SculptFaceOp::setGrid(int uCount, int vCount,
                           materializr::sculpt::PerimeterMode mode,
                           const std::vector<gp_Vec>& deltas)
{
    m_uCount = uCount;
    m_vCount = vCount;
    m_perimeter = mode;
    m_deltas = deltas;
}

bool SculptFaceOp::execute(Document& doc) {
    if (m_bodyId < 0 || m_face.IsNull()) return false;
    try {
        m_previousShape = doc.getBody(m_bodyId);
        if (m_previousShape.IsNull()) return false;

        materializr::sculpt::GridState state;
        if (!materializr::sculpt::initGrid(m_previousShape, m_face,
                                           m_uCount, m_vCount, m_perimeter, state)) {
            return false;
        }
        const int n = state.count();
        for (int i = 0; i < n && i < static_cast<int>(m_deltas.size()); ++i) {
            if (!state.isLocked(i)) state.deltas[static_cast<size_t>(i)] = m_deltas[static_cast<size_t>(i)];
        }

        auto res = materializr::sculpt::applySculpt(m_previousShape, m_face, state);
        m_lastOpenedShell = res.openedShell;
        m_lastMessage = res.message;
        if (!res.ok || res.shape.IsNull()) return false;

        doc.updateBody(m_bodyId, res.shape);
        return true;
    } catch (...) {
        return false;
    }
}

bool SculptFaceOp::undo(Document& doc) {
    if (m_bodyId < 0 || m_previousShape.IsNull()) return false;
    try {
        doc.updateBody(m_bodyId, m_previousShape);
        return true;
    } catch (...) {
        return false;
    }
}

std::string SculptFaceOp::description() const {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "Sculpt face (%dx%d grid)", m_uCount, m_vCount);
    return buf;
}

void SculptFaceOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Sculpt Face"));
    ImGui::Separator();
    ImGui::Text(materializr::tr("Grid: %d x %d"), m_uCount, m_vCount);
    const char* modeStr = "Fixed edge (G0)";
    if (m_perimeter == materializr::sculpt::PerimeterMode::SmoothEdgeG1)
        modeStr = "Smooth edge (G1)";
    else if (m_perimeter == materializr::sculpt::PerimeterMode::Unlocked)
        modeStr = "Unlocked (neighbors)";
    ImGui::Text("%s: %s", materializr::tr("Perimeter"), materializr::tr(modeStr));
    int moved = 0;
    for (const auto& d : m_deltas) if (d.SquareMagnitude() > 1e-12) ++moved;
    ImGui::Text(materializr::tr("Moved points: %d"), moved);
}

OperationDiff SculptFaceOp::captureDiff() const {
    OperationDiff d;
    if (m_bodyId >= 0 && !m_previousShape.IsNull())
        d.modifiedBefore.push_back({m_bodyId, m_previousShape});
    return d;
}

std::string SculptFaceOp::serializeParams() const {
    std::string blob;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "body=%d;nu=%d;nv=%d;lock=%d",
                  m_bodyId, m_uCount, m_vCount, static_cast<int>(m_perimeter));
    blob += buf;
    if (!m_previousShape.IsNull() && !m_face.IsNull()) {
        std::vector<TopoDS_Shape> f{m_face};
        std::string idx = SubShapeIndex::serialize(m_previousShape, f, TopAbs_FACE);
        if (!idx.empty()) blob += ";face=" + idx;
    } else if (m_faceIndex > 0) {
        std::snprintf(buf, sizeof(buf), ";face=%d", m_faceIndex);
        blob += buf;
    }
    std::string dStr;
    for (int i = 0; i < static_cast<int>(m_deltas.size()); ++i) {
        const gp_Vec& v = m_deltas[static_cast<size_t>(i)];
        if (v.SquareMagnitude() <= 1e-14) continue;
        if (!dStr.empty()) dStr += '|';
        std::snprintf(buf, sizeof(buf), "%d:%.6f,%.6f,%.6f", i, v.X(), v.Y(), v.Z());
        dStr += buf;
    }
    if (!dStr.empty()) blob += ";deltas=" + dStr;
    return blob;
}

bool SculptFaceOp::deserializeParams(const std::string& blob) {
    bool any = false;
    m_deltas.clear();
    m_faceIndex = -1;
    std::string deltaBlob;

    size_t pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        const std::string key = blob.substr(pos, eq - pos);
        const std::string val = blob.substr(eq + 1, end - eq - 1);
        if (key == "body") { m_bodyId = std::atoi(val.c_str()); any = true; }
        else if (key == "nu") { m_uCount = std::atoi(val.c_str()); any = true; }
        else if (key == "nv") { m_vCount = std::atoi(val.c_str()); any = true; }
        else if (key == "lock") {
            const int lm = std::atoi(val.c_str());
            m_perimeter = (lm == 1) ? materializr::sculpt::PerimeterMode::SmoothEdgeG1
                        : (lm == 2) ? materializr::sculpt::PerimeterMode::Unlocked
                                    : materializr::sculpt::PerimeterMode::FixedEdgeG0;
            any = true;
        }
        else if (key == "face") {
            auto parsed = SubShapeIndex::parse(val);
            if (!parsed.empty()) { m_faceIndex = parsed.front(); any = true; }
        }
        else if (key == "deltas") { deltaBlob = val; any = true; }
        pos = end + 1;
    }

    if (m_uCount >= 2 && m_vCount >= 2 && m_uCount <= 50 && m_vCount <= 50) {
        m_deltas.assign(static_cast<size_t>(m_uCount * m_vCount), gp_Vec(0, 0, 0));
        size_t dp = 0;
        while (dp < deltaBlob.size()) {
            size_t next = deltaBlob.find('|', dp);
            if (next == std::string::npos) next = deltaBlob.size();
            const std::string item = deltaBlob.substr(dp, next - dp);
            int idx = -1;
            double x = 0.0, y = 0.0, z = 0.0;
            if (std::sscanf(item.c_str(), "%d:%lf,%lf,%lf", &idx, &x, &y, &z) == 4 &&
                idx >= 0 && idx < static_cast<int>(m_deltas.size())) {
                m_deltas[static_cast<size_t>(idx)] = gp_Vec(x, y, z);
            }
            dp = next + 1;
        }
    }
    return any;
}

bool SculptFaceOp::rehydrateFromReload(const ReloadState& state, Document& /*doc*/) {
    if (m_bodyId < 0 || m_faceIndex <= 0) return false;
    m_previousShape.Nullify();
    for (const auto& [id, shp] : state.modifiedBefore) {
        if (id == m_bodyId) { m_previousShape = shp; break; }
    }
    if (m_previousShape.IsNull()) return false;

    std::vector<TopoDS_Shape> resolved;
    if (!SubShapeIndex::resolveAll(m_previousShape, {m_faceIndex},
                                   TopAbs_FACE, resolved) || resolved.empty()) {
        return false;
    }
    m_face = TopoDS::Face(resolved.front());
    return !m_face.IsNull();
}
