#include "UiTheme.h"
#include "ItemsPanel.h"
#include "../touch_mode.h"
#include "../core/ItemsPanelActions.h"
#include "MaterialPicker.h"
#include "LengthField.h"
#include "../core/Document.h"
#include "../core/History.h"
#include "../core/SelectionManager.h"
#include "../modeling/DeleteOp.h"
#include "../modeling/DeleteConstructionOp.h"
#include "../modeling/SeparateBodyOp.h"
#include <imgui.h>
#include <cfloat>
#include <glm/glm.hpp>
#include <cstring>
#include <cstdio>
#include <memory>
#include <string>
#include <algorithm>
#include "../i18n.h"
#include "../i18n.h"
#include "../i18n.h"
#include "../i18n.h"
#include "../i18n.h"

namespace materializr {

ItemsPanel::ItemsPanel() = default;

void ItemsPanel::setDocument(Document* doc) {
    if (doc != m_document) m_appearanceBodyId = -1;
    m_document = doc;
}

void ItemsPanel::setSelectionManager(SelectionManager* sel) {
    m_selection = sel;
}

void ItemsPanel::setHistory(History* hist) {
    m_history = hist;
}

std::vector<int> ItemsPanel::bodyDisplayOrder() const {
    std::vector<int> order;
    if (!m_document) return order;
    for (int fid : m_document->getAllFolderIds())
        for (int b : m_document->getBodiesInFolder(fid))
            order.push_back(b);
    for (int b : m_document->getBodiesInFolder(-1))
        order.push_back(b);
    return order;
}

void ItemsPanel::dropBodiesOn(int targetFolderId, int beforeBodyId) {
    if (!m_document || m_dragBodyIds.empty()) return;
    // Insert each in its current relative (on-screen) order, right before
    // beforeBodyId - moveBody re-finds beforeBodyId's index every call, so
    // each subsequent insert lands just after the ones already placed,
    // keeping the dragged set's relative order intact.
    for (int bid : m_dragBodyIds) {
        if (bid == beforeBodyId) continue; // dropped a row onto itself
        m_document->moveBody(bid, targetFolderId, beforeBodyId);
    }
    if (m_markDirty) m_markDirty();
    m_dragBodyIds.clear();
}

void ItemsPanel::applyRowClick(const SelectionEntry& entry) {
    if (!m_selection) return;
    if (ImGui::GetIO().KeyCtrl || m_multiArmed) m_selection->toggleSelection(entry);
    else                        m_selection->select(entry);
}

bool ItemsPanel::render() {
    ImGui::Begin("Items", nullptr, ImGuiWindowFlags_NoCollapse);
    const bool changed = renderContent();
    ImGui::End();
    return changed;
}

// Panel body without the window wrapper - the desktop render() hosts it in
// the docked "Items" window, the im-touch shell hosts it inside its right
// panel. Same return contract as render().
bool ItemsPanel::renderContent() {
    m_bodyDeleted = false;
    // AllowWhenBlockedByActiveItem: a held body row is the "active item", which
    // would otherwise make IsWindowHovered() report false - exactly during the
    // long-press we need to detect to arm its context menu.
    m_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows |
                                       ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

    if (!m_document) {
        ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s", materializr::tr("No document loaded."));
        return false;
    }

    // A swatch click swaps the list for that body's appearance editor until
    // Done. It is drawn in the panel, not a popup: an open popup holds the
    // mouse, and the viewport must stay live to orbit round the new look.
    if (m_appearanceBodyId >= 0) {
        const std::vector<int> ids = m_document->getAllBodyIds();
        if (std::find(ids.begin(), ids.end(), m_appearanceBodyId) != ids.end()) {
            renderAppearanceEditor(m_appearanceBodyId);
            return false;
        }
        m_appearanceBodyId = -1;   // undone or deleted under the editor
    }

    // Selected-body ids collected ONCE per frame - renderBodyRow used to
    // rescan the whole selection per row (O(bodies × selection) per frame).
    m_selectedBodyIdsFrame.clear();
    if (m_selection)
        for (const auto& e : m_selection->getSelection())
            if (e.type == SelectionType::Body && e.bodyId >= 0)
                m_selectedBodyIdsFrame.insert(e.bodyId);

    // Filter toggles at top
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Filter"));
    ImGui::Separator();

    // The toggles wrap to fit whatever width the host panel has - each one
    // stays on the current row only if it actually fits, so a narrow panel
    // (the touch shell's is user-resizable) stacks them instead of pushing
    // the panel wide. The width probe mirrors Button sizing (label +
    // 2×FramePadding.x); the [x] on/off states are same-width by design.
    {
        const ImGuiStyle& st = ImGui::GetStyle();
        // Measure from the PREVIOUS item's right edge (screen space) - after an
        // item the cursor is already at the next line's start, so CursorPosX
        // would always say "fits".
        auto fits = [&](const char* label) {
            const float w = ImGui::CalcTextSize(label).x + st.FramePadding.x * 2.0f;
            const float rightEdge = ImGui::GetWindowPos().x +
                                    ImGui::GetWindowContentRegionMax().x;
            return ImGui::GetItemRectMax().x + st.ItemSpacing.x + w <= rightEdge;
        };
        // Bracketed = section shown. Labels are rebuilt per frame from tr()
        // so a live language switch retranslates; ### pins each button's ID.
        char bLbl[80], sLbl[80], cLbl[80];
        std::snprintf(bLbl, sizeof(bLbl), m_showBodies ? "[%s]###secB" : " %s ###secB",
                      materializr::tr("Bodies"));
        std::snprintf(sLbl, sizeof(sLbl), m_showSketches ? "[%s]###secS" : " %s ###secS",
                      materializr::tr("Sketches"));
        std::snprintf(cLbl, sizeof(cLbl), m_showPlanes ? "[%s]###secC" : " %s ###secC",
                      materializr::tr("Construction"));
        if (ImGui::Button(bLbl)) {
            m_showBodies = !m_showBodies;
        }
        if (fits(sLbl)) ImGui::SameLine();
        if (ImGui::Button(sLbl)) {
            m_showSketches = !m_showSketches;
        }
        if (fits(cLbl)) ImGui::SameLine();
        if (ImGui::Button(cLbl)) {
            m_showPlanes = !m_showPlanes;
        }
    }

    ImGui::Separator();

    // Bodies section
    if (m_showBodies) {
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Bodies"));
        // "+ New folder" button at the section header creates an empty folder
        // (bodies join via right-click → Move to folder…).
        ImGui::SameLine();
        if (ImGui::SmallButton(materializr::tr("+ Folder"))) {
            m_newFolderForBodyIds.clear();
            m_newFolderName[0] = '\0';
            m_newFolderPopupOpen = true;
        }

        // 1) Folders, each with their member bodies indented underneath.
        for (int folderId : m_document->getAllFolderIds()) {
            ImGui::PushID(2000000 + folderId); // namespace away from body ids

            // Visibility checkbox (cascades to members in Document).
            bool fvis = m_document->isFolderVisible(folderId);
            if (ImGui::Checkbox("##fvis", &fvis)) {
                setFolderVisibleAndMark(*m_document, folderId, fvis, m_markBodyDirty);
            }
            ImGui::SameLine();

            // Tree-node arrow + name. Use TreeNodeEx so we can pre-set the
            // expanded state from the Document (persisted across frames).
            // Deliberately NO SpanAvailWidth - it makes the whole row a tree-
            // node hit target, which silently swallowed clicks on the colour
            // swatch (popup never appeared).
            ImGuiTreeNodeFlags fflags = ImGuiTreeNodeFlags_OpenOnArrow;
            bool wantExpanded = m_document->isFolderExpanded(folderId);
            ImGui::SetNextItemOpen(wantExpanded, ImGuiCond_Always);

            std::string fname = m_document->getFolderName(folderId);
            bool open = ImGui::TreeNodeEx(("##fnode" + std::to_string(folderId)).c_str(),
                                          fflags | (wantExpanded ? ImGuiTreeNodeFlags_DefaultOpen : 0));
            if (open != wantExpanded) {
                m_document->setFolderExpanded(folderId, open);
            }
            // Folder label, overlaid on the tree-node line.
            ImGui::SameLine();
            // Reserve room for the colour swatch on the right. Measured HERE,
            // after the tree-arrow is already drawn - taking this width
            // before the arrow (as a previous version did) under-accounts for
            // it, and since the name below is a real fixed-width Selectable
            // (not auto-sized Text), that overshoot pushes the swatch past
            // the panel's right edge and off-screen. The gap must be the
            // style's ItemSpacing.x - that's what SameLine() actually
            // advances by - or the swatch overhangs the panel edge under a
            // theme with wider spacing (the im-touch shell clipped it).
            float swatchW = ImGui::GetFrameHeight();
            float nameW = ImGui::GetContentRegionAvail().x - swatchW -
                          ImGui::GetStyle().ItemSpacing.x;
            const int renameKey = 2000000 + folderId;
            if (m_renamingId == renameKey) {
                ImGui::SetNextItemWidth(nameW);
                ImGui::SetKeyboardFocusHere();
                bool committed = ImGui::InputText("##frename", m_renameBuffer,
                                                  sizeof(m_renameBuffer),
                                                  ImGuiInputTextFlags_EnterReturnsTrue |
                                                  ImGuiInputTextFlags_AutoSelectAll);
                bool clickedOff = !ImGui::IsItemActive() && ImGui::IsMouseClicked(0);
                if (committed || clickedOff) {
                    m_document->setFolderName(folderId, m_renameBuffer);
                    if (m_markDirty) m_markDirty();
                    m_renamingId = -1;
                } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    m_renamingId = -1;
                }
            } else {
                // A Selectable (not plain Text) so it's a real drag-and-drop
                // item, same as every other row type in this panel. Not
                // wired into SelectionManager - folders aren't selectable -
                // so its own click/highlight is otherwise a no-op.
                ImGui::Selectable(fname.c_str(), false, 0, ImVec2(nameW, 0.0f));
                if (ImGui::BeginDragDropSource()) {
                    int tag = folderId;
                    ImGui::SetDragDropPayload("MZR_FOLDER_ID", &tag, sizeof(tag));
                    m_dragFolderId = folderId;
                    ImGui::TextUnformatted(fname.c_str());
                    ImGui::EndDragDropSource();
                }
                if (ImGui::BeginDragDropTarget()) {
                    if (ImGui::AcceptDragDropPayload("MZR_FOLDER_ID")) {
                        if (m_dragFolderId >= 0 && m_dragFolderId != folderId) {
                            m_document->moveFolder(m_dragFolderId, folderId);
                            if (m_markDirty) m_markDirty();
                        }
                        m_dragFolderId = -1;
                    }
                    // A body (or the current multi-selection) dropped on a
                    // folder header moves it into THIS folder, appended at
                    // the end - beforeBodyId=-1 is "the folder's header" (as
                    // opposed to dropping on a member row, which inserts
                    // ahead of that specific body).
                    if (ImGui::AcceptDragDropPayload("MZR_BODY_IDS")) {
                        dropBodiesOn(folderId, -1);
                    }
                    ImGui::EndDragDropTarget();
                }
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
                    m_renamingId = renameKey;
                    std::strncpy(m_renameBuffer, fname.c_str(), sizeof(m_renameBuffer) - 1);
                    m_renameBuffer[sizeof(m_renameBuffer) - 1] = '\0';
                }
                if (ImGui::BeginPopupContextItem("FolderContextMenu")) {
                    ImGui::BeginDisabled(m_historyLocked);
                    if (ImGui::MenuItem(materializr::tr("Rename"))) {
                        m_renamingId = renameKey;
                        std::strncpy(m_renameBuffer, fname.c_str(), sizeof(m_renameBuffer) - 1);
                        m_renameBuffer[sizeof(m_renameBuffer) - 1] = '\0';
                    }
                    if (ImGui::MenuItem(materializr::tr("Delete folder (keeps bodies)"))) {
                        m_document->removeFolder(folderId);
                        ImGui::EndDisabled();
                        ImGui::EndPopup();
                        ImGui::PopID();
                        continue;
                    }
                    ImGui::EndDisabled();
                    ImGui::EndPopup();
                }
            }

            // Colour swatch.
            ImGui::SameLine();
            glm::vec3 fcol = m_document->getFolderColor(folderId);
            if (ImGui::ColorEdit3("##fcolor", &fcol.x,
                    ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel |
                    ImGuiColorEditFlags_PickerHueWheel)) {
                setFolderColorAndMark(*m_document, folderId, fcol, m_markBodyDirty);
                if (m_markDirty) m_markDirty();
            }

            // Member bodies, only when expanded.
            if (open) {
                ImGui::Indent();
                for (int bid : m_document->getBodiesInFolder(folderId)) {
                    if (!renderBodyRow(bid, folderId)) {
                        // Body was deleted; member list is stale. Bail to
                        // outer loop, will re-fetch next frame.
                        ImGui::Unindent();
                        ImGui::TreePop();
                        ImGui::PopID();
                        goto end_bodies;
                    }
                }
                ImGui::Unindent();
                ImGui::TreePop();
            }
            ImGui::PopID();
        }

