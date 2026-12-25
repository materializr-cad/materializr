#pragma once
// What the LAST run of one operation did to the document, so undo() and
// captureDiff() answer from that run instead of from the settings the History
// panel has already rewritten (a step can be switched to another mode or body
// id before its undo() arrives, and then the old members would describe a run
// that never took place). One record per op: emptied when execute() starts,
// saved and restored by snapshotEditState()/restoreEditState().
#include "../core/Document.h"
#include "../core/Operation.h"
#include "FaceLineage.h"
#include <TopoDS_Shape.hxx>

struct BodyRecord {
    bool applied = false;              // this run is still in the document
    bool created = false;              // the run made the body; false: it changed one
    int bodyId = -1;
    TopoDS_Shape before;               // the body's shape before the run
    materializr::topo::FaceIdMap faceIds;  // its lineage before the run

    void clear() { *this = BodyRecord{}; }

    // The run is about to change this body: note how it is now. Not applied yet,
    // so undo() does nothing if the run is refused after this. The diff then
    // still names the body, which is what lets a saved step that failed (an
    // earlier step is off) come back editable instead of baked.
    void willChange(const Document& doc, int id) {
        clear();
        before = doc.getBody(id);
        bodyId = id;
        if (const auto* ids = doc.bodyFaceIds(id)) faceIds = *ids;
    }
    // The document now has this run in it. Call directly after updateBody().
    void changed() { applied = true; }
    void madeBody(int id) {
        clear();
        created = applied = true;
        bodyId = id;
    }
    // A step from a project file: the run is already in the document.
    void reloadedChange(int id, const TopoDS_Shape& shapeBefore) {
        clear();
        applied = true;
        bodyId = id;
        before = shapeBefore;
    }

    // Puts the document back. Not applied: nothing to do. The data STAYS, so
    // a diff of an undone step still says what ran. updateBody wipes the face
    // ids, so put them back when there were any.
    void undo(Document& doc) {
        if (!applied) return;
        if (created) {
            doc.removeBody(bodyId);
        } else {
            doc.updateBody(bodyId, before);
            if (!faceIds.empty())
                doc.setBodyFaceIds(bodyId, faceIds);
        }
        applied = false;
    }

    // The change this record describes, applied or not. Empty when no body is known.
    OperationDiff diff() const {
        OperationDiff d;
        if (bodyId < 0) return d;
        if (created) {
            d.created.push_back(bodyId);
        } else if (!before.IsNull()) {
            d.modifiedBefore.push_back({bodyId, before});
        }
        return d;
    }
};
