cmake_minimum_required(VERSION 3.20)

# ─── Google Test via FetchContent ────────────────────────────────────────────

include(FetchContent)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0
)
# Prevent overriding the parent project's compiler/linker settings on Windows
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()

# ─── Core library (sources under test) ──────────────────────────────────────
# OpenCASCADE and imgui_lib are already available from the parent CMakeLists.txt

find_package(ZLIB REQUIRED)
find_package(CURL REQUIRED)

add_library(materializr_core STATIC
    ${CMAKE_SOURCE_DIR}/src/core/Base64.cpp
    ${CMAKE_SOURCE_DIR}/src/core/Document.cpp
    ${CMAKE_SOURCE_DIR}/src/core/ModelDiagnostics.cpp
    ${CMAKE_SOURCE_DIR}/src/core/Material.cpp
    ${CMAKE_SOURCE_DIR}/src/core/History.cpp
    ${CMAKE_SOURCE_DIR}/src/core/SelectionManager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/MeshGuard.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ExtrudeOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/FilletOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/FilletProbe.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ChamferOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/BlendCut.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/BooleanOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/DeleteOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/TransformOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/BatchTransformOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/PushPullOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/Sketch.cpp
    ${CMAKE_SOURCE_DIR}/src/i18n.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/AirfoilImport.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SketchTool.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SketchOffset.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/PlaneReferences.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SketchEditOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/DuplicateSketchOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/DeleteSketchOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/DeleteConstructionOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/MoveHoleOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SketchSolver.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/Mate.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/MateSolver.cpp
    ${CMAKE_SOURCE_DIR}/src/ai/AiToolSchema.cpp
    ${CMAKE_SOURCE_DIR}/src/ai/AiToolDispatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/ai/AnthropicClient.cpp
    ${CMAKE_SOURCE_DIR}/src/ai/OpenAiCompatibleClient.cpp
    ${CMAKE_SOURCE_DIR}/src/ai/AiSessionController.cpp
    ${CMAKE_SOURCE_DIR}/src/ai/AiConnectionTest.cpp
    ${CMAKE_SOURCE_DIR}/src/plugin/PluginContext.cpp
    ${CMAKE_SOURCE_DIR}/src/plugin/PluginRegistry.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ShellOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/MoveFaceOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ThreadOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ThreadReuse.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SubShapeIndex.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/PlaneTransformOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/AxisTransformOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/CopyOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/AlignOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/MirrorOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SplitBodyOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SeparateBodyOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SketchTransformOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/LoftOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/GuidedLoftOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/BoundaryFillOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/PatchOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/FaceTweak.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/FaceTweakOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SewOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SweepOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ConstructionPlaneOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/MeshTraceSetupOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ConstructionAxisOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/OperationFactory.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/PatternOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/RevolveOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/TaperOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ScaleFaceOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/DefeatureOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/OffsetFace.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/OffsetFaceOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/NurbsSculpt.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SculptFaceOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/FitSpline.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SurfaceOps.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SurfaceEditOps.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SurfaceExtrudeOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/TrimSurfaceOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/MergeFacesOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ResizeCylindricalOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/CombineSketchesOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/PrimitiveOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ReplayOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/ProjectSketchOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/EdgeAnchor.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/FaceAnchor.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/TopoName.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/GenerationLedger.cpp
    ${CMAKE_SOURCE_DIR}/src/io/ProjectIO.cpp
    ${CMAKE_SOURCE_DIR}/src/io/SketchesAtStep.cpp
    ${CMAKE_SOURCE_DIR}/src/io/ImageDecode.cpp
    ${CMAKE_SOURCE_DIR}/src/io/MeshDiskCache.cpp
    ${CMAKE_SOURCE_DIR}/src/io/ImageEncode.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/FaceLineage.cpp
    ${CMAKE_SOURCE_DIR}/src/io/BrepIO.cpp
    ${CMAKE_SOURCE_DIR}/src/io/IgesIO.cpp
    ${CMAKE_SOURCE_DIR}/src/io/ObjExport.cpp
    ${CMAKE_SOURCE_DIR}/src/io/DxfExport.cpp
    ${CMAKE_SOURCE_DIR}/src/io/DxfImport.cpp
    ${CMAKE_SOURCE_DIR}/src/io/ThreeMfExport.cpp
    ${CMAKE_SOURCE_DIR}/src/io/GltfExport.cpp
    ${CMAKE_SOURCE_DIR}/src/io/StlIO.cpp
    ${CMAKE_SOURCE_DIR}/src/io/RefMeshImport.cpp
    ${CMAKE_SOURCE_DIR}/src/io/MeshDecimate.cpp
    ${CMAKE_SOURCE_DIR}/src/io/ProjectRecovery.cpp
    ${CMAKE_SOURCE_DIR}/src/io/SketchRecovery.cpp
    ${CMAKE_SOURCE_DIR}/src/core/Verbose.cpp
    ${CMAKE_SOURCE_DIR}/src/core/PerfLog.cpp
    ${CMAKE_SOURCE_DIR}/src/core/ProcessMemory.cpp
    ${CMAKE_SOURCE_DIR}/src/core/UiKeepAlive.cpp
    ${CMAKE_SOURCE_DIR}/src/core/ThrowTrace.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/Unfold.cpp
    ${CMAKE_SOURCE_DIR}/src/viewport/SectionCap.cpp
    ${CMAKE_SOURCE_DIR}/src/viewport/MeshWorker.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SketchRegionWorker.cpp
    ${CMAKE_SOURCE_DIR}/src/viewport/ParallelMesh.cpp
    # Picker + Camera are GL-free (pure OCCT + glm), so the hover-pick
    # regression test (test_picker.cpp) can drive them headless.
    ${CMAKE_SOURCE_DIR}/src/viewport/Picker.cpp
    ${CMAKE_SOURCE_DIR}/src/viewport/Camera.cpp
    # Op editors call materializr::inputNumber (ui/NumField.h), whose touch
    # branch lands in touchui::numberField. Tests never take that branch -
    # touchMode() is off - but the symbol still has to resolve at link time,
    # and this list is separate from the app's, so it does not inherit it.
    # The interactive-op controller base: its handle latch gates camera orbit
    # and pan, so the invariant needs a test (see test_iop_latch.cpp). Pulls in
    # only Document / History / SelectionManager / Operation + imgui.
    ${CMAKE_SOURCE_DIR}/src/app/InteractiveOpController.cpp
    ${CMAKE_SOURCE_DIR}/src/app/PushPullPreview.cpp
    ${CMAKE_SOURCE_DIR}/src/app/MoveFacePreview.cpp
    ${CMAKE_SOURCE_DIR}/src/app/FaceOpControllers.cpp
    ${CMAKE_SOURCE_DIR}/src/app/CylindricalPick.cpp
    ${CMAKE_SOURCE_DIR}/src/app/SnapshotPreview.cpp
    ${CMAKE_SOURCE_DIR}/src/app/GhostMesh.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/TouchWidgets.cpp
    # Installs OCCT's signal handler for every test binary - see the file for
    # why tests must run in the app's signal environment.
    ${CMAKE_CURRENT_SOURCE_DIR}/TestSignalInit.cpp
)

# The other half of that mechanism, and the one that was missing: the app
# defines OCC_CONVERT_SIGNALS on ITS target, but ShellOp.cpp & co. are compiled
# AGAIN into this library, which never got it - so every OCC_CATCH_SIGNALS in
# the code under test expanded to nothing and a kernel fault killed the test
# binary outright (issue #80, visible on OCCT 7.7.0). It has to be set here,
# where those sources are actually compiled; setting it on a test EXECUTABLE
# does nothing for them, since executables only link this library.
if(NOT WIN32)
    target_compile_definitions(materializr_core PRIVATE OCC_CONVERT_SIGNALS)


    # And force TestSignalInit.cpp's object INTO every test binary. Its
    # initialiser is referenced by nothing, and a static archive contributes
    # only the members whose symbols are needed - so the linker dropped it and
    # the handler was never installed (nm showed no OSD::SetSignal in the test
    # binary at all). `-u` on the consumer's link line makes ld pull the member
    # in. An OBJECT library would also fix it, but this archive RELIES on
    # dead-stripping: SketchTool.cpp references Text/SVG symbols that live in
    # the app, and the handful of tests needing them supply their own stubs.
    # `-u` takes the LINKER-level name, and those differ by object format:
    # Mach-O prefixes C symbols with an underscore, ELF does not. Passing the
    # ELF spelling to Apple's ld fails the link outright with
    # "Undefined symbols ... mzrInstallOcctSignalHandler, referenced from
    # <initial-undefines>" - it looks for a symbol that cannot exist there.
    if(APPLE)
        target_link_options(materializr_core INTERFACE "-u" "_mzrInstallOcctSignalHandler")
    else()
        target_link_options(materializr_core INTERFACE "-u" "mzrInstallOcctSignalHandler")
    endif()
endif()

# MSVC only. The app target sets these (see the MSVC block in the top-level
# CMakeLists.txt) but materializr_core never did, and that gap has broken the
# Windows build twice now: once when a lean core header used M_PI directly, and
# once when a test included core/Units.h (which pulls <cmath>) BEFORE an OCCT
# header. OCCT defines M_PI only via "#ifndef _USE_MATH_DEFINES / #define /
# #include <math.h>" in Standard_Real.hxx, which is a no-op once <math.h> has
# already been included, so the inline bodies in gp_Vec.hxx and gp_Dir.hxx then
# fail to compile.
#
# PUBLIC, not PRIVATE: the test targets link materializr_core and must inherit
# it, since they are where the bad include order actually appears.
if(MSVC)
    target_compile_definitions(materializr_core PUBLIC _USE_MATH_DEFINES NOMINMAX)
endif()

target_include_directories(materializr_core PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)
# Mark OpenCASCADE as a SYSTEM include so its own deprecated declarations
# (e.g. std::iterator under C++17) don't spam our build with warnings.
target_include_directories(materializr_core SYSTEM PUBLIC
    ${OpenCASCADE_INCLUDE_DIR}
)

# OCCT 7.8 renamed the data-exchange toolkits (TKSTL -> TKDESTL). The app target
# version-gates this (see the top-level CMakeLists); the test lib must too, or it
# won't link on the pre-refactor OCCT that distros like Ubuntu 24.04 ship (7.6.3,
# where the STL toolkit is still TKSTL). Gate on MAJOR/MINOR - the config sets
# those even when it leaves the combined OpenCASCADE_VERSION string empty.
if(OpenCASCADE_MAJOR_VERSION EQUAL 7 AND OpenCASCADE_MINOR_VERSION LESS 8)
    set(OCCT_STL_LIB TKSTL)
    set(OCCT_IGES_LIB TKIGES)
else()
    set(OCCT_STL_LIB TKDESTL)
    set(OCCT_IGES_LIB TKDEIGES)
endif()