        // 2) Root-level bodies (folderId == -1).
        for (int id : m_document->getBodiesInFolder(-1)) {
            if (!renderBodyRow(id, -1)) goto end_bodies;
        }
        // Drop zone below the last root row - dropping ON a row inserts
        // BEFORE it, which can't reach "last in the root list"; this thin
        // strip is the only way to land there (mirrors a folder header
        // itself always meaning "append to this folder's end").
        ImGui::Dummy(ImVec2(-1.0f, 4.0f));
        if (ImGui::BeginDragDropTarget()) {
            if (ImGui::AcceptDragDropPayload("MZR_BODY_IDS")) {
                dropBodiesOn(-1, -1);
            }
            ImGui::EndDragDropTarget();
        }
        end_bodies:;

        // "New folder…" name prompt (kept as a modal popup so it survives the
        // frame the user clicked the menu item - ImGui menus auto-close).
        if (m_newFolderPopupOpen) {
            ImGui::OpenPopup("New Folder##itemspanel");
            m_newFolderPopupOpen = false;
            m_newFolderFocusInput = true;
        }
        if (ImGui::BeginPopupModal("New Folder##itemspanel", nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s", materializr::tr("Folder name:"));
            if (m_newFolderFocusInput) {
                ImGui::SetKeyboardFocusHere();
                m_newFolderFocusInput = false;
            }
            bool committed = ImGui::InputText("##newfoldername",
                                              m_newFolderName,
                                              sizeof(m_newFolderName),
                                              ImGuiInputTextFlags_EnterReturnsTrue);
            bool createClicked = ImGui::Button(materializr::tr("Create"));
            ImGui::SameLine();
            bool cancelClicked = ImGui::Button(materializr::tr("Cancel"));
            bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
            if (committed || createClicked) {
                if (m_newFolderName[0] != '\0') {
                    int newId = m_document->addFolder(m_newFolderName);
                    for (int bid : m_newFolderForBodyIds) {
                        m_document->setBodyFolder(bid, newId);
                    }
                    if (m_markDirty) m_markDirty();
                }
                m_newFolderForBodyIds.clear();
                ImGui::CloseCurrentPopup();
            } else if (cancelClicked || escPressed) {
                m_newFolderForBodyIds.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    // Sketches section
    if (m_showSketches) {
        ImGui::Separator();
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Sketches"));

        std::vector<int> sketchIds = m_document->getAllSketchIds();
        if (sketchIds.empty()) {
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s", materializr::tr("(none)"));
        }
        for (int id : sketchIds) {
            ImGui::PushID(1000000 + id); // namespace away from body ids

            bool visible = m_document->isSketchVisible(id);
            if (ImGui::Checkbox("##svis", &visible)) {
                m_document->setSketchVisible(id, visible);
                // Sketch visibility is read live by the viewport's sketch
                // loop every frame - setting the flag here
                // forced a FULL re-tessellation of every visible body (a
                // multi-second stall on a heavy project) for a toggle that
                // doesn't touch body meshes at all.
            }
            ImGui::SameLine();

            bool isSelected = false;
            if (m_selection) {
                const auto& sel = m_selection->getSelection();
                for (const auto& e : sel) {
                    if (e.type == SelectionType::Sketch && e.sketchId == id) {
                        isSelected = true; break;
                    }
                }
            }

            // Rename ids are namespaced (1000000 + id) so they don't collide with
            // body rename ids in the shared m_renamingId.
            const int renameKey = 1000000 + id;
            auto beginRename = [&]() {
                m_renamingId = renameKey;
                std::string n = m_document->getSketchName(id);
                std::strncpy(m_renameBuffer, n.c_str(), sizeof(m_renameBuffer) - 1);
                m_renameBuffer[sizeof(m_renameBuffer) - 1] = '\0';
            };

            bool deleted = false;
            if (m_renamingId == renameKey) {
                ImGui::SetKeyboardFocusHere();
                bool committed = ImGui::InputText("##srename", m_renameBuffer,
                                                  sizeof(m_renameBuffer),
                                                  ImGuiInputTextFlags_EnterReturnsTrue |
                                                  ImGuiInputTextFlags_AutoSelectAll);
                bool clickedOff = !ImGui::IsItemActive() && ImGui::IsMouseClicked(0);
                if (committed || clickedOff) {
                    m_document->setSketchName(id, m_renameBuffer);
                    if (m_markDirty) m_markDirty();
                    m_renamingId = -1;
                } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    m_renamingId = -1;
                }
            } else {
                std::string name = m_document->getSketchName(id);
                if (isSelected && id != m_lastSelectedSketchId) {
                    ImGui::SetScrollHereY(0.5f);
                }
                if (ImGui::Selectable(name.c_str(), isSelected)) {
                    // The sketch being drawn is not a selectable item: the row
                    // fires on RELEASE, after a double-click has already opened
                    // the sketch, and selecting it then left the whole sketch
                    // selected inside its own edit session.
                    if (m_selection && !(m_sketchModeActive && id == m_activeSketchId)) {
                        SelectionEntry entry;
                        entry.type = SelectionType::Sketch;
                        entry.sketchId = id;
                        ImGuiIO& rio = ImGui::GetIO();
                        int a = -1, b = -1;
                        for (int i = 0; i < static_cast<int>(sketchIds.size()); ++i) {
                            if (sketchIds[i] == m_anchorSketchId) a = i;
                            if (sketchIds[i] == id)               b = i;
                        }
                        if (rio.KeyShift && a >= 0 && b >= 0) {
                            // Shift: the range from the anchor to this row, as the Bodies list
                            // does. Only Ctrl and Multi worked here before (#219).
                            if (a > b) std::swap(a, b);
                            m_selection->clear();
                            for (int i = a; i <= b; ++i) {
                                if (m_sketchModeActive && sketchIds[i] == m_activeSketchId) continue;
                                SelectionEntry se;
                                se.type = SelectionType::Sketch;
                                se.sketchId = sketchIds[i];
                                m_selection->addToSelection(se);
                            }
                        } else {
                            applyRowClick(entry);
                            if (!(rio.KeyCtrl || m_multiArmed)) m_anchorSketchId = id;
                            else if (m_anchorSketchId < 0) m_anchorSketchId = id;
                        }
                    }
                }

                // Double-click OPENS the sketch for editing, as it does in other
                // CAD packages; rename lives in the context menu. The sketch
                // already being drawn can't be re-entered mid-edit, so there
                // the double-click still renames (#158).
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
                    if (m_editSketch && !(m_sketchModeActive && id == m_activeSketchId))
                        m_editSketch(id);
                    else
                        beginRename();
                }

                if (ImGui::BeginPopupContextItem("SketchContextMenu")) {
                    ImGui::BeginDisabled(m_historyLocked);
                    // The sketch currently being drawn: Edit Sketch would
                    // re-enter it mid-edit (clobbering the live solver/undo
                    // floor) and Delete would remove it from under the tool
                    // that's still writing to it, silently reverting its
                    // m_activeSketchId to stale and re-losing the geometry
                    // this same save path exists to protect.
                    bool isBeingDrawn = m_sketchModeActive && id == m_activeSketchId;
                    if (ImGui::MenuItem(materializr::tr("Edit Sketch"), nullptr, false, !isBeingDrawn)) {
                        if (m_editSketch) m_editSketch(id);
                    }
                    if (ImGui::MenuItem(materializr::tr("Export as SVG…"))) {
                        if (m_exportSketchSvg) m_exportSketchSvg(id);
                    }
                    if (ImGui::MenuItem(materializr::tr("Export as DXF…"))) {
                        if (m_exportSketchDxf) m_exportSketchDxf(id);
                    }
                    // Make an independent copy - edit it freely (e.g. resize
                    // holes) to derive a same-layout variant without touching
                    // this sketch or any body built from it.
                    if (ImGui::MenuItem(materializr::tr("Duplicate Sketch"))) {
                        if (m_duplicateSketch) m_duplicateSketch(id);
                    }
                    // Baked copy of this sketch into a fresh project file -
                    // same "use it elsewhere" flow as a body's "Export to New
                    // Project". Acts on the whole SKETCH SELECTION when the
                    // clicked sketch is part of one.
                    if (m_exportSketchToProject &&
                        ImGui::MenuItem(materializr::tr("Export to New Project"))) {
                        std::vector<int> targets;
                        if (m_selection) {
                            for (const auto& e : m_selection->getSelection())
                                if (e.type == SelectionType::Sketch && e.sketchId >= 0)
                                    targets.push_back(e.sketchId);
                        }
                        if (std::find(targets.begin(), targets.end(), id) == targets.end() ||
                            targets.size() <= 1) {
                            targets.clear();
                            targets.push_back(id);
                        }
                        m_exportSketchToProject(targets);
                    }
                    // Copy this sketch (or the whole selection) into an
                    // already-open tab - same flow as a body's "Send to Open
                    // Project". Hidden when there's no other tab to send to.
                    if (m_sendSketchToTab) {
                        const auto tabs = m_openTabsProvider
                                              ? m_openTabsProvider()
                                              : std::vector<std::pair<size_t, std::string>>{};
                        if (!tabs.empty() &&
                            ImGui::BeginMenu(materializr::tr("Send to Open Project"))) {
                            std::vector<int> targets;
                            if (m_selection) {
                                for (const auto& e : m_selection->getSelection())
                                    if (e.type == SelectionType::Sketch && e.sketchId >= 0)
                                        targets.push_back(e.sketchId);
                            }
                            if (std::find(targets.begin(), targets.end(), id) == targets.end() ||
                                targets.size() <= 1) {
                                targets.clear();
                                targets.push_back(id);
                            }
                            for (const auto& [idx, label] : tabs) {
                                if (ImGui::MenuItem(label.c_str())) m_sendSketchToTab(targets, idx);
                            }
                            ImGui::EndMenu();
                        }
                    }
                    // Fold every OTHER coplanar sketch into this one (the app
                    // filters to the ones sharing this sketch's plane). Only
                    // offered when there's more than one sketch to fold.
                    //
                    // Pulls in EVERY other sketch id, so if the active sketch
                    // is registered at all it gets swept into the fold no
                    // matter which row is clicked - gate on that, not just
                    // whether this row IS the active sketch.
                    bool activeSketchInvolved = m_sketchModeActive && m_activeSketchId >= 0;
                    if (sketchIds.size() > 1 &&
                        ImGui::MenuItem(materializr::tr("Combine coplanar into this"), nullptr, false,
                                        !activeSketchInvolved)) {
                        if (m_combineSketches) {
                            std::vector<int> ids{ id };
                            for (int other : sketchIds)
                                if (other != id) ids.push_back(other);
                            m_combineSketches(ids);
                        }
                    }
                    if (ImGui::MenuItem(materializr::tr("Rename"), nullptr, false, !isBeingDrawn)) {
                        beginRename();
                    }
                    if (ImGui::MenuItem(materializr::tr("Delete"), nullptr, false, !isBeingDrawn)) {
                        if (m_deleteSketch) m_deleteSketch(id);
                        else m_document->removeSketch(id);
                        if (m_selection) m_selection->clear();
                        m_renamingId = -1;
                        deleted = true;
                    }
                    ImGui::EndDisabled();
                    ImGui::EndPopup();
                }
            }

            ImGui::PopID();
            if (deleted) break; // sketchIds is now stale
        }
    }

    // Construction (planes + axes) section
    if (m_showPlanes) {
        ImGui::Separator();
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Construction Planes"));

        std::vector<int> planeIds = m_document->getAllPlaneIds();
        if (planeIds.empty()) {
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s", materializr::tr("(none)"));
        }
        for (int id : planeIds) {
            ImGui::PushID(2000000 + id); // namespace away from body/sketch ids

            bool visible = m_document->isPlaneVisible(id);
            if (ImGui::Checkbox("##pvis", &visible)) {
                m_document->setPlaneVisible(id, visible);
                if (m_markDirty) m_markDirty();
            }
            ImGui::SameLine();

            bool isSelected = false;
            if (m_selection) {
                for (const auto& e : m_selection->getSelection()) {
                    if (e.type == SelectionType::Plane && e.planeId == id) {
                        isSelected = true; break;
                    }
                }
            }

            // Rename ids namespaced (4000000 + id) so they don't collide with
            // body / sketch / axis rename ids in the shared m_renamingId.
            const int renameKey = 4000000 + id;
            auto beginRename = [&]() {
                m_renamingId = renameKey;
                std::string n = m_document->getPlaneName(id);
                std::strncpy(m_renameBuffer, n.c_str(), sizeof(m_renameBuffer) - 1);
                m_renameBuffer[sizeof(m_renameBuffer) - 1] = '\0';
            };

            if (m_renamingId == renameKey) {
                ImGui::SetKeyboardFocusHere();
                bool committed = ImGui::InputText("##prename", m_renameBuffer,
                                                  sizeof(m_renameBuffer),
                                                  ImGuiInputTextFlags_EnterReturnsTrue |
                                                  ImGuiInputTextFlags_AutoSelectAll);
                bool clickedOff = !ImGui::IsItemActive() && ImGui::IsMouseClicked(0);
                if (committed || clickedOff) {
                    m_document->setPlaneName(id, m_renameBuffer);
                    if (m_markDirty) m_markDirty();
                    m_renamingId = -1;
                } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    m_renamingId = -1;
                }
            } else {
                const auto* p = m_document->getPlane(id);
                std::string label = p ? p->name : std::string("Plane ") + std::to_string(id);
                if (ImGui::Selectable(label.c_str(), isSelected)) {
                    if (m_selection) {
                        SelectionEntry entry;
                        entry.type = SelectionType::Plane;
                        entry.planeId = id;
                        applyRowClick(entry);
                    }
                }

                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
                    beginRename();
                }

                if (ImGui::BeginPopupContextItem("PlaneCtx")) {
                    ImGui::BeginDisabled(m_historyLocked);
                    if (ImGui::MenuItem(materializr::tr("Rename"))) {
                        beginRename();
                    }
                    if (ImGui::MenuItem(materializr::tr("Move..."))) {
                        // Select it (the gizmo follows the selection), then let
                        // the host arm Move exactly as the toolbar's Move does.
                        if (m_selection) {
                            SelectionEntry entry;
                            entry.type = SelectionType::Plane;
                            entry.planeId = id;
                            m_selection->select(entry);
                        }
                        if (m_movePlane) m_movePlane(id);
                    }
                    if (ImGui::MenuItem(materializr::tr("Flip Normal"))) {
                        m_document->flipPlaneNormal(id);
                        if (m_markDirty) m_markDirty();
                    }
                    if (ImGui::MenuItem(materializr::tr("Rotate About Axis..."))) {
                        if (m_rotatePlane) m_rotatePlane(id);
                    }
                    if (ImGui::MenuItem(materializr::tr("Delete"))) {
                        deleteConstructionEntity(m_history, *m_document, false, id);
                        if (m_selection) m_selection->clear();
                        m_renamingId = -1;
                        ImGui::EndDisabled();
                        ImGui::EndPopup();
                        ImGui::PopID();
                        break; // planeIds is stale
                    }
                    ImGui::EndDisabled();
                    ImGui::EndPopup();
                }
            }
            ImGui::PopID();
        }

