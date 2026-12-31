#pragma once
#include "gl_common.h"
#include <glm/glm.hpp>

namespace materializr {

class Camera;

enum class GizmoMode { Translate, Rotate, Scale };
// XY / YZ / XZ: the plane handles of the combined Move gizmo (translate
// within that world plane).
enum class GizmoAxis { None, X, Y, Z, XY, YZ, XZ };

struct GizmoResult {
    bool changed = false;
    GizmoMode mode = GizmoMode::Translate;
    GizmoAxis activeAxis = GizmoAxis::None;
    glm::vec3 delta{0};
};

class Gizmo {
public:
    Gizmo();
    ~Gizmo();

    bool initialize();

    // setMode leaves the combined Move gizmo (unless defaultCombined is used).
    void setMode(GizmoMode mode);
    GizmoMode getMode() const;
    // Fusion-style Move: arrows, rotation quarter-arcs and plane squares all
    // at once. Grabbing a handle switches effective mode (getMode) to
    // Translate or Rotate until the next grab.
    void setCombinedMove();
    void setCombinedEnabled(bool on) {
        if (on) m_combined = true;
        else m_combined = false;
    }
    bool isCombined() const { return m_combined; }
    void setEffectiveMode(GizmoMode mode) { m_mode = mode; }

    void setPosition(glm::vec3 pos);
    // Set Pivot orientation (columns = world X, Y, Z directions of the gizmo).
    void setOrientation(const glm::mat3& m) { m_orient = m; }
    const glm::mat3& orientation() const { return m_orient; }
    bool isOriented() const { return m_orient != glm::mat3(1.0f); }
    glm::vec3 axisDir(GizmoAxis a) const {
        const int i = a == GizmoAxis::X ? 0 : a == GizmoAxis::Y ? 1 : 2;
        return m_orient[i];
    }
    void setVisible(bool vis);
    bool isVisible() const;

    void render(const glm::mat4& view, const glm::mat4& projection);

    void renderArrowAlong(const glm::mat4& view, const glm::mat4& projection,
                          glm::vec3 position, glm::vec3 dir, glm::vec3 color);
    void renderRingAbout(const glm::mat4& view, const glm::mat4& projection,
                         glm::vec3 position, glm::vec3 axisDir, glm::vec3 color);
    void renderCubeAlong(const glm::mat4& view, const glm::mat4& projection,
                         glm::vec3 position, glm::vec3 dir, glm::vec3 color);

    GizmoResult handleInput(float mouseX, float mouseY,
                            float vpWidth, float vpHeight,
                            bool mouseDown, bool mouseJustPressed,
                            const Camera& camera);

    void cancelDrag();

private:
    GizmoMode m_mode = GizmoMode::Translate;
    // Off by default; enabled via Settings > Navigation (combinedMoveGizmo).
    bool m_combined = false;
    glm::vec3 m_position{0};
    glm::mat3 m_orient{1.0f};
    bool m_visible = false;

    GizmoMode m_draggingMode = GizmoMode::Translate;
    GizmoAxis m_draggingAxis = GizmoAxis::None;
    GizmoAxis m_hoveredAxis = GizmoAxis::None;
    GizmoMode m_hoveredMode = GizmoMode::Translate;
    glm::vec3 m_lastDragPos{0};
    float m_lastDragAngle = 0.0f;

    unsigned int m_program = 0;
    int m_locMVP = -1;
    int m_locColor = -1;
    int m_locAlpha = -1;

    unsigned int m_arrowVao = 0, m_arrowVbo = 0;
    int m_arrowVertCount = 0;

    unsigned int m_ringVao = 0, m_ringVbo = 0;
    int m_ringVertCount = 0;

    unsigned int m_cubeVao = 0, m_cubeVbo = 0;
    int m_cubeVertCount = 0;

    unsigned int m_planeVao = 0, m_planeVbo = 0;
    int m_planeVertCount = 0;

    unsigned int m_arcVao = 0, m_arcVbo = 0;
    int m_arcVertCount = 0;

    float m_viewH = 0.0f;
    float handleScale(const glm::mat4& view, const glm::mat4& proj, float vpH) const;
    void buildArcMesh();
    void buildArrowMesh();
    void buildRingMesh();
    void buildCubeMesh();
    void buildPlaneMesh();
    bool projectOnPlane(float mx, float my, float vpW, float vpH,
                        const Camera& camera, GizmoAxis plane, glm::vec3& out);
    bool compileShader(unsigned int& shader, unsigned int type, const char* source);

    struct PickResult { GizmoAxis axis; GizmoMode mode; float dist; };
    PickResult pickNearest(float mx, float my, float vpW, float vpH, const Camera& camera);
    glm::vec3 projectOnAxis(float mx, float my, float vpW, float vpH,
                            const Camera& camera, GizmoAxis axis);
    bool ringAngle(float mx, float my, float vpW, float vpH,
                   const Camera& camera, GizmoAxis axis, float& outDeg);
    float screenDistToSegment(glm::vec2 mouse, glm::vec2 a, glm::vec2 b);
    glm::vec2 worldToNDC(glm::vec3 pos, const glm::mat4& vp);
};

} // namespace materializr
