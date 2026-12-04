# wip-tests - staged headless regression tests (review, then promote)

**Gitignored** (`/wip-tests/` in `.gitignore`). These are new headless (no-GUI,
no-GL) gtest suites written 2026-07-07/08 to widen core-functionality coverage
so future releases don't regress silently. Each `.cpp` is picked up automatically
by a `file(GLOB ...)` block appended to `tests/CMakeLists.txt` (also uncommitted)
and built as its own ctest target linking `materializr_core`.

## Build & run (this dev box - has system OCCT)
```
cmake -B build -S . -DBUILD_TESTS=ON -DFETCHCONTENT_FULLY_DISCONNECTED=ON   # last flag: offline
cmake --build build --target <name> -j$(nproc)
./build/tests/<name>
# or the whole suite:  ctest --test-dir build/tests
```
`-DFETCHCONTENT_FULLY_DISCONNECTED=ON` is only needed while GitHub is unreachable
(uses the already-fetched imgui/gtest instead of git-updating them).

## On the build VM (192.168.1.110)
The folder is copied to `~/Documents/materializr/wip-tests` there too, BUT the VM
has no system OCCT yet (it was provisioned for the Android cross-build only), so
these can't build/run there until either OCCT dev is installed or they're built
**inside the AppImage Docker image** (which already carries the OCCT/SDL deps).

## Inventory (all passing on the dev box as of writing - 24 cases / 12 files)
| file | what it guards |
|------|----------------|
| test_pushpull_sketch_hole | **today's bug (9707f39)**: a sketch-region profile on a face cuts/extrudes THAT region, not the whole host face |
| test_pushpull_cut_vs_fill | **today's bug (4d76458)**: inward push through an existing hole FILLS (fuse) instead of no-op; a real deep cut still cuts |
| test_pushpull_through | (existing-style) all-consuming cut is refused; partial cut works |
| test_boolean_ops | Union / Subtract / Intersect volumes + tool consumed |
| test_primitives | Box/Cylinder/Sphere/Cone/Torus exact analytic volumes |
| test_extrude | Extrude-from-profile new body volume; draft-angle taper |
| test_revolve | Lathe a rectangle → washer (Pappus volume) |
| test_loft | loft two equal squares → box solid |
| test_pattern | Linear/Radial pattern makes count bodies |
| test_mirror | Mirror keeps original, adds mirrored copy on the far side |
| test_transform | Translate/Rotate preserve volume; translate moves bbox |
| test_split_body | midplane split → two halves summing to the original |
| test_fillet_chamfer | fillet/chamfer of box corners → valid solid, volume reduced |

## Ideas not yet written (need face-selection or slow setup - flagged for you)
- Thread validity (thread-per-turn breakthrough) - slow; probes exist in tests/
- ShellOp plain-box hollow volume - needs open-face anchor setup
- Taper / ScaleFace / MoveFace direction correctness - need a picked face
- occt-outward-normal cavity-wall push direction (pocket interior wall)
- Threads-last refusal + preview single-flight - these live in Application, not
  the ops, so they're not unit-testable without the app harness (would need the
  Xvfb+XTEST rig - see the headless-desktop-test-rig memory).

## Promotion
When you're happy with one, move it into `tests/` and add a normal
`add_executable`/`add_test` pair in `tests/CMakeLists.txt` (drop the WIP glob
block once the folder is empty).