        ImGui::Spacing();
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Construction Axes"));

        std::vector<int> axisIds = m_document->getAllAxisIds();
        if (axisIds.empty()) {
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s", materializr::tr("(none)"));
        }
        for (int id : axisIds) {
            ImGui::PushID(3000000 + id);

            bool visible = m_document->isAxisVisible(id);
            if (ImGui::Checkbox("##avis", &visible)) {
                m_document->setAxisVisible(id, visible);
                if (m_markDirty) m_markDirty();
            }
            ImGui::SameLine();

            bool isSelected = false;
            if (m_selection) {
                for (const auto& e : m_selection->getSelection()) {
                    if (e.type == SelectionType::Axis && e.axisId == id) {
                        isSelected = true; break;
                    }
                }
            }

            // Rename ids namespaced (5000000 + id) so they don't collide with
            // body / sketch / plane rename ids in the shared m_renamingId.
            const int renameKey = 5000000 + id;
            auto beginRename = [&]() {
                m_renamingId = renameKey;
                std::string n = m_document->getAxisName(id);
                std::strncpy(m_renameBuffer, n.c_str(), sizeof(m_renameBuffer) - 1);
                m_renameBuffer[sizeof(m_renameBuffer) - 1] = '\0';
            };

            if (m_renamingId == renameKey) {
                ImGui::SetKeyboardFocusHere();
                bool committed = ImGui::InputText("##arename", m_renameBuffer,
                                                  sizeof(m_renameBuffer),
                                                  ImGuiInputTextFlags_EnterReturnsTrue |
                                                  ImGuiInputTextFlags_AutoSelectAll);
                bool clickedOff = !ImGui::IsItemActive() && ImGui::IsMouseClicked(0);
                if (committed || clickedOff) {
                    m_document->setAxisName(id, m_renameBuffer);
                    if (m_markDirty) m_markDirty();
                    m_renamingId = -1;
                } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    m_renamingId = -1;
                }
            } else {
                const auto* a = m_document->getAxis(id);
                std::string label = a ? a->name : std::string("Axis ") + std::to_string(id);
                if (ImGui::Selectable(label.c_str(), isSelected)) {
                    if (m_selection) {
                        SelectionEntry entry;
                        entry.type = SelectionType::Axis;
                        entry.axisId = id;
                        applyRowClick(entry);
                    }
                }

                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
                    beginRename();
                }

