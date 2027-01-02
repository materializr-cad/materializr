#include "SculptFaceController.h"

#include "../core/Document.h"
#include "../core/SelectionManager.h"
#include "../modeling/SculptFaceOp.h"
#include "../ui/LengthField.h"
#include "../touch_mode.h"
#include "../ui_scale.h"
#include "../i18n.h"

#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace materializr {

namespace {

float distToSegment2D(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
    const glm::vec2 ab = b - a;
    const float len2 = glm::dot(ab, ab);
    if (len2 < 1e-6f) return glm::length(p - a);
    const float t = glm::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
    return glm::length(p - (a + ab * t));
}

float gizmoArrowWorldLen(const glm::vec3& camPos, const glm::vec3& origin) {
    // Matches Gizmo::renderArrowAlong(): (kAxisLength + kConeHeight) = 1.2f,
    // gizmoScale() = 0.225f on touch, 0.15f on desktop.
    const float gs = materializr::touchMode() ? 0.225f : 0.15f;
    return std::max(0.01f, glm::length(camPos - origin) * gs) * 1.2f;
}

} // namespace

glm::vec3 SculptFaceController::gizmoOrigin() const {
    if (m_selected.empty()) return glm::vec3(0.0f);
    glm::vec3 sum(0.0f);
    int n = 0;
    for (int idx : m_selected) {
        if (idx < 0 || idx >= m_grid.count()) continue;
        const gp_Pnt p = m_grid.currentPoint(idx);
        sum += glm::vec3(static_cast<float>(p.X()),
                         static_cast<float>(p.Y()),
                         static_cast<float>(p.Z()));
        ++n;
    }
    return n > 0 ? (sum / static_cast<float>(n)) : glm::vec3(0.0f);
}

void SculptFaceController::selectDefaultPoint() {
    m_selected.clear();
    const int ci = m_grid.uCount / 2;
    const int cj = m_grid.vCount / 2;
    const int center = m_grid.index(ci, cj);
    if (!m_grid.isLocked(center)) {
        m_selected.push_back(center);
        return;
    }
    for (int i = 0; i < m_grid.count(); ++i) {
        if (!m_grid.isLocked(i)) {
            m_selected.push_back(i);
            return;
        }
    }
}

void SculptFaceController::pruneLockedSelection() {
    m_selected.erase(
        std::remove_if(m_selected.begin(), m_selected.end(),
                       [&](int idx) { return m_grid.isLocked(idx); }),
        m_selected.end());
    if (m_selected.empty()) selectDefaultPoint();
}

int SculptFaceController::onBegin(const IopContext& ctx) {
    m_face.Nullify();
    m_origBody.Nullify();
    m_origWasSolid = false;
    m_selected.clear();
    m_hoverIdx = -1;
    m_hoverAxis = -1;
    m_dragAxis = -1;
    m_dragAccum = 0.0f;
    m_rawDragAccum = 0.0f;
    m_orientChecked = false;

    int body = -1;
    for (const auto& e : ctx.selection.getSelection()) {
        if (e.type == SelectionType::Face && e.bodyId >= 0 && !e.shape.IsNull()) {
            body = e.bodyId;
            m_face = TopoDS::Face(e.shape);
            break;
        }
    }
    if (body < 0 || m_face.IsNull()) {
        if (ctx.toast) ctx.toast(materializr::tr("Select a face to sculpt first."));
        return -1;
    }
    if (ctx.refuseMesh && ctx.refuseMesh("Sculpt Face")) return -1;

    m_origBody = ctx.doc.getBody(body);
    if (m_origBody.IsNull()) return -1;
    m_origWasSolid = TopExp_Explorer(m_origBody, TopAbs_SOLID).More();

    if (m_perimeter == sculpt::PerimeterMode::SmoothEdgeG1) {
        m_uCount = std::max(m_uCount, 5);
        m_vCount = std::max(m_vCount, 5);
    }
    if (!sculpt::initGrid(m_origBody, m_face, m_uCount, m_vCount, m_perimeter, m_grid)) {
        if (ctx.toast) ctx.toast(materializr::tr("Could not build a NURBS grid on this face."));
        return -1;
    }
    selectDefaultPoint();
    return body;
}

