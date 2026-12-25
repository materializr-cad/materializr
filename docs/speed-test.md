# Speed test

Three projects and one fixed script, so that anybody can measure the same work on
any device and compare the numbers. The script uses the
[speed log](usage.md#recording-a-speed-log).

## The projects

They are in [`tests/data/speed`](../tests/data/speed). Each one is the same kind of
part: a plate with a grid of holes, bosses and pockets, one pad, and M10 threads.

| | `speed-small.mzr` | `speed-medium.mzr` | `speed-large.mzr` |
| --- | --- | --- | --- |
| History steps | 13 | 29 | 54 |
| Faces of the body | 83 | 165 | 325 |
| Holes in the plate sketch | 24 | 70 | 154 |
| Threads | 1 | 1 | 2 |
| Entities in the sketch "Drag test" | 52 | 244 | 964 |

"Drag test" is a sketch beside the plate that no body uses. Dragging in it measures
the sketcher alone.

## Before you start

1. Copy the three files to the device. Use fresh copies for every run.
2. On a tablet or laptop, connect the charger and turn off any power saving mode.
   Close other apps.
3. In **Settings → General**, turn off **Autosave on close** and **Also autosave every
   few minutes**. Otherwise the app can save your edits into the test files.
4. In **Settings → Rendering**, set **Anti-aliasing** to 4x and **Mesh quality** to
   Medium, and press **Apply**.
5. Close all tabs and restart the app. Then turn on **Record a speed log** in
   **Settings → Rendering**.

## The script

Do these steps with the small project, then the medium one, then the large one. Wait
until each step is finished before you start the next, and do not touch the app while
it works.

1. **Open** the project. Wait until the part is on screen.
2. **Orbit** for 20 seconds without a pause: middle-drag, or one finger on a touch
   screen. Start on empty space. Move in slow circles and keep the whole part in view.
3. **Drag in a sketch.** In the Items list, select the sketch "Drag test" and choose
   **Edit Sketch**. With **Select / Move**, drag the top right corner of the big square
   in small circles for 20 seconds without letting go. Then finish the sketch.
4. **Change the last fillet.** In the History list, select the last step
   "Fillet R2.00 mm on 4 edge(s)". Set **Radius** to 3 and press **Apply Changes**.
5. **Change the first step.** Select step 1, "Extrude 8.00 mm". Set **Distance** to 10
   and press **Apply Changes**. Every later step is worked out again.
6. **Change the last thread.** Select the last step "External thread". Set **Pitch** to
   2 and press **Apply Changes**. Wait until the new thread is on screen.
7. **Close the tab** and choose **Don't Save**. An open project uses memory, which
   would count for the next one.

After the large project, press **Export speed log...** in **Settings → Rendering**.

If step 1 in the History list does not say "Extrude 8.00 mm", the file was changed by an
earlier run. Copy it again and start over.

In the touch layout the names differ a little: with the sketch selected, the button is
**Edit**. **History** opens a row of boxes; tap a box to see its full name, its values
and **Apply Changes**.

On a desktop the whole script takes less than 10 minutes. On a slow tablet, changing the
first step of the large project can take more than a minute. If a step takes longer than 5 minutes,
stop there and note which one.

## Reading the log

The log has one group of lines per project, in the order of the script:

| Step | Line | Value |
| --- | --- | --- |
| 1 | `open` | `ms` |
| 2 | `frames` with `"activity":"camera"` | `frame_ms`, `work_ms` and `probe_gpu_ms`: `p50` and `p95` |
| 3 | `frames` with `"activity":"sketch"` | the same |
| 4, 5, 6 | the last three `edit` lines of the project, in this order | `ms` |

- The sketch drag writes one or more `edit` lines of its own, before the three edits.
- A `frames` line covers 300 frames or 10 seconds, whichever comes first, so a slow
  device has fewer frames per line. Ignore lines with fewer than about 30 `frames`.
- An `edit` line names the last step of the history, not the step that you changed.
- To see what limits a device, do the script again with one setting changed:
  **Anti-aliasing** off, or **Mesh quality** Low.

## For comparison

One run on a desktop: Apple M4, macOS, view of 1984 x 1522 pixels, 60 Hz, version
1.8.1-beta.2, Release build. Milliseconds.

| | Small | Medium | Large |
| --- | --- | --- | --- |
| Open ** | 60 | 125 | 290 |
| Orbit, main-thread work, typical / slow 5 % | 1.3 / 1.7 | 0.9 / 1.7 | 1.8 / 2.3 |
| Sketch drag, main-thread work, typical / slow 5 % | not measured | 1.3 / 10.0 | 4.1 / 13.1 |
| Last fillet | 93 * | 214 * | 836 |
| First step | 276 * | 1717 * | 8528 |
| Last thread | 1506 * | 5654 * | 4827 |

\* Measured without a window, by `make_speed_projects --check`. For the large project
its three times were within 15 % of the times in the app.

\*\* Measured after 1.8.1-beta.2, with the projects as they are now: they hold the
outlines of their extrudes, as every new save does. The first projects did not, and took
715, 4153 and 19369 ms. Do not compare opening times of the two sets.

A typical frame took 16.7 ms in every project, because the display limits the frame rate. On such a device
compare `work_ms` and `probe_gpu_ms`.

## Changing the projects

`tests/make_speed_projects.cpp` writes the files. Two runs give the same files.

```bash
cmake --build build --target make_speed_projects
build/tests/make_speed_projects tests/data/speed
build/tests/make_speed_projects --check tests/data/speed/speed-*.mzr
```

`--check` opens each file, makes sure that every step can still be edited, and times
the three edits. New files cannot be compared with old results, so change them only
for a good reason, and measure again.