                if (ImGui::BeginPopupContextItem("AxisCtx")) {
                    ImGui::BeginDisabled(m_historyLocked);
                    if (ImGui::MenuItem(materializr::tr("Rename"))) {
                        beginRename();
                    }
                    if (ImGui::MenuItem(materializr::tr("Flip Direction"))) {
                        m_document->flipAxisDirection(id);
                        if (m_markDirty) m_markDirty();
                    }
                    if (ImGui::MenuItem(materializr::tr("Delete"))) {
                        deleteConstructionEntity(m_history, *m_document, true, id);
                        if (m_selection) m_selection->clear();
                        m_renamingId = -1;
                        ImGui::EndDisabled();
                        ImGui::EndPopup();
                        ImGui::PopID();
                        break;
                    }
                    ImGui::EndDisabled();
                    ImGui::EndPopup();
                }
            }
            ImGui::PopID();
        }
    }

    // Bottom: counts
    ImGui::Separator();
    char countText[128];
    std::snprintf(countText, sizeof(countText), "Bodies: %d", m_document->bodyCount());
    ImGui::Text("%s", countText);

    // Remember which body / sketch is the primary selection so the next frame
    // knows whether selection changed (= time to auto-scroll). Use -1 when
    // nothing is selected so the next pick of any id triggers a scroll.
    m_lastSelectedBodyId   = -1;
    m_lastSelectedSketchId = -1;
    if (m_selection) {
        for (const auto& entry : m_selection->getSelection()) {
            if (entry.type == SelectionType::Body && entry.bodyId >= 0) {
                m_lastSelectedBodyId = entry.bodyId; break;
            }
        }
        for (const auto& entry : m_selection->getSelection()) {
            if (entry.type == SelectionType::Sketch && entry.sketchId >= 0) {
                m_lastSelectedSketchId = entry.sketchId; break;
            }
        }
    }

    return m_bodyDeleted;
}