target_link_libraries(materializr_core PUBLIC
    imgui_lib
    glm::glm
    TKernel
    TKMath
    TKG3d
    TKBRep
    TKGeomBase
    TKTopAlgo
    TKPrim
    TKBool
    TKFillet
    TKOffset
    TKBO
    TKBin
    ${OCCT_STL_LIB}  # RWStl (STL read) for StlIO - TKSTL (<7.8) / TKDESTL (>=7.8)
    ${OCCT_IGES_LIB} # IGESControl for IgesIO (test_exchange_io) - same version gate
    TKXSBase     # exchange base for the IGES reader/writer
    TKShHealing  # ShapeUpgrade_UnifySameDomain for StlIO
    TKMesh       # BRepMesh_IncrementalMesh for Unfold (curved faces)
    ZLIB::ZLIB
    nlohmann_json::nlohmann_json
    CURL::libcurl
)

# ─── Test executables ────────────────────────────────────────────────────────

# test_document
add_executable(test_document test_document.cpp)
target_link_libraries(test_document PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_document COMMAND test_document)

# test_separate_body - Separate op splits disconnected solids into bodies
add_executable(test_separate_body test_separate_body.cpp)
target_link_libraries(test_separate_body PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_separate_body COMMAND test_separate_body)

# test_stepped_hole_profile - #60: stepped hole doesn't extrude a floating plug
add_executable(test_stepped_hole_profile test_stepped_hole_profile.cpp)
target_link_libraries(test_stepped_hole_profile PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_stepped_hole_profile COMMAND test_stepped_hole_profile)

# test_edgeop_highlight_reload - fallback recovers bevel faces without gen=
add_executable(test_edgeop_highlight_reload test_edgeop_highlight_reload.cpp)
target_link_libraries(test_edgeop_highlight_reload PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_edgeop_highlight_reload COMMAND test_edgeop_highlight_reload)

# test_topo_contract - THE topological-naming contract: one case per
# (reference kind x upstream-edit kind), driven through the real replay path.
add_executable(test_topo_contract test_topo_contract.cpp)
target_link_libraries(test_topo_contract PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_contract COMMAND test_topo_contract)

# test_thread_profiles - generalized thread cross-sections build valid solids
# (external + internal) + the fit-clearance path.
add_executable(test_thread_profiles test_thread_profiles.cpp)
target_link_libraries(test_thread_profiles PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_thread_profiles COMMAND test_thread_profiles)

# test_thread_reflow - ops on threaded bodies reflow beneath the Thread step
# (threads-last by reflow, not refusal) and the thread re-cuts on the result.
add_executable(test_thread_reflow test_thread_reflow.cpp)
target_link_libraries(test_thread_reflow PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_thread_reflow COMMAND test_thread_reflow)

# test_resize_cylindrical - Edit Diameter confines its change to the resized
# segment (shrinking one step of a stepped rod must not hollow the neighbour).
add_executable(test_resize_cylindrical test_resize_cylindrical.cpp)
target_link_libraries(test_resize_cylindrical PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_resize_cylindrical COMMAND test_resize_cylindrical)

# test_sketch_edit_cascade - editing a sketch drives a hole through a chamfer
add_executable(test_sketch_edit_cascade test_sketch_edit_cascade.cpp)
target_link_libraries(test_sketch_edit_cascade PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_edit_cascade COMMAND test_sketch_edit_cascade)

