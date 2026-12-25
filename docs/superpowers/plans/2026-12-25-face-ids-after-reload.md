# A fillet keeps its edge after a project is reopened and edited

Status: revision 2, approved.

## Problem

1. Open `tests/data/speed/speed-small.mzr`.
2. In History, select step 1 "Extrude 8.00 mm" and type 10 in Distance.
3. Press Return, then press Apply Changes.

Expected: 83 faces, and the fillet of step 4 stays at the foot of Boss 1.
Actual: 90 faces. The front rim of the plate is rounded and Boss 1 has no fillet.
The body name also changes from "Plate" to "Extrude". That is a different defect, see
"Not in this PR".

## Cause: the counter for face ids starts again at 1

A fillet or chamfer finds its edge by the ids of the two faces beside it (`edgefaces=29:35`).
These ids are saved with the step. The next free id (`FACEID_NEXT`) is saved only when a body
still has face ids (`src/io/ProjectIO.cpp:650`). Threads, shells, mirrors and other steps drop
them. So a project that ends with such a step opens with the counter at 1, while its steps
still hold higher ids.

What then happens in the sample:

| Moment | Id 31 means | Pair saved in step 4 | Result |
|---|---|---|---|
| After opening | blend on a plate corner (step 2, `genids=31,32,33,34`) | 29:35 | 83 faces |
| First apply | that blend, and also the new side face of Boss 1 | 29:31 | 83 faces, correct |
| Second apply | the same two faces | 29:31 | finds plate top + corner blend: 90 faces |

Return in the Distance field already applies the edit (`src/ui/HistoryPanel.cpp`,
`enterInProps`), so Return and then the button is two applies. `make_speed_projects --check`
applies once and does not see the error. `History::editStep` is the same in both.

The bug is not limited to two applies. The saved pair can also match new, unrelated ids on the
first apply. With the counter set to 6 or 7 by hand, the fillet of step 4 went to another edge
on the first apply.

Evidence:

- Two applies outside the app give the same saved text as the app: `edges=5`, `edgefaces=29:31`.
- With the counter set above every saved id after opening, and nothing else changed, all
  reopen tests pass.

## Tests (written)

`tests/test_face_ids_after_reload.cpp`, 25 cases, about 7 s. 13 fail today. All 25 pass in a
scratch copy of the test that raises the counter after opening.

- `ApplyingTheSameThicknessTwiceKeepsTheFoot`: a plate, a boss, and a fillet or a chamfer at the
  foot of the boss, with 0, 5 or 16 holes. Compares faces and volume with a part that was built
  with the new thickness.
- `EditSaveReopenEditKeepsTheFoot`: the same part, edited to 10 mm, saved, opened, then edited to
  10 mm and to 12 mm.
- Both run with a round boss (plate corners rounded, fails today) and with a square boss (plate
  corners sharp, passes today). The square cases protect the search by geometry, which the first
  edit after a reopen will use more often after the fix.
- `SpeedSmallKeepsItsShape`: the file of the report, faces and volume.

## Task 1: raise the counter when a step is reloaded

Files: `src/modeling/FaceLineage.h`, `src/modeling/FaceLineage.cpp`, `src/modeling/FilletOp.cpp`,
`src/modeling/ChamferOp.cpp`. These two steps are the only ones that save face ids.

1. Add one helper to `FaceLineage`:

   ```cpp
   // The first id above every id a saved edge step holds. A reloaded step passes it to
   // Document::setFaceIdCounter: a file without FACEID_NEXT opens with the counter at 1,
   // and new faces would get ids that the step already uses.
   int firstFreeId(const std::vector<int>& genIds,
                   const std::vector<std::pair<int, int>>& edgePairs,
                   const StableMint& memo, int refId = -1);
   ```

   It returns 1 + the highest id in the arguments.
2. At the start of `FilletOp::rehydrateFromReload` and `ChamferOp::rehydrateFromReload`, before
   any early return, call `doc.setFaceIdCounter(topo::firstFreeId(...))`. The chamfer also
   passes `m_refFaceId`. `setFaceIdCounter` only raises the counter, so the order of the steps
   and an existing `FACEID_NEXT` do not matter.
3. Add a test in the same file: a fillet and a chamfer loaded from text, with the highest id in
   `genids`, `edgefaces`, `mint` or `refid` in turn, each leave the counter above that id.
   `mint=` needs an `msig=` with the same number of entries, or the reader ignores it.
   Only the chamfer has `refid`.

All steps are reloaded before a step can execute, so no id is given out too early. The file
format does not change, and existing files open correctly.

`ExtrudeOp.cpp` and `Document.cpp` are not changed.

## Task 2: check and ship

1. Build, then run the new tests and the full suite:

   ```bash
   cmake --build build -j8
   ctest --test-dir build -j8 --output-on-failure
   ```

   `test_reload_then_move`, `test_face_lineage` and the push/pull tests are the most relevant.
2. Run `tools/no_em_dashes.py`, `tools/units_audit.py` and `tools/no_double_build.py`.
3. In the app, do the steps of "Problem". Expected: 83 faces, fillet at the foot of Boss 1.
   Save, reopen, set 12 mm, press Return and Apply Changes. Expected: the same.
4. Add to `docs/changelog.md`, under Unreleased: "**Fillet, chamfer:** after a project was
   reopened, applying a change to an earlier step could move a fillet or chamfer to another
   edge. It now stays where it was."
5. Open one public PR from `fix/fillet-edge-on-edit` (from `upstream/main`).

## Known limits

**Files that already hold a clash.** A file that was edited and saved by an older version can hold
`edgefaces=29:31`, where 31 has two meanings. Trial with such files and the raised counter:

| Next edit of the thickness (now 10 mm) | Result |
|---|---|
| 10 mm again | the fillet or chamfer still moves (6 of 6 cases) |
| 12 mm | correct (6 of 6 cases) |

The clash stays only when the plate is rebuilt unchanged, because its saved ids are then used
again. An edit of the corner radius does the same and was not tried. The user can undo. If the
file was saved after the fillet moved, the wrong edge itself is saved, and no repair of ids can
help: delete the fillet and add it again.

Recommended: accept this limit. A safe repair must compare the geometry of blends from different
steps, and a wrong match would drop good ids.

**Order of new faces.** Extrude, push/pull and boolean steps reuse their own ids by count only. If
an edit changes the order of the faces but not the count, an id can name another face. This is
older, separate, and does not cause this bug.

## Not in this PR: the body name

`Document::addOrPutBody` says that the name survives a rebuild, but it passes the default name to
`putBody`, which prefers it to the stored one. This occurs on the first edit, also without a
reopen. A one-line change there is not safe:

- A pattern with two sources reuses body ids by position. When the count changes, a copy of A
  would keep the name of a copy of B.
- Undo of a boolean names its tool "Boolean Tool (restored)", and that name would become permanent.
- Split and the primitives take a new body id on each rebuild, so they would not be repaired.

It needs its own small plan and PR.

## Rejected

- Always write `FACEID_NEXT`: does not help existing files. With Task 1 it adds nothing.
- Make Return not apply, or ignore a second apply of the same value: hides one trigger only.
- Try geometry before ids: ids exist because geometry fails when a face moves.