// One body row. Pulled out of render() so it can run at the root level OR
// inside a folder's expanded contents (indented by the caller). Returns false
// if this body was deleted via its context menu - caller must stop iterating
// because the body list is now stale.
bool ItemsPanel::renderBodyRow(int id, int folderId) {
    ImGui::PushID(id);

    bool visible = m_document->isBodyVisible(id);
    if (ImGui::Checkbox("##vis", &visible)) {
        setBodyVisibleAndMark(*m_document, id, visible, m_markBodyDirty);
    }
    ImGui::SameLine();

    const bool isSelected = m_selectedBodyIdsFrame.count(id) > 0;

    if (m_renamingId == id) {
        ImGui::SetKeyboardFocusHere();
        bool committed = ImGui::InputText("##rename", m_renameBuffer,
                                          sizeof(m_renameBuffer),
                                          ImGuiInputTextFlags_EnterReturnsTrue |
                                          ImGuiInputTextFlags_AutoSelectAll);
        bool clickedOff = !ImGui::IsItemActive() && ImGui::IsMouseClicked(0);
        if (committed || clickedOff) {
            m_document->setBodyName(id, m_renameBuffer);
            if (m_markDirty) m_markDirty();
            m_renamingId = -1;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_renamingId = -1;
        }
        ImGui::PopID();
        return true;
    }

    // Gap = ItemSpacing.x (what SameLine() advances by), not a hardcoded 6 -
    // else the swatch overhangs the right edge under wider-spacing themes.
    float swatchW = ImGui::GetFrameHeight();
    float nameW = ImGui::GetContentRegionAvail().x - swatchW -
                  ImGui::GetStyle().ItemSpacing.x;
    std::string name = m_document->getBodyName(id);
    // Show the kernel body id alongside the display name - it's the id that
    // Boolean/Separate/etc. properties reference ("Target Body ID: 22"), so
    // this is the only way to tell which body in the list a step operated on.
    // The Selectable keeps a stable widget id via the enclosing PushID(id), so
    // decorating the visible label is safe.
    std::string label = name + "  \xC2\xB7 b" + std::to_string(id);
    // Imported meshes are REFERENCE bodies - you sketch and snap against them,
    // but every modelling op declines them (core/MeshGuard.h). Say so in the
    // list, so the boundary is visible BEFORE a refusal, not just after: the
    // row otherwise looks exactly like a modelled body.
    const bool isMesh = m_document->isBodyMesh(id);
    if (isMesh) label += "   \xE2\x97\x87 mesh";
    // Auto-scroll into view ONLY when this is the lone selected body and it's
    // newly selected (typically a viewport pick changing selection). With
    // multi-select every selected row would otherwise re-issue SetScrollHereY,
    // causing the panel to ping-pong between the first and last selected rows.
    if (isSelected && id != m_lastSelectedBodyId &&
        m_selection && m_selection->selectedBodyCount() == 1) {
        ImGui::SetScrollHereY(0.5f);
    }
    if (isMesh) ImGui::PushStyleColor(ImGuiCol_Text, materializr::dimText());
    const bool rowClicked =
        ImGui::Selectable(label.c_str(), isSelected, 0,
                          ImVec2(nameW > 1.0f ? nameW : 0.0f, 0.0f));
    if (isMesh) ImGui::PopStyleColor();
    if (isMesh && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", materializr::tr("Imported mesh - a reference body.\nSketch on it and snap to it; modelling operations (booleans, fillets, push/pull) decline it."));
    }
    if (ImGui::BeginDragDropSource()) {
        // Dragging a row that's part of the current multi-selection moves
        // the WHOLE selection together - the same rule "Move to folder" and
        // "Export" already apply to a right-click on a multi-selected row.
        if (isSelected && m_selection && m_selection->selectedBodyCount() > 1) {
            std::vector<int> order = bodyDisplayOrder();
            m_dragBodyIds.clear();
            for (int b : order)
                if (m_selectedBodyIdsFrame.count(b)) m_dragBodyIds.push_back(b);
        } else {
            m_dragBodyIds = { id };
        }
        int tag = id; // payload is just a same-process tag - see m_dragBodyIds
        ImGui::SetDragDropPayload("MZR_BODY_IDS", &tag, sizeof(tag));
        if (m_dragBodyIds.size() > 1)
            ImGui::Text(materializr::tr("%zu bodies"), m_dragBodyIds.size());
        else
            ImGui::TextUnformatted(label.c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (ImGui::AcceptDragDropPayload("MZR_BODY_IDS")) {
            dropBodiesOn(folderId, id);
        }
        ImGui::EndDragDropTarget();
    }
    if (rowClicked) {
        if (m_selection) {
            ImGuiIO& io = ImGui::GetIO();
            auto makeEntry = [this](int bid) {
                SelectionEntry e;
                e.type = SelectionType::Body;
                e.bodyId = bid;
                try { e.shape = m_document->getBody(bid); } catch (...) {}
                return e;
            };
            if (io.KeyShift && m_anchorBodyId >= 0) {
                // Range select from the anchor to here using display order.
                std::vector<int> displayOrder = bodyDisplayOrder();
                int a = -1, b = -1;
                for (int i = 0; i < static_cast<int>(displayOrder.size()); ++i) {
                    if (displayOrder[i] == m_anchorBodyId) a = i;
                    if (displayOrder[i] == id)             b = i;
                }
                if (a >= 0 && b >= 0) {
                    if (a > b) std::swap(a, b);
                    m_selection->clear();
                    for (int i = a; i <= b; ++i)
                        m_selection->addToSelection(makeEntry(displayOrder[i]));
                    m_selection->setNavigationOnly(true);
                }
            } else if (io.KeyCtrl || m_multiArmed) {
                // Toggle this body in/out of the selection without disturbing
                // the others. Keeps the anchor where it was.
                m_selection->toggleSelection(makeEntry(id));
                m_selection->setNavigationOnly(true);
            } else {
                // Plain click → single-select, this body becomes the anchor.
                m_selection->select(makeEntry(id));
                m_selection->setNavigationOnly(true);
                m_anchorBodyId = id;
            }
        }
    }

    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
        m_renamingId = id;
        std::string bodyName = m_document->getBodyName(id);
        std::strncpy(m_renameBuffer, bodyName.c_str(), sizeof(m_renameBuffer) - 1);
        m_renameBuffer[sizeof(m_renameBuffer) - 1] = '\0';
    }

    bool deleted = false;
    if (ImGui::BeginPopupContextItem("BodyContextMenu")) {
        ImGui::BeginDisabled(m_historyLocked);
        if (ImGui::MenuItem(materializr::tr("Rename"))) {
            m_renamingId = id;
            std::string bodyName = m_document->getBodyName(id);
            std::strncpy(m_renameBuffer, bodyName.c_str(), sizeof(m_renameBuffer) - 1);
            m_renameBuffer[sizeof(m_renameBuffer) - 1] = '\0';
        }
        if (ImGui::MenuItem(materializr::tr("Delete"))) {
            if (m_history) {
                auto op = std::make_unique<DeleteOp>();
                op->setBodyId(id);
                m_history->pushOperation(std::move(op), *m_document);
            } else {
                m_document->removeBody(id);
            }
            if (m_selection) m_selection->clear();
            m_renamingId = -1;
            m_bodyDeleted = true;
            deleted = true;
        }
        // Mesh-only: sketch on 3 planes through the imported STL to trace it
        // back into parametric geometry. See Application::beginMeshTraceSetup.
        if (!deleted && isMesh && m_meshTrace &&
            ImGui::MenuItem(materializr::tr("Set Up Tracing Planes"))) {
            m_meshTrace(id);
        }
        if (!deleted && ImGui::MenuItem(materializr::tr("Isolate"))) {
            isolateBody(*m_document, id, m_markBodyDirty);
        }
        // The way back from Isolate in one click (mirrors the viewport
        // context menu) - beats re-ticking every checkbox above.
        if (!deleted && ImGui::MenuItem(materializr::tr("Show All Bodies"))) {
            showAllBodies(*m_document, m_markBodyDirty);
        }
        // Separate: only when the body actually holds more than one
        // disconnected solid (air-gapped lumps fused into one body). Splits
        // them into individual bodies - the largest keeps this one, the rest
        // become new bodies the user can inspect or delete.
        if (!deleted && m_history &&
            // Guarded: getBody throws when the row's body has just been
            // retired (a replay, a delete elsewhere) and the panel is drawing
            // one frame behind. Same class as the escape that silently exited
            // the app on Android - see Application_InteractiveOps.cpp's note.
            [&] { try { return SeparateBodyOp::solidCount(
                                   m_document->getBody(id)) > 1; }
                  catch (...) { return false; } }()) {
            if (ImGui::MenuItem(materializr::tr("Separate"))) {
                separateBody(*m_document, *m_history, id, m_markBodyDirty);
                if (m_markDirty) m_markDirty();
            }
        }
        // Export: every format the app can write, listed from the plugin
        // registry (Application supplies the names), acting on the whole
        // BODY SELECTION when the clicked body is part of one - the
        // print-in-place case, where the parts must land in one file with
        // their relative positions intact. Same multi-selection rule as
        // "Move to folder" below.
        const std::vector<std::string> exportFormats =
            m_exportFormats ? m_exportFormats() : std::vector<std::string>{};
        if (!deleted && m_exportBodies && !exportFormats.empty() &&
            ImGui::BeginMenu(materializr::tr("Export"))) {
            std::vector<int> targets;
            bool multi = false;
            if (m_selection) {
                for (const auto& e : m_selection->getSelection()) {
                    if (e.type == SelectionType::Body && e.bodyId >= 0)
                        targets.push_back(e.bodyId);
                }
                multi = targets.size() > 1 &&
                        std::find(targets.begin(), targets.end(), id) != targets.end();
            }
            if (!multi) { targets.clear(); targets.push_back(id); }
            if (multi)
                ImGui::TextDisabled(materializr::tr("%zu selected bodies"), targets.size());
            for (const auto& fmt : exportFormats) {
                const std::string label = fmt + "…";
                if (ImGui::MenuItem(label.c_str())) m_exportBodies(targets, fmt);
            }
            ImGui::EndMenu();
        }
        // Kept for the callers that still wire only the STL shortcut.
        if (!deleted && m_exportStl && exportFormats.empty() &&
            ImGui::MenuItem(materializr::tr("Export STL…"))) {
            m_exportStl(id);
        }
        // Baked copy of this body into a fresh project file - the "use this
        // part elsewhere" flow (the new file lands in Open Recent / the
        // landing page, ready for Import Parts from another project).
        if (!deleted && m_exportToProject &&
            ImGui::MenuItem(materializr::tr("Export to New Project"))) {
            // Same selection rule as Export above: the whole selection when
            // this body is part of one. No ellipsis - it opens a tab now
            // rather than asking for a filename.
            std::vector<int> targets;
            if (m_selection) {
                for (const auto& e : m_selection->getSelection())
                    if (e.type == SelectionType::Body && e.bodyId >= 0)
                        targets.push_back(e.bodyId);
            }
            if (std::find(targets.begin(), targets.end(), id) == targets.end() ||
                targets.size() <= 1) {
                targets.clear();
                targets.push_back(id);
            }
            m_exportToProject(targets);
        }
        // Copy this body (or the whole selection) straight into an ALREADY
        // OPEN tab - switches to it and selects the arrivals so the move
        // gizmo comes up immediately for the user to drag into place. Hidden
        // when there's no other tab open to send to.
        if (!deleted && m_sendToTab) {
            const auto tabs = m_openTabsProvider
                                   ? m_openTabsProvider()
                                   : std::vector<std::pair<size_t, std::string>>{};
            if (!tabs.empty() &&
                ImGui::BeginMenu(materializr::tr("Send to Open Project"))) {
                // Same selection rule as Export above: the whole selection
                // when this body is part of one.
                std::vector<int> targets;
                if (m_selection) {
                    for (const auto& e : m_selection->getSelection())
                        if (e.type == SelectionType::Body && e.bodyId >= 0)
                            targets.push_back(e.bodyId);
                }
                if (std::find(targets.begin(), targets.end(), id) == targets.end() ||
                    targets.size() <= 1) {
                    targets.clear();
                    targets.push_back(id);
                }
                for (const auto& [idx, label] : tabs) {
                    if (ImGui::MenuItem(label.c_str())) m_sendToTab(targets, idx);
                }
                ImGui::EndMenu();
            }
        }
        // Move-to-folder submenu. If the right-clicked body is part of a
        // multi-selection, the action moves EVERY selected body at once;
        // otherwise it just moves this one. Lists existing folders + a "(root)"
        // entry (when at least one target is currently in a folder) + a
        // "New folder…" prompt that drops all the targets into the new folder.
        if (!deleted && ImGui::BeginMenu(materializr::tr("Move to folder"))) {
            std::vector<int> targets;
            bool multi = false;
            if (m_selection) {
                for (const auto& e : m_selection->getSelection()) {
                    if (e.type == SelectionType::Body && e.bodyId >= 0)
                        targets.push_back(e.bodyId);
                }
                multi = targets.size() > 1 &&
                        std::find(targets.begin(), targets.end(), id) != targets.end();
            }
            if (!multi) { targets.clear(); targets.push_back(id); }
            // Are any of the targets currently in a folder?
            bool anyInFolder = false;
            for (int t : targets) {
                if (m_document->getBodyFolder(t) >= 0) { anyInFolder = true; break; }
            }
            const char* moveLabel = multi ? "(root - no folder) - all selected"
                                          : "(root - no folder)";
            if (anyInFolder && ImGui::MenuItem(moveLabel)) {
                for (int t : targets) m_document->setBodyFolder(t, -1);
                if (m_markDirty) m_markDirty();
            }
            for (int fid : m_document->getAllFolderIds()) {
                std::string label = m_document->getFolderName(fid);
                if (multi) label += " - all selected";
                if (ImGui::MenuItem(label.c_str())) {
                    for (int t : targets) m_document->setBodyFolder(t, fid);
                    if (m_markDirty) m_markDirty();
                }
            }
            ImGui::Separator();
            const char* newLabel = multi ? "New folder… (all selected)"
                                         : "New folder…";
            if (ImGui::MenuItem(newLabel)) {
                m_newFolderForBodyIds = targets;
                m_newFolderName[0] = '\0';
                m_newFolderPopupOpen = true;
            }
            ImGui::EndMenu();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    // The swatch opens material + colour together: what a body is made of is
    // part of how it looks.
    ImGui::SameLine();
    const glm::vec3 col = m_document->getBodyColor(id);
    if (ImGui::ColorButton("##bodycolor", ImVec4(col.x, col.y, col.z, 1.0f),
                           ImGuiColorEditFlags_NoTooltip))
        m_appearanceBodyId = id;   // the editor takes over the panel next frame
    if (ImGui::IsItemHovered()) {
        const Material* mat = findMaterial(m_document->getBodyMaterial(id));
        if (mat) ImGui::SetTooltip("%s", materializr::tr(mat->name));
    }

    ImGui::PopID();
    return !deleted;
}

// The appearance editor in place of the list: the whole panel, so a small
// screen gets room the old popup off a row never had, and a title naming the
// body. Picks apply as they are made; Done (or Esc in the panel) goes back
// to the list.
void ItemsPanel::renderAppearanceEditor(int id) {
    ImGui::TextColored(accentText(), "%s",
                       materializr::trFormat("Appearance: %s",
                                             m_document->getBodyName(id)).c_str());
    ImGui::Separator();
    const float footer = ImGui::GetFrameHeightWithSpacing() +
                         ImGui::GetStyle().ItemSpacing.y;
    if (ImGui::BeginChild("##appearanceBody", ImVec2(0.0f, -footer))) {
        const float w = std::min(ImGui::GetContentRegionAvail().x,
                                 ImGui::GetFontSize() * 18.0f);
        const AppearancePick pick = bodyAppearancePicker(
            m_document->getBodyMaterial(id), m_document->getBodyColor(id), w);
        if (pick.materialPicked) {
            setBodyMaterialAndMark(*m_document, id, pick.materialId, m_markBodyDirty);
            if (m_markDirty) m_markDirty();
        }
        if (pick.colorPicked) {
            setBodyColorAndMark(*m_document, id, pick.color, m_markBodyDirty);
            if (m_markDirty) m_markDirty();
        }
    }
    ImGui::EndChild();
    ImGui::Separator();
    // Esc only while the panel has focus - in the viewport it cancels tools.
    const bool escHere = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
                         ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (ImGui::Button(materializr::tr("Done"), ImVec2(-FLT_MIN, 0.0f)) || escHere)
        m_appearanceBodyId = -1;
}

} // namespace materializr