std::unique_ptr<Operation> SculptFaceController::buildOp(const IopContext&) {
    if (m_face.IsNull() || !m_grid.hasAnyDelta()) return nullptr;
    auto op = std::make_unique<SculptFaceOp>();
    op->setBody(bodyId());
    op->setFace(m_face);
    op->setGrid(m_grid.uCount, m_grid.vCount, m_grid.perimeter, m_grid.deltas);
    return op;
}

void SculptFaceController::onCleanup() {
    m_face.Nullify();
    m_origBody.Nullify();
    m_selected.clear();
    m_hoverIdx = -1;
    m_hoverAxis = -1;
    m_dragAxis = -1;
    m_dragAccum = 0.0f;
    m_rawDragAccum = 0.0f;
    m_orientChecked = false;
    m_zebra = false;
    setDraggingHandle(false);
}

void SculptFaceController::onViewportInput(const IopViewport& vp, const IopContext& ctx) {
    if (!active() || !vp.toScreen) return;

    // On open surface/skin bodies, orient the local normal arrow toward the
    // side facing the camera (solids already have outward normals).
    if (!m_orientChecked) {
        m_orientChecked = true;
        if (!m_origWasSolid && !m_selected.empty()) {
            const glm::vec3 toCam = vp.camPos - gizmoOrigin();
            if (glm::dot(m_grid.localFrame[2], toCam) < 0.0f) {
                m_grid.localFrame[2] = -m_grid.localFrame[2];
                m_grid.localFrame[1] = -m_grid.localFrame[1]; // keep right-handed
            }
        }
    }

    const float sc = materializr::uiScale();
    const float arrowPickPx = (materializr::touchMode() ? 22.0f : 12.0f) * sc;
    const float dotPickPx   = (materializr::touchMode() ? 24.0f : 13.0f) * sc;

    auto hitArrow = [&]() -> int {
        if (m_selected.empty()) return -1;
        const glm::vec3 origin = gizmoOrigin();
        const float len = gizmoArrowWorldLen(vp.camPos, origin);
        int bestAxis = -1;
        float bestDist = arrowPickPx;
        for (int a = 0; a < 3; ++a) {
            const glm::vec3 dir = m_grid.localFrame[a];
            glm::vec2 sA, sB;
            // Start hit segment slightly off origin so clicking a dot wins at the hub.
            if (!vp.toScreen(origin + dir * (len * 0.12f), sA)) continue;
            if (!vp.toScreen(origin + dir * len, sB)) continue;
            const float d = distToSegment2D(vp.mouse, sA, sB);
            if (d < bestDist) {
                bestDist = d;
                bestAxis = a;
            }
        }
        return bestAxis;
    };

    auto hitDot = [&]() -> int {
        int bestIdx = -1;
        float bestScore = dotPickPx;
        for (int idx = 0; idx < m_grid.count(); ++idx) {
            const gp_Pnt p = m_grid.currentPoint(idx);
            glm::vec2 s;
            if (!vp.toScreen(glm::vec3(static_cast<float>(p.X()),
                                       static_cast<float>(p.Y()),
                                       static_cast<float>(p.Z())), s)) {
                continue;
            }
            const float d = glm::length(vp.mouse - s);
            if (d < bestScore) {
                bestScore = d;
                bestIdx = idx;
            }
        }
        return bestIdx;
    };

    // Note: onViewportInput only runs while the viewport image itself is hovered
    // (floating panels already suppress it). vp.uiCaptured (io.WantCaptureMouse)
    // is true across the whole viewport window, so do not gate hover/click on it.
    if (m_dragAxis < 0) {
        m_hoverAxis = hitArrow();
        m_hoverIdx = (m_hoverAxis >= 0) ? -1 : hitDot();
    }

    if (vp.clicked) {
        const int ax = hitArrow();
        if (ax >= 0) {
            m_dragAxis = ax;
            m_dragAccum = 0.0f;
            m_rawDragAccum = 0.0f;
            setDraggingHandle(true);
            return;
        }
        const int dot = hitDot();
        if (dot >= 0) {
            if (m_grid.isLocked(dot)) {
                if (ctx.toast) {
                    ctx.toast(materializr::tr("Edge point is locked - switch Perimeter to Unlocked to move it."));
                }
                return;
            }
            const bool multi = ImGui::GetIO().KeyShift || ImGui::GetIO().KeyCtrl;
            if (multi) {
                auto it = std::find(m_selected.begin(), m_selected.end(), dot);
                if (it != m_selected.end()) m_selected.erase(it);
                else m_selected.push_back(dot);
            } else {
                m_selected.clear();
                m_selected.push_back(dot);
            }
            return;
        }
    }

    if (m_dragAxis >= 0 && vp.down && vp.dragAlongAxis) {
        if (glm::length(vp.mouseDelta) > 1e-4f) {
            const glm::vec3 origin = gizmoOrigin();
            const glm::vec3 axis = m_grid.localFrame[m_dragAxis];
            const float rawStep = vp.dragAlongAxis(origin, axis, vp.mouseDelta);
            m_rawDragAccum += rawStep;
            const float target = (ctx.snapToGrid && ctx.gridStep > 1e-4f)
                ? std::round(m_rawDragAccum / ctx.gridStep) * ctx.gridStep
                : m_rawDragAccum;
            const float step = target - m_dragAccum;
            if (std::abs(step) > 1e-5f) {
                m_dragAccum = target;
                const float falloffRadius = (m_softFalloffPct / 100.0f) * 0.85f;
                sculpt::applyDragDelta(m_grid, m_selected,
                                       gp_Vec(axis.x * step, axis.y * step, axis.z * step),
                                       falloffRadius);
                update(ctx);
            }
        }
    } else if (m_dragAxis >= 0 && !vp.down) {
        m_dragAxis = -1;
        setDraggingHandle(false);
    }
}

