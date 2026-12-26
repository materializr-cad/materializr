#pragma once
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class Document;
class SelectionManager;
class History;
struct SelectionEntry;   // global namespace, like SelectionManager itself

namespace materializr {

class ItemsPanel {
public:
    ItemsPanel();

    void setDocument(Document* doc);
    void setBodyDirtyCallback(std::function<void(int)> cb) { m_markBodyDirty = std::move(cb); }
    void setSelectionManager(SelectionManager* sel);
    void setHistory(History* hist);
    // The sketch currently being drawn, if any, can appear as a normal row
    // here the moment a mid-edit save registers it with the Document - but
    // it's still live in Application::m_activeSketch, uncoordinated with this
    // panel. Delete/Edit Sketch on that row would desync the two (stale
    // m_activeSketchId, clobbered undo floor); gate them while it's active.
    void setActiveSketchContext(bool inSketchMode, int activeSketchId) {
        m_sketchModeActive = inSketchMode;
        m_activeSketchId = activeSketchId;
    }

    // While a live operation is open, the menu entries that change steps or
    // delete items stay off.
    void setHistoryLocked(bool locked) { m_historyLocked = locked; }

    // The Multi toggle (touch stand-in for holding Ctrl). The viewport forces
    // io.KeyCtrl on only inside its own scope, so without this the rows here
    // never saw it and Multi did nothing in the Bodies / Sketches lists.
    void setMultiSelectArmed(bool armed) { m_multiArmed = armed; }