# test_extrude_recovered_profile - seed miss uses saved footprint, not ALL regions
add_executable(test_extrude_recovered_profile test_extrude_recovered_profile.cpp)
target_link_libraries(test_extrude_recovered_profile PRIVATE materializr_core gtest gtest_main)
target_compile_definitions(test_extrude_recovered_profile PRIVATE MZR_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
add_test(NAME test_extrude_recovered_profile COMMAND test_extrude_recovered_profile)

# test_extrude_touching_regions - one join / cut over two regions with a shared line
add_executable(test_extrude_touching_regions test_extrude_touching_regions.cpp)
target_link_libraries(test_extrude_touching_regions PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_extrude_touching_regions COMMAND test_extrude_touching_regions)

# test_project_wrap_orientation - sketch wrapped on a cylinder is not mirrored
add_executable(test_project_wrap_orientation test_project_wrap_orientation.cpp)
target_link_libraries(test_project_wrap_orientation PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_project_wrap_orientation COMMAND test_project_wrap_orientation)

# test_project_lathe - projection onto a lathed body, with a sliver region
add_executable(test_project_lathe test_project_lathe.cpp)
target_link_libraries(test_project_lathe PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_project_lathe COMMAND test_project_lathe)

# test_length_edit - the transactions behind every length widget (no ImGui)
add_executable(test_length_edit test_length_edit.cpp)
target_link_libraries(test_length_edit PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_length_edit COMMAND test_length_edit)

# test_units - display units: the one place a length changes unit (mm/cm/m/in/ft)
add_executable(test_units test_units.cpp)
target_link_libraries(test_units PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_units COMMAND test_units)

# test_dim_label_offset - dimension tag placement offsets (drag to reposition)
add_executable(test_dim_label_offset test_dim_label_offset.cpp)
target_link_libraries(test_dim_label_offset PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_dim_label_offset COMMAND test_dim_label_offset)

# test_dim_angle_arc - angle-dimension wedge geometry + leader target (#243):
# the leader must start ON the drawn arc, not on the centroid anchor that
# dimensionAutoAnchor uses for stored label offsets.
add_executable(test_dim_angle_arc test_dim_angle_arc.cpp)
target_link_libraries(test_dim_angle_arc PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_dim_angle_arc COMMAND test_dim_angle_arc)

# test_dim_angle_junction - wedge vertex for lines that meet WITHOUT a shared
# point ID (T-touch, X-crossing, overshoot): anchor at the true carrier
# intersection, not the closest-endpoint midpoint. Welded path must stay
# byte-identical to test_dim_angle_arc's pins.
add_executable(test_dim_angle_junction test_dim_angle_junction.cpp)
target_link_libraries(test_dim_angle_junction PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_dim_angle_junction COMMAND test_dim_angle_junction)

# test_dim_click_flow - two-click dimension commit: a pair dim goes ready on
# the second click with the label auto-placed (no third placement click);
# single-entity dims still place their label via the empty-space click.
add_executable(test_dim_click_flow test_dim_click_flow.cpp)
target_link_libraries(test_dim_click_flow PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_dim_click_flow COMMAND test_dim_click_flow)

# test_dim_draft_repro - the live draft-1.mzsketch geometry replayed through
# the real click path: every angle pair in the file must yield renderable
# wedge geometry (a false return is what makes the render pass draw nothing),
# the stored point-line dim's picks must reproduce its value, and the
# two-tier near-parallel window is pinned (band kinks auto-switch to angle,
# exact-collinear carriers still refuse).
add_executable(test_dim_draft_repro test_dim_draft_repro.cpp)
target_link_libraries(test_dim_draft_repro PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_dim_draft_repro COMMAND test_dim_draft_repro)

# test_fillet_probe - deadline guard for OCCT's uninterruptible fillet builder
add_executable(test_fillet_probe test_fillet_probe.cpp)
target_link_libraries(test_fillet_probe PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_fillet_probe COMMAND test_fillet_probe)

# test_section_cap - section-view cross-section cap geometry (issue #15)
add_executable(test_section_cap test_section_cap.cpp)
target_link_libraries(test_section_cap PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_section_cap COMMAND test_section_cap)

# test_ghost_mesh - the push/pull ghost is built from the profile's triangulation, never the mesher
add_executable(test_ghost_mesh test_ghost_mesh.cpp)
target_link_libraries(test_ghost_mesh PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_ghost_mesh COMMAND test_ghost_mesh)

# test_pushpull_preview - the off-thread preview equals a direct execute and never touches the live document
add_executable(test_pushpull_preview test_pushpull_preview.cpp)
target_link_libraries(test_pushpull_preview PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_pushpull_preview COMMAND test_pushpull_preview)

add_executable(test_move_face_preview test_move_face_preview.cpp)
target_link_libraries(test_move_face_preview PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_move_face_preview COMMAND test_move_face_preview)

add_executable(test_move_face_async test_move_face_async.cpp)
target_link_libraries(test_move_face_async PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_move_face_async COMMAND test_move_face_async)

# test_async_job - one owned worker job at a time, parked when replaced, joined by the destructor
add_executable(test_async_job test_async_job.cpp)
target_link_libraries(test_async_job PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_async_job COMMAND test_async_job)

# test_snapshot_preview - a snapshot-body op run on a private copy equals the inline execute and never touches the snapshot
add_executable(test_snapshot_preview test_snapshot_preview.cpp)
target_link_libraries(test_snapshot_preview PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_snapshot_preview COMMAND test_snapshot_preview)

# test_stl_truncation - an STL that only partly parses must fail, not import a fragment
add_executable(test_stl_truncation test_stl_truncation.cpp)
target_link_libraries(test_stl_truncation PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_stl_truncation COMMAND test_stl_truncation)

# test_preview_adoption - adopting the preview worker's result at commit only when the body and selection still match
add_executable(test_preview_adoption test_preview_adoption.cpp)
target_link_libraries(test_preview_adoption PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_preview_adoption COMMAND test_preview_adoption)

# test_op_progress - cancelling a heavy op from its progress reporter aborts the kernel algorithm and leaves the document untouched
add_executable(test_op_progress test_op_progress.cpp)
target_link_libraries(test_op_progress PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_op_progress COMMAND test_op_progress)

# test_draw_throttle - the load loop polls every body but draws its vsync'd progress frame only when the throttle allows
add_executable(test_draw_throttle test_draw_throttle.cpp)
target_link_libraries(test_draw_throttle PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_draw_throttle COMMAND test_draw_throttle)

# test_perf_log - the speed log records frames and edits as JSON lines against a fake clock, so every number is exact
add_executable(test_perf_log test_perf_log.cpp)
target_link_libraries(test_perf_log PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_perf_log COMMAND test_perf_log)

# test_process_memory - live process memory can only be checked against invariants (positive, peak >= use), never fixed values
add_executable(test_process_memory test_process_memory.cpp)
target_link_libraries(test_process_memory PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_process_memory COMMAND test_process_memory)

# The pool is core-only; the load integration also compiles the real caller
# on every desktop platform. Windows uses a dedicated sink that initializes
# GLEW's function pointers instead of defining ordinary GL symbols.
add_executable(test_parallel_mesh test_parallel_mesh.cpp)
target_link_libraries(test_parallel_mesh PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_parallel_mesh COMMAND test_parallel_mesh)
set_tests_properties(test_parallel_mesh PROPERTIES TIMEOUT 60)
get_target_property(_parmesh_app_sources materializr SOURCES)
get_target_property(_parmesh_core_sources materializr_core SOURCES)
foreach(_source IN LISTS _parmesh_app_sources)
    if(_source MATCHES "^src/" AND NOT _source STREQUAL "src/main.cpp")
        set(_absolute "${CMAKE_SOURCE_DIR}/${_source}")
        if(NOT _absolute IN_LIST _parmesh_core_sources)
            target_sources(test_parallel_mesh PRIVATE "${_absolute}")
        endif()
    endif()
endforeach()
# Compile the pool with its test-only invocation counter too. The archive
# copy stays unreferenced; production and the other core tests keep it.
# This relies on materializr_core being a STATIC archive, whose members
# are pulled in only to resolve an otherwise-undefined symbol - the two
# ParallelMesh.o's coexist because neither is ever forced to resolve
# against the other from this target. If materializr_core (or any of the
# other MZR_PARALLEL_MESH_TESTING-gated files: ShapeRenderer.cpp,
# Application.cpp) ever becomes a shared/object library, or is force-
# linked whole, this becomes a silent ODR violation with no compiler
# diagnostic.
target_sources(test_parallel_mesh PRIVATE
    ${CMAKE_SOURCE_DIR}/src/viewport/ParallelMesh.cpp)
if(WIN32)
    target_sources(test_parallel_mesh PRIVATE parallel_mesh_gl_sinks_win32.cpp)
else()
    target_sources(test_parallel_mesh PRIVATE parallel_mesh_gl_sinks.cpp)
endif()
target_compile_definitions(test_parallel_mesh PRIVATE MZR_PARALLEL_MESH_TESTING
    $<TARGET_PROPERTY:materializr,COMPILE_DEFINITIONS>)
target_include_directories(test_parallel_mesh PRIVATE
    $<TARGET_PROPERTY:materializr,INCLUDE_DIRECTORIES>)
target_link_libraries(test_parallel_mesh PRIVATE
    $<TARGET_PROPERTY:materializr,LINK_LIBRARIES>)

# test_iop_async_preview - the SnapshotBody engine's off-thread preview: inline until slow, trails the slider, cancel/commit mid-job
add_executable(test_iop_async_preview test_iop_async_preview.cpp)
target_link_libraries(test_iop_async_preview PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_iop_async_preview COMMAND test_iop_async_preview)

# test_pushpull_dispatch - inline until slow, one job at a time, land then relaunch when the arrow moved
add_executable(test_pushpull_dispatch test_pushpull_dispatch.cpp)
target_link_libraries(test_pushpull_dispatch PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_pushpull_dispatch COMMAND test_pushpull_dispatch)

# test_body_changes - which bodies an edit changed, so a preview re-tessellates only those
add_executable(test_body_changes test_body_changes.cpp)
target_compile_definitions(test_body_changes PRIVATE MZR_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_body_changes PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_body_changes COMMAND test_body_changes)

# test_mesh_dispatch - in-frame, worker or wait: never asks the worker twice for one request
add_executable(test_mesh_dispatch test_mesh_dispatch.cpp)
target_link_libraries(test_mesh_dispatch PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_mesh_dispatch COMMAND test_mesh_dispatch)

# test_mesh_tag - when the renderer may skip the mesher, including bodies with a face it cannot triangulate
add_executable(test_mesh_tag test_mesh_tag.cpp)
target_link_libraries(test_mesh_tag PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_mesh_tag COMMAND test_mesh_tag)

# test_turned_mesh - a lathe body's spline face is laid out as a grid, close to the surface and closed (#315)
add_executable(test_turned_mesh test_turned_mesh.cpp)
target_link_libraries(test_turned_mesh PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_turned_mesh COMMAND test_turned_mesh)

# test_mesh_worker - off-thread meshing lands the same triangulation as a direct run
add_executable(test_mesh_worker test_mesh_worker.cpp)
target_link_libraries(test_mesh_worker PRIVATE materializr_core gtest gtest_main Threads::Threads)
add_test(NAME test_mesh_worker COMMAND test_mesh_worker)

# test_picker - hover picking reuses the renderer mesh, never re-runs the mesher
add_executable(test_picker test_picker.cpp)
target_link_libraries(test_picker PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_picker COMMAND test_picker)

# test_history
add_executable(test_history test_history.cpp)
target_link_libraries(test_history PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_history COMMAND test_history)

add_executable(test_sketch_cascade_target test_sketch_cascade_target.cpp)
target_link_libraries(test_sketch_cascade_target PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_cascade_target COMMAND test_sketch_cascade_target)

# test_recovery - multi-instance recovery slots (flock claim/probe/orphan scan)
add_executable(test_recovery test_recovery.cpp)
target_link_libraries(test_recovery PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_recovery COMMAND test_recovery)

# test_recovery_popup_turntaking - headless dear imgui popup-stack regression
# for the "Recover Sketch?" modal rendering empty/stuck when it collides with
# another raw-every-frame OpenPopup (the launch update-check popup). Pure
# ImGui mechanics - links imgui_lib directly, no OCCT/materializr_core needed.
add_executable(test_recovery_popup_turntaking test_recovery_popup_turntaking.cpp)
target_link_libraries(test_recovery_popup_turntaking PRIVATE imgui_lib gtest gtest_main)
add_test(NAME test_recovery_popup_turntaking COMMAND test_recovery_popup_turntaking)

# Exchange formats: BREP round-trip, OBJ/DXF/3MF structural checks
add_executable(test_exchange_io test_exchange_io.cpp)
target_link_libraries(test_exchange_io PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_exchange_io COMMAND test_exchange_io)

# Face lineage: bevel identity through boolean splits + save/load (#49/#51)
add_executable(test_face_lineage test_face_lineage.cpp)
target_link_libraries(test_face_lineage PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_face_lineage COMMAND test_face_lineage)

# Sticky rim attachment: a point placed on a circle/arc rides it, then lets go
add_executable(test_sticky_rim test_sticky_rim.cpp)
target_link_libraries(test_sticky_rim PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sticky_rim COMMAND test_sticky_rim)

# Trim on a polygon edge deletes the whole polygon, not a partial line-trim
add_executable(test_sketch_trim_polygon test_sketch_trim_polygon.cpp)
target_link_libraries(test_sketch_trim_polygon PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_trim_polygon COMMAND test_sketch_trim_polygon)

add_executable(test_sketch_trim_spline test_sketch_trim_spline.cpp)
target_link_libraries(test_sketch_trim_spline PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_trim_spline COMMAND test_sketch_trim_spline)

# Select+Delete on a polygon edge/vertex/center cascades the whole polygon,
# not a partial corruption; Line-tool chain backtracking near a polygon
# doesn't destroy it either
add_executable(test_sketch_select_delete_polygon test_sketch_select_delete_polygon.cpp)
target_link_libraries(test_sketch_select_delete_polygon PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_select_delete_polygon COMMAND test_sketch_select_delete_polygon)

# test_sketch_copy_elements - sketch Copy duplicates every element type, not just points and lines (#182)
add_executable(test_sketch_copy_elements test_sketch_copy_elements.cpp)
target_link_libraries(test_sketch_copy_elements PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_copy_elements COMMAND test_sketch_copy_elements)

# test_arc_pick_zone - an arc is picked along the arc itself, not the whole circle it was cut from (#183)
add_executable(test_arc_pick_zone test_arc_pick_zone.cpp)
target_link_libraries(test_arc_pick_zone PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_arc_pick_zone COMMAND test_arc_pick_zone)

# test_sketch_pick_overlap - overlapping lines: construction first, repeat click cycles
add_executable(test_sketch_pick_overlap test_sketch_pick_overlap.cpp)
target_link_libraries(test_sketch_pick_overlap PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_pick_overlap COMMAND test_sketch_pick_overlap)

# test_plane_references - body outline / cross-section / other sketches on the plane become snap references
add_executable(test_plane_references test_plane_references.cpp)
target_link_libraries(test_plane_references PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_plane_references COMMAND test_plane_references)

# test_sketch_reference_tool - the Reference tool copies on-plane geometry into the sketch
add_executable(test_sketch_reference_tool test_sketch_reference_tool.cpp)
target_link_libraries(test_sketch_reference_tool PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_reference_tool COMMAND test_sketch_reference_tool)

# Select-mode click picks splines (sampled-curve distance, raw cursor)
add_executable(test_sketch_spline_click_select test_sketch_spline_click_select.cpp)
target_link_libraries(test_sketch_spline_click_select PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_spline_click_select COMMAND test_sketch_spline_click_select)

# Face-sketch grid direction: world-aligned edge beats the longest diagonal
add_executable(test_sketch_plane_axis test_sketch_plane_axis.cpp)
target_link_libraries(test_sketch_plane_axis PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_plane_axis COMMAND test_sketch_plane_axis)

# Typed sketch values beat the snap grid (circle radius, rect from centre)
add_executable(test_typed_sketch_values test_typed_sketch_values.cpp)
target_link_libraries(test_typed_sketch_values PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_typed_sketch_values COMMAND test_typed_sketch_values)

# DOF accounting for non-point freedoms (circle/arc radius)
add_executable(test_sketch_dof test_sketch_dof.cpp)
target_link_libraries(test_sketch_dof PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_dof COMMAND test_sketch_dof)

# Adjusting a dimension after the sketch has solved must not mirror geometry
add_executable(test_sketch_dim_adjust test_sketch_dim_adjust.cpp)
target_link_libraries(test_sketch_dim_adjust PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_dim_adjust COMMAND test_sketch_dim_adjust)

# Shrinking a hole that exits through a near-coplanar seam (#81 follow-on)
add_executable(test_shrink_over_seam test_shrink_over_seam.cpp)
target_link_libraries(test_shrink_over_seam PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_shrink_over_seam COMMAND test_shrink_over_seam)

# Split Body: off-centre planes, undo, and param round-trip (Split dialog)
add_executable(test_split_offset test_split_offset.cpp)
target_link_libraries(test_split_offset PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_split_offset COMMAND test_split_offset)

# test_split_on_edit - the second half of a split survives an edit of an earlier step
add_executable(test_split_on_edit test_split_on_edit.cpp
    ${CMAKE_SOURCE_DIR}/src/app/HistoryEditPreview.cpp)
target_link_libraries(test_split_on_edit PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_split_on_edit COMMAND test_split_on_edit)

# test_mode_change_undo - a step is undone with the settings it ran with
add_executable(test_mode_change_undo test_mode_change_undo.cpp
    ${CMAKE_SOURCE_DIR}/src/app/EdgeOpController.cpp
    ${CMAKE_SOURCE_DIR}/src/app/HistoryEditPreview.cpp)
target_link_libraries(test_mode_change_undo PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_mode_change_undo COMMAND test_mode_change_undo)

# test_edit_rollback - a refused edit puts every step and the document back
add_executable(test_edit_rollback test_edit_rollback.cpp)
target_link_libraries(test_edit_rollback PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_edit_rollback COMMAND test_edit_rollback)

# Merge Faces: whole-body vs face-scoped repair of split coplanar faces (#81)
add_executable(test_merge_faces test_merge_faces.cpp)
target_link_libraries(test_merge_faces PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_merge_faces COMMAND test_merge_faces)

add_executable(test_unify_guard test_unify_guard.cpp)
target_link_libraries(test_unify_guard PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_unify_guard COMMAND test_unify_guard)

# Extrude region identity: draw/extrude/draw-more replays correctly (#53)
add_executable(test_extrude_regions test_extrude_regions.cpp)
target_link_libraries(test_extrude_regions PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_extrude_regions COMMAND test_extrude_regions)

# test_operations
add_executable(test_operations test_operations.cpp)
target_link_libraries(test_operations PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_operations COMMAND test_operations)

# test_selection
add_executable(test_selection test_selection.cpp)
target_link_libraries(test_selection PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_selection COMMAND test_selection)

# test_reload_edit - boolean/delete rehydrate so edits upstream of them propagate
add_executable(test_reload_edit test_reload_edit.cpp)
target_link_libraries(test_reload_edit PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_reload_edit COMMAND test_reload_edit)

# test_body_ids_after_reopen - a new body does not get an id the history still uses
add_executable(test_body_ids_after_reopen test_body_ids_after_reopen.cpp)
target_link_libraries(test_body_ids_after_reopen PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_body_ids_after_reopen COMMAND test_body_ids_after_reopen)

# test_body_name_on_edit - a name the user typed survives an edit of the step that made the body
add_executable(test_body_name_on_edit test_body_name_on_edit.cpp)
target_link_libraries(test_body_name_on_edit PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_body_name_on_edit COMMAND test_body_name_on_edit)

# test_refused_apply - a step can still be edited after Apply refused a value
add_executable(test_refused_apply test_refused_apply.cpp)
target_link_libraries(test_refused_apply PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_refused_apply COMMAND test_refused_apply)

# test_unsaved_mark - an edited step counts as an unsaved change
add_executable(test_unsaved_mark test_unsaved_mark.cpp)
target_include_directories(test_unsaved_mark PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_unsaved_mark PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_unsaved_mark COMMAND test_unsaved_mark)

# test_move_hole - moving a through-hole (round/square) re-cuts cleanly
add_executable(test_move_hole test_move_hole.cpp)
target_link_libraries(test_move_hole PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_move_hole COMMAND test_move_hole)

# test_pushpull_normal - outward-normal correction on holed/annular faces
add_executable(test_pushpull_normal test_pushpull_normal.cpp)
target_link_libraries(test_pushpull_normal PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_pushpull_normal COMMAND test_pushpull_normal)

# test_pushpull_whole_sketch - one push moves every contour of a sketch the same way (#253)
add_executable(test_pushpull_whole_sketch test_pushpull_whole_sketch.cpp)
target_link_libraries(test_pushpull_whole_sketch PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_pushpull_whole_sketch COMMAND test_pushpull_whole_sketch)

# test_pushpull_through - a cut consuming the whole body must be refused
add_executable(test_pushpull_through test_pushpull_through.cpp)
target_link_libraries(test_pushpull_through PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_pushpull_through COMMAND test_pushpull_through)

# test_duplicate_sketch - a duplicated sketch is severed from the source's body (#21)
add_executable(test_duplicate_sketch test_duplicate_sketch.cpp)
target_link_libraries(test_duplicate_sketch PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_duplicate_sketch COMMAND test_duplicate_sketch)

# test_sketch_corner - sketch fillet / chamfer of a two-line corner
add_executable(test_sketch_corner test_sketch_corner.cpp)
target_link_libraries(test_sketch_corner PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_corner COMMAND test_sketch_corner)

# test_sketch_join_lines - deleting a point between two lines keeps the line (#190)
add_executable(test_sketch_join_lines test_sketch_join_lines.cpp)
target_link_libraries(test_sketch_join_lines PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_join_lines COMMAND test_sketch_join_lines)

# test_delete_sketch - sketch deletion goes through History and is undoable
add_executable(test_delete_sketch test_delete_sketch.cpp)
target_link_libraries(test_delete_sketch PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_delete_sketch COMMAND test_delete_sketch)

# test_region_adoption - a contour drawn after a Push/Pull or Extrude was made is added to it
add_executable(test_region_adoption test_region_adoption.cpp)
target_link_libraries(test_region_adoption PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_region_adoption COMMAND test_region_adoption)

# test_contour_scope - a feature applied to picked contours follows only their copies
add_executable(test_contour_scope test_contour_scope.cpp)
target_link_libraries(test_contour_scope PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_contour_scope COMMAND test_contour_scope)

# test_mirror_origin - mirror a body about the world origin planes (#153)
add_executable(test_mirror_origin test_mirror_origin.cpp)
target_link_libraries(test_mirror_origin PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_mirror_origin COMMAND test_mirror_origin)

# test_pattern_multibody - a pattern over several selected bodies (bug report 11-13-26)
add_executable(test_pattern_multibody test_pattern_multibody.cpp)
target_link_libraries(test_pattern_multibody PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_pattern_multibody COMMAND test_pattern_multibody)

# test_sweep - a profile swept along a path (#167)
add_executable(test_sweep test_sweep.cpp)
# The STEP round-trip test needs the STEP toolkits. OCCT_DATAEXCHANGE_LIBS is only
# set in the non-Windows branch of the top-level file (Windows links the umbrella
# ${OpenCASCADE_LIBRARIES} instead), so it is empty there and the test failed to link.
if(WIN32)
    set(_mzr_step_libs ${OpenCASCADE_LIBRARIES})
else()
    set(_mzr_step_libs ${OCCT_DATAEXCHANGE_LIBS} TKXSBase)
endif()
target_link_libraries(test_sweep PRIVATE materializr_core gtest gtest_main ${_mzr_step_libs})
add_test(NAME test_sweep COMMAND test_sweep)

# test_stl_import - STL triangle soup sews into a clean 6-face solid (parked feature)
add_executable(test_stl_import test_stl_import.cpp)
target_link_libraries(test_stl_import PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_stl_import COMMAND test_stl_import)

# test_unfold - planar-net flatten engine (box -> area-preserving net)
add_executable(test_unfold test_unfold.cpp)
target_link_libraries(test_unfold PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_unfold COMMAND test_unfold)

# test_generative_edges - fillet corner anchored to sketch vertex survives resize
add_executable(test_generative_edges test_generative_edges.cpp)
target_link_libraries(test_generative_edges PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_generative_edges COMMAND test_generative_edges)

# test_topo_name - unified naming layer: best-first resolve, unknown-scheme
# skip + preservation, ordinal round-trip (experiment/face-anchors)
add_executable(test_topo_name test_topo_name.cpp)
target_link_libraries(test_topo_name PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_name COMMAND test_topo_name)

# test_topo_edge - EdgeAnchor migrated behind the registry ("sketchedge"):
# resolveSet distinctness + survives-resize through the unified layer
add_executable(test_topo_edge test_topo_edge.cpp)
target_link_libraries(test_topo_edge PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_edge COMMAND test_topo_edge)

# test_topo_thread - a live op (ThreadOp) follows an upstream cylinder move by
# re-resolving its target-face topo::Ref and re-deriving axis/radius (rung 3)
add_executable(test_topo_thread test_topo_thread.cpp)
target_link_libraries(test_topo_thread PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_thread COMMAND test_topo_thread)

# test_topo_gen - generation-map lineage naming: a prism side face named by its
# generating profile edge resolves correctly after a profile edit (rung 4)
add_executable(test_topo_gen test_topo_gen.cpp)
target_link_libraries(test_topo_gen PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_gen COMMAND test_topo_gen)

# test_tool_dialog_sizes - saved tool-dialog sizes parse and serialize (#234)
add_executable(test_tool_dialog_sizes test_tool_dialog_sizes.cpp)
target_include_directories(test_tool_dialog_sizes PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tool_dialog_sizes PRIVATE gtest gtest_main)
add_test(NAME test_tool_dialog_sizes COMMAND test_tool_dialog_sizes)

# bench_stl_import - manual stopwatch for STL import stages (not run by ctest)
add_executable(bench_stl_import bench_stl_import.cpp)
target_link_libraries(bench_stl_import PRIVATE materializr_core)

# make_speed_projects - writes and checks the projects of docs/speed-test.md
# (not run by ctest)
add_executable(make_speed_projects make_speed_projects.cpp)
target_link_libraries(make_speed_projects PRIVATE materializr_core)
# A saved file names the version that wrote it. Without one the app takes it for an
# old file and re-runs the sketches on open, which would be timed as part of the open.
set_source_files_properties(${CMAKE_SOURCE_DIR}/src/io/ProjectIO.cpp PROPERTIES
    COMPILE_DEFINITIONS "MATERIALIZR_VERSION=\"${PROJECT_VERSION}${MATERIALIZR_VERSION_SUFFIX}\"")

# probe_anchor_coverage - diagnostic: anchor classification of a real project's
# fillets against every sketch (experiment/generative-edges, not run by ctest)
add_executable(probe_anchor_coverage probe_anchor_coverage.cpp)
target_link_libraries(probe_anchor_coverage PRIVATE materializr_core)

# probe_undo_redo - diagnostic: walk a real project's history down (undo) and up
# (redo), flagging failed/no-op steps and state drift
add_executable(probe_undo_redo probe_undo_redo.cpp)
target_link_libraries(probe_undo_redo PRIVATE materializr_core)

# probe_face_coverage - diagnostic: generative FACE naming coverage of a real
# project's bodies against every sketch (experiment/face-anchors)
add_executable(probe_face_coverage probe_face_coverage.cpp)
target_link_libraries(probe_face_coverage PRIVATE materializr_core)

# test_sketch_offset - Offset tool geometry core: chain walk, offsetting,
# corner fix-up and the "every offset point is exactly |d| from the source"
# validity invariant. Headless: no GL, no window.
# The state-machine cases pull in SketchTool.h/.cpp, which needs TextSketchOp
# (handleTextTool) and SvgImport (handleSvgTool) - same extra sources and
# Font_* libraries test_sketch_dimension links for the same reason.
add_executable(test_sketch_offset test_sketch_offset.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/TextSketchOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SvgImport.cpp)
target_link_libraries(test_sketch_offset PRIVATE materializr_core gtest gtest_main
    TKV3d TKService)
add_test(NAME test_sketch_offset COMMAND test_sketch_offset)

# test_gpu_limits - multisampling stops at 2x on Intel Arc (#123)
add_executable(test_gpu_limits test_gpu_limits.cpp)
target_link_libraries(test_gpu_limits PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_gpu_limits COMMAND test_gpu_limits)

# test_spline_offset_222 - offset splines stay closed and extrude (#222)
add_executable(test_spline_offset_222 test_spline_offset_222.cpp)
target_link_libraries(test_spline_offset_222 PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_spline_offset_222 COMMAND test_spline_offset_222)

# test_sketch_regions - multi-loop interior selection (wire-orientation fix)
add_executable(test_sketch_regions test_sketch_regions.cpp)
target_link_libraries(test_sketch_regions PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_regions COMMAND test_sketch_regions)

# test_sketch_drawn_regions - whole-sketch Push/Pull skips the host face's leftover region
add_executable(test_sketch_drawn_regions test_sketch_drawn_regions.cpp)
target_link_libraries(test_sketch_drawn_regions PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_drawn_regions COMMAND test_sketch_drawn_regions)

# test_sketch_ghost - a sketch emptied by undo hides until redo, purged once the redo chain is gone
add_executable(test_sketch_ghost test_sketch_ghost.cpp)
target_link_libraries(test_sketch_ghost PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_ghost COMMAND test_sketch_ghost)

# test_revolve_cascade - editing a Lathe's sketch rebuilds the body (cascade covers Revolve)
add_executable(test_revolve_cascade test_revolve_cascade.cpp)
target_link_libraries(test_revolve_cascade PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_revolve_cascade COMMAND test_revolve_cascade)

# test_seam_edges - the seam of a round face is hidden from render/highlight, rims and box edges stay
add_executable(test_seam_edges test_seam_edges.cpp)
target_link_libraries(test_seam_edges PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_seam_edges COMMAND test_seam_edges)

# test_camera_animation - the sketch-plane glide: smooth, exact end state, input settles it
add_executable(test_camera_animation test_camera_animation.cpp)
target_link_libraries(test_camera_animation PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_camera_animation COMMAND test_camera_animation)

# test_region_anchor - fuzzy region build + region identity across renumbering
add_executable(test_region_anchor test_region_anchor.cpp)
target_link_libraries(test_region_anchor PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_region_anchor COMMAND test_region_anchor)

# test_sketch_construction - construction geometry never changes what a sketch produces
add_executable(test_sketch_construction test_sketch_construction.cpp)
target_link_libraries(test_sketch_construction PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_construction COMMAND test_sketch_construction)

# test_sketch_region_worker - off-thread region builds for picking (#130)
add_executable(test_sketch_region_worker test_sketch_region_worker.cpp)
target_link_libraries(test_sketch_region_worker PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_region_worker COMMAND test_sketch_region_worker)

# probe_shell - diagnostic: reproduce Shell crash/failure headless (not ctest)
add_executable(probe_shell probe_shell.cpp)
target_link_libraries(probe_shell PRIVATE materializr_core)
target_compile_definitions(probe_shell PRIVATE OCC_CONVERT_SIGNALS)

# test_shell - ShellOp over-thick fails fast (no hang) + open-face rebind
add_executable(test_shell test_shell.cpp)
target_link_libraries(test_shell PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_shell COMMAND test_shell)

# test_shell_sealed - zero-opening (sealed hollow) and multi-opening Shell
add_executable(test_shell_sealed test_shell_sealed.cpp)
target_link_libraries(test_shell_sealed PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_shell_sealed COMMAND test_shell_sealed)

# probe_rebuild - repro: does fillet re-execution stack a phantom fillet
add_executable(probe_rebuild probe_rebuild.cpp)
target_link_libraries(probe_rebuild PRIVATE materializr_core)

# probe_fillet_repair - recover a fillet-corrupted project from its clean params
add_executable(probe_fillet_repair probe_fillet_repair.cpp)
target_link_libraries(probe_fillet_repair PRIVATE materializr_core)

# probe_undoredo - repro: phantom fillet via undo/redo cascade
add_executable(probe_undoredo probe_undoredo.cpp)
target_link_libraries(probe_undoredo PRIVATE materializr_core)

# probe_twist_face - de-risk: does a ruled ThruSections base->rotated-top loft
# produce a genuine twist, and at what angle does OCCT refuse?
add_executable(probe_twist_face probe_twist_face.cpp)
target_link_libraries(probe_twist_face PRIVATE materializr_core)

# test_twist_face - MoveFaceOp Kind::Twist: valid, twisted, volume-preserving
add_executable(test_twist_face test_twist_face.cpp)
target_link_libraries(test_twist_face PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_twist_face COMMAND test_twist_face)


# test_topo_fillet_gen - FilletOp publishes a generation ledger; a blend face
# named by lineage survives a corner-moving resize (general-kernel on real op)
add_executable(test_topo_fillet_gen test_topo_fillet_gen.cpp)
target_link_libraries(test_topo_fillet_gen PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_fillet_gen COMMAND test_topo_fillet_gen)

# test_topo_chamfer_gen - ChamferOp generation ledger; bevel face named by lineage
add_executable(test_topo_chamfer_gen test_topo_chamfer_gen.cpp)
target_link_libraries(test_topo_chamfer_gen PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_chamfer_gen COMMAND test_topo_chamfer_gen)

# test_surface_ops - surface geometry + Document-level ops (no StudioSpline)
add_executable(test_surface_ops test_surface_ops.cpp)
target_link_libraries(test_surface_ops PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_surface_ops COMMAND test_surface_ops)

# test_fit_spline - FitSpline C2 port golden-data + de Boor + OCCT round-trip
add_executable(test_fit_spline test_fit_spline.cpp)
target_compile_definitions(test_fit_spline PRIVATE MZR_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
target_link_libraries(test_fit_spline PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_fit_spline COMMAND test_fit_spline)

# test_spline_tangent - spline Tangent/G2 contacts and curvature comb
add_executable(test_spline_tangent test_spline_tangent.cpp)
target_link_libraries(test_spline_tangent PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_spline_tangent COMMAND test_spline_tangent)

# test_sketch_curve - single-curve selection, surface extrude/trim/sweep, plane/axis
add_executable(test_sketch_curve test_sketch_curve.cpp)
target_link_libraries(test_sketch_curve PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_curve COMMAND test_sketch_curve)

# test_surface_workflow - save/reopen round-trips + interactive controllers
add_executable(test_surface_workflow
    test_surface_workflow.cpp
    ${CMAKE_SOURCE_DIR}/src/app/SurfaceEditControllers.cpp
    ${CMAKE_SOURCE_DIR}/src/app/TrimSurfaceController.cpp
)
target_link_libraries(test_surface_workflow PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_surface_workflow COMMAND test_surface_workflow)

# test_offset_face - Offset Face core: face normal offset with neighbour
# extension, adjacent blend removal on outward moves (Fusion-style)
add_executable(test_offset_face test_offset_face.cpp)
target_link_libraries(test_offset_face PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_offset_face COMMAND test_offset_face)

# test_sculpt_face - NURBS control-point face sculpting (G0/G1/Unlocked + reload)
add_executable(test_sculpt_face test_sculpt_face.cpp)
target_link_libraries(test_sculpt_face PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sculpt_face COMMAND test_sculpt_face)

# test_chamfer_at_limit - a setback exactly equal to the neighbouring face builds
add_executable(test_chamfer_at_limit test_chamfer_at_limit.cpp)
target_link_libraries(test_chamfer_at_limit PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_chamfer_at_limit COMMAND test_chamfer_at_limit)

# test_bug_report - the pre-filled GitHub issue URL/body behind Help > Report a Bug
add_executable(test_bug_report test_bug_report.cpp)
target_link_libraries(test_bug_report PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_bug_report COMMAND test_bug_report)

# test_report_sender - reading the relay's reply / building its env JSON (the Send half of Report a Bug)
add_executable(test_report_sender test_report_sender.cpp ${CMAKE_SOURCE_DIR}/src/core/ReportSender.cpp ${CMAKE_SOURCE_DIR}/src/core/Base64.cpp)
target_include_directories(test_report_sender PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_report_sender PRIVATE CURL::libcurl gtest gtest_main)
add_test(NAME test_report_sender COMMAND test_report_sender)

# test_chamfer_overlap - a chamfer size that cannot fit is refused, not drawn as junk
add_executable(test_chamfer_overlap test_chamfer_overlap.cpp)
target_link_libraries(test_chamfer_overlap PRIVATE materializr_core gtest gtest_main)
target_compile_definitions(test_chamfer_overlap PRIVATE MZR_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
add_test(NAME test_chamfer_overlap COMMAND test_chamfer_overlap)

# test_cli_options - files and options the desktop program is started with
add_executable(test_cli_options test_cli_options.cpp)
target_include_directories(test_cli_options PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_cli_options PRIVATE gtest gtest_main)
add_test(NAME test_cli_options COMMAND test_cli_options)

# test_i18n_format_safety - no translation may reorder/add printf conversions (would crash trf())
add_executable(test_i18n_format_safety test_i18n_format_safety.cpp)
target_include_directories(test_i18n_format_safety PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_i18n_format_safety PRIVATE gtest gtest_main)
add_test(NAME test_i18n_format_safety COMMAND test_i18n_format_safety)

# test_chamfer_collinear_edges - two far-apart collinear chamfer edges in one op must stay native (no fake partial-taper bench)
add_executable(test_chamfer_collinear_edges test_chamfer_collinear_edges.cpp)
target_link_libraries(test_chamfer_collinear_edges PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_chamfer_collinear_edges COMMAND test_chamfer_collinear_edges)

# test_cascade_applied_only - the sketch cascade must not replay from a step above the undo tip
add_executable(test_cascade_applied_only test_cascade_applied_only.cpp)
target_link_libraries(test_cascade_applied_only PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_cascade_applied_only COMMAND test_cascade_applied_only)

# test_sketch_move_hosted - sketches drawn on a body travel with the sketch that builds it (#185)
add_executable(test_sketch_move_hosted test_sketch_move_hosted.cpp)
target_link_libraries(test_sketch_move_hosted PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_move_hosted COMMAND test_sketch_move_hosted)

# test_cascade_revival - steps a cascade switched off get another try on the next cascade of their sketch
add_executable(test_cascade_revival test_cascade_revival.cpp)
target_link_libraries(test_cascade_revival PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_cascade_revival COMMAND test_cascade_revival)

# test_sketch_point_delete - deleting a point takes the geometry anchored on it (no dangling references)
add_executable(test_sketch_point_delete test_sketch_point_delete.cpp)
target_link_libraries(test_sketch_point_delete PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_point_delete COMMAND test_sketch_point_delete)


# test_topo_pushpull - PushPullOp face-driven target via topo::Ref survives a resize
add_executable(test_topo_pushpull test_topo_pushpull.cpp)
target_link_libraries(test_topo_pushpull PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_pushpull COMMAND test_topo_pushpull)

# test_topo_pushpull_lineage - PushPull must PROPAGATE face lineage (updateBody
# clears it); without it every downstream fillet drifts on replay (body-412 bug)
add_executable(test_topo_pushpull_lineage test_topo_pushpull_lineage.cpp)
target_link_libraries(test_topo_pushpull_lineage PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_pushpull_lineage COMMAND test_topo_pushpull_lineage)

# test_batch_transform_reload - multi-body gizmo transform must reload as a REAL
# op that re-applies to live geometry, not a baked snapshot (batchtransform bakes)
add_executable(test_batch_transform_reload test_batch_transform_reload.cpp)
target_link_libraries(test_batch_transform_reload PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_batch_transform_reload COMMAND test_batch_transform_reload)

# test_topo_shell - ShellOp opened faces via topo::Ref through a REAL history
# replay (stale-sketch rollback + cascade override) on an L-body where the
# geometric fallback mis-picks
add_executable(test_topo_shell test_topo_shell.cpp)
target_link_libraries(test_topo_shell PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_shell COMMAND test_topo_shell)

# probe_moveface_shell - diagnostic: does MoveFaceOp keep a shelled body's cavity?
add_executable(probe_moveface_shell probe_moveface_shell.cpp)
target_link_libraries(probe_moveface_shell PRIVATE materializr_core)

# test_moveface_hollow - MoveFace on a shelled body refuses cleanly instead of
# inverting the shell / silently filling the cavity (Steve's in-app corruption)
add_executable(test_moveface_hollow test_moveface_hollow.cpp)
target_link_libraries(test_moveface_hollow PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_moveface_hollow COMMAND test_moveface_hollow)

# test_move_face_keeps_features - Move Face keeps holes, pockets, bosses and roundings, or
# is refused; it used to fill them, and now and then crippled the body
add_executable(test_move_face_keeps_features test_move_face_keeps_features.cpp)
target_link_libraries(test_move_face_keeps_features PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_move_face_keeps_features COMMAND test_move_face_keeps_features)

# test_reopened_step_settings - Move Face from a project file still knows its angle, size
# and holes; Remove Feature and Move Hole find their face on a rebuilt body
add_executable(test_reopened_step_settings test_reopened_step_settings.cpp)
target_link_libraries(test_reopened_step_settings PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_reopened_step_settings COMMAND test_reopened_step_settings)

# test_lathe_follows_sketch - moving a lathe part moves it, with its axis, and does not
# change its size
add_executable(test_lathe_follows_sketch test_lathe_follows_sketch.cpp)
target_link_libraries(test_lathe_follows_sketch PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_lathe_follows_sketch COMMAND test_lathe_follows_sketch)

# test_draft_finds_its_face - Draft on a body without named faces survives undo and
# redo and changes of earlier steps
add_executable(test_draft_finds_its_face test_draft_finds_its_face.cpp)
target_link_libraries(test_draft_finds_its_face PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_draft_finds_its_face COMMAND test_draft_finds_its_face)
# test_moved_sketch_reopen - a body that was moved with the sketch of its pocket, or a
# sketch moved without its body: after a reopen the steps still know where it was
add_executable(test_moved_sketch_reopen test_moved_sketch_reopen.cpp)
target_link_libraries(test_moved_sketch_reopen PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_moved_sketch_reopen COMMAND test_moved_sketch_reopen)

# probe_thread_loft - diagnostic: native twist-loft thread build timing/quality
add_executable(probe_thread_loft probe_thread_loft.cpp)
target_link_libraries(probe_thread_loft PRIVATE materializr_core)

# probe_thread_chunk - diagnostic: >40-turn rods as chunked swept segments
add_executable(probe_thread_chunk probe_thread_chunk.cpp)
target_link_libraries(probe_thread_chunk PRIVATE materializr_core)

# probe_thread_hole - diagnostic: boolean-path cost for internal threads
add_executable(probe_thread_hole probe_thread_hole.cpp)
target_link_libraries(probe_thread_hole PRIVATE materializr_core)

# test_topo_boolean_gen - boolean seam edge named by two-input gen lineage
# survives an upstream sketch edit (the unnameable-seam breakthrough)
add_executable(test_topo_boolean_gen test_topo_boolean_gen.cpp)
target_link_libraries(test_topo_boolean_gen PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_topo_boolean_gen COMMAND test_topo_boolean_gen)

# probe_owns_face - diagnostic: which faces fillet/chamfer steps claim on reload
add_executable(probe_owns_face probe_owns_face.cpp)
target_link_libraries(probe_owns_face PRIVATE materializr_core)

# test_full_replay - THE contract: every op type reloads editable through the
# real ProjectIO and the whole chain replays from step 0 after a sketch edit
add_executable(test_full_replay test_full_replay.cpp)
target_link_libraries(test_full_replay PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_full_replay COMMAND test_full_replay)

# test_svg_roundtrip - sketch -> SVG -> sketch: loops stay closed, corners
# shared, circles native (Steve's re-import-the-logo breakage)
add_executable(test_svg_roundtrip test_svg_roundtrip.cpp
    ${CMAKE_SOURCE_DIR}/src/io/SvgExport.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SvgImport.cpp)
# SvgImport renders SVG text to outline wires via StdPrs_BRepFont /
# StdPrs_BRepTextBuilder (TKV3d) on Font_* base classes (TKService) - the same
# font toolkits the app target links. materializr_core doesn't carry them, so
# this target must add them itself or it won't link.
target_link_libraries(test_svg_roundtrip PRIVATE materializr_core gtest gtest_main
    TKV3d TKService)
add_test(NAME test_svg_roundtrip COMMAND test_svg_roundtrip)

# test_sketch_fill - Fill tool: cosmetic region fills toggle per region, survive
# save/load and undo snapshots, change nothing modeling reads, and export to SVG
# as solid evenodd paths (grey or black) and DXF FILL-layer loops. SvgExport.cpp
# is not in materializr_core.
add_executable(test_sketch_fill test_sketch_fill.cpp
    ${CMAKE_SOURCE_DIR}/src/io/SvgExport.cpp)
target_link_libraries(test_sketch_fill PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_fill COMMAND test_sketch_fill)

# probe_kernel_matrix - one-line-per-case battery of kernel-sensitive modeling
# ops for diffing behavior across OCCT versions (7.6.x apt vs 7.9.3 vs 8.0.0);
# fork-isolated cases so crashes/hangs report instead of killing the battery.
# POSIX-only (fork/waitpid is the crash containment); neither is a ctest, so
# Windows loses no coverage by skipping them.
if(NOT WIN32)
add_executable(probe_kernel_matrix probe_kernel_matrix.cpp)
target_link_libraries(probe_kernel_matrix PRIVATE materializr_core)

# probe_validity_fuzz - deterministic randomized validity sweep (same seed =>
# identical case stream on every OCCT version, for cross-kernel diffing).
add_executable(probe_validity_fuzz probe_validity_fuzz.cpp)
target_link_libraries(probe_validity_fuzz PRIVATE materializr_core)
endif()

# test_blend_cut - #55: chamfer across a surface feature via the swept-wedge
# cut fallback matches chamfer-then-cut exactly; native-success path untouched
add_executable(test_blend_cut test_blend_cut.cpp)
target_link_libraries(test_blend_cut PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_blend_cut COMMAND test_blend_cut)


# test_audit_hardening - audit residual-finding fixes: settings clamping and
# .cfg injection, transactional-on-failure ProjectIO::load, SVG vertex budget
add_executable(test_audit_hardening test_audit_hardening.cpp
    ${CMAKE_SOURCE_DIR}/src/io/Settings.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SvgImport.cpp)
target_link_libraries(test_audit_hardening PRIVATE materializr_core gtest gtest_main
    TKV3d TKService)
add_test(NAME test_audit_hardening COMMAND test_audit_hardening)

# test_brepio_dos - the BREP length-prefix DoS guard (impossible section count
# rejected fast, valid file still round-trips, truncated file fails cleanly)
add_executable(test_brepio_dos test_brepio_dos.cpp)
target_link_libraries(test_brepio_dos PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_brepio_dos COMMAND test_brepio_dos)

# test_param_parse_bounds - the untrusted length/index fields in operation
# parameter blobs: the atoll wrap that defeated the `colon + 1 + n` bound, the
# topo::readTok cursor rewind that made Ref::parse hang, and the h<N>/p<N>/count
# fields that sized allocations straight from the file.
# RefParseTerminates HANGS rather than fails if the cursor fix regresses, so the
# per-test timeout below is the signal.
add_executable(test_param_parse_bounds test_param_parse_bounds.cpp)
target_link_libraries(test_param_parse_bounds PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_param_parse_bounds COMMAND test_param_parse_bounds)
set_tests_properties(test_param_parse_bounds PROPERTIES TIMEOUT 60)

# test_import_budgets - the DXF and image-decode input budgets (F6/F7): the
# over-long line that used to be allocated before its length was checked, the
# spline degree that signed-overflowed `n + degree + 1`, and the tiny PNG that
# declares 30000x30000 (~3.6 GB) which must be refused at the probe, before
# stbi_load_from_memory allocates.
add_executable(test_import_budgets test_import_budgets.cpp)
target_link_libraries(test_import_budgets PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_import_budgets COMMAND test_import_budgets)
set_tests_properties(test_import_budgets PROPERTIES TIMEOUT 120)

# test_sketch_dimension - DistancePointLine solver, dimension pair resolution,
# and K-line label-offset persistence (Onshape-style dimension tool).
# Pulls in SketchTool.h/.cpp (the Dimension pick state machine), which in turn
# needs TextSketchOp.cpp (handleTextTool) and SvgImport.cpp (handleSvgTool) -
# neither is in materializr_core, and SvgImport renders SVG text to outline
# wires via Font_* (TKV3d/TKService), same as test_svg_roundtrip above.
add_executable(test_sketch_dimension test_sketch_dimension.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/TextSketchOp.cpp
    ${CMAKE_SOURCE_DIR}/src/modeling/SvgImport.cpp)
target_link_libraries(test_sketch_dimension PRIVATE materializr_core gtest gtest_main
    TKV3d TKService)
add_test(NAME test_sketch_dimension COMMAND test_sketch_dimension)

# Embedded project thumbnail: THUMB_PNG save/peek round-trip + legacy skip
add_executable(test_project_thumbnail test_project_thumbnail.cpp)
target_link_libraries(test_project_thumbnail PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_project_thumbnail COMMAND test_project_thumbnail)

add_executable(test_base64 test_base64.cpp)
target_link_libraries(test_base64 PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_base64 COMMAND test_base64)

add_executable(test_ref_mesh_import test_ref_mesh_import.cpp)
target_link_libraries(test_ref_mesh_import PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_ref_mesh_import COMMAND test_ref_mesh_import)

# test_settings_sessions - tab-list persistence + the indexed-list SHRINK trap
# (the writer preserves keys it didn't emit, which resurrected closed tabs).
# Settings.cpp is not in materializr_core - compiled in directly, same as
# test_audit_hardening does.
add_executable(test_settings_sessions test_settings_sessions.cpp
    ${CMAKE_SOURCE_DIR}/src/io/Settings.cpp)
target_link_libraries(test_settings_sessions PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_settings_sessions COMMAND test_settings_sessions)

# test_key_bindings - rebindable keyboard shortcuts: the defaults table, chord
# text, conflict scopes, and the bind_<id> persistence (incl. the SHRINK trap
# where a reset shortcut would otherwise be resurrected by the writer's
# "preserve another version's keys" pass).
add_executable(test_key_bindings test_key_bindings.cpp
    ${CMAKE_SOURCE_DIR}/src/app/KeyBindings.cpp
    ${CMAKE_SOURCE_DIR}/src/io/Settings.cpp)
target_link_libraries(test_key_bindings PRIVATE materializr_core imgui_lib gtest gtest_main)
add_test(NAME test_key_bindings COMMAND test_key_bindings)

add_executable(test_ai_settings test_ai_settings.cpp
    ${CMAKE_SOURCE_DIR}/src/io/Settings.cpp)
target_link_libraries(test_ai_settings PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_ai_settings COMMAND test_ai_settings)

add_executable(test_ai_tool_schema test_ai_tool_schema.cpp
    TestSignalInit.cpp)
target_link_libraries(test_ai_tool_schema PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_ai_tool_schema COMMAND test_ai_tool_schema)

add_executable(test_ai_tool_dispatcher test_ai_tool_dispatcher.cpp
    TestSignalInit.cpp)
target_link_libraries(test_ai_tool_dispatcher PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_ai_tool_dispatcher COMMAND test_ai_tool_dispatcher)

add_executable(test_ai_anthropic_client test_ai_anthropic_client.cpp
    TestSignalInit.cpp)
target_link_libraries(test_ai_anthropic_client PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_ai_anthropic_client COMMAND test_ai_anthropic_client)

add_executable(test_ai_openai_client test_ai_openai_client.cpp
    TestSignalInit.cpp)
target_link_libraries(test_ai_openai_client PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_ai_openai_client COMMAND test_ai_openai_client)

add_executable(test_ai_session_controller test_ai_session_controller.cpp
    TestSignalInit.cpp)
target_link_libraries(test_ai_session_controller PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_ai_session_controller COMMAND test_ai_session_controller)

# ai_harness - manual tool, NOT a gtest and NOT registered with add_test. Drives
# the real AiSessionController/AiToolDispatcher/OpenAiCompatibleClient path
# over real HTTP against a mock OpenAI-compatible server, so the tool schema
# and system prompt can be exercised by hand against a "dumb model" without
# burning real API usage. See ai_harness_main.cpp for usage.
add_executable(ai_harness ai_harness_main.cpp)
target_link_libraries(ai_harness PRIVATE materializr_core)

# test_multibody_export - several disjoint solids export as ONE file with
# their spacing intact (print-in-place), and visibility selects the subset.
# StlExport.cpp is not in materializr_core - compiled in directly.
add_executable(test_multibody_export test_multibody_export.cpp
    ${CMAKE_SOURCE_DIR}/src/io/StlExport.cpp)
target_link_libraries(test_multibody_export PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_multibody_export COMMAND test_multibody_export)

# test_batch_transform_builder - a multi-body Move/Rotate relocates the shapes
# instead of NURBS-converting them (the GTransform path that crashed the app).
add_executable(test_batch_transform_builder test_batch_transform_builder.cpp)
target_link_libraries(test_batch_transform_builder PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_batch_transform_builder COMMAND test_batch_transform_builder)

# test_scale_meshed_body - scaling an on-screen (meshed) body leaves no null
# surfaces behind, so the save right after the commit no longer segfaults.
add_executable(test_scale_meshed_body test_scale_meshed_body.cpp)
target_link_libraries(test_scale_meshed_body PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_scale_meshed_body COMMAND test_scale_meshed_body)

# test_face_centroid - the face-centroid snap (the green centre marker) follows
# the sketch when the sketch plane is moved or rotated.
add_executable(test_face_centroid test_face_centroid.cpp)
target_link_libraries(test_face_centroid PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_face_centroid COMMAND test_face_centroid)

# test_stepper_nudge - a stepper clamp must never reverse the nudge.
add_executable(test_stepper_nudge test_stepper_nudge.cpp)
target_link_libraries(test_stepper_nudge PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_stepper_nudge COMMAND test_stepper_nudge)

# test_materials - body material catalogue, the pick's colour rule, mass, and
# the .mzr round trip (unknown ids survive).
add_executable(test_materials test_materials.cpp)
target_link_libraries(test_materials PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_materials COMMAND test_materials)

# test_project_compression - both gzip levels round-trip a project unchanged.
add_executable(test_project_compression test_project_compression.cpp)
target_link_libraries(test_project_compression PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_project_compression COMMAND test_project_compression)

# test_unicode_paths - save, open and export in a folder with letters of other alphabets
add_executable(test_unicode_paths test_unicode_paths.cpp)
target_include_directories(test_unicode_paths PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_unicode_paths PRIVATE materializr_core gtest gtest_main)
if(MSVC)
    target_sources(test_unicode_paths PRIVATE ${CMAKE_SOURCE_DIR}/packaging/windows/utf8.manifest)
endif()
add_test(NAME test_unicode_paths COMMAND test_unicode_paths)

# test_hole_tilt - MoveHoleOp Tilt (pin the far rim) and EdgeMove (drag one
# straight side); round + square holes, and the refusals for curves and folds.
add_executable(test_hole_tilt test_hole_tilt.cpp)
target_link_libraries(test_hole_tilt PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_hole_tilt COMMAND test_hole_tilt)

# test_mesh_guard - imported meshes are reference bodies; modelling ops decline.
add_executable(test_mesh_guard test_mesh_guard.cpp)
target_link_libraries(test_mesh_guard PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_mesh_guard COMMAND test_mesh_guard)

# test_grid_snap - with snap-to-grid on, clicks land on the lattice and the
# drawn grid IS that lattice. Needs TextSketchOp/SvgImport stubs (in the test).
add_executable(test_grid_snap test_grid_snap.cpp)
target_link_libraries(test_grid_snap PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_grid_snap COMMAND test_grid_snap)

add_executable(test_scale_face_range test_scale_face_range.cpp)
target_link_libraries(test_scale_face_range PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_scale_face_range COMMAND test_scale_face_range)

# test_scale_face_exact - a uniformly scaled circle stays a CIRCLE (cone wall,
# centred cap, exact volume), grow leaves ONE cap; and push/pull shortens an
# extruded cylinder cleanly, alone and after a scale.
add_executable(test_scale_face_exact test_scale_face_exact.cpp)
target_link_libraries(test_scale_face_exact PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_scale_face_exact COMMAND test_scale_face_exact)

# test_disabled_thread - a DISABLED Thread step must not leave its body
# counting as threaded (isBodyThreaded skipped the isEnabled() check its
# isBodyShelled sibling always had).
add_executable(test_disabled_thread test_disabled_thread.cpp)
target_link_libraries(test_disabled_thread PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_disabled_thread COMMAND test_disabled_thread)

add_executable(test_plane_axes test_plane_axes.cpp)
target_link_libraries(test_plane_axes PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_plane_axes COMMAND test_plane_axes)

# test_cut_target_pick - Subtract-from-sketch picks the body it actually cuts
# (geometry, not the sketch's source-body link), so a free-floating sketch stops
# being a silent no-op and a sweep that misses can't land an empty History step.
add_executable(test_cut_target_pick test_cut_target_pick.cpp)
target_link_libraries(test_cut_target_pick PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_cut_target_pick COMMAND test_cut_target_pick)

# test_tangent_inference - the tangent guide fires at the FULL inference level
# from an anchor ON a circle/arc (D == R), honours an arc's real span, and
# names the curve actually aimed at
add_executable(test_tangent_inference test_tangent_inference.cpp)
target_link_libraries(test_tangent_inference PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_tangent_inference COMMAND test_tangent_inference)

# test_sketch_draft_slot - the in-progress sketch draft is per-instance, so two
# running copies can't overwrite (or be offered) each other's unfinished sketch
add_executable(test_sketch_draft_slot test_sketch_draft_slot.cpp)
target_link_libraries(test_sketch_draft_slot PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_draft_slot COMMAND test_sketch_draft_slot)

# test_sketch_draft_tab - a restored in-progress sketch comes back in the tab
# it was drawn in, not grafted onto whatever project tab 0 happens to hold
add_executable(test_sketch_draft_tab test_sketch_draft_tab.cpp)
target_link_libraries(test_sketch_draft_tab PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_draft_tab COMMAND test_sketch_draft_tab)

# test_corner_inference - the corner bisector / corner tangent guides at a
# vertex of two segments (Full / Max only), and the displacement budget that
# stops a nearby inference from quantizing a short segment's length
add_executable(test_corner_inference test_corner_inference.cpp)
target_link_libraries(test_corner_inference PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_corner_inference COMMAND test_corner_inference)

# test_mode_inference - the directional inference family (angle snap, tangent,
# perpendicular/parallel-to-previous) works in the arc, circle, polygon and
# spline tools too, anchored on the point actually being extended
add_executable(test_mode_inference test_mode_inference.cpp)
target_link_libraries(test_mode_inference PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_mode_inference COMMAND test_mode_inference)

# test_arc_typed_dimension - the arc tool takes a typed chord, then a typed
# sweep angle or radius for the apex (SketchTool::ArcDimMode)
add_executable(test_arc_typed_dimension test_arc_typed_dimension.cpp)
target_link_libraries(test_arc_typed_dimension PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_arc_typed_dimension COMMAND test_arc_typed_dimension)

# test_shape_spec - Line / Circle / Rectangle / Arc panels: typed length, angle,
# width, height, chord, sweep or radius override the cursor (SketchTool::ShapeSpec)
add_executable(test_shape_spec test_shape_spec.cpp)
target_link_libraries(test_shape_spec PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_shape_spec COMMAND test_shape_spec)

# test_placement_preview - the Text / SVG / Airfoil placement preview does not
# outlive the tool that filled it (#268)
add_executable(test_placement_preview test_placement_preview.cpp)
target_link_libraries(test_placement_preview PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_placement_preview COMMAND test_placement_preview)

# test_plane_reference_round - the Reference tool on round / symmetric bodies:
# seam-split arcs merge into one circle, mirror-image walls both survive
add_executable(test_plane_reference_round test_plane_reference_round.cpp)
target_link_libraries(test_plane_reference_round PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_plane_reference_round COMMAND test_plane_reference_round)

# test_loft_host_and_rails - a loft section ignores the host face of a sketch
# drawn on a body; a guided-loft rail below the base plane is read the right way up
add_executable(test_loft_host_and_rails test_loft_host_and_rails.cpp)
target_link_libraries(test_loft_host_and_rails PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_loft_host_and_rails COMMAND test_loft_host_and_rails)

# test_extrude_host_face_resize - an extrude-cut drawn on a body face: enlarging
# its circle must not leave the old hole's disc standing (the "pancake")
add_executable(test_extrude_host_face_resize test_extrude_host_face_resize.cpp)
target_link_libraries(test_extrude_host_face_resize PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_extrude_host_face_resize COMMAND test_extrude_host_face_resize)

# test_i18n - the translation layer: ImGui ##id suffixes survive translation,
# and every shipped string fits the glyph range the font atlas is built with
add_executable(test_i18n test_i18n.cpp)
target_link_libraries(test_i18n PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_i18n COMMAND test_i18n)

# test_airfoil_import - Selig + Lednicer airfoil coordinate files, blunt
# trailing edges, decimation, and placement as two interpolating splines
add_executable(test_airfoil_import test_airfoil_import.cpp)
target_link_libraries(test_airfoil_import PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_airfoil_import COMMAND test_airfoil_import)

# Patch: N-sided surface fitted across picked edges, with tangency/curvature
# continuity into the faces the edges came from.
add_executable(test_patch test_patch.cpp)
target_link_libraries(test_patch PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_patch COMMAND test_patch)

# Local face tweak: move a face, rebuild only its neighbourhood.
add_executable(test_face_tweak test_face_tweak.cpp)
target_link_libraries(test_face_tweak PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_face_tweak COMMAND test_face_tweak)

# A deactivated controller must not keep a viewport handle latched.
add_executable(test_iop_latch test_iop_latch.cpp)
target_link_libraries(test_iop_latch PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_iop_latch COMMAND test_iop_latch)

# Sew: loose surfaces into one body, and into a solid when they close.
add_executable(test_sew test_sew.cpp)
target_link_libraries(test_sew PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sew COMMAND test_sew)

# ─── wip-tests: staged, gitignored headless suites (see wip-tests/README.md) ─
# Each .cpp there gets its own ctest target linking materializr_core, same
# shape as every add_executable above. No-op when the folder is empty/absent.
file(GLOB _mzr_wip_tests "${CMAKE_SOURCE_DIR}/wip-tests/*.cpp")
foreach(_wip_src ${_mzr_wip_tests})
    get_filename_component(_wip_name ${_wip_src} NAME_WE)
    add_executable(${_wip_name} ${_wip_src})
    target_link_libraries(${_wip_name} PRIVATE materializr_core gtest gtest_main)
    add_test(NAME ${_wip_name} COMMAND ${_wip_name})
endforeach()

# ─── Loader path for a source-built OCCT ─────────────────────────────────────
# With MZR_OCCT_PREFIX the kernel lives outside the loader's default search
# path, and the test binaries then die at startup with "libTKBRep.so.7.9:
# cannot open shared object file". That failure is badly disguised: ctest
# reports it as ~90 Failed tests in 0.00s, which reads as a catastrophic
# regression until you open the log.
#
# A build RPATH does NOT fix this. The linker emits DT_RUNPATH, and DT_RUNPATH
# is not transitive - it resolves the binary's own DT_NEEDED entries, but not
# the libs those pull in, and most of the OCCT toolkits arrive that way. So
# hand the path to ctest instead, which covers every dependency at once and
# leaves the shipped binaries untouched.
#
# DIRECTORY/TESTS is read here, at the end of the file, so it picks up every
# test declared above without each one having to opt in. Keep it last.
if(DEFINED MZR_OCCT_PREFIX)
    get_property(_mzr_all_tests DIRECTORY PROPERTY TESTS)
    if(_mzr_all_tests)
        set_tests_properties(${_mzr_all_tests} PROPERTIES
            ENVIRONMENT "LD_LIBRARY_PATH=${MZR_OCCT_PREFIX}/lib:$ENV{LD_LIBRARY_PATH}")
    endif()
endif()

# test_grid_scale - the sketch grid's drawn lattice vs its snap lattice.
# GridScale.h is header-only and deliberately GL-free, so this links against
# neither the viewport nor ImGui.
add_executable(test_grid_scale test_grid_scale.cpp)
target_include_directories(test_grid_scale PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_grid_scale PRIVATE gtest gtest_main)
add_test(NAME test_grid_scale COMMAND test_grid_scale)

# Mates stored on the Document
add_executable(test_mate_store test_mate_store.cpp)
target_link_libraries(test_mate_store PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_mate_store COMMAND test_mate_store)

# Mate solver: topological placement, not an iterative constraint system
add_executable(test_mate_solver test_mate_solver.cpp)
target_link_libraries(test_mate_solver PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_mate_solver COMMAND test_mate_solver)

# probe_report_holes - replay a tester's push/pull-holes report (sketch edits,
# delete + undo a circle, hidden plane after an upstream edit) headlessly
add_executable(probe_report_holes probe_report_holes.cpp)
target_link_libraries(probe_report_holes PRIVATE materializr_core)

# test_construction_visibility - a hidden plane/axis survives undo + re-execute
add_executable(test_construction_visibility test_construction_visibility.cpp)
target_link_libraries(test_construction_visibility PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_construction_visibility COMMAND test_construction_visibility)

# test_sketch_rotate_constraints - the rotate gizmo must not flatten an H/V rectangle (#187)
add_executable(test_sketch_rotate_constraints test_sketch_rotate_constraints.cpp)
target_link_libraries(test_sketch_rotate_constraints PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_rotate_constraints COMMAND test_sketch_rotate_constraints)

# test_sketch_rect_drag - dragging a rotated rectangle / parallel quad must not tear it apart (#187)
add_executable(test_sketch_rect_drag test_sketch_rect_drag.cpp)
target_link_libraries(test_sketch_rect_drag PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_rect_drag COMMAND test_sketch_rect_drag)

# test_arc_goes_along - an arc stays on its ends when they are dragged, moved or turned (#309)
add_executable(test_arc_goes_along test_arc_goes_along.cpp)
target_link_libraries(test_arc_goes_along PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_arc_goes_along COMMAND test_arc_goes_along)

# test_sketch_edit_keeps_host - replaying a sketch's edits keeps the body it is drawn on (#185)
add_executable(test_sketch_edit_keeps_host test_sketch_edit_keeps_host.cpp)
target_link_libraries(test_sketch_edit_keeps_host PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_edit_keeps_host COMMAND test_sketch_edit_keeps_host)

# test_reload_then_move - a saved and reopened history still follows a moved sketch (#185)
add_executable(test_reload_then_move test_reload_then_move.cpp)
target_link_libraries(test_reload_then_move PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_reload_then_move COMMAND test_reload_then_move)

# test_face_ids_after_reload - a reopened project never reuses the face ids its steps were saved with
add_executable(test_face_ids_after_reload test_face_ids_after_reload.cpp)
target_link_libraries(test_face_ids_after_reload PRIVATE materializr_core gtest gtest_main)
target_compile_definitions(test_face_ids_after_reload PRIVATE MZR_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
add_test(NAME test_face_ids_after_reload COMMAND test_face_ids_after_reload)

# test_combine_sketches - Combine Sketches keeps lines and constraints on the copied elements
add_executable(test_combine_sketches test_combine_sketches.cpp)
target_link_libraries(test_combine_sketches PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_combine_sketches COMMAND test_combine_sketches)

# test_model_diagnostics - the numbers-only model block appended to bug-report logs
add_executable(test_model_diagnostics test_model_diagnostics.cpp)
target_link_libraries(test_model_diagnostics PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_model_diagnostics COMMAND test_model_diagnostics)

# test_tool_dialog_width - a self-sizing tool dialog is not stretched wide (#234)
add_executable(test_tool_dialog_width test_tool_dialog_width.cpp)
target_include_directories(test_tool_dialog_width PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tool_dialog_width PRIVATE materializr_core imgui_lib gtest gtest_main)
add_test(NAME test_tool_dialog_width COMMAND test_tool_dialog_width)

# test_gl_version - a computer without OpenGL 3.3 gets a reason, not an access violation
add_executable(test_gl_version test_gl_version.cpp)
target_include_directories(test_gl_version PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_gl_version PRIVATE gtest gtest_main)
add_test(NAME test_gl_version COMMAND test_gl_version)

# test_screen_edges - the interface keeps clear of a phone's cutout and rounded corners (#343)
add_executable(test_screen_edges test_screen_edges.cpp)
target_include_directories(test_screen_edges PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_screen_edges PRIVATE gtest gtest_main)
add_test(NAME test_screen_edges COMMAND test_screen_edges)

# test_pad_confirm - a number typed on the touch pad counts when Apply is tapped without Enter
add_executable(test_pad_confirm test_pad_confirm.cpp)
target_include_directories(test_pad_confirm PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_pad_confirm PRIVATE materializr_core imgui_lib gtest gtest_main)
add_test(NAME test_pad_confirm COMMAND test_pad_confirm)

# test_window_order - buttons over the 3D view stay above it and under tool windows (#228)
add_executable(test_window_order test_window_order.cpp)
target_include_directories(test_window_order PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_window_order PRIVATE imgui_lib gtest gtest_main)
add_test(NAME test_window_order COMMAND test_window_order)

# test_user_axes - the app's X/Y/Z match exported files (right-handed, Z up)
add_executable(test_user_axes test_user_axes.cpp)
target_include_directories(test_user_axes PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_axes PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_user_axes COMMAND test_user_axes)

# test_sketch_pick_tie - a duplicated sketch's regions can be picked (the newer sketch wins a tie)
add_executable(test_sketch_pick_tie test_sketch_pick_tie.cpp)
target_include_directories(test_sketch_pick_tie PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sketch_pick_tie PRIVATE gtest gtest_main)
add_test(NAME test_sketch_pick_tie COMMAND test_sketch_pick_tie)

# test_cascade_duplicate_bodies - failed transactional editStep must not leak duplicate bodies (#257)
add_executable(test_cascade_duplicate_bodies test_cascade_duplicate_bodies.cpp)
target_include_directories(test_cascade_duplicate_bodies PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_cascade_duplicate_bodies PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_cascade_duplicate_bodies COMMAND test_cascade_duplicate_bodies)

# test_tab_focus_order - Tab jumps straight between input fields, skipping steppers/sliders (#237)
add_executable(test_tab_focus_order test_tab_focus_order.cpp)
target_include_directories(test_tab_focus_order PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tab_focus_order PRIVATE materializr_core imgui_lib gtest gtest_main)
add_test(NAME test_tab_focus_order COMMAND test_tab_focus_order)

# test_thread_reuse - an edit away from a thread carries it over instead of cutting it again (#230)
add_executable(test_thread_reuse test_thread_reuse.cpp)
target_include_directories(test_thread_reuse PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_thread_reuse PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_thread_reuse COMMAND test_thread_reuse)

# test_later_steps_follow - a step finds its face or edge again after an earlier step changed (#293)
add_executable(test_later_steps_follow test_later_steps_follow.cpp)
target_include_directories(test_later_steps_follow PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_later_steps_follow PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_later_steps_follow COMMAND test_later_steps_follow)

# test_frozen_steps - a step that was off, or had a waiting change, when the project was saved (#289, #291)
add_executable(test_frozen_steps test_frozen_steps.cpp)
target_include_directories(test_frozen_steps PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_frozen_steps PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_frozen_steps COMMAND test_frozen_steps)

# test_save_keeps_file - a save that fails leaves the file that was there alone
add_executable(test_save_keeps_file test_save_keeps_file.cpp)
target_include_directories(test_save_keeps_file PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_save_keeps_file PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_save_keeps_file COMMAND test_save_keeps_file)

# test_slanted_extrude - Extrude with a draft angle is measured from the sketch
add_executable(test_slanted_extrude test_slanted_extrude.cpp)
target_link_libraries(test_slanted_extrude PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_slanted_extrude COMMAND test_slanted_extrude)

# test_engraving_turns_along - an engraving stays on its side when the part is turned
add_executable(test_engraving_turns_along test_engraving_turns_along.cpp)
target_link_libraries(test_engraving_turns_along PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_engraving_turns_along COMMAND test_engraving_turns_along)

# test_starting_body_stays - a step leaves the body it starts from as it is
add_executable(test_starting_body_stays test_starting_body_stays.cpp)
target_link_libraries(test_starting_body_stays PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_starting_body_stays COMMAND test_starting_body_stays)

# hunt - looks for faults with random parts, run by hand: docs/bug-hunt.md
set(HUNT_SOURCES hunt/World.cpp hunt/Steps.cpp hunt/Checks.cpp hunt/Projects.cpp)
add_executable(hunt hunt/main.cpp ${HUNT_SOURCES})
target_include_directories(hunt PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(hunt PRIVATE materializr_core)

# test_hunt_knows_every_step - a new step of the app has to be known to the bug hunter
add_executable(test_hunt_knows_every_step test_hunt_knows_every_step.cpp ${HUNT_SOURCES})
target_include_directories(test_hunt_knows_every_step PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_hunt_knows_every_step PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_hunt_knows_every_step COMMAND test_hunt_knows_every_step)