void SculptFaceController::drawGizmos3D(const IopGizmo3D& g) const {
    if (!active() || m_selected.empty() || !g.arrow) return;
    const glm::vec3 origin = gizmoOrigin();
    // Packed 0xAABBGGRR: Red (Face U), Green (Face V), Blue (Face Normal).
    const unsigned baseCol[3]  = {0xFF3838E0u, 0xFF38C24Du, 0xFFF57538u};
    const unsigned hoverCol[3] = {0xFF7070FFu, 0xFF70F080u, 0xFFFFA570u};
    const unsigned dragCol     = 0xFF1ACCFFu; // gold

    for (int a = 0; a < 3; ++a) {
        unsigned col = baseCol[a];
        if (m_dragAxis == a) col = dragCol;
        else if (m_dragAxis < 0 && m_hoverAxis == a) col = hoverCol[a];
        g.arrow(origin, m_grid.localFrame[a], col);
    }
}

void SculptFaceController::drawOverlay(const IopOverlay& ov) const {
    if (!active() || !ov.toScreen || !ov.line || !ov.disc) return;
    const float sc = materializr::uiScale();

    // Project all grid points once.
    const int n = m_grid.count();
    std::vector<glm::vec2> pts2d(static_cast<size_t>(n));
    std::vector<uint8_t> vis(static_cast<size_t>(n), 0);
    for (int idx = 0; idx < n; ++idx) {
        const gp_Pnt p = m_grid.currentPoint(idx);
        glm::vec2 s;
        if (ov.toScreen(glm::vec3(static_cast<float>(p.X()),
                                  static_cast<float>(p.Y()),
                                  static_cast<float>(p.Z())), s)) {
            pts2d[static_cast<size_t>(idx)] = s;
            vis[static_cast<size_t>(idx)] = 1;
        }
    }

    // Draw U x V control-cage lines.
    const unsigned kCageLine = 0xAAFFF0C8u;
    const float lineW = 1.4f * sc;
    for (int i = 0; i < m_grid.uCount; ++i) {
        for (int j = 0; j < m_grid.vCount; ++j) {
            const int a = m_grid.index(i, j);
            if (!vis[static_cast<size_t>(a)]) continue;
            if (i + 1 < m_grid.uCount) {
                const int b = m_grid.index(i + 1, j);
                if (vis[static_cast<size_t>(b)])
                    ov.line(pts2d[static_cast<size_t>(a)], pts2d[static_cast<size_t>(b)], kCageLine, lineW);
            }
            if (j + 1 < m_grid.vCount) {
                const int b = m_grid.index(i, j + 1);
                if (vis[static_cast<size_t>(b)])
                    ov.line(pts2d[static_cast<size_t>(a)], pts2d[static_cast<size_t>(b)], kCageLine, lineW);
            }
        }
    }

    // Draw control point dots (locked grey, free cyan, hovered yellow, selected orange).
    const unsigned kOutline  = 0xEE181818u;
    const unsigned kWhite    = 0xFFFFFFFFu;
    const unsigned kLocked   = 0xCC7C8592u;
    const unsigned kFree     = 0xFFFFD64Au;
    const unsigned kHover    = 0xFF40EBFFu;
    const unsigned kSelected = 0xFF2090FFu;

    for (int idx = 0; idx < n; ++idx) {
        if (!vis[static_cast<size_t>(idx)]) continue;
        const bool isLocked = m_grid.isLocked(idx);
        const bool isSel = std::find(m_selected.begin(), m_selected.end(), idx) != m_selected.end();
        const bool isHov = (idx == m_hoverIdx);
        const glm::vec2 c = pts2d[static_cast<size_t>(idx)];

        if (isSel) {
            ov.disc(c, 7.6f * sc, kOutline);
            ov.disc(c, 6.4f * sc, kWhite);
            ov.disc(c, 4.8f * sc, kSelected);
        } else if (isHov && !isLocked) {
            ov.disc(c, 7.0f * sc, kOutline);
            ov.disc(c, 5.5f * sc, kHover);
        } else if (isLocked) {
            ov.disc(c, 4.4f * sc, kOutline);
            ov.disc(c, 3.1f * sc, kLocked);
        } else {
            ov.disc(c, 5.8f * sc, kOutline);
            ov.disc(c, 4.4f * sc, kFree);
        }
    }

    // Live drag distance readout.
    if (m_dragAxis >= 0 && ov.label) {
        const char* axisName = (m_dragAxis == 0) ? "U" : (m_dragAxis == 1) ? "V" : "N";
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s: %s", axisName,
                      materializr::fmtLength(m_dragAccum).c_str());
        ov.label(ov.mouse + glm::vec2(14.0f * sc, -14.0f * sc), buf, 0xFF3CC8FFu);
    }
}