    // True if the panel was hovered last frame - the touch input layer uses this
    // to arm long-press (right-click) over the panel's rows for their context
    // menus, the same way it does over the viewport.
    // False when the list is not on screen; it used to keep its last answer there.
    bool isHovered() const;
    // Called whenever a rename / non-history mutation happens so the
    // Application can mark the project dirty (otherwise closing without a
    // manual Save silently drops the change).
    void setDirtyCallback(std::function<void()> cb) { m_markDirty = std::move(cb); }
    // Called when the user picks "Export STL…" from a body's context menu.
    // ItemsPanel doesn't own STL I/O, so the Application wires this up to
    // route the click into its own per-body export flow.
    void setExportStlCallback(std::function<void(int)> cb) { m_exportStl = std::move(cb); }
    // The formats the "Export" submenu offers, in menu order, from the plugin
    // registry - a new export plugin shows up here without touching this
    // panel. The callback below gets the bodies to export (the whole
    // selection when the clicked body is part of one) and the chosen name.
    // A PROVIDER, not a fixed list: the panel is wired up before the plugins
    // register their IO formats, so anything captured at wiring time would be
    // empty forever. Asked at menu-open instead, which also survives any
    // future re-ordering of startup.
    void setExportFormatsProvider(std::function<std::vector<std::string>()> p) {
        m_exportFormats = std::move(p);
    }
    void setExportBodiesCallback(
        std::function<void(const std::vector<int>&, const std::string&)> cb) {
        m_exportBodies = std::move(cb);
    }
    // "Export to New Project" on a body's context menu - routes to
    // Application::exportBodiesToNewProject, which opens the parts in a new
    // tab as an unsaved project. Takes the whole body selection, same rule
    // as the Export submenu.
    void setExportToProjectCallback(
        std::function<void(const std::vector<int>&)> cb) {
        m_exportToProject = std::move(cb);
    }
    // The other open tabs, as (session index, display label) pairs, for a
    // body's "Send to Open Project" submenu - a PROVIDER, not a captured
    // list, because tabs open/close/rename while the app runs and this menu
    // is asked fresh each time it opens. Excludes the active tab.
    void setOpenTabsProvider(
        std::function<std::vector<std::pair<size_t, std::string>>()> p) {
        m_openTabsProvider = std::move(p);
    }
    // Called when the user picks a tab off that submenu. Routes to
    // Application::sendBodiesToTab, which switches to the chosen tab, drops
    // baked copies of the bodies in at their original coordinates, and
    // selects the arrivals so the move gizmo comes up immediately - the
    // point of this flow is picking where they land, not just having them
    // exist somewhere in that project.
    void setSendToTabCallback(
        std::function<void(const std::vector<int>&, size_t)> cb) {
        m_sendToTab = std::move(cb);
    }
    // Called when the user picks "Edit Sketch" from a sketch's right-click
    // menu. Routes to Application::editSketch which enters sketch mode on
    // that sketch - the only way to re-enter a sketch that was created in
    // a previous session.
    void setEditSketchCallback(std::function<void(int)> cb) { m_editSketch = std::move(cb); }
    // Called when the user picks "Export as SVG…" from a sketch's right-click
    // menu. Routes to Application::exportSketchAsSvg (1:1-mm polyline SVG for
    // laser / 2.5D CNC). Sketch-only by design - a File-menu export would also
    // catch non-planar geometry, which SVG can't represent.
    void setExportSketchSvgCallback(std::function<void(int)> cb) { m_exportSketchSvg = std::move(cb); }
    void setExportSketchDxfCallback(std::function<void(int)> cb) { m_exportSketchDxf = std::move(cb); }
    // "Export to New Project" / "Send to Open Project" on a sketch's context
    // menu - same flows as the body versions above (setExportToProjectCallback
    // / setSendToTabCallback), routed separately because Application copies a
    // Sketch, not a body shape. Shares m_openTabsProvider with the body menu.
    void setExportSketchToProjectCallback(
        std::function<void(const std::vector<int>&)> cb) {
        m_exportSketchToProject = std::move(cb);
    }
    void setSendSketchToTabCallback(
        std::function<void(const std::vector<int>&, size_t)> cb) {
        m_sendSketchToTab = std::move(cb);
    }
    // Called when the user picks "Duplicate Sketch" - makes an independent copy.
    // Routes to Application::duplicateSketch.
    void setDeleteSketchCallback(std::function<void(int)> cb) { m_deleteSketch = std::move(cb); }
    void setDuplicateSketchCallback(std::function<void(int)> cb) { m_duplicateSketch = std::move(cb); }
    // Called when the user picks "Combine sketches" - merges the selected
    // coplanar sketches into the first. Routes to Application::combineSketches.
    void setCombineSketchesCallback(std::function<void(const std::vector<int>&)> cb) {
        m_combineSketches = std::move(cb);
    }
    // Called when the user picks "Rotate About Axis…" from a construction
    // plane's right-click menu. Routes to Application, which opens the
    // rotate-plane-about-axis popup targeting the given plane id.
    void setRotatePlaneCallback(std::function<void(int)> cb) { m_rotatePlane = std::move(cb); }
    // Plane context menu "Move...": the host arms the Move gizmo + typed panel.
    void setMovePlaneCallback(std::function<void(int)> cb) { m_movePlane = std::move(cb); }
    // Called when the user picks "Set Up Tracing Planes" from a mesh body's
    // right-click menu. Routes to Application::beginMeshTraceSetup.
    void setMeshTraceCallback(std::function<void(int)> cb) { m_meshTrace = std::move(cb); }

