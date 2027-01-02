#include "OperationFactory.h"
#include "PlaneTransformOp.h"
#include "SweepOp.h"
#include "LoftOp.h"
#include "GuidedLoftOp.h"
#include "BoundaryFillOp.h"
#include "PatchOp.h"
#include "FaceTweakOp.h"
#include "SewOp.h"
#include "SketchTransformOp.h"
#include "SplitBodyOp.h"
#include "SeparateBodyOp.h"
#include "MirrorOp.h"
#include "CopyOp.h"
#include "AlignOp.h"
#include "AxisTransformOp.h"
#include "../core/Operation.h"

#include "PatternOp.h"
#include "ExtrudeOp.h"
#include "PushPullOp.h"
#include "MoveFaceOp.h"
#include "CombineSketchesOp.h"
#include "DuplicateSketchOp.h"
#include "DeleteSketchOp.h"
#include "DeleteConstructionOp.h"
#include "RevolveOp.h"
#include "ConstructionPlaneOp.h"
#include "ConstructionAxisOp.h"
#include "MeshTraceSetupOp.h"
#include "FilletOp.h"
#include "ChamferOp.h"
#include "ShellOp.h"
#include "TaperOp.h"
#include "ScaleFaceOp.h"
#include "DefeatureOp.h"
#include "OffsetFaceOp.h"
#include "SculptFaceOp.h"
#include "SurfaceEditOps.h"
#include "SurfaceExtrudeOp.h"
#include "TrimSurfaceOp.h"
#include "MergeFacesOp.h"
#include "MoveHoleOp.h"
#include "ProjectSketchOp.h"
#include "ResizeCylindricalOp.h"
#include "ThreadOp.h"
#include "PrimitiveOp.h"
#include "BooleanOp.h"
#include "DeleteOp.h"
#include "TransformOp.h"
#include "BatchTransformOp.h"

#include <map>

namespace OperationFactory {

namespace {
template <class Op> std::unique_ptr<Operation> make() { return std::make_unique<Op>(); }

using Maker = std::unique_ptr<Operation> (*)();
const std::map<std::string, Maker>& makers() {
    static const std::map<std::string, Maker> all{
        // Ops that can rehydrate to a fully editable state on reload. Each must
        // implement serializeParams / deserializeParams / rehydrateFromReload.
        //   - "pattern":  whole-body reference + scalar params.
        //   - "extrude":  profile re-derived from a persistent sketch id (Tier 2a);
        //                 declines rehydration for face-driven extrudes.
        //   - "pushpull": per-target profiles re-derived from (sketch id, region);
        //                 declines when any target is a bare body face.
        //   - "revolve":  profile re-derived from its sketch; axis is geometric
        //                 (origin+direction) and serialises directly.
        //   - datum creation ops: self-contained - params carry the computed
        //     plane/axis + its document id, so reloaded steps undo/redo cleanly.
        {"pattern", make<PatternOp>},
        {"extrude", make<ExtrudeOp>},
        {"pushpull", make<PushPullOp>},
        {"moveface", make<MoveFaceOp>},
        {"combine_sketches", make<CombineSketchesOp>},
        {"revolve", make<RevolveOp>},
        {"construction_plane", make<ConstructionPlaneOp>},
        {"construction_axis", make<ConstructionAxisOp>},
        // "mesh_trace_setup": no rehydrateFromReload (see MeshTraceSetupOp.h) -
        // falls back to a baked ReplayOp on reload, same as any op that hasn't
        // opted into full replay-editability.
        {"mesh_trace_setup", make<MeshTraceSetupOp>},
        //   - plane/axis gizmo transforms: pure pose snapshots, fully in the blob.
        //     Without these a brand-new file containing one plane move reloaded
        //     with frozen steps and the misleading "older save" amber banner.
        {"plane_transform", make<PlaneTransformOp>},
        {"axis_transform", make<AxisTransformOp>},
        //   - full-history-replay coverage: every remaining op type. align/mirror/
        //     split are body-id + numeric params; copy re-copies its live source;
        //     sketchtransform is a pure sketch-plane pose; loft/sweep persist
        //     their picked profile geometry as BREP compounds in the blob.
        {"align", make<AlignOp>},
        {"copy", make<CopyOp>},
        {"mirror", make<MirrorOp>},
        {"split_body", make<SplitBodyOp>},
        {"separate_body", make<SeparateBodyOp>},
        {"sketchtransform", make<materializr::SketchTransformOp>},
        {"loft", make<LoftOp>},
        {"guided_loft", make<GuidedLoftOp>},
        {"boundary_fill", make<BoundaryFillOp>},
        {"patch", make<PatchOp>},
        {"face_tweak", make<FaceTweakOp>},
        {"sew", make<SewOp>},
        {"sweep", make<SweepOp>},
        //   - Tier 2b (persistent sub-shape identity, see SubShapeIndex.h):
        //     edges/faces persist as ordinal indices into the step's input shape.
        {"fillet", make<FilletOp>},
        {"chamfer", make<ChamferOp>},
        {"shell", make<ShellOp>},
        {"taper", make<TaperOp>},
        {"scale_face", make<ScaleFaceOp>},
        {"defeature", make<DefeatureOp>},
        {"offset_face", make<OffsetFaceOp>},
        {"sculpt_face", make<SculptFaceOp>},
        {"extend_surface", make<ExtendSurfaceOp>},
        {"offset_surface", make<OffsetSurfaceOp>},
        {"surface_extrude", make<SurfaceExtrudeOp>},
        {"trim_surface", make<TrimSurfaceOp>},
        {"mergefaces", make<MergeFacesOp>},
        {"move_hole", make<MoveHoleOp>},
        {"project_sketch", make<ProjectSketchOp>},
        {"resize_cylindrical", make<ResizeCylindricalOp>},
        {"thread", make<ThreadOp>}, // pure derived geometry
        {"batchtransform", make<BatchTransformOp>},
        //   - body-id-referencing ops: target/tool/body ids (+ mode) live in the
        //     blob; rehydrate restores the pre-step shapes from the step diff so an
        //     editStep replays them as REAL ops. Without this they reload as baked
        //     ReplayOps that overwrite any edit made to an upstream step.
        {"boolean", make<BooleanOp>},
        {"delete", make<DeleteOp>},
        {"transform", make<TransformOp>},
        // Parametric primitives: kind + extents/radii live in the blob; the body
        // id is replayed via rehydrateFromReload's `created` list.
        {"primitive", make<materializr::PrimitiveOp>},
        // Sketch duplication: the copy is saved in the project's sketch list and
        // reloads on its own; this step binds to it for cross-session undo/redo.
        {"duplicate_sketch", make<DuplicateSketchOp>},
        // Sketch deletion: the sketch is gone from the saved list, so this reloads
        // as an inert step (rehydrateFromReload declines).
        {"delete_sketch", make<DeleteSketchOp>},
        // Construction plane / axis deletion: gone from the saved lists too, so the
        // blob carries the literal an undo re-adds.
        {"delete_construction", make<DeleteConstructionOp>},
    };
    return all;
}
} // namespace

std::unique_ptr<Operation> create(const std::string& typeId) {
    const auto it = makers().find(typeId);
    return it == makers().end() ? nullptr : it->second();
}

std::vector<std::string> typeIds() {
    std::vector<std::string> out;
    for (const auto& [typeId, maker] : makers()) out.push_back(typeId);
    return out;
}

} // namespace OperationFactory