void SculptFaceController::panelBody(const IopContext& ctx, bool& changed) {
    ImGui::TextDisabled("%s", materializr::tr("Click dots (Shift+click multi). Drag arrows."));

    // Variable grid density (keeps sculpted shape on change).
    // Higher cap on desktop (50) than touch/mobile (30) so long edges get
    // plenty of points without letting a tablet accidentally build 2500+ poles.
    int newU = m_grid.uCount;
    int newV = m_grid.vCount;
    const int minPts = (m_grid.perimeter == sculpt::PerimeterMode::SmoothEdgeG1) ? 5 : 3;
    const int maxPts = materializr::touchMode() ? 30 : 50;
    auto countStepper = [&](const char* id, const char* label, int& val) {
        ImGui::Text("%s: %d", label, val);
        ImGui::PushID(id);
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        const float h = std::max(ImGui::GetFrameHeight(),
                                 materializr::touchMode() ? 34.0f : 26.0f);
        static const int kSteps[6] = {-10, -5, -1, 1, 5, 10};
        bool first = true;
        for (int delta : kSteps) {
            char b[16];
            std::snprintf(b, sizeof(b), "%+d", delta);
            if (!first) {
                const ImGuiStyle& st = ImGui::GetStyle();
                const float w = ImGui::CalcTextSize(b).x + 2.0f * st.FramePadding.x;
                const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
                if (ImGui::GetItemRectMax().x + st.ItemSpacing.x + w <= right) ImGui::SameLine();
            }
            first = false;
            if (ImGui::Button(b, ImVec2(0.0f, h))) {
                val = std::max(minPts, std::min(maxPts, val + delta));
            }
        }
        ImGui::PopItemFlag();
        ImGui::PopID();
    };
    countStepper("sculptU", materializr::tr("U points"), newU);
    countStepper("sculptV", materializr::tr("V points"), newV);
    if (newU != m_grid.uCount || newV != m_grid.vCount) {
        if (sculpt::resampleGrid(m_origBody, m_face, newU, newV, m_grid)) {
            m_uCount = m_grid.uCount;
            m_vCount = m_grid.vCount;
            selectDefaultPoint();
            changed = true;
        }
    }
    if (m_grid.count() > 400) {
        ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.35f, 1.0f),
                           materializr::tr("High grid density (%d pts) may drag slower."),
                           m_grid.count());
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(materializr::tr("Perimeter"));
    int pMode = static_cast<int>(m_grid.perimeter);
    bool pChanged = false;
    pChanged |= ImGui::RadioButton(materializr::tr("Fixed edge (G0)"), &pMode, 0);
    pChanged |= ImGui::RadioButton(materializr::tr("Smooth edge (G1)"), &pMode, 1);
    pChanged |= ImGui::RadioButton(materializr::tr("Unlocked (move neighbors)"), &pMode, 2);
    if (pChanged) {
        m_perimeter = (pMode == 1) ? sculpt::PerimeterMode::SmoothEdgeG1
                    : (pMode == 2) ? sculpt::PerimeterMode::Unlocked
                                   : sculpt::PerimeterMode::FixedEdgeG0;
        m_grid.perimeter = m_perimeter;
        if (m_perimeter == sculpt::PerimeterMode::SmoothEdgeG1 &&
            (m_grid.uCount < 5 || m_grid.vCount < 5)) {
            sculpt::resampleGrid(m_origBody, m_face,
                                 std::max(5, m_grid.uCount),
                                 std::max(5, m_grid.vCount), m_grid);
            m_uCount = m_grid.uCount;
            m_vCount = m_grid.vCount;
        } else {
            sculpt::updateLockMask(m_origBody, m_face, m_grid);
        }
        pruneLockedSelection();
        changed = true;
    }

    ImGui::Spacing();
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SliderFloat("##sculptFalloff", &m_softFalloffPct, 0.0f, 100.0f,
                       materializr::tr("Soft falloff: %.0f%%"));

    ImGui::Checkbox(materializr::tr("Zebra stripes"), &m_zebra);

    ImGui::Spacing();
    const float halfW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button(materializr::tr("Reset Point"), ImVec2(halfW, 0.0f))) {
        for (int idx : m_selected) {
            if (idx >= 0 && idx < m_grid.count())
                m_grid.deltas[static_cast<size_t>(idx)] = gp_Vec(0, 0, 0);
        }
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Reset All"), ImVec2(halfW, 0.0f))) {
        for (auto& d : m_grid.deltas) d = gp_Vec(0, 0, 0);
        changed = true;
    }

    // Check if zero unlocked points exist on a coarse trimmed face.
    int freeCount = 0;
    for (int i = 0; i < m_grid.count(); ++i) if (!m_grid.isLocked(i)) ++freeCount;
    if (freeCount == 0) {
        ImGui::TextWrapped("%s", materializr::tr(
            "No movable points at this density. Raise U/V points or switch Perimeter to Unlocked."));
    }

    // Warn cleanly if an Unlocked perimeter edit opened a solid into a shell.
    if (m_origWasSolid && m_grid.hasAnyDelta() && bodyId() >= 0) {
        const TopoDS_Shape cur = ctx.doc.getBody(bodyId());
        if (!cur.IsNull() && !TopExp_Explorer(cur, TopAbs_SOLID).More()) {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.30f, 1.0f), "%s",
                               materializr::tr("Perimeter edit opened solid into a surface shell."));
        }
    }
}

} // namespace materializr