    // Returns true if a body was deleted (caller must clear stale hover)
    bool render();
    // Panel body without the "Items" window wrapper - for hosting inside
    // another container (im-touch shell right panel). Same return contract.
    bool renderContent();

private:
    Document* m_document = nullptr;
    std::function<void(int)> m_markBodyDirty;
    SelectionManager* m_selection = nullptr;
    History* m_history = nullptr;
    std::function<void()> m_markDirty;
    std::function<void(int)> m_exportStl;
    std::function<void(const std::vector<int>&)> m_exportToProject;
    std::function<std::vector<std::pair<size_t, std::string>>()> m_openTabsProvider;
    std::function<void(const std::vector<int>&, size_t)> m_sendToTab;
    std::function<std::vector<std::string>()> m_exportFormats;
    std::function<void(const std::vector<int>&, const std::string&)> m_exportBodies;
    std::function<void(int)> m_editSketch;
    std::function<void(int)> m_exportSketchSvg;
    std::function<void(int)> m_exportSketchDxf;
    std::function<void(const std::vector<int>&)> m_exportSketchToProject;
    std::function<void(const std::vector<int>&, size_t)> m_sendSketchToTab;
    std::function<void(int)> m_duplicateSketch;
    std::function<void(int)> m_deleteSketch;
    std::function<void(const std::vector<int>&)> m_combineSketches;
    std::function<void(int)> m_meshTrace;
    std::function<void(int)> m_rotatePlane;
    std::function<void(int)> m_movePlane;
    bool m_sketchModeActive = false;
    bool m_historyLocked = false;
    bool m_multiArmed = false;   // Multi toggle: rows add/remove like Ctrl+click
    int m_activeSketchId = -1;
    int m_renamingId = -1;
    char m_renameBuffer[128] = {};
    // Selected body ids, rebuilt once at the top of render() - renderBodyRow
    // reads it per row instead of rescanning the whole selection.
    std::set<int> m_selectedBodyIdsFrame;
    bool m_showBodies = true;
    bool m_showSketches = true;
    bool m_showPlanes = true;
    bool m_bodyDeleted = false;
    bool m_hovered = false;   // panel hovered last frame (for touch long-press arming)
    int m_renderedFrame = -10; // ImGui frame of the last render
    // Body whose appearance editor replaces the list, -1 = showing the list.
    int m_appearanceBodyId = -1;
    void renderAppearanceEditor(int id);
    // Auto-scroll: when the selected body / sketch changes (e.g. a viewport
    // pick), scroll its row into view. -1 = no pending scroll.
    int m_lastSelectedBodyId = -1;
    int m_lastSelectedSketchId = -1;
    // Anchor body for shift-click range selection in the Items panel. Set
    // whenever a plain click (no Ctrl, no Shift) selects a body.
    int m_anchorBodyId = -1;
    int m_anchorSketchId = -1;   // Shift-click range anchor in the Sketches list (#219)
    // "New folder…" submenu prompts for a name - kept across frames until the
    // user confirms / cancels via Enter / Esc. The body being moved is
    // remembered so we can assign it once the folder exists.
    bool m_newFolderPopupOpen = false;
    bool m_newFolderFocusInput = false; // first-frame focus only - else the
                                        // input steals focus from Create/Cancel
                                        // every frame and the popup locks up.
    char m_newFolderName[128] = {};
    // Bodies to move into the newly-created folder once its name is confirmed.
    // Empty = create the folder empty (e.g. "+ Folder" header button).
    std::vector<int> m_newFolderForBodyIds;

    // Drag-and-drop reordering (bodies/folders in the Items panel). ImGui's
    // payload buffer is a flat byte copy, so it can't hold a real vector<int>
    // - the ids being dragged live here instead, and the payload is just a
    // same-process tag telling the drop target "read m_dragBodyIds". Snapshot
    // at drag-source time: if the dragged row is part of the current multi-
    // selection, the WHOLE selection moves together (matching "Move to
    // folder"'s multi-select rule below); otherwise just that one body.
    std::vector<int> m_dragBodyIds;
    // Same tag trick for a dragged folder header (see MZR_FOLDER_ID below).
    // -1 outside of an active folder drag.
    int m_dragFolderId = -1;
    // Moves bodyId (or its whole multi-selection, per m_dragBodyIds above) to
    // just before beforeBodyId (or the end, if < 0) inside targetFolderId.
    // Shared by every body-row / folder-header drop target.
    void dropBodiesOn(int targetFolderId, int beforeBodyId);

    // Click behaviour for the sketch / plane / axis rows: a plain click
    // selects just this item, Ctrl+click toggles it in or out of whatever is
    // already selected. Body rows keep their own version because they also
    // support Shift range-select. Without this the non-body rows always
    // REPLACED the selection, so Ctrl+clicking a sketch silently dropped the
    // bodies you had picked - while Ctrl+clicking a body afterwards did
    // extend, which is what made the behaviour look arbitrary.
    void applyRowClick(const SelectionEntry& entry);

    // Body ids in the same top-to-bottom order they're drawn in: every
    // folder's members (in folder iteration order), then root bodies. Shared
    // by shift-click range-select and multi-body drag (both need "what's
    // between/around these two rows on screen").
    std::vector<int> bodyDisplayOrder() const;

    // Renders one body row (visibility + name + colour + context menu).
    // Pulled out of render() so it can be called both at the root level and
    // inside each folder's expanded content. folderId is where THIS row
    // lives (-1 = root) - needed so a drop onto this row knows which folder
    // to re-parent the dragged body/bodies into.
    bool renderBodyRow(int id, int folderId);
};

} // namespace materializr
