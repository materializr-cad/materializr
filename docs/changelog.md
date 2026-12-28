# Changelog

All notable changes to Materializr are documented here. Format loosely follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions follow SemVer.

## [Unreleased]

- **Windows, folders with letters such as ü, Я or 李:** projects and exports can be saved there and opened from there. Before, that failed without a message, so with such a user name nothing could be saved in Documents or on the Desktop. A project that was saved under such a name in another folder has a garbled name on the disk; it opens, and can be renamed. Needs Windows 10 version 1903 or later.
- **AI Assistant can be switched off:** Settings > AI Assistant has a switch for it. Then there is no AI button in any layout, and nothing is sent. The key and the model stay saved (#331).
- **Speed log:** Settings > Rendering has a switch that records how fast the 3D view is drawn, how long opening, importing and editing take, and memory use, with a button to export the file. Off by default; the log stays on the device until you export it.
- **Speed test:** three sample projects and a fixed script (`docs/speed-test.md`), so that speed reports from different devices can be compared.
- **Android, small screens:** a tool window is never taller than the view. What does not fit scrolls, also by swiping its empty space, so Create and Cancel of the new-shape windows can always be reached. On an upright phone, tool windows, Settings, the user guide and the shortcuts list stay on the screen instead of running off the right edge.
- **Android phones:** the buttons stay clear of the camera cutout and of the screen's rounded corners, also on its side and in full screen. Before, only the top edge was kept free, and in full screen none (#343). On an upright screen, the name of the program no longer covers the Exit button of the home screen.
- **Recovery:** saving a project clears its recovery copy. After Android closed the app in the background, the next start offered work as unsaved that was already in the file.
- **Opening a project is faster:** saving now stores the outline of every extrude that joins, cuts or intersects. Before, a project worked these out again when it was opened, which was most of the wait in a large one. Save an older project once to get the same.
- **Lathe bodies with a spline profile show much faster at High and Ultra mesh quality:** one that took about 40 seconds at Ultra now takes about one, just as close to the real surface (#315).
- **Sketch edits after reopening a project:** a region stretched to more than 1.5 times its area, or joined with its neighbour, no longer goes back to its old size on the body. Bodies extruded to both sides no longer get their outline twice.
- **im-touch, Modern:** the floating buttons stay under an open tool window. A tap on one used to lift it over the window, where it covered the window's buttons and took their taps (#228).
- **Touch number pad:** a number you typed counts when you go on without Enter, by a tap on Apply, Confirm, Create, Finish or the next field. Before, the old value was used without a message, with the new one still on the screen. The cross still throws the number away.
- **"Recover Sketch?" after the sketch was finished and saved:** the question came up at the next start when a step was undone in the sketch before Finish, and "Restore it" added the sketch a second time. It also came for a sketch that you had discarded, had only looked at, or had saved while it was open. Now it comes only when there is a sketch that was not saved.
- **im-touch:** a tool's hint line starts below the top buttons instead of partly behind them.
- **Fillet, chamfer:** after a project was reopened, applying a change to an earlier step could move a fillet or chamfer to another edge. It now stays where it was. That also holds when the change gives the part another size (#310).
- **Steps switched off or undone after reopening a project:** a new body could get the internal number of a body that an earlier step still used, such as the tool of a boolean. Switching that boolean off, or a copy back on, then lost one of the two bodies. Both now stay.
- **Body names:** a name you typed stays when the step that made the body is edited, undone or redone. It used to go back to a default such as "Extrude". When the count of a pattern over several bodies changes, each copy also keeps its own colour.
- **Push/Pull:** a push that cuts one body and makes another no longer loses its cut when it is edited.
- **Push/Pull:** when Apply Changes refuses a value in the History panel, the step can still be edited. Later values were often refused too.
- **Boxes, cylinders and other basic shapes** keep their name, colour and folder when they are edited, and a later step that uses one follows the edit.
- **Split Body:** changing an earlier step, such as dragging a fillet, no longer deletes one of the two halves. Both halves keep their name, colour and folder, and a later step that uses one follows the edit.
- **Extrude, join and cut over regions that touch:** the step no longer switches itself off when the sketch is edited, and joining or cutting with a whole sketch that has such regions works. A fillet on the result stays on its edge. A draft angle now also works on such regions; before, the walls stayed straight without a message, so an older step with a draft angle gets its slope the next time it is rebuilt.
- **Changing the mode or the body of a step in the History panel** (Extrude, Lathe, Mirror, Boolean, Transform, Align): the step first takes back what it really did. Before, Subtract changed to New Body left the pocket in the block, New Body changed to Subtract left the old body, and a new Target Body ID could replace that body with a copy of the first one. A change that would remove a body a later step needs is now refused, and the model stays as it was.
- **Breakpoint in the History panel:** changing a step while a breakpoint is set now rebuilds the steps above it too. Before, a step above the breakpoint ran a second time on its own result, and a change below it lost the steps above. The message about a step that could not rebuild now names the right step after another step is added or deleted, and a change that did not rebuild that step no longer removes it.
- **Fillet, chamfer:** dragging one no longer deletes a body when a later step has a change you did not apply yet, such as Extrude set to New Body, Mirror with Keep Original, or another tool in a Boolean. The drag uses that change and the body stays. After a size that a later step refuses, a Push/Pull with such a change no longer leaves its old cut in the body.
- **Fillet, chamfer:** Cancel of a drag puts the model back exactly as it was. Before, a change in the History panel that you did not apply yet, such as Extrude set to New Body, went into the model. That change now keeps waiting in the panel. While a drag or another live operation is open, you cannot change steps, delete or duplicate items, or import, as Undo and Redo were locked before.
- **A change that is refused** in the History panel or after a sketch edit now puts back every step, not only some types. Before, a Shell, a Move Face or a thread kept the body of the refused change, and a later Undo or edit put it into the model. A thread is also no longer cut a second time after the refusal.
- **Unsaved changes:** changing a step, switching it off, or doing something else after an undo now counts as a change. Before, closing the project lost it without asking, and no recovery copy was written.
- **Changing the size of an earlier step:** later steps find their face or edge again. Before, a feature on the end of an extrude could jump to the other end, Scale Face and Push/Pull could keep the old shape, and a fillet, chamfer or draft on a mirrored, copied or patterned body refused every change.
- **Steps that are switched off, or have a change you did not apply yet,** no longer come back frozen when a project is reopened. A step stays frozen when its body got other faces or edges while the step was off.
- **Mirror:** the plane is saved with the project. Before, every mirror came back as YZ, and the next change of an earlier step put the copy in the wrong place. Older projects are repaired when they are opened, and a message says so when the plane cannot be found.
- **Arc:** when an end is dragged, moved or turned, the arc goes along and keeps its angle, or its radius when a dimension holds it. The same when the line next to it is dragged. Before, only the point moved, and a closed outline was open (#309).
- **Arc:** a third click nearly in line with the two ends, or far away from a short arc, no longer makes an arc with a radius of kilometres.
- **Open File** says so when a project cannot be opened, because it is damaged or not a project.
- **Double-click on a project, "Open with", and a file name on the command line** open the file on Linux and Windows. Before, the file was ignored and an empty "Untitled" came up. The Windows installer now registers project files, so a double-click opens them in Materializr, unless you chose another program for them. On macOS, `.mzr` files now belong to Materializr too, not only `.materializr`.
- **Windows:** when the graphics do not offer OpenGL 3.3, as without a graphics driver or in some virtual machines, a message says so. Before, the program ended without a word. Two projects dropped on the window together open in two tabs; the second one used to replace the first.
- **IGES import:** faces that belong together come in as a solid, not as loose surfaces. **BREP export** leaves out hidden bodies. **glTF export** uses the colours of the bodies, and a file named `.gltf` is written as text.
- **Touch:** holding a step in the History list opens its menu. Before, that worked only after the Items list had been open.
- **Saving never loses the saved project:** the new file is written next to the old one and then takes its place. Before, the old file was emptied first, so a full disk or a crash while saving left a broken file. When a save fails, the app says so, and a project that could not be saved is not closed.
- **Opening a damaged file** no longer puts the open project at risk. Before, the tab kept the name of that project while it was already empty, so the next Save wrote an empty project over it.
- **Recovery after a crash** keeps the history steps, except in very large projects. Those come back as a new project with a name of its own. Before, Restore and then Save replaced the steps of the saved project by plain shapes.
- **Android:** Save in the "Unsaved Changes" question now closes the project afterwards. When the chosen place does not take the file, the app says so, and the project stays marked as not saved.
- **Export:** a message says so when nothing could be exported or written.
- **Move Face after reopening a project:** a tilted or scaled face kept its shape but not its angle or size in the file, nor which holes move along. Undo and Redo, or switching the step off and on, then lost it, and changes to earlier steps were refused. All of it is stored now. In a project saved by an older version such a step cannot be edited, but Undo and Redo bring it back.
- **Remove Feature:** closing the gap can take the kernel seconds, on a small part too, and the app stood still for it, twice. The preview now runs in the background, and confirming takes it over; if it is not ready yet, a progress window with Cancel shows. A face that cannot be removed is now refused with a message; before, it added a step that did nothing.
- **Remove Feature, Move Hole:** both find their face again when the body is built again. Before, undoing and redoing past them, or changing an earlier step, was refused.
- **Edit Diameter:** the change stays on its cylinder when an earlier step changes. A shaft made shorter kept its old length as a thin tube, one made longer (or a hole in a thicker plate) had the new diameter only part of the way, and a moved one got a ring beside it.
- **Moving a lathe part moves it.** The part is built again from its sketch, but the axis stayed behind, so a move to the side made the part larger and a turn gave it another shape. The axis now goes with the sketch.
- **Shell on a pipe with a sharp corner no longer ends the program.** One click was enough, at any thickness. It is refused now. The cause was not in Shell: on Linux, any check of ours that failed inside the geometry kernel could end the program, and that is gone with it.
- **A hole moved in its sketch after the project was reopened** goes along. From its own radius on it stayed at the old place in the body, while the sketch showed it at the new one. The same for every contour that Extrude uses.
- **Undo and later changes start from an undamaged part.** Joining and cutting could write into the part they started from, and so did Tweak Face, even when it was refused or only previewed. A Push/Pull changed to add and back to cut then added both times.
- **Turning a part with an engraving on it** (Projection) takes the engraving along at any angle. From 45 degrees on it was switched off, or went into another side.
- **Extrude with a draft angle** starts from the sketch. Before, it was measured from the height 0 of the world: a sketch 50 mm up gave a part that was 4 mm too small on every side at 5 degrees, and a part that was turned changed its shape.
- **Push/Pull on the end of a lathe part** finds its face again when the profile is moved off the axis. Before, the outline of the old end was pushed into the new part, and the next change of any value gave another shape.
- **Move Face keeps the rest of the body.** Sliding, tilting, scaling or twisting a face filled holes and pockets in the sides without a word, and took bosses away. A block with one fillet could shrink to a sliver, or not: the same step gave another result each time. A pocket in the moved face now stays, and a move that would lose something else is refused with a message. So is a move of a wall inside a hollow box, which swept material into the hollow. For a tilt, Local (rebuild neighbours) often works there. Twisting a face with an uneven outline no longer makes the body lean over.
- **Move Face refused now and then for no reason**, on a body where a cut had only touched a round wall. The same click worked the next time.
- **Another tab while an arrow of the gizmo is held** (Ctrl+T, say): the drag ends, and what was dragged goes back to where it was. Before, a sketch stayed at the new place without a step in the history, and the view in the other tab could not be turned until Escape was pressed.
- **Draft** finds its face again on a loft or another body without named faces. Undo and Redo past it, and changes of earlier steps, were refused.
- **A moved body after reopening a project:** moving a body takes the sketches drawn on it along. After the project was opened again, the steps built from such a sketch looked for it at the new place. A change of any earlier value then lost the pocket, or put it somewhere else, without a message, and Undo left the sketch behind. The same went for a body whose sketch had been moved without it: the body jumped to the sketch. Both now stay where they were.
- **Changing the sketch of a pocket after its body was moved:** the pocket was looked for at the new place of the body and was gone, or the change was refused. It now follows.
- **Projection:** changing the engraved sketch and then any earlier value brought the old outline back. An engraving also keeps the drawing it was made from when its sketch is cleared and used for something else.
- **Tweak Face:** the other pieces of a body that is several separate pieces stay, and so does a closed cavity. Before, only one piece was left.
- **Move Face:** when an earlier step gives the body other sides (a lathe turned less far, say), the step looks for its face in the same plane. It used to go on with the face of the old body, which gave a mix of both. Without such a face the change is refused.

## [1.8.1-beta.2] - 2026-12-19

Beta (Settings > Include pre-release builds). Changes since 1.8.1-beta.1, from the tester
reports of 12-07 to 12-18.

**The Y axis now points the other way.** The axes are right-handed with Z up, the frame
STL and STEP export already used: a part moved +10 in Y now arrives at +10 in the exported
file, where it used to arrive at -10. A Top sketch's +Y is the app's +Y. Existing projects
rebuild the same shapes, but their Y values (readouts, step descriptions) show with the
opposite sign (#242).

### Added

- **The Corner tool works on curves:** it rounds or bevels where a line meets an arc, or
  where two arcs meet (#256).
- **Typed values:** Projection has a Depth field (0.01 to 10 mm), and SVG import takes a
  typed width and a typed angle (#250, #251).
- **Tool dialogs can be resized** from their edges and corners, or the bottom-right corner
  on touch. Each dialog remembers its size per layout, and a double-click goes back to
  fitting the content (#234).
- **Imports frame what was imported:** the camera glides to the new bodies (#231).
- **W and E** pick up the move and rotate gizmo for a selected sketch, plane or axis, like
  the toolbar buttons (#238).
- **Touch:** a flick over a panel keeps it scrolling for a moment after the finger lifts
  (#235), and Multi-Select stays available in the Reference tool (#236).

### Changed

- **Axis colours:** X is red, Y green and Z blue in the gizmo, the ViewCube, the floor
  grid and the panels (#242).
- **Sketch dimensions between two elements commit on the second click,** with the label
  placed where you clicked. Clicking the same element again confirms a one-element
  dimension instead of showing "Same entity", a gap between two lines starts at the first
  click, and near-parallel lines get an angle dimension (#254).
- **A tool's first field takes the keyboard when it opens,** so you can type straight
  away: Line, Circle, Rectangle, Arc, Polygon, Text, Corner, Construction Plane, the
  primitives, and Linear and Circular Pattern. Not on touch, where it would raise the
  keyboard (#237).
- **Tool dialogs stay on screen,** also when a number pad unfolds in them (#242).

### Fixed

- **Projection** (#252):
  - a sketch drawn on the face it is projected onto engraved only a sliver; it now cuts
    the full depth;
  - a sketch behind the face (on the base plane, or moved into the body) cut the wrong
    way; on a flat face the cut now always goes into the body;
  - a sketch drawn on a face and then moved also stamped the whole face it was drawn on;
    only the drawn shapes are projected now.
- **A line could not be drawn** after clearing a length field ("Size must be greater
  than 0.") (#255).
- **Offset** (#222): the applied curve stays within about 0.08 mm of the preview; offsetting
  a circle gives a circle, not a single point; deleting the original polygon no longer deletes its
  offset; Sharp corners against a spline are mitred; contours that run into a spline
  close.
- **Tool dialogs no longer grow very large** (a 1.8.1-beta.1 bug). Sizes saved by
  beta.1's resize grip are not carried over (#234).
- **Y and Z were swapped** in the Move Sketch panel, the Construction Axis origin, Mirror's
  Y axis and Z axis buttons, Duplicate's offset and the Scale panel's % mode (#242).
- **A duplicated sketch's regions can be picked and extruded;** a click always went to the
  original. Extrudes already made this way stay on the original sketch (#246).
- **Section view:** clicks only land on what is still drawn, not on the cut-away part
  (#249).
- **Sketch picking:** splines are easier to click in Select, and the sketch and the 3D view
  agree on what was hit (#133, #245). Angle dimension leaders start at the arc, and the
  arc sits at the corner the lines make (#243, #244, #254).

## [1.8.1-beta.1] - 2026-12-06

Beta (Settings > Include pre-release builds). Changes since 1.8.0, from the tester lists
of 11-25 to 12-06.

### Added

- **Traditional Chinese (繁體中文)** is the eighth interface language (#208).
- **Tabs can be reordered and closed without switching to them.** Drag in Classic and
  Modern; Move Left / Move Right is in every layout's tab menu. Ctrl+T opens and Ctrl+W
  closes a tab, the Home Screen strip has a menu, and closing a tab goes back to where you
  were, Home Screen included (#184, #192).
- **Tool dialogs open in one shared spot,** clear of the ViewCube, framed the same way,
  and remember where you drag them. Scale Face takes typed values, the Construction Plane's
  typed Move has its own dialog and a Move / Rotate gizmo toggle, and the AI Assistant
  opens where you left the last dialog (#196, #201).
- **More tool dialog work:** in Modern and im-touch, Fillet and Chamfer on a face are one
  split button, faces get Add Plane, Fillet keeps the face toolbar, and Scale has a Close
  button (#196).
- **Modern tool rail:** Sketch on..., Primitive and Construct can be rearranged like the
  other tools (#180).
- **ViewCube: an orthographic view on demand,** next to Home. It orbits as a level
  turntable.
- **Home Screen:** "Remove from list" on a recent project (#217), and Modern and im-touch
  get the logo menu button that Classic's menu bar has (#197).
- **Add Axis along edges** makes one axis per selected straight edge (#198).
- **Project onto a cylinder** has a radial-walls option for marks wrapped around it.
- **Sketch list:** Shift selects a range of sketches, and the History names the sketch a
  step uses (#218, #219). In im-touch the timeline also lights up a step's sketch.
- **Report a Bug sends from inside the app on iOS / iPadOS too,** as on desktop and
  Android, instead of opening a pre-filled GitHub page (that page is still the fallback).
  The Log attachment is offered there as well. The log now carries a block of numbers
  about the open model, and the dialog says that replies are not notified and points to
  the issue link. `PRIVACY.md` is updated to match.

### Changed

- **Dragging a point onto another point joins them,** and so does carrying one there with
  the move gizmo (#203, #213).
- **Offset and Mirror no longer weld new points to anything within 0.3 mm.** A small
  offset used to land on top of the line it was made from (#216, #222).
- **Offset keeps its selection** lit and selected, remembers Round or Sharp corners across
  restarts, and Cancelling Mirror keeps the selection it started from (#199, #200, #220,
  #221).
- **Small Push, Extrude and Subtract values** show a fixed-size direction arrow with the
  value on a leader line (#224). The sketch rotate ring and the Mirror ring say what they
  are and show the steps they snap to; the Mirror ring follows the Angle snap setting
  (#189, #214).
- **Subtract into an imported STL** now says meshes can't be cut, instead of "doesn't
  reach any body" (#210).
- **Linux and macOS keep `imgui.ini` in the config folder,** not the folder the program
  was started from (#191).
- **Classic: the Move, Rotate and Scale rows of the Interactions panel** are one row each,
  with the key beside the label (#233).

### Fixed

- **Offset on tight spline bends.** The offset of a spline with sharp arches (about 0.2 to
  0.8 mm radius) showed false points where it cut across a bend, and the applied curve
  could drift up to 0.1 mm from the preview. Both are fixed (#222).
- **Touch: picking Move from a menu no longer clears the selection.** A tap on a menu or
  window in front of the 3D view was also read as a tap on the view once it closed, so
  Transform > Move could clear what you had just selected and close Move again (#223).
- **STEP export:** bent sweeps no longer lose their elbow when the file is imported again
  (#227).
- **Android: a hovering stylus moves the cursor again** (button highlights, tooltips, the
  sketch cursor). This was a regression in 1.8.0 (#223).
- **Classic: every item in an inactive tab's right-click menu** (Save, Save As, Move,
  Close Tab) did nothing; they work now (#232).
- **Moving one of two circles drawn from the same centre** no longer drags the other
  (#215).
- **Tabs:** closing a tab's menu by clicking away or right-clicking a background tab no
  longer switches to it, closing from a tab's menu no longer clicks the next tab, and
  opening a deleted project from the Home Screen no longer leaves an empty tab (#184, #192).
- **Deleting a point between two lines** keeps the line (#190).
- **Combine Sketches:** absorbed lines and constraints stay on the copied elements.
- im-touch: the step editor popup no longer runs off the bottom of an iPad screen, and a
  rail tool held for reordering is not dropped by panel scrolling (#180).

## [1.8.0] - 2026-11-23

The first stable 1.8.0, after six betas. Everything in the beta entries below is in
it; this entry adds what changed since beta.6: the 11-16 tester list, the sketch-move
and Home Screen reports (#176 to #188), and a Windows launch with no console window.

**Known issue.** A chamfer built on another chamfer can still lose its edges when the
sketch under it is moved by some distances (a Y move of about 4.5 mm on one test
part). The feature is switched off with a message rather than drawn wrongly, and
deleting and re-applying it fixes it.

### Changed

- **Windows opens only its own window.** The program no longer starts a black console
  beside the app. Clicking that console used to freeze the program before its window
  appeared (#188). Started from a terminal it still prints there (`--help`, logs).
- **Moving a sketch now takes the sketches drawn on its body with it,** and so does moving
  the body itself, so the features built from them (Push/Pull, chamfers, a hole cut from
  one) follow instead of being switched off (#185). A saved project that is reopened
  follows a move too, and a chamfer built on a chamfer keeps its edges. A project saved
  before this keeps a chamfer-on-chamfer switched off until it is rebuilt once.

- **Extrude, Subtract and Push/Pull now remember what they were applied to.**
  Applied to the **whole sketch** (picked from the Items list, or Extrude/Subtract
  on the sketch), the feature belongs to the sketch: edit the sketch and every
  contour in it, old or new, gets the feature. Applied to **contours picked in the
  viewport** (even if you picked all of them), it follows those contours, and any
  **copy** of them made with Multiply or Mirror, and leaves everything else in the
  sketch alone. Cut a hole with one circle, Multiply that circle, and the copies
  are cut too; a circle you draw by hand next to it is not. This reverses the
  beta.5 behaviour for picked contours, where every contour drawn later was swept
  along. Projects saved earlier keep the old behaviour (they have no record of what
  was picked); remake the feature to get the new one.

### Added

- **Simplified Chinese** is the seventh interface language (Settings > General).
- **Tool rails can be rearranged.** Long-press a tool and drag it; with a mouse it drags
  straight away, and holding shows a charging outline (#180).
- **The Home Screen lists the projects open in tabs** and switches to one with a click;
  Open File there shows the file picker first and only then makes a tab, and a tab opened
  from Home closes back to Home (#184).
- **Progress and Cancel for the slow spots:** big body patterns, Booleans, switching to a
  heavy tab and Undo/Redo of a Boolean now run behind a card with a Cancel instead of
  freezing the window (#181).
- **Help > Report a Bug.** A "Report a problem" form (Bug / Feature / Question,
  title, description). Press Send and the report is filed as a GitHub issue for
  you, with no GitHub account needed. It carries your version, OS, GPU, layout and
  touch-mode details, and optionally a screenshot of the window (taken with the
  form hidden; Retake grabs a fresh one), the recent diagnostic log, and a copy of
  your project. The screenshot and log are public on the issue; the project file is
  private to the maintainers. Everything is deleted from the report service after
  14 days. If the service can't be reached, "Open a pre-filled GitHub issue
  instead" is there as a fallback, and iOS uses that route for now. Nothing is sent
  unless you press Send. **Android now requests the Internet permission** for this
  (and only this); `PRIVACY.md` is updated to match.
- **Angle snap** in Snap & Grid, next to Display unit.
- **-10 .. +10 steppers in the im-touch shape panels**, as in the other layouts.
- **Line tool, two ways to draw (now documented, not a bug).** Click (or tap) the
  start, then click each next point: the lines chain end to end. Press, drag and
  release instead: that draws one line and stops, and the next starts from a fresh
  point.
- Double-tap a sketch in the im-touch Items list to edit it; Multi / Ctrl now
  selects several sketches there.

### Fixed

- **Rotating a selection in a sketch keeps its shape** (#187). A rectangle's sides are
  held horizontal and vertical, and turning it asked the solver for sides that were
  both at once, so it collapsed to a line. The constraints are now rewritten for the
  rotation (a quarter turn swaps them, any other angle keeps the sides parallel and
  square).
- **Dragging a corner of a rotated rectangle, or of a four-sided shape held by parallel
  sides, no longer tears it apart** (#187). Parallel and Perpendicular could flip a side
  end for end or overshoot at a shared corner until the points ran off to 1e12 and
  broke the whole view. A solve that runs away is now undone instead of kept.
- **A sketch drawn on a body stays with it through repeated moves** (#185). Replaying a
  sketch's edits used to wipe which body it was drawn on, so the second move left it
  behind and the features made from it stopped following.
- **Copy, Multiply, patterns, Mirror and Offset handle every kind of curve** (#182,
  #186): splines repeat, polygons stay polygons, Offset previews every chain, follows
  one side of parallel lines and no longer leaves gaps on tight or sharp splines.
- **Picking an arc** works along the arc itself, not the whole circle it came from
  (#183).
- **Camera:** a perspective zoom-out stops a thousand kilometres out and always moves
  at least a millimetre per notch, so you can scroll out from beside a thin wall.
- **Android im-touch lists** draw nothing for off-screen rows, which fixes smeared text,
  and the Items box goes nearly opaque while you work in it (#177).
- **Two Chinese translations could show wrong numbers or crash.** "Imported %d parts
  from %s" had its two values swapped (the part count was read as the file name),
  and the "Selection: points, lines, curves" readout dropped placeholders so the line
  and curve counts were shifted. Both are corrected, and a new test checks every
  language so a translation can never reorder or add placeholders again.
- **Chamfer sizes that can't fit are refused instead of drawn as junk, and the
  panel says so.** On a part with short edges (a 1 mm wall) a chamfer behaved up to
  about 0.7 mm, turned strange from 0.8 to 1 mm, and past 1 mm the preview just
  vanished. Two bevels that collide, or a setback as wide as the face beside the
  edge, made the fallback builder return valid-looking geometry with 14 to 18 extra
  faces and less volume than a smaller size. It now refuses those sizes, and the
  chamfer/fillet panel shows "This size doesn't fit on the selected edges" with a
  hint, instead of leaving an empty preview. A single edge as wide as its neighbour
  (1.0 mm here) now builds correctly.
- **Chamfering several edges in one go no longer adds a stray band.** Selecting
  four short wall-base edges and chamfering them together joined the two bevels
  with an extra ramp, though doing them two at a time came out right. A safety
  check that spots half-finished chamfers misread edges lying on the same line as
  one long, gappy edge and threw away a good result. It now measures each edge on
  its own.
- **The -10..+10 buttons no longer stop at 50 mm.** Starting from a small value,
  the Extrude, Push/Pull, Subtract (and other length) buttons stalled at +-50 and
  only ran free after a viewport drag took the value past it. The ceiling is gone;
  a radius or thickness still can't go to zero or below.
- **Android: three fingers on the screen froze the app.** The system claiming the
  touch (its three-finger gesture) left the app believing fingers were still
  down, so every button went dead until it was restarted. A cancelled touch, or
  losing focus, now clears them.
- **Stylus:** the pen no longer also arrives as a mouse in touch mode, which
  cleared the selection and the active tool as it hovered near the screen. (Not
  yet confirmed on a device.)
- **Touch dimension popup:** Enter on the number pad no longer applies the whole
  popup (only **Confirm (Enter)** does), and an open pad follows the -10 .. +10
  steppers.
- **Extrude and Subtract take every selected contour,** across sketches, not just
  the first one (they now match Push/Pull). Contours on a different plane than the
  first are left out, with a message.
- **A red dimension** on a sketch away from the origin: the solver asked a float32
  point for a 1e-6 answer and gave up. Its tolerance now scales with the sketch.
- **Home view** frames every visible sketch, not only the bodies.

## [1.8.0-beta.6] - 2026-11-15

Beta (Settings ▸ Include pre-release builds), desktop and Android. The 11-10,
11-13 and 11-14 tester lists: typed values for the sketch shapes, snapping and
moving geometry, loft, and sketch edits that now reach the body.

### Added

- **An Exit button on the home screen**, right of Help (not on iOS). It quits
  through the usual path, so unsaved work still gets its prompt.
- **Line, Circle, Rectangle and Arc take typed values in a panel, like Polygon.**
  Line: length (with -10 .. +10 steppers) and angle (-90 .. +90). Circle: a
  Radius / Diameter switch and the size. Rectangle: width, height and angle (0
  keeps the sides horizontal and vertical; any other angle turns it, held square
  by perpendicular constraints). Arc: chord, then sweep in degrees or radius in
  one window. **Place** puts the shape down now; **Follow cursor** hands every
  value back to the mouse. A value you type stays fixed while the rest follows the
  cursor; a stepper changes it live. 0 on a length gives it back to the cursor.
- **Circle and Rectangle show how they draw.** The tool icon carries the dots
  that say where the clicks go - centre and rim point, two rim points, two
  corners, or centre and corner - from launch, in every layout. Tapping the small
  corner triangle (and a fingertip's margin round it) opens the "Draw from" menu
  on the first tap.
- **Dimension popup:** wide enough for -10 .. +10 on one row, and a **Confirm
  (Enter)** button for mouse and touch.
- **The logo menu remembers which sections you opened**, and the two-way switches
  on the tools (draw from, radius / diameter, arc by degrees / radius, polygon
  in / circumscribed, corner fillet / chamfer, primitive radius / diameter) are
  remembered across launches.
- Polygon: a 0 button on the size row (gives the size back to the cursor).
- **Press X for the Construction tool.** Rebindable in Settings ▸ Navigation.
- **A start-point marker with Snap to Grid on.** A yellow ring shows the grid
  intersection a Point, Line, Circle, Rectangle, Arc, Spline or Polygon will start
  on, before the first click. It hides when an endpoint, midpoint or on-line
  marker already shows, or when the mouse is far away.
- **More of the interface speaks your language.** About 20 settings texts,
  prompts and messages that showed in English now have Spanish, Portuguese,
  French, German and Italian text, and so do the dimension popup's "(controls
  geometry)" / "(measures only)" labels and the sketch-mode banner.

### Changed

- **The -/+ buttons beside length fields are gone** - the -10 .. +10 row under
  each already has -1 and +1. The label sits where they were.
- **Selected construction lines stay dashed**, in amber rather than the gold of
  selected normal lines.
- **Moving sketch geometry no longer sticks to invisible snaps.** Dragging a
  point keeps its endpoint, midpoint and centre snaps and lines up with another
  point's X or Y when it is close (Full and Max inference); dragging a line or a
  selection moves it rigidly and only the grid snaps it. A slow drag no longer
  swallows its first fraction of a millimetre.

### Fixed

- **A tab you closed no longer comes back** after the app is killed (swipe-away,
  an Android restart, a crash). The tab list is now saved when a tab closes, not
  only on a clean exit.
- **"Recover Sketch?" Discard clears every leftover sketch draft**, not just the
  newest, so the prompt no longer reappears once per leftover.
- **Multi works in the Bodies and Sketches lists** in the Classic and Modern
  layouts (it only ever worked in the viewport and in im-touch), so several
  bodies or sketches can be picked without Ctrl.
- **Linear and Circular Pattern, Mirror and Duplicate act on every selected
  body**, not just the first. A pattern is still one step; Mirror and Duplicate
  add one step per body. Split still takes one body.
- **Offset: a typed or tapped distance stays put.** Clicking into the value field
  or pressing Enter freezes the distance instead of letting the cursor overwrite
  it. In touch mode a tap fixes the distance and the **Offset** button places it;
  the new **Follow cursor** button hands it back to the pointer.
- **The grid scales with zoom outside a sketch too** when "Scale grid with zoom"
  is on (it only did inside a sketch).
- **Line: a fast click no longer ends the chain.** A click that moved a few pixels
  between press and release counted as a drag and ended the polyline; now only a
  drag that starts a segment does.
- **im-touch: the Bodies list no longer grows over the buttons.** It stays below
  the top buttons and the ViewCube and above the bottom-corner button, and
  scrolls inside that space.
- **Android runs at the display's refresh rate** instead of a fixed 60 fps cap
  (a 90 Hz tablet was held to about 62).
- **Snap to grid now works in the sketch.** Moving selected sketch geometry with
  the gizmo (and the mirror and pattern pickers) always snapped to the grid,
  whatever the Snap & Grid checkbox said.
- **A sketch edit no longer leaves the body behind when you save.** A heavy model
  defers the rebuild to Finish; saving before then wrote the old body, and the
  file reopened that way. Save now brings the model up to date first, and files
  saved by 1.8.0-beta.5 or earlier are checked against their sketches when opened.
- **Loft from a sketch drawn on a body face** took that whole face as its base, so
  the loft grew from a body that was never selected. Only the shape you drew is
  used.
- **Guided loft with a rail on the far side of the base plane** read the rail
  upside down (a cone came out as an hourglass). The loft now climbs the way the
  rail goes.
- **Reference tool on round bodies.** A sphere's outline and a cylinder's walls
  were copied only in part: the outline arrives split at the seam, and one of two
  mirror-image walls was lost to a key collision. Arcs that close a circle are one
  circle, and both walls are offered.
- Android: the test build said 1.7.7 on the home screen.
- **Pattern, Ctrl+D Duplicate, rotating with the gizmo and plugin sketch edits now
  rebuild the body.** Before, the sketch changed but the body kept its old
  holes until you reloaded the project. Finish Sketch also checks the sketch
  against the last rebuild and queues one if they differ.
- **"On Vertical Axis" / "On Horizontal Axis" is now exact.** The guide rounded
  both coordinates to the grid, so a point could be labelled on the axis and still
  be slightly off it. Only the free coordinate snaps now.
- **The sketch gizmo follows the points you move** with its centre handle instead
  of staying behind until release (Rotate still pivots on the start centre).
- **The selection glow skips construction lines** and follows a spline's curve.
- **Dimension popup:** Backspace and the buttons work as expected, and the
  "(Del)" label now reads "(delete dimension)". A size of 0 or a negative value in
  the shape sizes is handled and refused with a message instead of making a bad
  shape.
- **Guided loft: a rail that crosses the base plane** is lofted per side, so a
  slanted rail through the plane shrinks one way and widens the other instead of
  reading upside down.

## [1.8.0-beta.5] - 2026-11-09

Beta (Settings ▸ Include pre-release builds), desktop and Android. A menu and
home-screen tidy-up, icons in the classic layout, and the fixes from the 11-7
reports.

### Changed

- **Home screen header matches the open-project layout.** The logo, Open File,
  Settings and Help are on the left, where the menu is once a project is open;
  the name and version are on the right.
- **Modern and im-touch: the logo is the menu button.** The three dots, the three
  stripes and the "Materializr" wordmark are gone. The menu behind the logo
  shows File, Edit, View and Help as sections you expand one at a time (no more
  waiting on nested submenus), then Settings, then Exit on its own at the
  bottom. It scrolls if it does not fit the window.
- **Classic: tool buttons have icons.** The same icon the other layouts use,
  beside the full text label. A button too narrow for both keeps just the label.

### Fixed

- **Home-screen tiles could show another project's picture.** Quitting with
  several tabs open and "Autosave on close" on saved each background tab with the
  picture of the tab you were looking at. Background tabs now keep the thumbnail
  they already had. A tile that is already wrong is repaired by saving that
  project once from its own tab.
- **Typing a line's length in the dimension popup keeps its start point.** Before,
  a line retyped from 18 to 50 grew at both ends and drifted off where you drew
  it; now only the far end moves.
- **Garbled giant characters when zoomed far into a sketch.** The dashed guides
  drew a segment per dash across the whole line, millions of them at high zoom,
  which overflowed the phone and tablet graphics buffers. They are now drawn only
  where visible. Dimension and hint text too far off screen to see is skipped.
- **New plane through a point.** With a vertex selected, the Construction Plane
  popup has "Through selected point", which sets the distance for you (XY, XZ,
  YZ or parallel to a face).
- **Length fields: typing a value and pressing Enter was ignored** in every
  desktop length field (Polygon size, Offset, ...).
- **Corner tool: a chamfer or fillet that uses exactly the available side now
  applies**, without leaving a zero-length line behind.
- Polygon "Inscribed": the cursor marks the middle of a side, not a corner.
- Dimension popup: Delete and Backspace edit the text while the field has focus,
  it has a -10 to +10 stepper row, and Esc closes it.
- Items panel: double-click Edit no longer re-selects the sketch being edited
  when the mouse is released.
- **Project follows its sketch.** Editing or moving the sketch rebuilds the
  projection.
- **Loft and Guided Loft follow their sketches** on edit, move, delete and
  reload. Lofts saved before this have no sketch links and still will not
  follow.
- Sketch edits reach the body while you are still editing, for mid-size
  sketches (the wait before deferring to Finish Sketch went from 0.4 s to 2 s).

## [1.8.0-beta.4] - 2026-11-06

Beta (Settings ▸ Include pre-release builds), desktop and Android. Fixes from the
beta.3 reports, plus a few tools that were asked for.

### Added

- **Sketch Corner tool** (the "Corner" button in a sketch). Rounds (fillet) or
  bevels (chamfer) a corner where two lines meet: set the size, then click each
  corner.
- **Polygon panel.** Size the polygon as a radius or a diameter, of the circle
  through the corners or the one touching the sides, type an exact size and the
  angle of the first corner, with the usual stepper buttons.
- **Mirror across a line in the sketch.** The sketch Mirror panel has "Along a
  sketch line": click a line and the mirror line takes its position and angle.
- **Fillet and Chamfer on a face.** With a face selected, the two tools round or
  bevel every edge around it.
- **Projection can be mirrored.** Project's panel has As drawn / Mirrored, since
  which way round a logo should read depends on where the sketch sits.
- **Radius or diameter** when creating a cylinder, sphere, cone or torus.

### Fixed

- **Deleting a sketch removes what was built from it.** A cut or projection made
  from the sketch is now switched off and the body rebuilt without it, in the
  same step, so one Undo brings everything back. Finishing a sketch after
  deleting all its contents does the same and can be undone.
- **Moving a sketch on its own moves the body built from it.** Before, the body
  stayed where it was and the link between them was cut.
- **Projected engravings and embossing follow their sketch.** Editing the sketch
  rebuilds them; deleting it removes them.
- **Cancelling Fillet or Chamfer keeps your edge selection.**
- **Touch mode: the Measure window could grow taller than the screen** and then
  not be shrunk or closed. Windows no longer resize from their top edge, Measure
  opens at its normal size clear of the top buttons, and it has a Close button.
- Guided Loft now says it stays centred over its base and points to Sweep for
  following a path.

## [1.8.0-beta.3] - 2026-11-03

Desktop beta (Settings ▸ Include pre-release builds). Fixes from the beta.2
reports, and a new Sweep tool.

### Added

- **Sweep** (Loft group). Carries a closed sketch profile along a sketch path
  with a constant cross-section, for pipes, rails and channels. Guided Loft
  still tapers between sections; use Sweep when the width must stay the same.
- **Update model from sketches** in the Edit menu, for a project whose bodies
  have fallen behind their sketches.
- **Mirror through the origin** for bodies (YZ, XY, XZ planes) and for sketches.
- The camera glides to a new primitive instead of jumping.

### Fixed

- **Editing a sketch now updates the body made from it.** Adding a circle,
  typing a dimension, Trim, Offset, Mirror, toggling construction and deleting
  an element all reached the body only after an Undo and Redo, and a saved file
  reopened out of date. Projects saved by beta.2 or earlier are brought up to
  date when opened.
- **A contour added to a sketch is picked up** by the Extrude or Push/Pull built
  from it (the most recent feature on that sketch adopts it).
- **Undoing the delete of a construction plane or axis** restores it.
- **Deleting a sketch together with its bodies is one Undo step**, and the
  sketch returns to its place in the list.
- **A closed contour with a crescent shape was not tinted.**
- **Click zone at maximum zoom** no longer covers the whole window.
- The +/- steppers stop at their limits.
- Push/Pull on a sketch whose body is gone no longer extrudes within the sketch
  plane.

## [1.8.0-beta.2] - 2026-11-02

Desktop beta (Settings ▸ Include pre-release builds). Mostly fixes from the
beta.1 reports.

### Added

- **Autosave every few minutes (optional).** Settings ▸ General ▸ "Also autosave
  every few minutes" (off by default, 1 to 30 minutes) for projects already
  saved to a file. It waits while a tool, a sketch or an edge operation is in
  progress. Saving on close is unchanged.
- **Deleting a sketch can delete the bodies built from it** (Settings ▸ Sketch,
  off by default). Each body is its own undo step.
- **Closed contours are tinted** in the sketch you are editing, so it is clear
  which outlines are closed. Open ends are still marked as before.
- **Reference tool:** Ctrl+click follows a run of lines, arcs and splines; a
  spline is referenced as a whole curve; with Construction on, referenced
  geometry comes in as construction.
- **Offset** from a selection goes straight to the distance, and several
  separate chains offset together.
- **Move...** in the right-click menu of a construction plane.
- **Interface scale works in touch mode** (50 to 250%), and the +/- steppers now
  show in the touch layouts for Extrude, Fillet, Chamfer and Push/Pull. The
  Length and Project depth steppers have minus buttons.

### Fixed

- **Reference tool missed a wall of a pipe.** One of the two arcs of a section
  circle was dropped.
- **Undo, then Redo, of a resized hole** could leave the hole at the old size
  and remove the other holes in the sketch.
- **Lathe used only one of two contours** in a sketch; every closed contour is
  revolved now.
- **Text from Project on a cylinder came out mirrored.**
- **Moving a construction plane:** the typed Move and Rotate panels did nothing
  until Move was started; they now wait for it, and Move is in the plane's menu.
- A cone with equal top and bottom radii builds a cylinder instead of nothing.
- The click zone for sketch elements shrinks as you zoom in, so a click no
  longer picks something far from the cursor.
- The seam line of a round face can no longer be selected.
- Construction geometry of a sketch you are not editing is hidden.
- Closing a tab while sketching in it really closes the project.
- The Polygon "Custom" field was too narrow to read in touch mode, and stepper
  rows overflowed on narrow panels.
- **iPad layout on iPadOS 27 (#150).** In a window, or after switching apps, a
  landscape window could be laid out as portrait, with the screen half black and
  the bottom of the UI cut off.

## [1.8.0-beta.1] - 2026-11-01

Desktop beta (Settings ▸ Include pre-release builds). Feedback welcome.

### Added

- **Reference tool** in the sketch tools. Copies geometry that lies on the
  sketch plane into the sketch as real elements: edges of a body, the outline
  where the plane cuts through a body, and lines, circles and points of another
  sketch on the same plane. Click takes one line or circle (hover shows it in
  cyan); Ctrl+click takes the whole connected run of lines.
- **Snapping to what is already on the plane.** On entering a sketch, the cursor
  can now snap to body edges and corners lying on the sketch plane, to the
  cross-section where the plane cuts a body (bodies up to 400 faces), and to
  points and lines of other visible sketches on the same plane.
- **Shell with several openings, or none.** Click as many faces as you like
  while the Shell panel is open to leave them all open; select a body and choose
  Shell with no faces for a sealed internal void.
- **Open ends show.** Extrude, Push/Pull and Lathe refused for a sketch with no
  closed contour now say so and blink the free ends red. The Lathe window lists
  what blocks Apply and stays open if the build fails.
- **Window and crossing selection.** Drag left to right to select only what is
  fully inside the box; right to left selects anything it touches (the box turns
  green). In sketches and in 3D.
- **Offset from a selection.** Select segments first, then choose Offset, to
  offset just those instead of the whole connected contour.
- **-10 / -1 / -0.1 / +0.1 / +1 / +10 buttons** on the primitive popups (and
  -10 / -1 / -0.1 on Shell's thickness).
- Version numbers in the Linux and Windows download names, like macOS and
  Android already had.

### Changed

- While a sketch is open, the other visible sketches are drawn muted so the one
  you are editing stands out.
- Double-clicking a sketch in the Items panel opens it for editing (rename is in
  the right-click menu).
- Esc in a sketch with an idle tool switches to Select first; a second Esc
  finishes the sketch.
- In the Classic layout the active tool button is filled with the accent colour
  instead of a thin grey border.
- A new primitive frames everything visible.
- Length fields typed into as text (Extrude, Push/Pull, Fillet, Chamfer, Shell)
  no longer accept a digit the display unit does not show.
- Offset keeps the construction setting of what it copies (Construction on flips
  it); clicking one of several overlapping lines picks the construction one
  first and a second click cycles to the next.

### Fixed

- **A Lathe that vanished after editing its sketch.** If an edit made a step
  impossible (a profile dragged across the Lathe axis), the model switched the
  step and everything built on it off, and kept them off after the edit was
  undone. They are now retried the next time the sketch changes.
- **A hole resized in its sketch did not change the body**, and other holes
  disappeared after reopening the file (a cut through a curved body).
- Deleting a sketch point left its lines behind, pointing at nothing; it now
  takes them with it.
- Zooming far into a sketch could clip everything away and leave the view broken
  until Home was pressed.
- Ctrl+Z in a reopened sketch now undoes that sketch's earlier edits.
- A closed outline with something attached at one corner offsets as one closed
  outline.

## [1.7.7] - 2026-10-31

### Added

- **Grid rendering (experimental)** in Settings ▸ Rendering: three workarounds
  for a grid that shimmers or flickers with anti-aliasing on certain GPU drivers
  (seen on Intel Arc). Leave it on Default unless the grid looks wrong.
- **Scale grid with zoom** switch in the snap popup under the ViewCube. On, as
  before, the sketch grid uses a coarser or finer step to suit the zoom; off, the
  grid and snapping always use exactly the step you picked.
- **Step switch size** slider next to it (4 to 40 px, default 8): how wide a grid
  cell may get before the step changes while you zoom. Raise it for a coarser
  grid on a screen where the cells look too fine, lower it for a finer one.
- **Interface scale** slider (Settings ▸ Appearance, 75% to 250%) on desktop.
  Scales the whole interface together (text, buttons, spacing, panels) on top
  of the size picked for your display, for when everything is too small to read
  without switching to Touch mode. Takes effect on restart; use Reset panel
  layout afterwards if the panels look cramped.
- **Construction geometry (first pass).** A **Construction** button in the
  sketch tools. With lines, circles, arcs or splines selected it turns them into
  construction (or back); otherwise it makes what you draw next construction.
  Construction geometry draws dashed and teal, stays selectable and snappable,
  and has no effect on the shape: regions, extrudes, push/pull and SVG/DXF
  export come out exactly as if it were not there. Trim, mirror, copy and
  patterns keep the flag. This is an early version: feedback on what it needs
  next (infinite lines, horizontal/vertical/parallel helpers, tangents) is
  welcome.
- **Android: Full screen** switch (Settings ▸ Appearance). Off by default, which
  keeps the status bar visible; on hides it as well.

### Changed

- **Rectangle and Circle choose their origin from a menu.** Click the tool again
  while it is active to pick Corner or Center (Center or 2-Point for circles).
  This replaces the extra "Draw from" button that appeared under them.
- **Buttons that open a menu now say so.** A small corner wedge marks the tool
  rail's group buttons (Multiply, Transform, Repair, Import, Construct, Sketch
  on, Primitive) and Rectangle, Circle and Polygon, so the options are no longer
  hidden behind an unmarked button.
- **Frame rate follows your display.** The VSync option is gone; the frame rate
  is capped at the refresh rate of the monitor the window is on, so a 144 Hz
  screen is no longer held to 60.
- The "Working" window now draws over the last frame instead of blanking the
  viewport.
- **Construction Plane** stays open after you drag it with the gizmo, with Apply
  and Cancel; the move is recorded in history and kept through undo and reload.
  A typed tilt is now saved too.
- Editing a sketch on a very heavy model no longer rebuilds the body after every
  edit: once a rebuild is slow, the body updates once when you finish the sketch.
- Camera: leaving orthographic view no longer rolls or snaps.
- **Sketch grid steps pass through 0.5 and 5 as you zoom.** The grid used to
  jump a whole decade at a time (0.1, 1, 10), so zooming out from a 0.1 grid
  showed 1 with nothing between. It now steps 0.1, 0.5, 1, 5, 10. Inch and foot
  grids keep whole steps.

### Fixed

- Lathe / Cut: a body picked after opening the dialog is no longer ignored.
- Android: the status bar stays visible and the menu bar sits below it, instead
  of being covered on tablets that draw edge-to-edge (Android 15).
- Android/iOS: the "Working" window now sits over the last frame of the app
  instead of a grey screen, as on desktop.
- Select-tool measurement labels (Settings ▸ Sketch) now show in the modern
  and touch layouts right after the app starts, not only after switching layouts.
- Android: with Full screen on, the top bar no longer leaves a blank strip
  where the status bar was.

## [1.7.5] - 2026-10-25

Sketching and laser work: fill regions for engraving, rebindable keyboard
shortcuts, a Trim that cuts splines, and a round of fixes from tester reports.

### Added

- **Fill tool for laser engraving.** In sketch mode, click or tap a closed
  region to fill it, and again to clear it. Fills are cosmetic: they never
  affect Extrude, Push/Pull or any other modeling. SVG export writes each
  fill as a path and DXF export puts it on a FILL layer. Exporting a sketch
  with fills asks whether to make them grey, so laser software can give them
  a different operation than the outlines.
- **Rebindable keyboard shortcuts.** Settings ▸ Navigation lists 18
  shortcuts; click one and press the new combination. A combination already in
  use is taken from its old action. The menus, the Interactions panel and
  Help ▸ Keyboard Shortcuts show your bindings.
- **Custom polygon sides.** The Polygon tool has a "Custom..." entry for any
  side count from 3 to 128.
- **Camera glide into a sketch.** The view now eases into the sketch plane
  instead of jumping. Settings ▸ Navigation ▸ Animate camera moves turns it off.

### Changed

- **Trim cuts splines and polygon edges.** Before, one click removed the whole
  spline or polygon. Now a spline is cut at its crossings and only the stretch
  under the cursor goes, and a polygon edge is trimmed like a line. Splines
  also act as cutters when trimming lines, arcs and circles, and the hover
  preview shows exactly what a click will remove.
- Seam lines on round faces are no longer drawn.
- Chamfer and Fillet: a rejected size keeps your selection and the panel open
  instead of dropping you out, and the size stepper gains -0.1, -1 and -10
  buttons.
- The startup tab no longer carries a stray demo cube, so opening a project
  from the home screen doesn't leave an extra tab behind.

### Fixed

- **Push/Pull on a whole sketch** no longer cuts or raises the entire face
  behind it.
- **Deleting circles, arcs and splines** from a sketch works, and deleting
  from a sketch now updates bodies built from it, including Lathe. Undo and
  redo follow too.
- **Undo "stuck in a loop".** Undoing a sketch edit could jump forward through
  steps you had just undone.
- **Typed Extrude and Push/Pull distances** are now exact. Pressing Enter with
  grid snap on rounded a typed 0.2 to the grid and committed nothing.
- **Chamfer** with a setback exactly equal to the neighbouring face no longer
  fails as invalid geometry.
- **Scaling a body** could close the app on the next autosave. Uniform scale
  is now exact, and a save error is reported instead of crashing.
- **Edge selection** works when you click just outside a silhouette edge, and
  thin faces keep a usable edge target.
- **Selecting a circle by its rim** with drawing aids off no longer misses.
- Translation gaps filled across the sketch toolbars and menus.

## [1.7.4] - 2026-10-17

Materials and grids: give each body a real material with a mass and a finish,
and pattern sketches into grids.

### Added

- **Materials.** Each body can carry a material, picked from the colour swatch
  in Items or the Properties panel. The list covers common 3D printing
  plastics (PLA, PETG, ABS, ASA, TPU, nylon and more), metals, wood and a few
  others. Plastics keep the body's colour; metals and wood repaint it. The
  material is saved with the project.
- **Volume and mass in Properties.** For printing plastics there is also an
  estimated printed mass from the infill percentage and wall count, counted
  the way a slicer does.
- **Material finishes in the viewport.** Metals reflect a photographed studio
  and wood shows a grain under a satin finish. Settings ▸ Appearance ▸
  Materials turns the studio reflections off.
- **Grid sketch patterns.** Linear Pattern can now copy left, right, up and/or
  down, each with its own count and spacing. Two or more directions make a
  grid, and all four centre it on the original. Directions follow the screen,
  whichever way the sketch faces.

### Changed

- The appearance editor opens in place of the Items list instead of a popup,
  so the viewport stays usable while it is open.

### Fixed

- **Tiled sketch patterns close into regions.** A copy whose corner lands on
  a neighbour's now shares that point, so every cell of a tiled pattern can
  be picked for Push/Pull or Extrude. Before, a tiled mesh formed no regions
  at all.

## [1.7.3] - 2026-10-10

A smoothness release: fewer freezes, a friendlier touch interface, and a new
windowing layer underneath on every platform.

### Added

- **Drag and drop (desktop).** Drop a project file on the window to open it in
  its own tab. STEP, IGES, BREP, SVG and DXF files import into the current
  project, STL opens its options dialog, and PNG / JPG / BMP images become
  reference images. In sketch mode only SVG is accepted.
- **Deleting a sketch can be undone.**
- **Redo button** next to Undo in the touch layout.

### Changed

- **New windowing layer.** Materializr now runs on SDL3 on every platform. You
  shouldn't notice anything except that window resizing is smoother and iOS 27
  devices launch the app again.
- **Number pad on every numeric field in touch mode.** Extrude, Push/Pull,
  Fillet, Chamfer, Shell, patterns, threads, planes, Revolve, Scale and more
  now use the in-app pad instead of the full keyboard, and a typed leading
  zero no longer applies a live zero-distance operation. The pad gained an AC
  key, and floating dialogs keep themselves on screen so the pad is reachable.
- **Open shows progress.** Opening a project from File or Open Recent now has
  a progress bar and no longer locks up the window while the history rebuilds.
- **Cleaner menus and history on touch.** Desktop shortcut hints (Ctrl+S,
  Alt+F4) no longer appear on touch devices, and long History rows end in an
  ellipsis with the full text in the tooltip.
- A new rectangle's History step now reads "Rectangle 25.00 x 22.00 mm"
  instead of naming its first automatic constraint.

### Fixed

- **Push/Pull on complex sketches no longer freezes.** The first preview runs
  in the background, so a sketch along a curved face no longer stalls the app
  for tens of seconds. A very large cut (a multi-body model with hundreds of
  small regions) dropped from over five minutes to about a second, and now
  produces the correct result.
- **The first click in a sketch no longer freezes the app.** Region
  detection is done off the main thread.
- **Extrude with a near-zero distance** is refused instead of building a
  degenerate solid that took about 40 seconds to display.
- **Slow Extrude drags** no longer stall.
- **STL export** no longer produces cracked meshes where bodies touch or on
  extruded splines.
- **Sketch Offset** no longer leaves tiny slivers at near-tangent junctions.
- **Picking** ignores edges hidden behind a nearer face.
- **Window resize on Wayland** keeps redrawing while you drag, instead of
  freezing until you let go.
- **Android** idles at about 10% CPU instead of 83%.
- The Fillet / Chamfer panel showed a literal "Radius (%s)"; it now shows
  the unit.
- Closing a tab with unsaved changes no longer asks about "opening another
  project".
- Windows: fixed a build break caused by a stray system header.

## [1.7.2] - 2026-10-03

### Added

- **Move type-in panel.** The Translate gizmo now has a panel for typing an
  exact X / Y / Z offset in your display unit. Typed values bypass grid
  snapping, and the move goes through the same history path as a drag.
- **Exact rotation for anything.** The Rotate type-in panel now appears
  whenever the Rotate gizmo is active, so a single body, a sketch, or a
  sketch plus a body can be rotated by an exact angle (it used to need two or
  more bodies). Fields persist until you leave the tool, Apply rotates by the
  change, and a new Undo button reverts the panel's last Apply.
- **Measurements on selection.** A new Settings -> Sketch option, "Show
  measurements with Select tool" (off by default), labels selected lines with
  their length, circles with diameter and radius, and arcs with radius, sweep
  and arc length, plus a total when several lengths are selected.

### Changed

- **History and Lay Flat show Z-up axes.** Transform steps now report their
  axes the way the ViewCube does, so a move toward the ground reads as Z, not
  Y. The Lay Flat target planes are renamed to match (Ground XY, XZ, YZ).
- **Translations.** The interface catalogue grew from 1192 to 1436 strings in
  all five languages, covering toasts, Mates, the AI Assistant, Patch and Sew
  dialogs, Sketch Offset and more.

### Fixed

- **Long traced outlines no longer freeze the app.** A single spline with
  hundreds of control points could stall Extrude for minutes, freeze the app
  on the click that starts an orbit, and hang project load at high mesh
  quality. Curve fitting is thinned, region building on click is skipped for
  such sketches, and heavy bodies mesh in the background.
- **A committed sketch is recovered after a crash.** Sketch-only projects are
  now snapshotted, and finishing a sketch snapshots before the draft is
  discarded.
- **Faster meshing of swept and trimmed walls.** Extruded outlines and walls
  trimmed by a boolean are meshed exactly instead of falling back to a slow
  general mesher: STL export of a lettering-heavy part dropped from 82 s to
  0.1 s, and reopening it from 8 s to well under a second.
- **A good union is no longer rejected.** On bodies with large B-spline
  faces, OCCT's volume estimate could be wrong enough that a valid union was
  refused with "an operand was lost". The check now falls back to a bounding
  box test when the estimates disagree, and the failure is reported in 2 s
  instead of 8.
- **Error toasts stay on screen.** A toast raised right after a long
  operation used to expire before it was drawn.
- **Sketch inference follows edges again.** Edge-following now works past the
  first point of a chain, and parallel/perpendicular guides no longer hold the
  cursor over a whole grid square. Snap and inference ranges follow the
  visible, zoom-scaled grid (#127).
- **The Move/Rotate gizmo appears when you pick a sketch before a body.**
- **ViewCube phantom click.** On a view looking along a plane edge-on (such as
  a sketch's Front view), any click in the viewport counted as a click on the
  Right face, snapping the camera.
- **Duplicate Lathe button.** A second Lathe button appeared under Transform
  and raised an ImGui conflicting-ID error.
- **Swapped Y/Z colours** in the Rotate, Scale and Sketch Move panels now
  match the gizmo (X red, Y blue, Z green).
- **Extrude cut shows progress** on bodies with 40 or more faces, with a
  cancel button, like Push/Pull.

## [1.7.0] - 2026-09-19

### Added

- **Assembly Mates.** Position one body against another and keep the
  relationship: pick the reference body first, then the one that should
  move, and hit Mate. Two round faces infer Concentric, two flat faces infer
  Planar, anything else falls back to Fasten - always overridable
  afterwards. Moving the reference (by any op, or by another mate) carries
  everything mated to it along; the first body you reference becomes the
  assembly's grounded root. Mates persist through save/reload and survive
  undo/redo of the ops that move a mated body.
- **AI Assistant.** A chat panel (desktop only) that turns a plain-language
  request - "make a 20mm cube with a 5mm hole through the center" - into
  real, undoable modeling operations. Point it at Anthropic's API, OpenAI's,
  or any OpenAI-compatible endpoint (Ollama, LM Studio, OpenRouter) with your
  own key; a Test Connection button in Settings -> AI Assistant confirms your
  setup before you ever open the chat. The assistant works in a loop: it can
  list the bodies already in your project, read your current selection, add
  and transform primitives, run booleans, push/pull faces, extrude sketched
  shapes and polygons, loft between profiles, fillet or chamfer one edge or
  all of them on a body or face, shell a body, mirror/duplicate/pattern/delete
  bodies, and take its own screenshot of the viewport to check its progress
  against a translucent reference mesh you supply - correcting its own
  mistakes within a bounded number of steps per prompt. Every action it takes
  is a normal operation in your History, so Ctrl+Z undoes it exactly like
  anything you did by hand. Reasoning and replies stream in live for
  OpenAI-compatible providers instead of sitting behind a static "Thinking..."
  label, and a Cancel button stops a request that's taking too long (common
  with a local model on modest hardware). API keys live in your local
  settings file only - never in an exported settings backup, and never sent
  anywhere but the provider you chose.
- **Display units.** Settings gains a display unit (millimetres, centimetres,
  metres, inches, or feet) that every length field, dimension, caption, and
  the sketch grid itself now reads and writes in - type "2 in" for a hole
  size without doing the mm conversion in your head, or read a part's
  bounding box in feet on a large assembly. The model, the .mzr file, and the
  scripting API stay millimetres underneath; only what you see and type
  changes. Angles, percentages, and pixel counts are unaffected.
- **Unofficial FreeBSD build support**, alongside Linux, Windows and macOS.

### Changed

- **The sketch grid now scales with zoom.** The grid step you set is a base
  value; the step actually drawn and snapped to is that base scaled by whole
  decades so a grid cell stays a sensible size on screen (matching how Fusion
  360 and Onshape behave) - zoom out far enough from a 1 mm base and you're
  snapping at 10 mm, then 100 mm, instead of an invisible sub-pixel lattice.
  The number you typed and saved is unchanged; only what it expands to at the
  current zoom is new.
- **A new sketch's opening view no longer floats a shape metres above the
  origin.** Framing a fixed number of display units around an empty sketch
  made sense in millimetres (40 mm) but not in larger units (40 ft opened a
  twelve-metre view); the opening view is now bounded at the equivalent of
  300 mm regardless of your display unit.

### Fixed

- **Move Face no longer freezes on a many-hole face.** Translating, tilting,
  twisting, or scaling a face with many holes in it (a perforated plate, a
  vented panel) ran the whole body rebuild on the main thread once per
  mouse-release, stepper click, or keystroke - up to 15 seconds on a
  400-hole face (measured; the cost grows faster than linear with hole
  count, since each hole gets its own loft and boolean cut against a
  progressively more complex body). The rebuild now runs on a worker thread
  the same way Push/Pull's and Shell's already do; the body updates a beat
  after you release instead of freezing the window. Dragging the face
  itself was already cheap (only a ghost silhouette moves mid-drag) and is
  unaffected.

- **Push/Pull stays responsive while dragging on a heavy body.** The live
  preview ran the real boolean on the main thread on every drag frame; on a
  plate with 300 holes that was 1.3 s per frame, so the drag froze. Once one
  preview frame of a gesture takes 30 ms or more, the rest of the gesture
  draws the tinted tool volume at the arrow immediately and computes the
  preview on a worker thread from copies of the bodies, landing each result
  when it is ready and asking again if the arrow moved meanwhile. The body
  therefore trails the arrow at the worker's pace instead of stalling the
  app. Committing such a gesture still runs the operation once at the final
  distance, on the main thread, as the dense-body ghost path always did.
  Small bodies preview exactly as before. The ghost tool volume is now built
  from the profile's own triangulation instead of being meshed each frame
  (32 ms per frame on a 300-hole profile, now 1 ms), so a drag on such a body
  costs the frame a few milliseconds. Committing no longer recomputes what the
  drag already measured: if the last preview frame matches what commit is
  about to do, the worker's own result is adopted instead of running the
  operation a second time (Shell and Scale Face commits that took 2.9 s and
  0.6 s on a 300-hole plate now land in well under a millisecond). And a
  commit whose own preview measured itself as slow no longer freezes the
  frame it lands on: the commit is deferred to the next frame the same way a
  heavy Project Sketch commit already was, so a 565 ms Push/Pull commit no
  longer stalls the UI. Both Push/Pull and Shell's commits can also be
  cancelled mid-boolean now, the same way a long re-cut always could.
- **Booleans ran twice.** Cut, Fuse and Common's two-shape constructor already
  performs the operation; a trailing `Build()` on the same object ran it a
  second time and silently discarded any setter called in between (fuzzy
  tolerance, non-destructive mode). Every one of the 31 call sites across the
  modeling operations now builds once. A representative cut went from 946.7 ms
  plus a discarded 930.3 ms rebuild to 949.5 ms - about half the wall time on
  every boolean-based operation in the app.
- **A malformed or truncated STL import used to report success.** The reader
  stops at the first facet it cannot parse without failing the read, so a
  file a writer terminated early, or one whose blank lines between facets this
  reader rejects, came back as a handful of triangles sewn into an invisible
  sliver with no explanation (one real case: a 26,988-facet model imported as
  one triangle). Import now cross-checks what the file itself declares -
  the triangle count in a binary header, or a straight count of `facet`
  tokens in an ASCII file - against what was actually read, and refuses the
  import with a specific reason (a truncated file, or the blank-line
  incompatibility with a suggested fix) when the shortfall is too large to be
  the reader's normal, harmless discarding of zero-area triangles.
- **The touch Items tree re-tessellated the whole project on every tap.**
  Selecting, renaming or toggling visibility from the touch layout's Items
  panel raised the full-rebuild flag like the desktop panels always have, so
  a 145-body project repainted every body's mesh for one row's change
  (270.9 ms). It now marks only the bodies the tap actually changed, the same
  per-body marking every other interactive edit already uses (5.5 ms).
- **Opening a project was slow, mostly for reasons that had nothing to do
  with the geometry.** Two separate fixes, measured together on a 145-body
  project: the load loop drew a full progress frame per body under vsync, so
  a 1.9 ms body cost a 17 ms display refresh - 2453 ms of the load was
  waiting on the screen, not doing anything. That frame is now drawn on a
  throttle (at most every 200 ms, or four times the last frame's own cost)
  instead of every body, which took the same load to 385 ms. The remaining
  tessellation is now split across a worker per core instead of run one body
  at a time - independent bodies are checked for shared geometry before they
  are pooled, falling back to the old per-body loop for the (rare) case they
  do - taking the same load to 229 ms, a 91% reduction from where it started.
  The pool runs on macOS and Linux; Windows and mobile builds keep the
  original sequential loop.
- **Editing a sketch, undoing, or running a menu operation no longer
  re-tessellates every body.** Roughly fifty call sites raised the
  full-rebuild flag after an edit: the viewport then retired and re-adopted
  every visible body, dropped the hover-pick cache and re-sliced the Section
  View, once per dimension keystroke, per Ctrl+Z and per menu action. Each of
  those now marks only the bodies whose shape or visibility actually changed,
  which for a pure sketch edit is none (the bodies a sketch drives are
  re-derived by the cascade, which already marked exactly those). Project
  load, mesh-quality changes, imports, session switches and the panels whose
  own render call performs the edit (the History, Items and Properties panels)
  still rebuild everything, which is what they mean to do. A commit deferred between
  frames (Project Sketch) also marks per body now instead of flagging a full
  rebuild when it lands.
- **Shell, Draft, Scale Face, and Fillet and Chamfer when creating one, stay
  responsive while dragging on a heavy body** (re-editing an existing fillet
  or chamfer is unchanged). These previews execute the operation on the
  body on every slider change, on the main thread; on a plate with 300 holes
  a shell frame took 3 s, a scale-face frame 0.9 s and a fillet frame 0.2 s,
  so the drag froze. As with Push/Pull, once one preview frame of a gesture
  takes 30 ms or more the rest of the gesture runs the operation on a worker
  thread against a private copy of the body, landing each result when it is
  ready and asking again if the slider moved meanwhile; the body trails the
  slider instead of stalling the app (the frame pays about 4 ms to copy the
  body). Confirming still runs the operation once on the main thread. Small
  bodies preview exactly as before.
- **Interactive previews no longer re-tessellate every body on a many-body
  project.** Pattern, loft, boundary fill, patch, extrude, revolve and the
  other live previews raised the full-rebuild flag on every frame, so the
  viewport walked every visible body, dropped the hover-pick cache and
  re-sliced the whole Section View once per drag frame. Each edit now marks
  only the bodies whose shape or visibility actually changed.
- **Selecting a face the mesher cannot triangulate no longer re-runs the mesher
  on every frame.** The selection tint meshes a face on demand when it has no
  triangulation, and a face that cannot be meshed failed that attempt again on
  every frame it stayed selected. The failure is now remembered and the face
  draws no tint.
- **A body with a face the mesher cannot triangulate is no longer re-meshed on
  every rebuild.** Some faces (a self-intersecting wire, some fused tangent
  surfaces) never get a triangulation. The renderer used to take that as a sign
  the whole body was unmeshed and ran the mesher over it again on every
  rebuild, so any operation on such a model stalled by the body's full mesh
  time. It now remembers which faces came out bare and re-meshes only when the
  quality changes or the geometry does.
- **Editing a heavy body no longer freezes the viewport while it re-meshes.**
  After every operation the changed body was re-meshed on the main thread
  before the next frame could draw; on a body that takes long to mesh the app
  stalled for that time. A body whose last mesh took 20 ms or more is now
  meshed on a worker thread from a private copy while its previous mesh and
  edges stay on screen, and the new mesh lands when it is ready; on a plate
  with 300 holes the frame now pays about 3 ms to copy the body instead of
  about 50 ms to mesh it. Quicker bodies, the first mesh of a new body, and
  project load are unchanged. While
  the new mesh is pending the body cannot be picked, its Section View cap and
  outline are missing, and when it is dragged it follows the cursor at the
  pace the worker meshes it.
- **Section View no longer runs any OCCT boolean.** The filled cross-section
  came from a half-space boolean on each body, re-meshed (735 ms on a
  1683-face plate and 210 ms on a fused part per plane change, and far longer
  on swept surfaces), and the outline from a section boolean. Both are now
  sliced from the mesh the viewport already draws, in 0.2 to 5 ms on the same
  parts (a cut through all 400 holes of a plate at once, the worst case, takes
  210 ms instead of 690), so outline and cap sit exactly on the clipped body
  and the overlay follows the plane as it moves instead of appearing after it
  stops. At Low quality a curved section reads as the mesh's polygon where it
  used to be a smooth curve. A face the mesher could not triangulate still
  gets its neighbours' outline but no cap.
- **Meshing a body with many holes no longer takes a second.** OCCT's default
  triangulator slows down sharply on a face with many curved inner wires, which
  is what hole patterns and SVG outlines produce: a 400-hole plate took 1.1 s to
  mesh after every edit and on every project load. Every mesh call now uses
  OCCT's Delabella kernel (84 ms for the same plate, never slower elsewhere,
  same triangle counts), and the mesher no longer runs a second, redundant pass
  over each body (25 ms more on that plate).
- **Hovering a body no longer burns a CPU core.** Every rendered frame with the
  cursor over a body re-ran the OCCT mesher on it "to make sure it was
  tessellated". The mesher rebuilds its whole data model on each call even when
  it changes nothing: 9 ms on a 54-face part and 66 ms on a 1683-face part, per
  frame, so a detailed part dragged the frame rate down just by being pointed
  at. The picker now reuses the mesh the viewport already built and keeps
  each body's bounding box and edge polylines between frames instead of
  recomputing them per hover (hover picks measure 0.14 ms and 0.33 ms on the
  same parts, and a pick that misses everything costs nothing measurable),
  and the hit point is snapped onto the exact surface so Measure is
  unaffected by mesh quality. At Low
  quality the old path also re-meshed every body finer than the viewport asked
  for on the first hover after each edit; that is gone too. An idle cursor no
  longer picks at all: a frame whose cursor, camera and visible bodies, planes
  and axes are unchanged answers from the previous pick.
- **The viewport re-meshed every body after every operation.** The check meant
  to skip bodies that were already tessellated at the current quality compared
  the requested deflection against the value OCCT stores on the mesh, which is
  the *achieved* deflection (0 on a plane), so it never matched. Bodies the
  last operation did not touch now keep their mesh and their edge lines (both
  renderers hand back the GPU buffers they built last time instead of
  re-tessellating, re-discretizing and re-uploading), and a thread cut on a
  worker thread is no longer meshed a second time on the main thread. glTF
  export now meshes a copy of each body, so an export can no longer leave the
  viewport holding an export-quality mesh.
- **Exported STL could fold in on itself near a fillet or fine thread.** The
  pinhole-repair pass that welds nearby mesh vertices used a pure
  spatial-distance check with no verification that a merge corresponded to an
  actual shared edge in the underlying model - on one part it welded vertices
  from unrelated, merely-nearby surface patches into a mesh that visibly
  overlapped itself (2012 non-manifold edges introduced by the weld pass
  alone, confirmed by direct measurement). Welds are now checked against the
  model's real edges and any that don't correspond to one are undone; a small
  hole's closing fan is also now cut by proper ear-clipping instead of
  blindly fanning from one vertex, which had the same fold risk on a
  non-convex loop.
- **Sew and Split could silently discard whole bodies.** Sew collapsed to a
  single shell whenever nothing had visibly failed to join, even when that
  meant several genuinely separate closed solids (two boxes that never
  touched); Split kept only the first two pieces of a cut that actually
  produced three or more. Both operations now refuse cleanly with an
  explanation instead of quietly returning fewer bodies than you started
  with.
- **Trim and Select+Delete on a sketch polygon corrupted the sketch.**
  Clicking Trim on a polygon's edge partial-trimmed the underlying line
  instead of deleting the whole polygon (the intended behavior), and
  Select+Delete on a polygon's edge, vertex, or center point left the
  polygon's internal bookkeeping pointing at a piece that no longer existed -
  both left a rendered gap that persisted through save/reload and
  undo/redo. Both tools now cascade to the whole polygon, the same way they
  already do everywhere else a polygon is involved.
- **A click that looked dead-on a spline could silently miss it.** The
  tolerance for detecting a click on an existing curve (needed to split and
  weld it into a shared vertex, e.g. to close a loop) didn't scale with zoom
  like every other snap radius, so on a normally-sized part viewed whole it
  shrank to sub-pixel and the click registered nothing. It now has its own
  screen-pixel floor. Separately, hovering or selecting a sketch region
  before double-clicking into it to edit could leave that region highlight
  re-running a full boolean fuse on every single frame for the rest of the
  session, reading as the app hanging on messy geometry - both highlights are
  now skipped for the sketch actually being edited.
- **The crash-recovery autosave could take multiple seconds on a project with
  a lot of history.** It re-serialized and re-compressed the entire undo
  history on every write, so cost scaled with total historical churn rather
  than current complexity. It now only needs to restore current geometry on a
  crash, so it skips the undo history entirely; a normal Ctrl+S save is
  unaffected and keeps the full history as always.
- **"Autosave" was a periodic full-fidelity save on the main thread**,
  blocking the UI for seconds at a time on a project with a lot of
  accumulated history, every time the interval elapsed. It's now a save that
  happens once, right before the project actually closes - including when
  quitting the app via the window's close button or Ctrl+Q, which previously
  fell back to a save prompt instead of honoring the setting.
- **A crash-recovery snapshot from an unrelated, separately-crashed window
  could overwrite an open tab.** Restoring an orphaned recovery file always
  landed it in whichever tab was currently active, which is only safe right
  after a fresh launch. It now checks whether that tab already holds a real
  project and opens the orphan in a new tab instead of silently replacing
  your work.
- **A spline endpoint placed visibly on a curve could save measurably off
  it, with grid snap on.** The grid-snap walk that lands a point on the
  lattice assumed a straight-line direction; against a curve it used only a
  rough local approximation of the tangent, dragging the saved point off the
  actual curve by an amount that grew with local curvature. On-curve contact
  points now skip that walk and use the exact curve projection.
- **Importing a STEP or IGES file could freeze the window for 5-12+ seconds
  on a many-body assembly.** The import ran on the main thread and the
  resulting mesh rebuild tessellated every body serially with no deferral.
  Both the menu import and the Ctrl+I shortcut now run through the same
  deferred, worker-pooled path project load already uses.
- **Steady-state viewport framerate dropped to about 8fps once a project held
  400+ bodies, even fully idle.** A grid-tier check re-walked every visible
  body's exact bounding box on a fixed timer regardless of whether anything
  had changed. It now only recomputes when a body is actually added,
  removed, or edited; idle framerate on a 423-body project rises from ~8fps
  to a steady 12fps.
- **Push/Pull could implicitly target an imported STL mesh body it should
  have refused.** Push/Pull's own selection is already blocked from picking a
  mesh body, but two other paths - re-hosting a sketch onto its source body
  after a reload, and the sweep that finds a body to cut through - still
  handed a mesh body to the same boolean, which can produce a non-manifold
  result. Both paths now exclude mesh bodies the same way extrude's own
  cut-candidate search already does.
- **A Fillet or Chamfer could enter a blend that couldn't be cancelled.** The
  OCCT call that builds the blend can't be interrupted once started, so a
  radius that turns out to be infeasible on the given geometry could hang the
  app until it finished on its own. The radius is now probed under a
  configurable time limit first, and the whole retry ladder is bounded.
- **Dimension labels can now be dragged** to a new position, and a plain
  click no longer pins an auto-placed label in place.
- **A sketch line drawn to close a loop right on top of its start point could
  fail to close after switching the display unit.** The coincidence check
  that welds a closing line's endpoint used a radius scaled from the old
  millimetre-valued grid step; it's now a screen-space check like every other
  click-aim tolerance in the tool, so closing a loop behaves the same
  regardless of your display unit.

## [1.6.3] - 2026-08-28

### Added

- **The interface speaks five new languages.** Spanish, Portuguese (Brazilian),
  French, German and Italian, chosen on first run - the Getting Started tour
  now opens with a language page, each language listed in its own name - or
  any time in Settings → Appearance. Switching is instant, no restart. Menus,
  tools, tooltips, panels, dialogs and the settings descriptions are covered;
  the translations are machine-drafted against a CAD glossary and native-
  speaker review is welcome. ViewCube labels deliberately stay as they are.
- **Arcs take typed dimensions.** Like circles and rectangles already did:
  type the chord after the first click, then one number for the bow - a swept
  angle (180 = semicircle) or a radius, chosen with a Degrees/Radius toggle in
  the input dialog. The radius floor (half the chord) is shown and enforced,
  and which way the arc bows still follows the cursor.
- **Drawing guides in every sketch tool.** The angle snap, tangent,
  perpendicular/parallel and alignment guides only worked while drawing lines.
  Arcs, circles (two-point), polygons and splines now get the same assistance,
  measured from the point actually being placed - and splines chain
  perpendicular/parallel off their last control leg like line chains do.
- **Tangent guides from the curve itself.** Starting a line ON a circle and
  drawing off tangentially, or continuing tangent from an arc's endpoint, now
  fires the tangent guide (it previously only worked from a point standing
  clear of the curve). Splines can be tangent references too, arcs honour
  their real span, and with several curves in range the guide names the one
  actually aimed at.

### Fixed

- **Windows starts again.** 1.6.1 and 1.6.2 crashed on launch before showing a
  window (#82) - a logging setup call that Windows' C runtime rejects outright.
  The packaging pipeline now smoke-launches the packaged exe so this class of
  crash cannot ship again. Thanks to the reporter for pinning down 1.6.0 as
  the last working release.
- **The sketch grid on round faces lines up with the world.** Sketching on the
  top of a tube or flange could come out with the grid rotated to a keyway
  flat or slot side - a couple of short straight edges outvoted a boundary
  that is circles by any sane reading. Round faces now align to the world
  axes; genuinely edge-dominated faces still align to their edges.
- **Sweep angle and radius stay honest in the arc dialog** - a typed sweep is
  exact and is not pulled onto the 15° snap the way a dragged apex is.

### Changed

- Loft grew tip-split sampling, face sections and body bridging; extrude and
  booleans are time-boxed so a pathological case cancels instead of hanging;
  STL export welds and repairs the mesh so slicers stop rejecting prints;
  Merge Faces gained a linear tolerance and clearer refusal messages; Lay
  Flat on Plane works from a right-clicked planar face and for sketches; and
  a union that comes back smaller than its largest input is rejected as the
  data-loss it is.

## [1.6.2] - 2026-08-22

### Changed

- **The Linux interface scale is detected, not configured.** The manual
  Low/High setting and its first-run prompt are gone: the scale is measured
  from the display, so the app comes up the right size on a HiDPI laptop with
  nothing to set. The mouse cursor and the initial window size follow the same
  scale, so the pointer is no longer a speck and the toolbars are no longer
  jammed against the viewport. `--ui-scale` still overrides it.
- **Interface elements scale with it.** Buttons across the dialogs sized
  themselves in fixed pixels while their text grew with the scale, so labels
  ran past their own edges at 2x. The ViewCube, its rotation arrows, the Home
  button, the axis triad and the snap widget had the opposite problem - they
  stayed at 1x while everything around them grew. All of them now follow the
  interface scale. Touch mode is deliberately unchanged.
- **Materializr lets the screen sleep.** It was holding the display awake for
  as long as it was open, which on a laptop meant a flat battery rather than a
  suspended machine. It now idles out like any other application.

### Fixed

- **Union and Intersect could silently do nothing.** On some geometry the
  cosmetic pass that merges seam faces after a boolean would corrupt the
  result - changing the part's volume and leaving it invalid - and the
  operation then discarded a perfectly good result and reported nothing at
  all, so the button looked dead. That merge is now rejected whenever it
  changes the part, and a boolean that genuinely fails says so instead of
  failing in silence. The same protection covers Push/Pull, Extrude, Scale
  Face, Move Hole, Resize and Merge Faces, where the same pass could reshape a
  body while telling you nothing had happened.
- **Sketch dimensions hold the side they were placed on.** A point-to-line
  dimension records which side of the line it was on and now enforces it, so
  the sketch no longer mirrors itself and snap back across the line on a later
  unrelated edit. Arcs no longer lose their radius or oscillate between
  solves, and an arc's degrees of freedom are counted correctly, so a
  fully-pinned arc no longer reads as over-constrained.
- **Shift+drag pans in sketch mode** with trackpad navigation enabled, instead
  of panning and drawing a sketch element at the same time.
- **Reference images draw in front of the model** rather than underneath every
  body, so a photo being traced stays visible.
- **The Android build compiles again.** A display-scaling change did not build
  for Android, which would have left the release with no F-Droid build and no
  APKs.

## [1.6.1] - 2026-08-16

### Added

- **Move a hole.** Select a hole's rim edge and drag: one rim tilts the bore,
  one straight side reshapes it, both rims slide the whole hole across the face
  it pierces. Clicking the bore wall itself also offers Move, for the
  slide-the-whole-hole case. The selection picks the verb, and the drag
  previews the verb it will commit.
- **Push / Pull and Extrude are both offered for a sketch**, whichever it is
  attached to. A sketch drawn on a face used to offer only Push - exactly when
  "make this a separate body instead of fusing it" is what you want.
  Attachment now picks the ORDER of the two, not which one exists.
- **Lathe on a selected sketch in the classic layout.** It had always been
  there in the modern and im-touch rails.
- **Merge Faces**, for the seam lines that run across an otherwise flat face on
  an imported STEP part - which also confuse Unfold and sketch-on-face, because
  what looks like one panel is several faces. Two ways in, and they try
  different amounts. Select a **body** and it merges only what is exactly
  coplanar, which is safe to point at a whole part but leaves the near-miss
  seams alone. Select **two or more faces** and it merges just those, and
  because you have said which faces are one it can accept planes that are a
  fraction of a degree apart. Either way the result is checked for validity and
  for volume before it is kept, so a merge that would reshape the part is
  refused rather than applied. New parts should not need it: the modelling ops
  no longer leave these seams behind in the first place.

### Changed

- **One face-scale tool, not two.** With a face selected, Scale and Scale Face
  were the same operation - measurably so: a 20mm box top scaled to 50% came
  back as the identical frustum either way, because Scale was Scale Face with
  the blend length pinned to the full depth, which is already its default. Scale
  is gone from the face tools; if you press it (or R) with a face selected you
  get Scale Face. Shortening the blend length, so the taper stays near the face
  instead of running from the base, is the thing that was only ever reachable
  through one of the two buttons.
- **Split is one tool with a ghost plane, not three blind buttons.** Split X,
  Split Y and Split Z each cut through the body's bounding-box centre and gave
  no way to see where the cut would land or to move it. There is now a single
  **Split**: pick the axis, slide the cut off centre, and a translucent plane in
  the viewport shows exactly where it goes before you commit. The offset is
  clamped inside the body, since a plane that misses produces a history step
  that did nothing. The underlying op always accepted an arbitrary plane - only
  the buttons ever assumed the middle.
- **Two rail groups: Transform and Multiply.** Move, Rotate and Scale are now
  one **Transform** flyout, and Duplicate, Mirror, the patterns and the splits
  are one **Multiply** flyout - everything that changes how many bodies you end
  up with. "Transform" previously labelled the copy-and-mirror group, which is
  why the actual transforms had nowhere to live. Modern and im-touch rails only;
  the classic palette already headed that trio "Transform" and is unchanged.
- **Taper is now called Draft.** It reads as a weaker Rotate under the old
  name, and for one flat face that is nearly true. It is the moulding-draft
  operation: several faces at one angle about a fixed neutral plane, and it
  works on curved walls, where Rotate isn't offered at all - a cylinder drafts
  into a cone. The tooltips now say so. Saved projects are unaffected.
- **Previews no longer appear in the History panel.** Pattern, Loft, Boundary
  Fill and the two construction popups used to add a real, undoable step the
  moment their panel opened, and take it away again on each change - so Ctrl+Z
  reached into the middle of a gesture and the panel listed a step you hadn't
  committed to. History now stays put until Apply.
- **Scale Face is one control that grows and shrinks**, instead of asking you
  to pick a mode first, and it no longer offers a range the chosen mode can't
  deliver.
- **Imported meshes are reference bodies.** Sketch on them and snap to them,
  but modelling ops decline them with an explanation rather than producing
  broken geometry.
- Saving no longer pays for compression that bought almost nothing - large
  projects write faster.

- **Subtract can cut every body it passes through.** A checkbox on the Subtract
  panel ("All bodies" on touch). Off, it cuts one body - the one the sketch sits
  on when it has a host. On, a profile driven through a stack cuts each body it
  reaches, one undoable step per body. Off by default: a sketch drawn on a face
  means that face's body, and carving a neighbour it merely overlaps would be a
  surprise.

### Fixed

- **The sketch inference level is reachable on touch.** It was in the tool
  catalogue all along, but only inside the "More" flyout at the bottom of a dock
  that scrolls once the sketch tools outgrow the screen - so on a tablet it sat
  below the fold and read as missing. It now has a permanent Inference button in
  the top bar during a sketch, beside snap, the way the other two layouts have
  always had one. Tap to cycle Full → Reduced → Off → Max.
- **Tool banners are no longer hidden behind the touch layout's chrome.** The
  "EXTRUDE - drag in viewport…" line sat at a fixed offset inside the viewport,
  which in the touch layout is underneath the floating logo, menu and project
  chips: the visible half read "EXT… Escape to cancel", and the half that
  vanished was the one naming the gesture. Banners and transient messages now
  start below whatever chrome the layout floats over the viewport.
- **Subtract from a sketch is no longer a button that does nothing.** It cuts
  what the profile actually runs into, instead of insisting the sketch still be
  linked to the body it was drawn on. A sketch on a construction plane, on an
  origin plane, or one that had been moved off its face used to print a line to
  the terminal and stop - the button was there, and pressing it did nothing at
  all. It now works like Extrude followed by a Subtract: sweep the profile, then
  cut it out of the body it reaches. A sketch that still sits on a face keeps
  cutting that face's body. The other silent failure is gone too: a cut whose
  sweep stops short of the body used to land on the History panel as a step that
  changed nothing, and it now says the profile doesn't reach anything and leaves
  the distance open so you can push it further or reverse it. And for a sketch
  with no host body the arrow starts out aimed at the nearest body rather than
  at whichever way the plane happens to face.
- **A point placed on a circle or arc stays there.** Landing on a rim already
  worked, but nothing remembered it, so the first drag threw the relationship
  away - and with snap-to-grid on, dragging a line rounded BOTH its ends to the
  nearest grid point, which pulled them off their circles, rotated the line and
  shortened it, on a drag of essentially no distance. Now the point remembers
  its rim: move the line and the end slides around the circle; pull it clear and
  the attachment simply lets go. Sticky, not locked - there is nothing to
  delete, and no dialog. It survives save and reload, and shows the same "On
  Circle" marker that On Line has always shown.
- **The constraint badge no longer reads Over-constrained on a legitimately
  dimensioned circle.** The sketch's degree-of-freedom tally counted only point
  coordinates, but a circle's radius lives on the entity itself and the solver
  drives it directly. Every circle therefore came out one degree short: a circle
  with a locked centre and a driven radius - three equations against three
  freedoms, exactly determined - showed Over-constrained, and a sketch carrying
  a circle could show "fully constrained" while it was still free to move.
  Nothing in the app gates on solver state, so this was a misleading readout
  rather than blocked editing. The counter predates the Dimension tool; the new
  circle dimensions are simply the first thing to lean on it. It remains a plain
  equation count with no redundancy detection, so a zero still does not prove a
  sketch is fully constrained.
- **A rim-to-rim gap smaller than the circles can reach no longer thrashes the
  sketch.** The gap bottoms out at minus the sum of the two radii - concentric.
  A value below that implies a negative centre distance, which nothing can
  satisfy, and the solver drove the centres through each other and back for its
  whole iteration budget, leaving the pair wherever the last pass dropped them.
  It now settles at the closest arrangement it can actually reach and leaves the
  constraint marked unsatisfied, instead of shaking the geometry.
- **A dimension driven through zero no longer mirrors the sketch.** A distance
  reads the same on either side, so nothing recorded which side you put it on:
  drive a point-to-line distance down to zero and back out and the point came
  back on the far side of the line, and a vertical pair of points driven to zero
  and back out separated along the horizontal instead - the number was right and
  the shape had quietly turned ninety degrees. Each of these dimensions now
  remembers the arrangement it was placed in, as a side relative to the line's
  own direction, so it survives the line rotating. A point-to-line distance is
  now measured signed against that side, so drifting across the line is an
  error the solver corrects rather than a position it accepts. A point-to-point
  distance keeps the direction the pair last genuinely had, and consults it only
  at the moment the two points coincide and the geometry offers nothing.
  Projects saved before this pick the information up as they are solved.
- **An arc is counted as the freedoms it actually has.** It stores seven values
  - centre, both endpoints and a radius - for a shape with five: centre, radius
  and the two endpoint bearings. The other two are the relations tying the
  endpoints to the radius, and they are only subtracted where something holds
  them: a driving radius dimension does, because its correction slides both
  endpoints. With no radius dimension nothing does, and the arc really can
  reach all seven, incoherent ones included.
- **A radius of zero or less leaves the geometry alone.** The value clamps to a
  hair above zero; now that a radius dimension slides an arc's endpoints with
  it, applying such a value would drag them onto the centre and collapse the
  profile around it. It simply does not apply, and the constraint stays marked
  unsatisfied.
- **Adjusting an arc's radius from a dimension moves the arc.** The solver's
  radius setter wrote the stored value and left the endpoints where they were,
  so the dimension and the arc built from centre, endpoints and radius
  disagreed. It now goes through the same resize the Properties panel has always
  used, sliding both endpoints onto the new radius along their existing bearings
  and leaving the swept angle untouched.
- **A value you type in a sketch beats the snap grid.** Typing a 7.3mm circle
  diameter on a 1mm grid built an 8mm circle - and recorded a Radius constraint
  of 3.65 against it, so the circle disagreed with its own constraint from the
  moment it existed. Typed values are no longer re-rounded. Anything you did
  not type still snaps.
- **A rectangle drawn from its centre no longer doubles a typed width.** Typing
  the width and then *clicking* the height spanned the full typed value either
  side of the centre. Typing both values was always correct, which is why it
  took a specific sequence to see.
- **The sketch grid on a face follows the world, not the longest edge.** A
  symmetric tapered face put the grid on one of its diagonals, because the rule
  was "align to the longest straight edge" and a trapezoid's longest edges are
  its diagonals. It now prefers the edge that agrees best with the world axes,
  and falls back to the longest edge only when nothing agrees - so a part
  deliberately rotated off-axis still follows its own geometry.


- **A body could change id on every frame of a drag.** Extrude's preview
  created a new body per keystroke; anything referring to it downstream saw a
  different body each time.
- **Scaling a circular face by the same amount in both directions kept it a
  circle.** It was being rebuilt as a spline, which left the side walls subtly
  wrong and could leave a sliver behind when pushed back down.
- **Move Face refused to move a flat cap**, mistaking it for a pocket.
- **The Move Face arrows pointed the wrong way** in several cases - flipping
  with an incidental normal direction, and coloured by the world axes rather
  than the ones shown in the UI.
- **A disabled Thread step still counted as threaded**, so operations kept
  reflowing beneath a thread that wasn't there.
- **Windows builds have been broken since the hole work landed** - `near` is a
  `windows.h` macro.
- Scale Face and Taper had become **unreachable** in a shipped build; both are
  their own entries again.

### Internal

Most of the work in this cycle doesn't show up above: the interactive
operations (Move Face, Extrude, Push/Pull, fillet/chamfer, the face ops) moved
out of the `Application` god-class into self-contained controllers, and every
live preview was moved off the history stack. See `docs/architecture.md` for
the three preview models and why the distinction matters.

## [1.6.0] - 2026-08-02

### Added

- **Tabbed workspaces**: several projects open at once, each with its own
  history, camera and crash recovery. Ctrl+Tab switches; the "+" button offers
  New / Open / Open Recent; closing the last tab returns to the home screen.
  Tabs appear in all three layouts.
- **Home screen** with project thumbnails: recent projects show a rendered
  preview of the model rather than a filename. Project files carry the
  thumbnail with them, and **parts from another project** can be opened
  alongside what you already have.
- **Multi-start threads**: interleaved helixes, bottle-cap style, with a
  stepped Starts field and a depth cap that matches what actually gets cut.
  Groove width is now set explicitly instead of being derived from the pitch.
- **Number pad for touch**: numeric fields unfold a pad in place instead of
  raising the OS keyboard - digits, sign, decimal, backspace and Enter, across
  every numeric field in the app. Follows the Touch mode setting, so a device
  with a keyboard keeps using it.
- **Export any format per body**, and export a multi-selection: the viewport's
  body menu and the Items panel both offer the full format list.
- Ctrl+click in the Items panel extends a selection across types.

### Fixed

- **The snap grid wandered**: clicks now land on the lattice, and the grid the
  viewport draws IS that lattice. Directional inference guides can choose which
  lattice point you land on but can no longer take you off it, and the drawn
  grid is anchored in the sketch plane's own frame instead of world space,
  where it sat 10–50% of a cell out of step.
- **Moving several bodies at once could close the app** - and was slow enough
  to stall the UI for over a second per drag. A multi-body move relocates the
  bodies instead of rebuilding every surface as a NURBS.
- **Walls vanishing** when a rectangle was drawn on a busy sketch face:
  coincident straight edges collapse to one instead of breaking the loop
  walker.
- **Saving while drawing a sketch discarded it.** The in-progress sketch is
  registered with the document before the file is written.
- **The face-centre marker didn't follow a moved sketch**, sitting exactly as
  far behind as the sketch had moved.
- **Construction planes drew behind bodies** instead of in front.
- **Arcs shifted after placement** - the centre no longer welds itself off its
  own endpoints.
- A sketch whose host body was deleted is treated as free-floating rather than
  aiming operations at a body that no longer exists.
- **macOS: Save, Save As and every export did nothing** - no dialog, no error.
  Command is now the shortcut key throughout, including Undo/Redo/Select-All,
  which were alone on Control.
- **Truncated or malformed BREP files** are refused before the kernel reader
  opens them, rather than faulting inside it (a hard crash on Windows).
- Escaped exceptions cost a frame instead of the session, and a stale body
  lookup no longer exits the app silently.

### Changed

- ImGui is pinned to a release tag and appimagetool to a checksummed release,
  so a given Materializr version builds the same way twice.
- Windows builds with `/EHa`, which the codebase already assumed, so kernel
  faults are catchable rather than fatal.

## [1.5.1] - 2026-07-26

### Added

- **Sketch dimension tool** (`D` or toolbar): measure or drive line lengths,
  circle diameters, arc radii, point/line distances, angles, rim-to-rim gaps
  and hole-centre offsets. Reference by default (bracketed grey labels that
  measure without moving anything); typing a value or ticking *Driving* makes
  the solver hold the geometry to the number. Contributed by @TechHQUSA.
- **Thread profiles**: trapezoidal (ACME/leadscrew), square, buttress and
  rounded join the standard V profile - external and internal - plus a radial
  fit clearance for 3D-printed bolt+nut pairs.
- **Polygon tool readout**: live radius and side count while placing.
- The Thread tool gets its own icon instead of sharing the rotate arrows.

### Fixed

- **Parts showing through walls** on complex assemblies: the renderer no
  longer displaces faces to break depth ties, so faces and edges sit exactly
  where they should at every zoom level.
- **Multi-body transforms bake on reload**: moving several bodies at once now
  reloads as an editable history step; upstream edits propagate and undo
  restores every body.
- **Fillets drifting after push/pull edits**: push/pull hands face identity
  through to downstream features, so fillets/chamfers stay on their edges
  across replay.
- **Threads**: cut correctly on unioned bodies; run through end chamfers like
  a real bolt lead-in; resizing one segment of a stepped rod no longer carves
  the neighbour; internal rounded threads keep a continuous smooth bore at
  any length; re-cuts are cancellable mid-boolean.
- **Section view** no longer stalls on threaded bodies - computes in the
  background and can be cancelled.
- **Malformed BREP files** with absurd section counts are rejected instantly
  instead of hanging the importer.

## [1.5.0] - 2026-07-18

### Highlights

- **File exchange, wholesale.** BREP import/export, OBJ export, 3MF export and
  DXF sketch export join the roster, DXF **import** stamps laser/CNC profiles
  straight into a sketch, and IGES finally applies the Y-up/Z-up axis
  conversion. Project files prefer the shorter **`.mzr`** extension
  (`.materializr` stays interchangeable).
- **Reference images.** Drop a picture into the viewport and model against it,
  with GL upload state pinned and recovery snapshots on import.
- **New modeling ops:** **Guided Loft** (loft steered by guide curves),
  N-section loft, **Boundary Fill**, and **Separate** (split a body's
  disconnected solids into individual bodies).
- **Chamfer/fillet, rebuilt.** True corner miters and hips, interior-gap
  coverage detection, swept-wedge/arc fallbacks when a blend crosses a surface
  feature, asymmetric-distance retries - and **topological naming** backed by
  face lineage, so bevel/blend identity survives booleans, reloads and
  history edits instead of drifting onto the wrong face.
- **History that follows.** Extrude remembers its regions and the cascade
  disables steps that can't follow (up to 8 before reverting); hovering a
  history step highlights its geometry in the viewport.
- **Desktop QoL:** Linux HiDPI interface scale, click-drag line tool with
  on-release segment commits, movable operation panels, Push/Pull correctly
  gated off curved faces.
- **Android Play compliance:** target SDK 35, 16 KB page support, and an app
  bundle (AAB) build alongside the per-ABI APKs.

### Fixed

- **macOS startup crash on new systems** (#12): the bundled SDL2 is now built
  from source against a current SDK with a macOS 14.0 deployment floor -
  1.3.0–1.4.3 dmgs aborted in dyld init on macOS 26.5.x.
- **Audit hardening** (#65): Sweep/Loft/Extrude boolean results are
  validity-gated before committing to the document, SVG import gets text and
  global-vertex budgets, settings integers are clamped and `.cfg` writes
  sanitized against newline injection, and a failed project load leaves an
  empty document instead of half a project.
- Shell: honestly reports fillet-ringed faces it can't hollow instead of
  producing a silent sealed hollow, with a mirror-body fallback for box faces
  (#30).
- Stepped-hole sketches no longer extrude a floating plug from the inner
  circle (#60); duplicated-sketch, soft-keyboard and snap fixes carried
  forward from the 1.4.x line.
- Recovery autosave debounces on quiescence instead of ticking every 5
  seconds; two-finger touch gestures no longer click the widget under the
  first finger.

## [1.4.3] - 2026-07-07

Rolls up the whole `1.4.0 … 1.4.3` line (the intermediate patch releases shipped
version-only bumps). Headline changes since **1.3.0**:

### Highlights

- **One OpenCASCADE kernel everywhere - 7.9.3.** Desktop, Windows, macOS and
  Android now all build against the same OCCT 7.9.3 (Windows was pulled off a
  broken 8.0.0 that hung long-rod thread generation). More consistent
  boolean/fillet behaviour across platforms.
- **Section View gets a real cross-section cap.** Clipped bodies render solid at
  the cut plane instead of hollow (#15).
- **Per-ABI Android packaging.** Separate arm64-v8a and x86_64 APKs so Intel
  tablets/Chromebooks get a native build.
- **Touch (im-touch) polish.** The operation popups (Push/Pull, Extrude,
  Fillet/Chamfer, Move Face, sketch dimensions) are unified into one **movable**
  dialog you can drag by a slim grip, the on-screen keyboard now rises when you
  **tap** a value field, and the rail shows **Push/Pull vs Extrude** based on
  whether the selected sketch drives a body.

### Fixed

- **Duplicated sketches are now independent** of the original's body - editing,
  push/pull or extrude on a copy builds a new body instead of retro-modifying
  the source, and the stray selection fill is gone (#21).
- **Soft keyboard on touch** now appears when you tap Push/Pull, Extrude and
  Fillet/Chamfer value fields (#22).
- **Snap to grid** is honored by Extrude, Push/Pull and Move Face (the distance
  and in-plane slide snap to the grid step); Fillet/Chamfer stay free (#24).
- macOS "no file-dialog program found" on Import/Export; overlapping bodies
  z-fighting; assorted sketch/history reload fixes.

## [1.3.0] - 2026-07-02

The stable rollup of the whole `1.3.0-beta.1 … beta.11` line, plus one fix that
landed after the last beta. Per-beta detail is in the entries below; the
headline additions since **1.2.8**:

### Highlights

- **Unfold / flatten to 2D cut patterns.** Lay a 3D body flat into a developable
  net and export it as **SVG** or **tiled PDF** - with a live page-break preview,
  magenta **registration crosses** in the overlaps for precise multi-sheet
  assembly, rotate / auto-fit, and a conformal option for double-curved shells.
  Straight from solid to laser cutter, vinyl, or paper template.
- **STL import.** Bring in a mesh (accuracy slider, wireframe toggle) and sketch
  on its flat faces - reference or rework printed/scanned parts.
- **Twist Face** and direct face editing - the Rotate gizmo's third ring spins a
  face about its normal to spiral the walls; alongside taper and scale-face.
- **Interactive Mirror** - place and rotate a mirror line, snap, and mirror
  points / lines / circles / arcs / splines with coincident welding.
- **Navigation that tracks 1:1.** Pan, push/pull, extrude and scale-face drags
  move exactly with the cursor at any zoom; **orbit spins around the object**
  (the pivot re-anchors onto the geometry at the view centre).
- **Crisp UI on scaled Windows displays.** The app is now per-monitor DPI-aware,
  so at 125–200% scaling it renders at native resolution (sharp) instead of a
  blurry bitmap-upscale. *(New in stable - landed after beta.11.)*
- **Smarter sketch snapping** - snaps onto the host body's adjacent-face edges
  and continuously along in-plane hole rims / fillet arcs; grid-relative snap
  bands so fine grids draw short segments; post-draw resize of lines, rects and
  arcs by exact dimension.
- **Opt-in beta channel** - Settings toggle to receive pre-release builds early.
- A broad **stability & performance pass**: multi-instance crash-recovery fix,
  GPU-cached sketch/selection rendering, and a backend audit - smoother on
  complex models and tablets.

APK versionCode 28.

## [1.3.0-beta.11] - 2026-07-02 (pre-release)

Feature-complete cut for 1.3.0. APK versionCode 27.

### Added

- **Twist Face.** The direct face-editing gizmo's Rotate mode gains its third
  ring - the blue one, lying *in* the face plane (about the face normal). Grab it
  to **spin a face relative to the opposite cap**, spiralling the walls between
  them; the panel also takes an exact twist angle. Built as a layered ruled loft,
  so any total angle works (a single loft would cap at ~45°), and an over-twist
  that self-intersects is refused cleanly rather than producing garbage. Tilt and
  twist are separate operations - one gesture does either, not both.

### Changed

- **Navigation tracks 1:1 at any zoom.** Pan, and the push/pull, extrude, and
  scale-face drag handles, now move the world/face exactly one pixel's worth per
  pixel dragged, instead of a fixed scale that felt sluggish zoomed in and jumpy
  zoomed out. The grabbed point stays under the cursor.
- **Orbit spins around the object.** The pivot re-anchors onto the geometry at
  the view centre at the start of each orbit (with a ring-sample fallback that
  lands between two parts when you're looking down the gap between them), instead
  of a point that had drifted behind the model - which used to read as a blend of
  pan and rotate. The image doesn't jump; only the pivot moves.
- **Sketch snapping scales with the grid.** At a fine grid (e.g. 0.1 mm) the snap
  bands are now grid-relative, so you can draw short segments and place points one
  increment apart. Point/endpoint snapping - including loop closure - is gated
  behind the inference toggle: with inferences off, nothing captures the cursor.
  The live length readout shows hundredths (trailing zeros trimmed).
- **Isolate & visibility.** Right-click **Isolate** now actually hides the other
  bodies from the viewport menu, a new **Show All Bodies** brings them back, and
  the redundant "Hide Others" entry was removed.

### Fixed

- **Crash-recovery race between two running instances** (a `SIGBUS` / wrong-session
  restore) - each instance now claims its own recovery slot via an OS file lock,
  so they never fight over one autosave file.
- **"Unhide sketch → not responding"** on heavy projects - unhiding a complex
  sketch no longer forces a full re-tessellation or an OCCT region rebuild on the
  hover path.
- **Push/pull on an unlinked sketch** no longer fuses the new material into the
  body the sketch was *originally* drawn on; a detached sketch behaves as
  free-floating.
- **Couldn't draw short lines/arcs** - a segment no longer welds its second point
  back onto its own start, so sub-0.3 mm geometry commits.
- **Selection outline / gizmo lagging** at the pre-move position after a
  multi-body move.
- **Non-finite numeric input** (e.g. `1e999` → infinity) is rejected at every
  entry box instead of flowing into the geometry kernel; pattern instance counts
  are clamped so a huge typed number can't hang the app.

### Performance

- Big pass for complex projects and tablets: **gizmo Move/Rotate/Scale drags are
  GPU-only** (no per-frame remesh), **static sketches and selection highlights
  render from cached GPU buffers**, and several per-frame document walks (the
  sketch↔body link map, the toolbar's face scans, history/items panel work) are
  now memoized. Noticeably smoother orbit and drag with many bodies on screen.
- Leftover per-interaction debug output is now gated behind `--verbose`, and a
  round of dead code was removed.

## [1.3.0-beta.10] - 2026-06-30 (pre-release)

### Fixed

- **Oversized window on small / scaled Windows displays.** On a 1080p (or
  smaller) Windows screen at the OS-default 125–150% display scaling, the fixed
  1600×900 window opened larger than the virtualised desktop and spilled past
  every edge - hiding the taskbar, the title-bar close button, and the sides of
  both dock panels. The window now clamps its initial size to the display's
  usable work area (taskbar excluded) and starts **maximized** when the screen is
  too small; the clamped size becomes the restore size, so un-maximizing or a
  minimize→restore no longer overruns the display. 2K+ Windows screens, Linux,
  macOS, and Android were unaffected.

### Changed

- **Android: OCCT geometry kernel 7.8.1 → 7.9.3**, matching the desktop/Linux
  build so behaviour stays consistent across platforms. APK versionCode 26.

## [1.3.0-beta.9] - 2026-06-30 (pre-release)

### Added

- **Flat-pattern viewer: rotate + print preview.** The Unfold dialog can now
  **rotate** the whole pattern - a slider, **−/+ 1°** fine steps, a **+90°**
  button, and **Auto-fit**, which snaps to the orientation that needs the fewest
  pages. A single **Export** button with an **SVG / PDF** dropdown drives the
  preview: SVG shows a clean 1:1 layout, PDF overlays a live **page-break grid**
  with a page count so you can see exactly how it tiles before exporting.
- **PDF alignment marks.** Tiled PDFs get magenta **registration crosses** in the
  page overlaps - the same point prints on both adjacent sheets, so you overlay
  and slide until the crosses coincide for precise assembly. A **Marks** dropdown
  (None / Sparse / Normal / Dense) sets their density.

### Fixed

- **Conformal unwrap of a cone** came out a wrapped full disk (~12000% stretch);
  it now slits the apex and unwraps to a clean **sector** like the developable
  net. Conformal on a closed solid (which can't flatten to one piece) now shows a
  clear warning steering you to untick Conformal for the developable net.

## [1.3.0-beta.8] - 2026-06-30 (pre-release)

### Added

- **Unfold / flatten surfaces into 2D cut patterns.** Select a body - or just
  the faces of one panel - and **Unfold / Flatten** lays the surfaces out flat
  for laser cutters, CNC, or printed templates. Flat and box-like parts unfold
  into a connected net; **developable** curved skins (cylinders, cones, extruded
  profiles, a square→round loft) unroll into one connected piece, hinging whole
  panels along their shared edges and picking the layout with the smallest flat
  area. **Doubly-curved** surfaces (spheres, funnels) flatten via an opt-in
  **Conformal unwrap** (Least-Squares Conformal Map, Blender-style) that
  auto-cuts a seam to open closed shapes. A **material** setting (Pliable /
  Semi-rigid / Rigid) and **thickness** drive the bend/score lines and mitre
  offsets (e.g. ½″ ply at a 90° corner → a 6.5 mm mitre line). Export the flat
  pattern as **SVG** (1:1 mm, for laser/CNC) or a **tiled, full-size PDF** (US
  Letter or A4) with crop marks, tile overlap, and a 50 mm scale bar to verify
  the print came out at true scale.

## [1.3.0-beta.7] - 2026-06-29 (pre-release)

### Added

- **Import STL meshes.** File ▸ Import ▸ STL brings in an STL (ASCII or binary)
  as a mesh body. An import dialog offers an **Accuracy** slider - lower
  simplifies the mesh (faster, with larger merged flat faces), higher keeps more
  detail - and a **wireframe** toggle. Genuinely near-coplanar facets are merged
  into single planar faces, so you can **pick a flat region and use "Sketch on
  Face"** to retrace it by hand - handy for recreating a model from a scan or a
  print when it can't be done automatically. Sketching on a mesh face best-fits
  the plane to the region you picked, so it stays accurate even on a simplified
  import. Imported bodies are tagged as meshes (saved with the project) and use a
  fast cached picker so selection stays smooth; the facet wireframe can be turned
  off here or in Settings ▸ Rendering.

### Fixed

- The sketch grid step now persists across launches (it was written to the
  settings file but never read back).
- Settings export/import (JSON) now round-trips the panel-visibility toggles and
  touch sensitivities, matching the on-disk settings.

## [1.3.0-beta.6] - 2026-06-29 (pre-release)

### Added

- **Snap to the host body's edges while sketching.** Starting a sketch on a
  solid's face already let the cursor snap to that face's own corners and edges;
  now it also snaps to the edges of every neighbouring face that touches it -
  the side walls and bordering edges around the face you're drawing on - so you
  can line geometry up with the existing body, not just the single face.
- **Continuous snapping along round host edges.** Hole rims and fillet arcs that
  lie in the sketch plane are now snapped along their whole perimeter (respecting
  the arc's span), instead of catching only at a few sampled points.

## [1.3.0-beta.5] - 2026-06-29 (pre-release)

### Added

- **Interactive Mirror.** The sketch Mirror tool now places a movable, rotatable
  mirror line (with a live ghost preview) instead of mirroring instantly across a
  fixed vertical axis. The line carries the same move/rotate gizmo as sketch
  elements - drag the arrows/centre to position it, the ring to rotate (snaps to
  5° increments) - plus Vertical/Horizontal presets and ±45° nudges in its panel.
  It now mirrors points, lines, circles, arcs and splines (was points + lines),
  welding coincident vertices. The line snaps to half the grid step, so the
  reflected geometry lands on whole grid increments.

### Changed

- **Copy lands offset and selected.** A sketch Copy now drops the duplicate two
  grid steps away (not exactly on the original) with the move gizmo already over
  it, so you can immediately drag it into place instead of fishing two stacked
  copies apart.
- **Box-select catches curves.** Click-and-drag selection now includes circles,
  arcs and splines, not just points and lines - and selected splines are
  highlighted like everything else.
- **Splines render in the standard cobalt** instead of green, matching every
  other sketch element.
- **Bigger move/rotate gizmo on touch.** The sketch gizmo's handles and catch
  radius scale up in touch mode so they're comfortably finger-sized.

### Fixed

- **ViewCube frames the in-progress sketch.** Clicking the ViewCube during the
  very first sketch (no committed bodies yet) snapped to a tiny default cube;
  it now encompasses the sketch you've drawn so far.
- **Two-finger pan/zoom mid-sketch leaves no debris.** Starting a two-finger
  gesture while a drawing tool is active no longer drops a stray start vertex or
  half-placed shape from the first finger - the placement is rolled back so
  navigation is clean without the Move button.
- **History item highlight is dismissable.** Clicking a sketch history step
  highlights its element; clicking the same step again now clears it.

## [1.3.0-beta.4] - 2026-06-28 (pre-release)

### Changed

- **Touch - calmer pan, faster zoom by default.** The baseline (1.0×)
  two-finger pan was twitchy and the pinch-zoom was painfully slow. The base
  sensitivities are retuned (pan ×0.5, zoom ×2.5) so the out-of-the-box feel is
  right; the Settings sliders still scale from there.

### Fixed

- **Sketch Select/Move no longer shows inference guides.** Snap markers and
  labels only appear while you're actually drawing now - hovering with the
  Select/Move tool (or with touch "Move" mode on) no longer clutters the view
  with guides it can't act on.
- **Selecting a sketch element no longer leaves it highlighted after you switch
  tools.** Picking a line/point with Select/Move and then choosing a drawing
  tool now clears the golden highlight instead of leaving it stuck on.
- **Touch - scrolling a menu no longer selects the options it passes over.** A
  drag-to-scroll over the Tools list released the press *on* the button it
  started on, registering as a tap. The cursor is now parked off-screen before
  the release so a scroll flick just scrolls.
- **Touch - panels scroll with a natural finger drag.** Dragging inside the
  Settings window (and other panels) moved the whole window instead of
  scrolling. Windows are now movable from the title bar only, so body drags fall
  through to drag-to-scroll.

## [1.3.0-beta.3] - 2026-06-28 (pre-release)

### Fixed

- **Splash screen no longer hangs until you touch the window.** The post-launch
  render grace only overrode the focus check, not the idle-skip - so at a fresh,
  idle startup the first real UI frame stayed undrawn behind the loading screen
  until a tap or mouse-move woke the loop. The grace now overrides the idle-skip
  too, so the splash→UI handoff always completes on its own.

## [1.3.0-beta.2] - 2026-06-28 (pre-release)

### Fixed

- **ViewCube - edges and corners stay selectable until a face is edge-on.** The
  new edge-click feature culled edge spots and corner dots once a face tilted
  past ~45°, even though the face itself stayed visible to 90°. Visibility is now
  derived from face adjacency (a vertex/edge is live while a face bordering it
  faces the camera), so they track the real silhouette.

## [1.3.0-beta.1] - 2026-06-28 (pre-release)

First build of the **beta channel**. Headline feature: sketch elements are now
resizable after they're drawn.

### Added

- **Resize sketch geometry from the Properties panel.** Select an element while
  editing a sketch and change its size directly:
  - **Lines** - set the **Length**; the line grows symmetrically about its
    midpoint, and anything sharing its endpoints (chained lines, rectangle
    corners, arc ends) follows along.
  - **Rectangles** - select any side to edit **Width × Height**; the centre
    stays put. Detected automatically from one selected side.
  - **Arcs** - **Radius** and **Chord** both scale the arc keeping its shape
    (chord = the straight distance between the endpoints); **Sweep** changes the
    included angle. Moving a point shared with an arc bends that arc to preserve
    its swept angle.
  - These edits are proper undoable history steps, and selecting an element
    highlights its history step (and vice-versa).
- **ViewCube edge clicks for two-face views.** The cube could snap to a single
  face or a three-face corner; now hovering near a visible edge highlights that
  seam, and clicking looks straight down it so both adjacent faces are seen at
  once (12 edge spots - 4 vertical, 4 top, 4 bottom). Hover-revealed, no
  persistent marker, so the cube stays uncluttered.
- **Beta update channel.** A new *Settings → Include pre-release (beta) builds*
  opt-in. With it on, the in-app update check also offers pre-releases (like
  this one); left off, you stay on stable releases only. The two channels are
  kept apart automatically - stable users are never shown betas.

### Fixed

- **ViewCube clicks no longer go dead.** A regression gated cube clicks on
  `WantCaptureMouse`, which is true across the whole docked viewport - so faces,
  corners, rotate arrows, roll arcs, Home, and drag-to-orbit all stopped
  responding. Clicks are now gated on window hover instead, restoring every
  cube interaction.

## [1.2.8] - 2026-06-27

macOS arrives, plus security hardening, correctness fixes, and sketch/history polish.

### Added

- **macOS (Apple Silicon) desktop build.** A native arm64 build, shipped as a
  `.dmg` - the fourth platform alongside Linux, Windows, and Android. Retina /
  HiDPI viewport, the system OpenGL backend, and a self-contained bundle.

### Fixed

- **Sketch - lines latch anywhere on an arc**, not just at its endpoints. Arcs
  now snap like circles do, with the latch confined to the arc's actual span.
- **Sketch - arcs (and splines) divide regions.** An interior arc that splits a
  face (e.g. the band between two arcs) is now its own selectable, push/pullable
  region instead of being swallowed by the surrounding area.
- **History - disabling a step no longer deletes the whole body.** Toggling a
  step rebuilds the model in place, so disabling a lone push/pull on a base body
  reverts just that move and keeps the body; re-enabling restores it cleanly
  instead of erroring. Disabled steps are also respected by undo/redo (no model
  desync), and the threaded thread-cut worker no longer races the render thread.

### Security

- **Hardened the untrusted-file parsers and the update flow** following a code
  audit: decompression-bomb caps on the project/recovery and SVG loaders,
  bounded length-prefixes and count loops, try/catch around STEP / IGES /
  project import (including OCCT kernel faults), a shell-free URL opener with
  https-pinned update URLs, and a size-/redirect-capped update checker. No
  behavior change for valid files.

### Changed

- **Docs now match reality:** de-advertised features that weren't actually
  reachable (Sweep, the 2D Drawing workspace, Align, DXF / image export) and
  relabeled SVG export as the real per-sketch path.

## [1.2.7] - 2026-06-26

Bug fixes from the first round of community reports.

### Fixed

- **Shell no longer crashes** when a hollow exceeds the body's available wall
  space (e.g. shelling one face, then another, and dragging the thickness past
  what fits). The operation now fails cleanly instead of taking the app down.
  Under the hood this re-armed OCCT's kernel-fault guard in release builds, so
  other modeling tools are more crash-resistant on degenerate geometry too.
- **Measure → Object** reports a body's size on the correct axes - height now
  reads under **Z**, not Y.
- **Touch:** a slow, deliberate two-finger pan no longer flips into a zoom.
  Pan/zoom intent is judged from net finger travel with a bias toward pan, so
  the small non-parallel wobble of two fingers can't be mistaken for a pinch.
- **Settings:** fixed an internal control-ID clash on the touch Orbit/Pan
  sensitivity sliders (a debug-build warning; harmless but real).

## [1.2.6] - 2026-06-25

Crash safety and grid polish.

### Added

- **Crash/hang recovery autosave.** The whole project - including an **unsaved**
  one with no file yet - is snapshotted to a recovery sidecar as you work, so a
  crash, hang, or kill no longer loses your model. On the next launch it offers
  to restore the recovered work. Independent of the (off-by-default) autosave,
  which only writes an already-saved file.

### Changed

- **Grid:** removed the "Grid shade" slider (it only tinted the sketch-plane
  grid and looked inert in the normal view), and gave the every-10th decade
  lines more contrast against the rest in both the ground and sketch grids.

## [1.2.5] - 2026-06-25

Modeling and viewport polish.

### Added

- **Grid line thickness.** A "Grid thickness" slider (0.1×–2×) in Settings →
  Appearance scales the grid line width, alongside the existing opacity and
  shade controls. Applies to both the ground and sketch grids.

### Fixed

- **Move Face on a plain face.** Move Face wrongly refused an ordinary face
  (e.g. a cube side) with an "only through-holes can be moved" message - the
  hole detector flagged a face with no bore as a "pocket". Plain faces now move
  normally; real hole-moving is unchanged.
- **ViewCube no longer steals panel clicks.** Clicking a panel that overlaps the
  ViewCube's corner (e.g. the Move Face *Cancel* button) registered as a
  cube-face click and snapped the camera to that face. The cube now ignores
  clicks an on-screen widget consumed.
- **Orbiting out of a Top/Bottom view.** The first orbit after leaving a
  straight-down/up view snapped the camera to a fixed right-side view; it now
  tips off the pole following the view's current orientation.
- **Splash flash.** Removed an occasional black flash on the startup splash by
  priming both swap-chain buffers on the first frame.

### Changed

- **Move Face arrows** are coloured by world axis (X red, Y green, Z blue) to
  match the main move gizmo, instead of a single yellow.
- **Thicker gizmo handles** - the move arrows and rotate rings are easier to
  grab.

## [1.2.4] - 2026-06-24

UI clarity and robustness.

### Added

- **Box / Cylinder / Sphere / Cone / Torus primitives**, authored in the Z-up UI
  convention so they stand up correctly.
- **Multi-target Subtract** - checkbox modal to subtract many tools from many
  bodies at once, with an option to keep the tool bodies.

### Fixed

- **World grid** no longer drops out at grazing/level camera angles.
- **Boolean robustness** - a tiny-fuzzy retry plus a `BRepCheck_Analyzer`
  validity gate so a Subtract never commits self-intersecting geometry.
- **Desktop startup** draws the UI without needing a click when the window
  manager is slow to focus a terminal-launched window.

### Changed

- **Radial Pattern → Circular Pattern**, and **Lathe vs Revolve**: the toolbar
  button reads "Lathe" for a selected sketch (spin a profile into a solid) and
  "Revolve" for a body (rotate around an axis - a fan or hinge).
- The **Shell** thickness slider snaps to 0.1.

## [1.2.3] - 2026-06-21

Android startup fixes (regressions/oversights from 1.2.2).

### Fixed

- **Android: the loading screen no longer hangs on "Almost there" until you tap.**
  1.2.2's render-on-demand suspended drawing while the window reported no input
  focus, but Android doesn't report focus until the first touch - so the splash
  never handed off to the UI. The background render-suspension now only applies
  on desktop (Android already suspends backgrounded apps at the OS level).
- **Android: the splash showed the wrong version (1.2.0).** The Android native
  build hardcoded the version string separately from the app version and had
  drifted. It's now passed through from the build's `versionName`, so it can't
  drift again.

## [1.2.2] - 2026-06-21

Resource-usage and autosave fixes. Backward compatible - existing projects open
unchanged.

### Fixed

- **Autosave actually runs now.** It was effectively never firing unless you
  interacted continuously, so a project you edited and then left alone was never
  saved and closing always prompted "unsaved changes." The check now runs while
  idle, on a wall-clock timer.

### Changed

- **Render on demand - much lower CPU/GPU/battery use.** The app no longer
  redraws at 60fps when there's nothing to show: it stops rendering when idle,
  when a sketch or a live preview (push/pull, fillet, move, …) is left open and
  untouched (a 1s grace covers interaction), and - most importantly - **whenever
  the window is in the background.** A backgrounded app previously kept the GPU
  busy enough to make the whole desktop's cursor stutter on shared-GPU systems;
  that's gone. Interaction and orbiting are unchanged (still smooth at 60fps).

### Added

- **AppStream metadata** in the AppImage, so AppImage managers (Gear Lever,
  AppImagePool) and software centres show the description, screenshot, links and
  release notes instead of just the name.

## [1.2.1] - 2026-06-21

Parametric-edit reliability fixes found while dogfooding multi-feature parts.
Backward compatible - existing projects open unchanged.

### Fixed

- **Editing a fillet/chamfer picks the right one.** Clicking a rounded face to
  edit it no longer grabs a neighbouring fillet of a different radius, and the
  "Edit Fillet/Chamfer" option no longer disappears after you cancel an edit.
  Face→feature mapping is now matched by blend geometry instead of fragile
  index bookkeeping, and is refreshed after every edit (commit *and* cancel).
- **Editing an early feature no longer deletes geometry.** A body built from a
  duplicated sketch (e.g. a lid) could, on a reloaded project, be cut into a
  body it happened to overlap - deleting part of that body (a box losing its
  floor) and stranding the rest of the history. A reloaded additive extrude now
  faithfully recreates its own body instead.

## [1.2.0] - 2026-06-20

Features that were long overlooked, plus a round of parametric-reliability and
viewport fixes. Backward compatible - existing projects open unchanged.

### Added

- **Move Hole** - slide a through-hole laterally across the face it pierces
  (round, square, polygon; constant, countersunk, counterbored and stepped
  holes). Reuses the Move tool + gizmo; under the hood a boolean re-cut, so
  cavities are never filled. Survives save/reload as an editable step.
- **Light theme for the viewport** - the background gradient, grid, and ViewCube
  now follow the UI theme (dark-on-light grid + ink) instead of staying dark.
- **Repair Geometry** (Face Operations) - remove a face and heal the surrounding
  faces back together: take a baked fillet/chamfer back to a sharp edge so it can
  be re-applied, or clean an unwanted round/hole off an imported part.
- **Sketch grid opacity + shade** controls (Settings → Sketch) - dim the grid and
  set its greyscale so it reads on a light/white body or a dark scene.
- **Duplicate Sketch** + edit a sketch element's size (circle Ø / arc R) straight
  from the Properties panel - for same-layout/different-holes variants.
- **Editable circle diameter from history**, and **symmetry + pre-placement
  alignment** sketch inferences.

### Changed

- **History** names each sketch step by its geometry and size ("Rectangle
  80 × 45 mm") instead of a generic "Add sketch element"; **frozen (baked) steps
  are marked amber** so they're easy to spot.
- **Section view** offset range now adapts to the model's size (was a fixed
  ±100 mm that couldn't traverse bigger parts).
- The load-time "older save" warning is honest (no impossible "re-apply" advice -
  it points at Repair Geometry) and dwells longer.

### Fixed

- **Grid no longer bleeds through bodies / punches through the face you sketch
  on** (it's drawn after geometry with depth-writes off), and it now fades
  cleanly under the opacity slider instead of leaving a grey ghost.
- **Sketch on a flat-but-non-planar-surface face** (e.g. the slanted sides of a
  scaled-down box) now works, and the grid aligns to the face edge instead of
  sitting ~45° off.
- **Parametric edits survive reload**: editing an op upstream of a boolean/delete
  now propagates; sketch ids are preserved (sketch edits no longer bake);
  circle-diameter edits reach the body; a failed sketch edit reverts cleanly
  instead of half-building. **Move-hole now reloads editable** (was always baked).
- **Push/pull no longer inverts** on a holed / annular face.
- **Startup "(not responding)" freeze** - the launch update-check runs off the
  main thread.

## [1.1.0] - 2026-06-18

Feature + fix release, with a large pass on the Android touch experience.

### Added

- **Sketch → SVG export** (1:1 mm, polyline) for laser cutters and 2.5D CNC -
  from the Items-panel sketch menu and the new viewport sketch menu.
- **Viewport sketch context menu** - right-click (or long-press) a sketch:
  Edit / Export as SVG / Move / Rotate / Delete.
- **Settings → Panels** - per-panel show/hide (Tools, Interactions, History,
  Items, Properties), persisted.
- **Touch sensitivity sliders** (orbit / pan / zoom) under Settings → Navigation.
- **AppImage delta auto-update** - the Linux AppImage now embeds gh-releases
  update info and ships a `.zsync`, so AppImageUpdate / Gear Lever can update it.
- In-app **"Join our Discord"** link in the About dialog.

### Changed

- **Boolean Union/Intersect** combine ALL selected bodies; **Subtract** asks
  which body to keep.
- **Sketch snapping** tiered by inference level: grid-vs-curve nearest-wins
  (Reduced), land on grid∩curve (Full/Max), grid+endpoint only (Off).
- Settings reorganized (Navigation tab; per-panel visibility; tidier grouping).
- Listing/README positioning: "the middle ground between Tinkercad and FreeCAD".

### Fixed

- **Push/pull direction** on faces whose orientation was inverted (the truly
  outward normal is now verified via a solid-classifier test).
- **Gizmo move** no longer drifts the un-moved axes when snapping.
- STL/STEP export enforce their file extension when the picker returns a bare name.
- **Touch:** panels resize and re-dock by drag; the Settings scrollbar drags;
  double-tap selects the body (even over a sketch); two-finger pan/zoom lock to
  one gesture at a time; box-select via Alt+drag in trackpad mode.

## [1.0.1] - 2026-06-14

Bugfix release. Android-focused: STEP import could crash the app instantly on
some files. Desktop behaviour is unchanged apart from a hardened importer.

### Fixed

- **STEP import crash on Android.** OpenCASCADE's shape-healing resource loader
  closes a file descriptor in a way Android's fd-sanitizer treats as fatal,
  aborting the process the moment a STEP file was opened. The sanitizer is now
  downgraded to warn-only at startup, so imports complete normally. (Desktop has
  no fd-sanitizer and was never affected.)
- STEP import now catches OpenCASCADE exceptions and reports a graceful error
  instead of letting a malformed or unusually complex file take down the app.

## [1.0.0] - 2026-06-12

First public 1.0 release: cross-platform (Linux desktop + Android), with a
built-in tutorial and a round of tablet dogfooding fixes. Android ships as a
release-signed arm64 APK; Linux as an AppImage.

### Added

- **Getting Started tutorial.** A skippable, step-by-step onboarding overlay
  (Help → Getting Started) that explains the basics and shows both mouse and
  touch controls, highlighting whichever the current device uses. Built as its
  own plugin on two new generic plugin hooks (per-frame overlay rendering and
  menu-item contributions).
- **Touch ergonomics.** Drag-to-scroll panels, per-side collapse tabs to fold
  the Tools / Items columns away on small screens (desktop: View → Hide Panels
  / F9), a larger finger-friendly navigation cube, and a "designed for tablets"
  notice on very small screens.
- **Storage Access Framework** on Android: system document picker for open /
  save, and a Share / Save-to-device sheet for STL / STEP / IGES / glTF export.
  No broad-storage permission requested.

### Fixed

- Edges could be selected *through* curved faces (cylinders, fillets, spheres):
  the occlusion test now uses the face normal at the actual click point.
- Sketch dimension input (line, and the rectangle's height step) clipped its
  text; the box is now a fixed size and stays on-screen.
- Push/Pull (and other face-op) click-drag now works on desktop with a
  left-orbit / trackpad binding, not just on touch.

## [0.9.9.1] - 2026-06-12

Touch sketching polish from tablet dogfooding. Everything here gates on touch
mode or the inference level, so desktop behaviour is unchanged - except the two
fixes noted as cross-platform.

### Fixed

- **Crash when tapping Undo repeatedly while a sketch was open.** Only the
  Ctrl+Z path guarded against undoing past sketch entry into the host body; the
  menu / History-panel / command paths did not, so on touch (where you tap a
  button) it could roll the body back under the live sketch and abort. A history
  undo-floor now blocks every undo path at the sketch-entry step and greys the
  buttons out there. *(All platforms.)*

### Added

- **Press-drag-release sketching on touch.** The line tool drops its first
  vertex on press, rubber-bands the segment as you drag (with a live length
  readout), and commits on release - then chains. The arc tool follows the same
  flow for its first two points (press-drag the chord), then a tap sets the
  bulge. Tap-to-place still works as a fallback.
- **Arc chord hint.** While drawing an arc's chord, a curved hint arcs over it
  so it reads as an arc-in-progress rather than a plain line. *(All platforms.)*
- **Chain controls** on the touch context bar: **Finish / Back / Cancel** for
  line and spline chains - Back drops the last segment/point, Cancel scraps the
  whole chain.
- **"Max" inference tier.** Everything Full does, plus wider snap/alignment
  catch ranges tuned for fingertips. Full and below are identical on every
  device, so mouse/keyboard users are never over-snapped. Defaults on for touch.
- **Sketch line width** setting (Settings ▸ Display, 1–6 px) so sketch geometry
  reads over the grid; vertex markers scale with it and now render on Android
  (the GL ES point-size path was missing).

### Changed

- **Touch tooltips time out** after 15 s of no interaction, so a tip left
  hanging by a finger-lift clears itself.

## [0.9.9] - 2026-06-12

### Added

- **Android support.** Materializr now builds and runs as a touch-capable
  Android app (arm64), with file open/save, immersive fullscreen, and the full
  modeling kernel. OpenCASCADE / SDL2 / FreeType are cross-compiled from pinned,
  SHA-256-verified upstream source.
- **Touch mode - a runtime setting on every platform** (Settings ▸ General),
  not a separate build. Defaults on for Android, off on desktop, and can be
  flipped either way - so a tablet with a mouse/keyboard runs the full desktop
  model, and a desktop touchscreen / convertible / Surface can switch to touch.
  When on: larger hit targets and HiDPI scaling, long-press for right-click
  context menus, press-drag-release sketch placement (circle/rectangle in one
  gesture), one-finger orbit / two-finger pan / pinch zoom, draggable push-pull
  and gizmo arrows, sub-shape multi-select (edges and faces), on-screen
  Multi-Select / Move toggles, and a soft-keyboard toggle for text fields.

### Changed

- **Windowing and input now run on SDL2 on every platform** (desktop included),
  replacing GLFW, so one backend serves Linux, Windows, and Android. No change
  to desktop mouse/keyboard behavior.

## [0.9.8.1] - 2026-06-11

### Fixed

- **Rippled curved surfaces in exported STL / glTF.** The mesh used a 0.5-radian
  (~28°) angular tolerance, so small fillets came out as a few flat steps - a
  90° fillet got ~3 facets. Export now tessellates at a print-quality 0.01mm
  chord / ~5.7° (STL) and a finer chord / ~11° (glTF), so blends come out
  smooth. Files are somewhat larger, which is the right trade for printing.

## [0.9.8] - 2026-06-11

### Added

- **Face transforms respect feature boundaries.** Move / Scale / Rotate Face
  used to loft to the opposite end of the body and rebuild the whole solid, so
  on a multi-feature part it erased everything in between (scale a funnel's
  spout and the funnel collapsed into a cone). They now find where the adjacent
  feature actually ends and loft only within it, booleaning the result back so
  every other feature survives - funnels, stepped boxes, and chained transforms.
- **SVG import, much more tolerant.** Line-art icons (stroke-only paths) are
  offset into closed ribbons; `<text>` renders to glyph outlines in your
  installed fonts; `<style>` class fills are inlined before parsing. More of
  what you grab off the web "just imports."
- **Wrap a logo around a cylinder.** Engrave/emboss onto a curved face now maps
  the sketch around the surface (no silhouette limit, correct orientation,
  hollow counters), with a click-to-toggle region picker plus Select all, Clear,
  and "Cycle loops/islands" to choose what stamps.
- **Progress bars for long operations.** Dense projections run off the main
  thread with a live, cancelable bar instead of freezing; thread cutting shows
  the same indicator.

### Fixed

- **Drag-and-drop crash on Wayland** - dragging a file over the window crashed
  the app (a GLFW Wayland bug); it now runs under X11/XWayland where that path
  is safe. A backtrace is printed on any fatal signal now.
- **Non-deterministic geometry** - GL rendering left the FPU in flush-to-zero
  mode, so imports and booleans came out subtly different run to run; the FPU is
  now restored every frame.
- **Shell on scaled/lofted faces** silently did nothing; it now retries with an
  intersection-join offset and reports failure instead of no-op-ing.
- **Sketching on a curved face** dropped onto a random tangent plane; it now
  refuses and points you at Add Plane….
- Dense-logo projection survives a stray bad region (one-shot → batched →
  per-tool) instead of failing wholesale; counter holes detect deterministically.

## [0.9.3] - 2026-06-07

### Added

- **Symmetric push/pull** - a checkbox in the push/pull panel (plane
  sketches) sweeps the region the same distance to BOTH sides of the
  sketch plane as a single body: no mid-plane seam edge, ever. The panel
  shows the per-side distance and a live total-width readout; the slider
  stays positive while symmetric. (Unioning two separately pulled halves
  keeps a seam edge on curved walls - an upstream OCCT limitation, since
  its face unifier only merges flat/elementary surfaces. Symmetric mode
  sidesteps it by construction.)

### Fixed

- **Selection highlight on prism caps** - the geometry kernel reuses one
  face object for both caps of a prism, and the highlight system drew the
  back cap's selection on the front cap (invisible from behind), so back
  faces seemed to ignore clicks. Every push/pull and extrude result now
  carries fully independent faces.
- **Thin and symmetric bodies no longer lose their caps to the sketch** -
  when a body's surface sits within tolerance of its sketch plane, clicks
  on the caps used to select the sketch region instead. Ties now go to
  the face; the region (or anything else beneath) is one same-spot click
  away via selection cycling.

## [0.9.2] - 2026-06-07

Fixes the dual-direction push/pull workflow end to end - pulling a sketch
region both ways no longer produces bodies that look unselectable, and the
interactive preview can no longer interfere with your committed work. Two
deep bugs wearing one symptom:

### Fixed

- **Bodies pulled from the same sketch are now fully independent.** OCCT's
  prism builder reuses the profile face as the prism's caps, so two pulls
  from one region produced bodies literally sharing faces (with each other
  and the sketch) - selections on them worked internally but the highlight
  and face menus didn't respond, making faces look unclickable. Every
  push/pull and extrude now builds from its own copy of the profile.
- **The push/pull preview no longer touches the history at all.** The old
  preview re-wrote the history stack every frame, which made body ids
  churn, opened click-windows where the document was momentarily empty,
  and - if anything else touched history mid-preview (the Edit menu, the
  History panel) - could permanently erase the last committed step. The
  preview now snapshots and restores directly, and commits exactly one
  step. Undo/redo and the History panel are disabled while a preview is
  live; viewport selection clicks are ignored during legacy previews.
- **Selection depth cycling**: when a sketch region and a body face
  overlap under the cursor, the nearest one is picked first and clicking
  the same spot again selects the other - nothing is ever unreachable.

### Internal

- Click/pick/renderer-slot/mesh-failure diagnostics now log to stderr
  (one line per click; detailed dumps only on misses) - field reports of
  "can't click X" are now self-explanatory from the log.

## [0.9.1] - 2026-06-06

Bugfix release - the first finds of the post-0.9.0 field-testing phase.

### Fixed

- **Push/pull works on interior and pocketed faces.** The outward
  direction came from a bounding-box heuristic that was exactly backwards
  for hollow bodies: cavity walls no-opped entirely, pocket floors
  pushed/pulled inverted. The face normal OCCT reports is already
  outward-corrected, so the heuristics (all three generations of them)
  are simply gone.
- **No more slightly-crooked "snapped" lines.** Directional sketch
  inferences (perpendicular / parallel / tangent / axis / angle) could
  place an endpoint a hair off-axis, producing lines 1° off horizontal
  that every later inference then aligned to. An inferred segment within
  ~4° of an axis now collapses exactly onto it (and back onto the grid);
  genuinely slanted inferences are untouched.

### Added

- Vector logo drafts (full-colour + mono engrave variant) in `docs/`.

## [0.9.0] - 2026-06-06

Feature-complete for the original vision: from here to 1.0 is polish and
field testing.

### Added

- **SVG import** - two ways in. The sketch toolbar's **Import SVG** tool
  places artwork interactively: live ghost preview of the actual paths at
  the cursor, width in mm, 90° rotation, click to stamp, **Backspace to
  remove the last placement** (also works in the Text tool). Or
  **File → Import → SVG** for the quick path: the file lands as a named
  sketch on the ground plane at natural size. Paths, shapes, transforms,
  groups and viewBox all handled (vendored nanosvg); imported outlines
  form true closed regions - extrude a logo or engrave it onto a
  cylinder. Stroke-only SVGs import as open centrelines (no regions);
  convert strokes to paths for full geometry.
- **Region-granular selection everywhere** - box-select now picks up the
  individual closed regions inside the rectangle (same as Ctrl+clicking
  each one), so multi-shape sketches get the same tools and the same
  correct extrudes as single picks. **Ctrl+click toggles**: clicking a
  selected region deselects it. Selected regions render with a
  **translucent fill** (hover gets a lighter wash) so the selection reads
  as surfaces, not outlines.
- **Multi-island extrude** - extruding a whole sketch (or a box-selected
  set) now groups closed wires even-odd by containment: every island
  extrudes with its proper holes. Previously the largest outline
  swallowed every other wire as a "hole", which fed OCCT inverted
  geometry and produced non-manifold bodies on SVG/text sketches. The
  parametric rebuild path uses the same construction, so reloaded
  extrudes reproduce exactly.

### Changed

- **"Project Sketch" is now "Projection"** - the noun reads one way.
  Projection scoping (click regions in the viewport while the panel is
  open) is mentioned in the tooltip so it's discoverable.

### Fixed

- **Projection of regions with several holes** failed with a misleading
  "sketch must land fully inside the face" message - a six-bladed logo
  couldn't engrave. The face assembly now builds each projected wire
  independently and subtracts holes with a boolean, which needs no wire
  winding coordination.
- **Multi-island and multi-region extrudes swept in the wrong direction**
  (flat "2D projection" bodies) when the sketch plane contained the world
  Z axis - compound profiles fell back to a default direction instead of
  the profile's own normal.
- **SVG circles vanishing from region detection** - SVG paths legally
  contain zero-length curve segments at joints; one zero-length sketch
  line made the wire builder silently discard the whole loop. Degenerate
  segments are now scrubbed at import AND skipped by the wire builder, so
  affected sketches heal on load.
- **Zoom stutter on dense scenes** - every scroll tick ray-cast the whole
  document to find the zoom focus; it now reuses the hover pick.
- **Saving while a tool preview was live** could crash, and silently
  persisted the preview body into the project file. Autosave now waits
  for tools to close; a manual save cancels live previews first.

## [0.8.5] - 2026-06-06

### Added

- **Project Sketch onto Face** - pick a body face → **Project Sketch** →
  the chosen sketch's regions project onto the face along the sketch's
  normal and **engrave** (cut in) or **emboss** (raise out) to a depth.
  The projected outline is rebuilt on the target face's own surface, so
  the result follows the curvature exactly - wrap a logo or label onto a
  cylinder. Scope it live: with the panel open, click sketch regions in
  the viewport to project only those (Ctrl+click adds; click empty space
  for all); clicking a region also picks its sketch. Depth is measured
  along the projection direction, like a stamp pressed straight in.
  Sketches that hang off the face are refused cleanly. Parametric and
  reload-editable.
- **Text in sketches** - a **Text** tool in the sketch toolbar inserts
  real TrueType outlines (three bundled fonts: JetBrains Mono, DejaVu
  Sans, DejaVu Serif) as ordinary sketch geometry: letters form closed
  regions with proper holes, so they extrude, push/pull, and project like
  anything drawn by hand. Letter height is the measured capital height in
  mm. A dashed preview box with a baseline follows the cursor before
  placing; rotate in 90° steps from the popup - the default orientation
  reads upright in the current view. Glyph outlines stay out of the way:
  no vertex markers, no snap/inference grabbing, no welding new lines
  onto letter points.
- **Per-region extrude** - click one closed region of a sketch (a single
  letter, the circle inside a rectangle) → **Extrude From** extrudes just
  that region; Ctrl+click several regions to extrude them together. A
  whole-sketch selection still extrudes the full profile.

### Fixed

- **Region picking respects nesting** - clicking anywhere inside a closed
  region now selects exactly that region; previously only a click near
  the region's centre worked, and clicks near edges selected the
  surrounding sketch. Strict containment beats boundary proximity, and
  the smallest containing region wins.
- **Concurrent tool previews no longer corrupt each other** - starting
  any interactive operation now cancels whichever other preview is live
  (and vice versa). Previously, cancelling a tool while another preview
  ran on the same body could leave phantom geometry on the body with no
  history step to undo it.
- Region detection is cached - hovering sketches with many curves (text,
  dense profiles) no longer recomputes the region layout every frame.
- **Windows packages now include the bundled fonts** - the UI font
  rendered as a fallback on Windows because the assets folder was never
  staged into the zip/installer.

### Internal

- The Linux AppImage now bundles the executable's full shared-library
  closure (minus the system GL/X11 layer) instead of a hand-maintained
  list - new library dependencies can no longer ship missing.

## [0.8.4] - 2026-06-06

### Added

- **Scale Face.** Select a flat end face → **Scale Face** → the body
  re-slopes toward a scaled copy of that face's profile. Defaults to the
  whole body following from its base (scale a box top → frustum, height
  unchanged); dial the length down for a localized blend, switch to Extend
  mode to add a tapered tip instead. **Non-uniform scaling** via two
  in-plane sliders or by **dragging the on-face arrow handles** (red/blue,
  live percentages); a Uniform checkbox links them. >100% flares. The
  winglet op: pinch a wing-tip profile and the skin follows. Fully
  parametric and reload-editable.
- **Startup splash screen** - the blank window during long project
  auto-opens is now a branded loading screen with live status.
- **Application icon on Windows** - embedded in the exe (Explorer,
  installer) and set at runtime (taskbar); X11 docks get it too.

### Changed

- **Sketch inferences keep their hands off the cursor**: directional snaps
  (perpendicular / parallel / tangent / 15° increments) are capped at
  ~1.5 mm of actual cursor deviation - their angular tolerances used to
  make capture distance grow with line length.
- Dashed inference guides extend past the anchor end only, so the
  endpoint marker at the cursor stays visible.
- The **Delete key** removes selected construction planes and axes (same
  as the Items panel's right-click).
- The Taper panel explains the kernel's face-type limit (flat /
  cylindrical / conical walls only) and points freeform cases to Scale
  Face.

### Fixed

- Two dangling-lifetime bugs producing impossible geometry: the first
  polygon per session came out scrambled (vector reallocation invalidated
  the centre pointer - also shipped in 0.8.2's notes, fully resolved
  here), and Scale Face stopped working entirely while drawing a "red
  line to infinity" (reference into a temporary plane → garbage axes).

## [0.8.3] - 2026-06-06

### Added

- **Taper Face.** Select one or more faces of a body → **Taper** (Face
  Operations) → tilt them about the body's base with a live-preview angle
  slider (−45° to +45°). A cylinder wall becomes a cone; a box's sides
  become a pyramid frustum. Pull axis is automatic (cylinders and cones
  draft along their own axis; flat faces pick a sensible upright) with
  manual X/Y/Z override and a flip-base option for which end stays fixed.
  The panel reports live whether the preview is working, with guidance when
  a face/axis combination can't be drafted. Fully parametric: undoable,
  saved, re-editable after reload.

### Fixed

- **STL exports now stand upright in slicers** - the Y-up scene rotates to
  the Z-up convention on export (a proper rotation, not a mirroring axis
  swap), matching what STEP export already did.

## [0.8.2] - 2026-06-05

The dogfood release: ten fixes straight from real from-scratch modeling
sessions.

### Fixed

- **First polygon per session came out scrambled** - vertices missing their
  centre offset or landing ~10²⁶ mm away. A dangling pointer into the
  sketch-point array across a reallocation; an undo retained the grown
  capacity, which is why retrying the same clicks always worked.
- **Arc tool committed on the wrong side of the chord, seemingly at
  random** - the mid (bulge) click was discarded after computing the
  centre while everything downstream sweeps CCW start→end. Endpoints are
  now stored in the order whose sweep passes through the clicked bulge.
- **Sketch-on-face landed the camera on the wrong side** for faces whose
  stored normal points into the body (narrow side faces) - the camera now
  stands off on the face's outward side.
- **The sketch grid vanished when zooming in** - the fade was centred on
  the orbit target, which cursor-zoom walks away from; it now centres on
  the view ray's intersection with the grid plane.
- **Construction axis from a planar face** fires from the face centroid
  instead of a corner (the surface's parametric origin).
- **Polygon dimension popup rendered half cut-off** until typing forced a
  re-measure (wrapped text inside an auto-resizing window).
- Inference guide label no longer sits on top of the measurement readout
  on short lines.

### Changed

- **Ctrl+Z during an in-progress sketch placement cancels the shape being
  drawn**; committed elements undo on the next press.
- **Backspace removes the last spline control point** during placement
  (cleaning up its dot unless something else uses the point); Esc on an
  in-progress spline removes all its placed points.
- **Picking a snap-grid step closes the snap popup** - no click-away
  needed before resuming drawing.

## [0.8.1] - 2026-06-05

Section View actually works out of the box.

### Fixed

- **Section View default plane** was the ground plane with its normal up -
  enabling it clipped everything above the floor, showing only the bottom
  face. Default is now a vertical (front) plane, and toggling Section View
  on auto-aims the cut through the centre of the visible bodies.
- **Edge wireframes now clip with the section plane** - previously the full
  body's edge overlay ghosted through the removed half.

### Changed

- The Section View panel moved to the top-centre of the viewport (it was
  pinned top-right, hidden behind the Items/Properties panels) and gained an
  **Exit Section View** button (Escape also exits).
- Offset is a slider (−100 to +100 mm; Ctrl+click to type exact values
  beyond the range).

## [0.8.0] - 2026-06-05

The "threads and curves" release: real modeled ISO threads with a validated
cutting engine, a working spline tool, and a section view for looking inside
parts without cutting them.

### Added

- **Threads.** Select a cylindrical face (rod or hole) → **Thread** → ISO
  coarse defaults are pre-filled from the diameter; pitch, depth, length and
  handedness are editable. Threads are real cut geometry - they export to
  STEP/STL and survive project reload as an editable parametric step.

  **How the cutting works:** a fast single-tool pass handles clean cylinders;
  anything harder (interrupted or partial cylinders) falls back to a
  turn-by-turn engine that cuts one thread turn at a time and **validates
  every cut** - removed volume plus classifier probes for groove depth,
  crest integrity, and full groove width - before accepting it. Two
  complementary cutter families (square-ended bands for whole/holed rods,
  tapered tools for split halves) are selected automatically per body. A cut
  that cannot be verified is skipped or the whole operation fails cleanly -
  threads can no longer produce garbage solids or crash the app.

  **Workflow rule - apply threads LAST.** Modeling operations on a threaded
  body (push/pull, boolean, split) are refused with guidance: delete the
  Thread step in History, make the change, then re-apply the thread (the
  step is parametric, so re-applying is a couple of clicks). The Thread
  panel states this.

  **What threads handle today:** plain rods, chamfered rods, rods with
  transverse holes, internal threads in holes, and lengthwise-split halves
  (split first, then thread each half). **Known limitations:** slots crossing
  the threaded length can leave gapped turns near the slot (failed cuts are
  skipped honestly, never garbled); threading long or interrupted rods takes
  up to a minute - every turn is being individually verified; the
  "operation refused on threaded body" message currently only appears in the
  console log.

- **Spline sketch tool - now real geometry.** Previously the spline drew a
  display-only polyline that couldn't extrude. Now: smooth centripetal
  Catmull-Rom curves that follow your clicks live, close into extrudable
  regions (click your first point to close, your last point or Enter to
  finish open), chain with lines and arcs into mixed profiles, and feed
  extrude/revolve/loft with exactly the curve you see - renderer and
  geometry sample the same function.
- **Section View** (View menu). A render-only clipping plane: pick a world
  plane or any construction plane, drag the offset, flip sides. Bodies open
  up visually with interior lighting and exact intersection curves traced on
  the cut - inspect thread profiles or wall thickness with zero booleans and
  zero risk to the model.

### Changed

- **Push/pull on dense bodies** (threaded rods and anything else past ~250
  faces) shows a tinted ghost of the tool volume during the drag and runs
  the real boolean once on release - live dragging no longer freezes the
  app for seconds per frame.
- Boolean cuts inside the thread engine run with OCCT's parallel mode.

### Fixed

- Threads no longer produce "stacked poker chip" bodies, inverted cuts,
  uneven groove widths, or blunt unfinished groove ends at the rod faces -
  the validated per-turn engine rejects every one of these (each was
  reproduced and beaten during development).
- Two segfault classes traced to unvalidated thread cuts reaching the
  tessellator are gone with their cause.

## [0.7.0] - 2026-06-04

The "real parametric CAD" release: a reopened project is no longer a frozen
replay - its history comes back **live and editable**.

### Added

- **Cross-session parametric editing.** History steps reload as their real,
  re-editable operations instead of baked snapshots: **Pattern** (count,
  spacing, angle, axis), **Extrude** (distance, draft), **Push/Pull** -
  sketch-region *and* bare-face targets - (distance), **Revolve** (angle,
  axis), **Fillet** (radius), **Chamfer** (distance), **Shell** (thickness,
  preserved openings), **Cylinder resize** (diameters), and **construction
  plane/axis creation** (undo/redo with stable ids). Sketch-sourced profiles
  re-derive from their sketch; edges and faces persist via a new
  sub-shape-identity scheme and survive reloads exactly.
- **Geometric edge re-binding.** Editing an upstream feature regenerates the
  body - downstream fillets/chamfers now re-locate their edges on the new
  shape by carrier geometry (same line/circle), so fillet→chamfer chains
  survive re-edits. A genuinely consumed edge still fails loudly rather than
  blending the wrong one.
- **Recompute failure handling.** A step that can't recompute is suspended
  with an explanation in the History panel and comes back automatically when
  the upstream edit is reverted; an edit the operation itself can't build
  (fillet radius larger than its host) snaps back to the last working value
  and leaves the model untouched.
- **Radial pattern around construction axes** - the rotation-axis dropdown
  lists every construction axis (plus world X/Y/Z), taking both direction and
  origin from the axis.
- **Editable cylinder-resize step** - diameter field(s) in Properties.
- **Editor ergonomics** - Enter commits a parameter edit; the History panel
  pins Apply below a scrollable parameter area; interactive fillet/chamfer
  re-edit (select a blend face → *Edit Fillet*) previews the full downstream
  replay live.

### Fixed

- **Loft with ring profiles forms tubes** - inner boundaries loft into
  channels and are cut from the outer body; loft and revolve both pick the
  outermost sketch region instead of an arbitrary one.
- **Revolve popup defaults to "Sweep Sketch profile"** when a sketch is
  selected (previously stayed on Rotate Body and committed a snapshot step).
- **History fidelity across saves**: nine operations saved empty body diffs
  (pattern, loft, sweep, copy, boolean, shell, cylinder-resize, align,
  snapshot transforms) making their reloaded steps un-undoable; re-saving a
  reloaded project no longer collapses its history; revolve steps now record
  their diff at all.
- **Autosave can no longer truncate history** - it holds off while you're
  below the history tip (mid-undo), and Close Project routes to the explicit
  prompt instead of quietly saving a gutted file.
- **Close Project clears the viewport fully** - construction planes/axes no
  longer linger as unclickable ghosts.
- Emptied sketches leave the Items panel on finish.
- Fillet/chamfer drag quantises to the displayed 0.1 mm (an on-screen "2.0"
  no longer stores 1.9948).
- **Windows build restored** (broken since 0.5.2 by a POSIX-only include).

## [0.6.3] - 2026-06-02

### Added

- **Construction axes brought to parity with construction planes.** A new
  contextual **"Add Axis…"** dropdown in the Tools panel creates axes from the
  current selection, each resolving to an (origin, direction) the host computes:
  - **From cylinder axis** - a cylindrical face's centreline
  - **Along edge** - a straight edge
  - **Through two vertices**
  - **Normal to face** - a planar face's normal
  - **Intersection of two planes** - computed via `IntAna_QuadQuadGeo`

  The plain Construction Axis button also auto-defaults to the right mode for
  whatever is selected.
- **Flip Direction for axes** - `Document::flipAxisDirection`, available from
  the Items-panel axis context menu and the Properties panel.
- **Axis Properties readout** - a selected axis shows origin / direction /
  length, plus a Flip button.

### Fixed

- **Axis transforms are now undoable across the board.** A new
  `AxisTransformOp` (before/after origin + direction) is wired into the axis
  gizmo's move branch, so `Ctrl+Z` reverts axis drags - the same fix
  `PlaneTransformOp` brought to planes.

## [0.6.2] - 2026-06-02

### Added

- **Construction planes completed into a full datum-creation system.** New
  creation modes surfaced contextually behind a single **"Add Plane…"**
  dropdown that only lists what the current selection supports: Midplane
  (centred between two parallel planes/faces), Normal to axis/edge, Tangent to
  cylinder, Perpendicular to cylinder axis, and Through cylinder axis
  (longitudinal). All reduce to "plane with normal N through point P"; the host
  computes (N, P) from the selection.
- **Flip Normal** for planes (`Document::flipPlaneNormal`) with a visible
  normal stalk drawn by `PlaneRenderer`, plus a **Rotate/hinge about axis**
  popup (hinge = plane U/V, a construction axis, an edge, or a cylinder
  centreline).
- **Undoable plane transforms** via `PlaneTransformOp`, wired into the plane
  gizmo and the rotate-about-axis Apply.
- **Plane Properties readout** - origin / normal / in-plane-X / tilt (user
  Z-up), with Flip and Rotate buttons.
- **Construction Axes** (new datum type) and **Revolve** (profile around an
  axis, 0–360°) folded in under this release.

### Fixed

- **Coplanar pick tie-break** - a construction plane sitting on a body face no
  longer steals the click; the face wins ties so coplanar faces stay
  selectable (`Picker.cpp`). The sketch path is untouched.

## [0.6.0] - 2026-06-02

### Added

- **Construction planes as first-class document objects.** Create planes via
  the Construction Plane popup (XY / XZ / YZ in user-Z-up convention, plus
  Parallel-to-Face) with a live preview, an offset slider, and a typeable
  `Rotate by N° around X/Y/Z` field. Planes survive history reload and
  render as translucent blue quads with a darker border. Selected planes
  switch to a warm amber highlight. Hidden while sketching in ortho so the
  drawing canvas stays clean.
- **Click-selectable planes.** Picker hit-tests every visible plane after
  bodies; a closer plane wins. Selection routes through a new
  `SelectionType::Plane` entry; the Tools panel switches to a Construction
  Plane group with Sketch-on-Plane / Move / Rotate.
- **Move + Rotate gizmo on planes.** Same gizmo handles that move sketch
  planes today, now for construction planes via a new `m_planeGizmoDrag`
  list. Translate dollies the plane along world axes; Rotate spins around
  the plane's own origin. Auto-armed during the placement popup, opt-in
  via W/E (or the toolbar Move/Rotate buttons) after commit - so a plane
  click alone just highlights.
- **Sketch on Plane.** The Tools panel exposes "Sketch on this Plane"
  when a plane is selected, routing through the same enter-sketch path the
  XY/XZ/YZ start-sketch actions use, just with the plane's stored
  `gp_Pln` as the host.
- **Plane gizmo readouts.** Cursor-pinned amber pill during a plane drag:
  `Δ N.NN mm | Origin M.MM mm` for Move (left = this drag, right =
  signed distance from world origin along the plane's normal), `N.N°
  about X/Y/Z` for Rotate. Both respect the corner-widget snap step.
- **Finer rotation snap for planes.** Rotation snap is 5° (hard) / soft
  15° while dragging a plane, versus the body/sketch 15° / soft 45°.
  Plane orientation is often a precise angle (15° chamfer-line, 23° draft)
  that the looser body snap fought against.
- **Plugin render-pass invocation.** `Application` now iterates registered
  `RenderPassContribution` entries each frame, after the grid/background
  and before the body/edge pass. Each pass's `initialize()` runs once on
  the GL thread. ConstructionPlanePlugin uses this to own its
  `PlaneRenderer` end-to-end (no more `m_planeRenderer` in Application).
- **`PluginContext::isInSketchMode()`** exposes the host's sketch-mode
  state so plugins can suppress visual decorations during sketch-edit.

### Changed

- **Construction-plane orientation in Z-up.** "XY" plane (the popup's first
  radio) is now the floor - normal = world +Y, offset slider drives height.
  "XZ" is the front wall, "YZ" the side wall. Reads naturally in the user's
  Z-up convention.
- **Body Dimensions section in Properties is read-only.** The editable
  dim fields moved into the Scale gizmo popup, which now has a **% / mm**
  toggle. In mm mode the X/Y/Z inputs pre-fill from the body's live bbox
  extents (Z-up); typing applies a per-axis scale anchored at bbox-min so
  the body grows along +axis only. % mode keeps the centre-pivot
  multi-axis scale.
- **Push/Pull snaps to the corner-widget grid step.** Drag the arrow,
  type a distance, or move the slider - all snap to 0.1 / 0.5 / 1 / 10 mm
  (whatever the snap widget says). Toggling snap off mid-drag immediately
  frees the distance back to fine values.
- **Fillet / Chamfer readout pinned to the cursor.** Arrow + handle still
  come out of the edge; the mm pill now sits 14 px right of the mouse
  (same UX as the arc-angle preview) instead of floating at the edge
  midpoint where your eye has to track it.
- **Toolbar grid-step row removed.** Snap on/off + step are exclusively
  the corner widget next to the ViewCube. Duplicate grid rows in the
  sketch and body toolbar groups were removed.

### Fixed

- **Plane gizmo drag no longer pushes a phantom `TransformOp` with
  `bodyId = -1`.** Previous code reached the single-body commit branch
  with `nBodies = 0` for plane-only drags, pushing a bad op that crashed
  the next launch with `Body not found: -1`. New `planeOnly` branch
  short-circuits the body/sketch commit paths since plane drags already
  write through `Document::setPlane` during the live drag. Also added a
  defensive `Document::putBody` reject for `id < 0` and a try-catch
  around the full-rebuild loop so a corrupt project can still load.
- **Construction-plane offset slider** now syncs with the live preview
  plane each frame - gizmo-driven moves update the value rather than
  leaving it stuck at zero.
- **Single rotate readout per drag.** The body/sketch rotate °-label was
  appearing alongside the plane-aware cursor-pinned pill, showing two
  different snapped values. The body/sketch readout now skips when only
  a plane is in the drag.
- **Arc angle preview readout matches the snap policy.** Reads the same
  rounded value the cursor will actually land on.

## [0.5.2] - 2026-06-01

### Added

- **Editable body dimensions in the Properties panel.** Selecting a single body
  shows X / Y / Z extent fields (Z-up convention - X/Y the floor axes, Z the
  height). Type a new value to scale the body along that axis, anchored at its
  bbox-min corner so growth is along +axis only.
- **JetBrains Mono bundled for the UI font.** Slashed zero, distinct 0 / 8 / B
  glyphs - fixes the "is that a 0 or an 8?" reading problem on the default
  ProggyClean. ~270 KB in the AppImage; loaded from
  `share/materializr/fonts/JetBrainsMono-Regular.ttf` at startup.
- **Cursor-aware mouse-wheel zoom.** Scrolling now dollies toward whatever the
  cursor is over (ray-pick onto geometry, fallback to a target-plane projection
  over empty space). Solves the "can't zoom into a small off-origin object
  without a pan-zoom-tilt dance" problem.
- **`F` key = frame selection.** Hit `F` to fit the camera to the selected
  bodies, or to all visible bodies if nothing's selected. Standard CAD shortcut;
  suppressed in sketch-edit and while typing into a text field.
- **Arc tool: live sweep angle readout + 15° snap.** While placing the third
  click, the cursor shows the inferred sweep (e.g. `90.0° (¼)`, `180.0° (½)`),
  pinned 14 px right of the cursor. Within ±5° of a 15° multiple the cursor
  jumps to the exact apex via `d = (L/2)·tan(θ/4)` - same side of the chord
  preserved, no flipping. Snap defers to the global snap toggle.
- **Angle constraint dimension arc + label.** The Angle constraint between two
  sketch lines now renders a SolidWorks-style arc at the intersection vertex,
  with a `°` label hugging the outside of the arc midpoint. Auto-detects the
  vertex from the closest endpoint pair (handles loose Coincident pairs).
- **Bold push/pull, extrude, fillet, chamfer arrows.** The dim-arrow style for
  active body operations is now amber (255, 200, 60) with a black halo, 3 px
  line, ~2× larger arrowhead, and an amber border on the mm/° label - readable
  against any body colour. Sketch inferences and the move-gizmo readout keep
  the lighter style.

### Changed

- **Snap on/off + step are now exclusively the corner widget** next to the
  ViewCube. Removed the duplicate checkboxes from the Settings dialog and from
  both Toolbar groups (sketch + body). Threshold slider stays in Settings.
- **Body dimension bbox + Measure tool bbox use `AddOptimal`.** Analytic bounds
  rather than tessellation + per-face Tolerance padding: a Ø80 cylinder reads
  exactly `80.000 / 80.000 / 20.000` instead of `80.007 / 80.005 / 20.010`.
- **Move-gizmo readout reports the body's bottom along the up axis** rather
  than its centre. A cylinder sitting on Z=0 now reads `Z 0.00` (drag up 10 mm
  → `Z 10.00`) - matches what the user sees on the grid.

### Fixed

- **Sketch push/pull no longer accumulates banding on the vertical wall during
  the slider drag.** `Document::removeBody` now publishes `BodyRemovedEvent`,
  and `Application` listens to drop the renderer's mesh + edge slots
  immediately. Previously each preview-undo deleted the body from the document
  but left its mesh in the ShapeRenderer until the next full rebuild - N
  overlapping prism previews stacking up during a drag.
- **Push/Pull on a free-floating sketch no longer marks every invisible body
  dirty every frame.** The missing-slot loop now restricts itself to visible
  bodies, so a 100+ body project doesn't burn re-tessellation budget on hidden
  geometry.
- **Snap-widget click bleed-through.** The corner widget now uses manual
  hit-testing (ViewCube pattern) and publishes its hover state to the
  viewport input gate, so clicking the widget opens the popup instead of
  starting a sketch line beneath it.
- **Snap-widget layout-cursor pollution.** Setting changes via the corner
  widget no longer make subsequent items render directly under the button -
  `InvisibleButton + SetCursorScreenPos` was tripping ImGui's
  boundary-extension assert; replaced with `IsMouseHoveringRect`.

## [0.5.1] - 2026-05-31

### Added

- **v3 project file format - `.materializr` files are ~5× smaller.** Binary
  BREP via OCCT's `BinTools` (no display triangulation), gzip-wrapped at max
  compression, and a length-prefixed `PARAMS_LEN` block for op-parameter
  blobs so a single op can carry multiline / arbitrary content. The reader
  auto-detects v2 vs v3 by the gzip magic + header version; old files load
  unchanged, new saves write v3. A real-world 16 MB project saves at ~3 MB
  in v3.
- **Constraints panel on the live sketch.** Selecting a sketch (or any
  region of one) outside sketch-edit shows every constraint in the
  Properties panel:
  - Distance / Radius (shown as Ø diameter) / Angle constraints get inline
    text editors that commit on Enter or focus-out.
  - Non-dimensional constraints (Horizontal, Parallel, Coincident, etc.)
    appear as muted bullet rows so you can see what's applied.
  - Edits run the solver immediately and push a `SketchEditOp` covering
    before+after onto history (undoable).
  - Works across sessions - operates on the live sketch, not historical
    snapshots.
- **History → Properties editor survives reload.** `SketchEditOp` now
  serializes both before+after sketch snapshots into the project file's
  per-step params blob. On load, the rehydrator reconstructs a real
  `SketchEditOp` (binding to the live sketch by id) instead of a
  parameterless `ReplayOp`, so clicking a sketch-edit step in History on
  an old project still surfaces editable constraint values.

### Changed

- **`Sketch::setCircleRadius` / `setArcRadius`** mutators on Sketch - the
  constraint solver now actually writes the constraint value back into the
  circle/arc geometry when a Radius constraint applies, instead of treating
  Radius as "informational only" (the previous comment in the solver). So a
  Radius constraint set to 30 mm now produces a 30 mm circle, not a 30-mm-
  labelled 130-mm circle.
- **Taskbar icon resolves correctly under Dash-to-Panel / GNOME.** The GLFW
  window now sets `WM_CLASS = "Materializr"` (X11) and `app-id =
  "Materializr"` (Wayland) via `glfwWindowHintString`, and the bundled
  `.desktop` includes `StartupWMClass=Materializr` so the running window
  matches its launcher entry. Without these, GLFW defaulted to `glfw` and
  Dash-to-Panel showed a generic blank.

### Fixed

- **Document::findSketchId(Sketch*)** helper added so callers can do a
  reverse lookup from a held `shared_ptr<Sketch>` back to its document id -
  used by `SketchEditOp::serializeWithDocument` to stamp the live id into
  saved snapshots.
- **Parser refactor**: extracted `parseSketchBody(istream, Sketch&,
  endTok)` out of the existing `readSketch` so the same parser serves both
  top-level sketches and embedded SketchEditOp snapshots. No behavioural
  change for v2 files.

### Known limitations

- **Downstream ops don't auto-cascade yet.** Editing a sketch's constraint
  resizes the sketch correctly, but an `ExtrudeOp` / `PushPullOp` /
  `FilletOp` that consumed that sketch (or its resulting body) doesn't
  automatically re-execute. The body that came from the old sketch keeps
  its old shape until you redo the op manually. Tracked as task #98
  "replay-on-sketch-edit"; the toponaming work needed to safely re-run
  fillets etc. is being treated as its own future release.

## [0.5.0] - 2026-05-31

### Added

- **Loft plugin.** New solid op that morphs between two closed sketch
  profiles via `BRepOffsetAPI_ThruSections`. The plugin contributes a "Loft"
  button to the Sketch panel AND the Region panel - select two whole
  sketches or two regions on different sketches and click. With only one
  selected, a non-modal banner nudges you to Ctrl-click a second profile
  (the previous modal version blocked viewport picks). On click with two
  selected, a popup opens with **Solid / Shell**, **Smooth / Ruled**, and
  **Reverse profile B vertex order** toggles, each re-pushing a live preview
  `LoftOp` onto history; Apply commits, Cancel/Esc undoes the preview.
  Tooltip explains the "parallel-plane assumption" so users understand why
  orthogonal-plane lofts produce a pyramid-tent surface.
- **Sketch-as-construction-plane** workflow. A standalone sketch can now
  serve as a movable construction plane:
  - The viewport picker reaches sketches via either their closed-region
    interior (`SelectionType::SketchRegion`) or any edge (`SelectionType::
    Sketch`) - open profiles like an arc or a spline are now selectable too.
  - Box-select also captures sketches by projecting their points to
    screen-space.
  - When a sketch is selected outside ortho / sketch-edit, clicking **Move**
    or **Rotate** in the Tools panel arms a Move/Rotate gizmo centred on
    the sketch's bbox centroid. Dragging mutates the sketch's plane (and
    its geometry rides along) via a new `SketchTransformOp`, snapshotted
    for undo. A three-input X/Y/Z popup offers exact translations.
  - Selection-change disarms the gizmo automatically, so picking a sketch
    just surfaces the toolbar options first - no surprise gizmo on top.
- **Construction Plane popup.** Replaces the no-op New Construction Plane
  button: a live-previewed popup with **XY / XZ / YZ** radio buttons, an
  optional **Parallel to selected face** mode (auto-enabled when a planar
  face is in the selection), and an **Offset** slider that pushes the plane
  along its normal. Backed by `ConstructionPlaneOp` on history. (Plane
  rendering in the viewport + Items-panel listing remain a TODO - for now
  use the sketch-as-plane workflow above.)
- **Editable dimension constraints from the History panel.** Clicking a
  sketch-edit step in History now shows every Distance / Radius / Angle
  constraint with inline `InputDouble` fields (diameter for radius,
  matching the in-sketch popup). Typing a value re-solves the snapshot
  immediately; Apply Changes propagates it through `editStep`. Non-
  dimensional constraints (Horizontal, Parallel, …) appear as read-only
  rows.
- **Snap-grid corner widget** next to the ViewCube. Small square showing
  the current grid step (0.1 / 0.5 / 1 / 10 mm). Solid-blue border when
  snap is on, faint grey when off. Left-click opens a Snap & Grid popup
  (snap toggle + step buttons); right-click quick-toggles snap. Every
  change persists to `settings.cfg`, so the choice survives launches.
- **Persistent snap & grid settings** (`snapToGrid`, `sketchGridStep`)
  written to the same `~/.config/materializr/settings.cfg` as the other
  preferences, round-tripping through the JSON import/export path too.
- **App icon + banner.** Replaced the placeholder "C" SVG with the real
  M-cube `icon.png`, resized to 256×256 + 512×512 hicolor sizes by
  ImageMagick during the Docker build. `banner.png` lives at the repo
  root for the GitHub social-preview image.

### Changed

- **Sketch on XY / XZ / YZ now produce visibly distinct camera views.**
  `alignCameraToActiveSketch`'s continuity-projection used to snap the up
  vector to the same in-plane axis for both XY and XZ when starting from
  an empty viewport, making them indistinguishable. The three explicit
  toolbar entry points now prime the camera up with the canonical
  Top / Front / Right axis before entering, so the projection lands on
  the right `faceY` for each.
- **Gizmo readout shows the dragged axis** and matches the Z-up user
  convention (red = X, green = Z, blue = Y) instead of the world internals.
  Translate label leads with the axis letter and the coord tuple is
  re-ordered to `(user X, user Y, user Z)`. Rotate label does the same
  for its axis letter.
- **Gizmo translate snap is now absolute-position** (pivot lands on grid
  intersections) instead of delta-snap. Matches the rest of the app's
  grid-snap semantics; off-grid starting positions jump onto grid on the
  first qualifying drag. Rotate snap is hard 15° when snap-to-grid is on,
  free with a 7° soft-snap near 45° when off.
- **Gizmo dimension line draws from the world origin** to the current
  pivot, with the absolute coords in the label - easier to read "where
  is this now" than "how far did I drag this".
- **Gizmo hides during any interactive op** (Push/Pull, Loft, Construction
  Plane, Pattern, Shell, Resize, sketch-edit, …). Previously the rotate
  gizmo stuck around on top of those popups' previews.
- **Toolbar tooltips wrap across multiple lines** instead of running off
  one line. Long blurbs (Loft, Move/Rotate on sketches, the parallel-plane
  caveat) now read as paragraphs.
- **Sketch selection highlight covers open profiles.** `SketchRenderer::
  renderSketchHighlight` walks every primitive (lines / circles / arcs /
  splines / polygon edges) in solid yellow at 4 px when a whole sketch is
  selected, so an arch or open polyline lights up the same way a closed
  region does.

### Fixed

- **Vertical / open sketches were unpickable** in the viewport. Two causes:
  the picker only tested closed regions, and the body-vs-sketch occlusion
  rejected sketches lying on a body face because the mesh-triangle hit and
  the analytical plane hit can disagree by microns. Picker now falls back
  to an edge-distance test (returns the parent sketch as `SelectionType::
  Sketch`) and the occlusion threshold loosened to `max(0.5 mm, 0.5 %
  view-distance)` with an automatic source-face exemption.
- **Push/pull on a reloaded sketch around an existing hole** produced a
  solid bar instead of a tube. `Sketch::buildRegions` now grafts inner
  wires from the source face onto each sketch face whose outer wire fully
  contains them, fixing BOPAlgo not partitioning when edges don't intersect.

## [0.4.0] - 2026-05-30

### Added

- **SketchUp-style drawing-time inferences.** While you place sketch points,
  ghost guide lines show what the cursor is aligned to and the cursor snaps to
  that alignment - without leaving any persistent constraint behind. Seven
  inference kinds: endpoint (yellow square), midpoint (cyan triangle), on-line
  (lavender diamond), axis-from-point red horizontal and green vertical
  dashed guides, perpendicular-to-previous (orange dashed), and parallel-to
  -previous (magenta dashed). When two inferences fire at once (e.g. the line
  is perpendicular to the previous segment AND the cursor's X is aligned with
  an earlier point) the cursor snaps to their **intersection**, which makes
  drawing a square or any axis-aligned closed shape effectively one click per
  corner. Every guide is haloed in black so it stays visible against the
  light-blue sketch face / dark grid backdrop.
- **Auto-close on chain-start.** Clicking back onto the starting point of a
  line chain commits the closing segment and ends placement. Combines with
  the endpoint inference so you don't have to aim precisely - get within snap
  range, click, done.
- **Opt-in formal sketch constraints.** Right-click any selected sketch
  element(s) and a context menu offers "Add Constraint ▸" with seven types:
  Horizontal, Vertical, Coincident, Parallel, Perpendicular, Equal length,
  Fix Position. Items are filtered by selection arity so you only ever see
  options that can actually apply. Once added, a constraint enforces itself
  during subsequent drags (e.g. dragging a Horizontal line can shorten or
  reposition it but never tilt it). Constraints round-trip through the
  project file so they survive save/reload. Geometry you never click a
  constraint on stays totally free - constraints are 100% opt-in.

### Changed

- **No more silent autoConstrain.** Newly drawn lines used to pick up
  invisible Horizontal / Vertical / Coincident constraints based on their
  drawn angle. They no longer do - the inference system above provides the
  alignment help drawing-time, and persistent constraints come only from
  explicit user clicks.
- **Sketch line palette.** Committed sketch lines (lines / circles / arcs) are
  now deep cobalt (was pastel blue, washed out against the sketch face tint).
  Preview lines are bright yellow (was white, indistinguishable from the
  dimension overlay). Dimension overlay stays grey-white. Three colours, three
  clearly distinct meanings.

## [0.3.5] - 2026-05-30

### Added

- **Per-body STL export.** Right-click any body in the viewport or its row
  in the Items panel and pick **Export STL…** to dump just that body to
  a file. The save dialog opens with the body's current name (as shown
  in the Items panel) as the default filename - `<body name>.stl`, with
  filesystem-unfriendly characters (`/ \ : * ? " < > |`) sanitised to
  `_`. Separate from File → Export STL, which still writes every visible
  body to one file; this one is for pulling individual parts out of a
  multi-body project without juggling visibility.

### Internal

- New `Application::exportBodyAsStl(int bodyId)`, called from both
  context menus.
- `ItemsPanel` gained a `setExportStlCallback(std::function<void(int)>)`
  hook so it can route the menu click without depending on the STL I/O
  module directly.

## [0.3.4] - 2026-05-30

Tiny cleanup release - drops scaffolding left over from troubleshooting in
0.3.3 that didn't end up driving any behaviour. No user-facing changes.

### Internal

- Removed the `wasOrtho` flag in `Camera::orbitLevel` (and its `(void)`
  discard). It was captured for an experiment that snapped the orbit
  target to world origin on ortho-exit; the experiment was reverted
  earlier in the same session in favour of preserving the sketch's
  grid-aligned anchor, so the variable served no purpose.
- Removed the `SavedCamera` struct, `m_savedCameraForSketch` member, and
  the `saveCameraInto` helper. The original purpose - restoring the
  pre-sketch camera in `exitSketchMode` - was deleted in 0.3.3 in
  favour of leaving the camera in place. The snapshot was still being
  captured at every sketch entry but nothing read it.

## [0.3.3] - 2026-05-30

A long session of polish: ViewCube redesign + axis triad + roll buttons,
ortho-snap respecting turntable, picker depth occlusion fix, sketch-tool
highlight, polygon preview / rotation / corner-snap, push/pull direction
correction on STEP imports, two-step Escape + Exit-Sketch discard button,
and op-parameter persistence in the project file.

### Added

- **ViewCube overhaul** to match FreeCAD's layout: smaller cube body, four
  cardinal triangle-arrow orbit buttons, two large sweeping corner arrows
  for 90° camera roll around the view axis, a home / reset-view button
  with a house glyph, and a coloured XYZ axis triad that rotates with the
  camera. Triad colours follow the world grid convention (X red,
  Y green = world up, Z blue = world forward).
- **Side-face labels** shortened to `L / F / R / B` so the smaller cube
  reads cleanly; Top / Bottom keep full labels.
- **Roll buttons** (`RollLeft` / `RollRight` actions) rotate the camera's
  up vector 90° around the view direction - a snapped ortho view stays
  snapped but spins in place.
- **Z-up turntable respect on Top / Bottom ortho snap.** The new ortho
  view's up vector is computed from the camera's horizontal forward
  direction so whatever was ahead of you before clicking the face ends
  up at the top of the screen. Front / Back / Left / Right snaps keep
  world +Y up (those are unambiguous).
- **Sketch-on-face turntable + axis snap.** When sketching on a horizontal
  face the projected camera up degenerates; we fall back to the camera's
  forward direction projected onto the plane, then snap to whichever of
  ±faceY / ±faceX is closest, so the sketch view always lands axis-aligned
  but in the quadrant the user was facing.
- **Sketch grid origin snapped to the nearest world-grid intersection**
  projected onto the sketch plane - grid lines coincide with whole-mm
  world positions on the face plane instead of being shifted by the
  face centre's fractional coords. Same snapped point becomes the camera
  target, so an orbit out of ortho pivots around the area you were
  sketching on.
- **Active sketch-tool highlight.** The current tool's button in the
  sketch toolbar gets a 2 px mid-grey (`#808080`) border so it's
  unambiguous at a glance which mode (Line / Circle / Rectangle / Arc /
  Spline / Polygon / Trim) is active.
- **Polygon tool overhaul.** Dimension popup label reads "Sides" (≥3) and
  typing a count + Enter updates the live preview without committing -
  the user can iterate on side count, rotation, and radius before clicking
  to commit. The cursor's direction from the centre sets the polygon's
  rotation so the first vertex lands exactly on the (snapped) cursor -
  same "corner snaps to grid" behaviour as the circle tool.
- **Two-step Escape in sketch mode.** First press cancels just the
  in-progress shape (line mid-stroke, polygon awaiting its second click,
  etc.); second press exits sketch mode entirely.
- **Exit Sketch (discard) button** under Finish Sketch. Rewinds history
  to before the sketch was entered, removes the sketch from the document
  if empty, and exits - leaves the body in its pre-sketch state. Useful
  for bailing on a half-built sketch.
- **Op parameter persistence in the project file.** Each saved history
  step gains an optional `PARAMS "blob"` line; FilletOp, ChamferOp,
  ResizeCylindricalOp, ShellOp, and PatternOp each implement
  `serializeParams` / `deserializeParams` to round-trip their scalar
  inputs (radius, distance, count, axis, origin, etc.). ReplayOp carries
  the blob across save / load so a future edit-after-reload pass has the
  data already on hand. Older project files without `PARAMS` lines load
  unchanged.

### Fixed

- **Picker depth occlusion: clicking edges through a face.** The previous
  view-direction depth tolerance scaled with view distance (4 % then
  0.5 %), which at typical CAD scales let edges of a 1 mm wall on the
  far side of the body remain "clickable through" the front face. Now
  the picker computes the face's surface normal at the hit point and
  rejects edge segments whose signed distance to the face's tangent
  plane is more than 0.3 mm behind the camera-side. The check is
  camera-angle-independent, so a 1 mm wall reads as 1 mm behind whether
  the view is shallow or steep.
- **Edges of small / zoomed-out faces stealing clicks** from the face
  centre. The 8 px edge-promotion threshold is now clamped to ¼ of the
  face's projected on-screen size, so a 20 px face has at most a 5 px
  edge zone (vs every interior pixel previously being within 8 px of
  some boundary edge).
- **Push / Pull direction wrong on STEP-imported horizontal faces.**
  `BRepGProp_Face::Normal` returns the geometric surface normal, which
  on imported geometry sometimes points INTO the body - so push went
  into the solid and pull cut into thin air. Push / Pull now probes the
  body's solid classifier on BOTH sides of the face at 1 mm; if forward
  is inside and back is outside it flips the normal. Same check fires
  for the live arrow display in `beginPushPull` so arrow and extrusion
  agree.
- **Sketch on STEP-imported face plane normal verified by the classifier.**
  Mirror of the push/pull fix at sketch-entry time so the sketch plane
  itself faces outward - fixes the case where push/pull on a sketch
  region had to fight an inverted underlying plane.
- **Orbit out of sketch ortho** resets the camera up vector to world +Y
  (was carrying over the sketch's chosen up, which caused the post-orbit
  view to look rotated / twisted) and preserves the snapped sketch
  anchor as the orbit target so the model stays framed.
- **Exit Sketch leaves the camera where it is.** Previously
  `exitSketchMode` force-restored the pre-sketch camera, yanking the user
  back to wherever they were before they clicked the face. Now exit
  feels like leaving ortho-snap: the area being looked at stays framed,
  only the sketch grid disappears.
- **Trackpad-mode gizmo drag suppressed camera drag.** When orbit and pan
  are both bound to the Left button (trackpad mode), the camera drag
  block fired in addition to gizmo drag - so trying to drag a gizmo
  handle also yawed the camera. The camera drag now checks
  `m_gizmoDragging` first and suppresses itself while the gizmo owns the
  interaction.
- **ViewCube click-through.** The sketch input block now also gates on
  `m_viewCube->wasHovered()`, mirroring the body picker. Clicking a roll
  arrow or face on the cube no longer leaks a line-draw to the sketch
  underneath.

### Changed

- **Side faces of the ViewCube** are labelled `L / F / R / B` (single
  letters) to fit the smaller cube comfortably.
- **`addPolygon`** gained a `rotationRad` parameter so the first vertex
  can be aligned with the cursor direction. Existing callers that don't
  pass it default to 0 rotation as before.

### Internal

- `Operation` gained `serializeParams()` / `deserializeParams()` virtuals
  (empty default). ReplayOp carries the blob across save / load via
  `setStoredParams` / `storedParams()`.
- `ProjectHistoryStep` gained an opaque `params` field. ProjectIO writes
  `PARAMS "blob"` per step when non-empty; load tolerates missing lines.

## [0.3.2] - 2026-05-30

Sketch pattern polish: circles + arcs now actually replicate, the radial
origin picker drops a yellow snap-to-grid dot inside the sketch, and the
whole popup previews live the way the body pattern popup does.

### Added

- **Live preview for sketch patterns.** Each parameter change (count,
  spacing, sweep angle, origin pick) immediately rebuilds the preview
  on the sketch. Apply commits the current state as a `SketchEditOp`;
  Cancel / Esc cleanly restores the pre-popup sketch.
- **In-sketch radial origin picker.** Replaces the coordinate text
  fields. Click *Pick origin in sketch* in the popup, then click in
  the viewport - a yellow dot with `(x, y)` follows the cursor on the
  sketch plane, snapped to the current grid step. Click commits the
  origin and re-previews; Esc bails out of pick mode.

### Fixed

- **Sketch patterns now replicate circles and arcs**, not just points
  and lines. A sketch made of (say) just circles previously patterned
  nothing visible because the apply loop only walked points / lines.
  The whole-sketch fallback (no element selection) now includes every
  primitive type.

### Internal

- Sketch pattern state grows a `before` snapshot + captured involved
  ids; preview frames restore the snapshot then re-apply the
  transform, so previews never accumulate. Commit diffs against the
  same snapshot to build the `SketchEditOp`.

## [0.3.1] - 2026-05-30

Toolbar polish + Linear / Radial Pattern popups + sketch-mode patterns +
Z-up axis labels.

### Added

- **Toolbar tooltips** on every button (built-in tools and plugin
  contributions). Hover for a one-line description. Toggle via
  Settings → General → Interface → Show toolbar tooltips.
- **Linear Pattern popup** (body): pick an axis (X / Y / Z), count, and
  spacing, with a slider that lives-previews each change.
- **Radial Pattern popup** (body): pick an axis, count, total angle, and
  the world-space origin of the rotation axis - interactively by clicking
  a *Pick axis origin in viewport* button which drops a yellow snap-to-
  grid dot on the picker plane (perpendicular to the chosen rotation
  axis). The picker plane is overlaid with a faint grid so the snap
  points are visible.
- **Sketch-mode Linear / Radial patterns.** Same popup style as body
  patterns, without the axis radio (the sketch is on a fixed plane).
  Linear copies along sketch +X by a user-set spacing; Radial rotates
  around a user-supplied sketch-coords (X, Y) origin. Undoable via the
  normal sketch-edit op.
- **Z-up axis convention** in user-facing axis radios (Pattern, Split):
  X = left / right, Y = forward / back, Z = up. The world stays Y-up
  internally; only labels swap.

### Fixed

- **Items-panel visibility, scroll jitter, popup focus** (already in
  0.3.0; called out again here since users reported related cases).
- **Split X / Y / Z axes** now match the Z-up label convention. *(Note:
  the 0.3.0 ad-hoc X↔Z swap is superseded by the proper user-axis →
  world-axis mapping in 0.3.1.)*
- **Plugin button visibility under face selection.** Split, Duplicate,
  Linear Pattern, Radial Pattern no longer appear when a face is
  selected - those are whole-body operations and would just confuse.
  Move / Rotate / Scale / Mirror still appear (they're useful with a
  face picked: they move the parent body).

### Changed

- **Plugin contribution struct** grows an optional `tooltip` string.
  Existing plugins compile unchanged; new plugin buttons opt in by
  passing a 7th brace-init field.
- **PluginContext** gains `requestInteractiveOp(name)` /
  `takeRequestedInteractiveOp()` - a small request channel a plugin
  can use to defer to Application's popup machinery. Currently used
  by PatternPlugin to hand off the Linear / Radial button to the
  interactive popup; future plugins that need viewport + UI plumbing
  can reuse the same hook.

### Internal

- New `Application::userAxisToWorldVec()` / `userAxisToWorldIdx()`
  helpers centralise the Z-up label → world-axis remap.
- `PatternOp::setRadialOrigin()` lets the rotation axis pass through
  an arbitrary world-space point instead of the implicit (0, 0, 0).

## [0.3.0] - 2026-05-29

Geometry-correctness pass on the cylindrical-resize op and the push/pull
direction, plus an Items-panel rework that adds folders and multi-select.
Merges friend's Settings tabs + JSON preferences + Command Palette removal.

### Added

- **Folders in the Items panel.** `+ Folder` button creates an empty folder;
  any body's right-click menu has a **Move to folder ▶** submenu listing
  existing folders, a `New folder…` option that prompts for a name and drops
  the body into the new folder, and (if the body is currently in one)
  a `(root - no folder)` option to lift it back out. Folders own a
  visibility checkbox and a colour swatch, both of which **cascade to every
  body inside**: hiding the folder hides all members; setting the folder
  colour overwrites every member's colour (re-customisable per body
  afterwards). Folder names are renamable via double-click or context menu.
  Project save / load round-trips folders; older project files load
  unchanged with all bodies at root.
- **Multi-select in the Items panel.** Plain click single-selects (and
  becomes the shift-click anchor); **Ctrl-click** toggles a body in/out of
  the selection; **Shift-click** range-selects from the anchor to the
  clicked body across folders + root in display order. Right-clicking a
  body that's part of a multi-selection makes the Move-to-folder submenu
  act on **every selected body at once** ( " - all selected" is shown on
  each menu entry to make this explicit).
- **`--verbose` / `-v` CLI flag** (with `--log <path>` to override the
  default `/tmp/materializr.log` destination). Flips a process-global
  `materializr::isVerbose()` and redirects stderr to the log file (line-
  buffered, so a crash mid-op still flushes recent traces). Useful when
  triaging modeling bugs - `[Resize]`, `[Push/Pull]`, etc. diagnostics
  land in a file that survives the session. Off by default; normal
  launches stay quiet.

### Fixed

- **Cylindrical resize on holes that pierce non-perpendicular caps.**
  Previously the fill ring used the cylindrical face's parametric V range
  as a flat-disc height, which is correct only when the cap is exactly
  perpendicular to the cylinder axis. For tilted-flat caps (common on
  STEP-imported parts) the ring stuck out past the cap on the high-V
  angles and fell short on the low-V angles, leaving a visible "washer"
  ring of old-radius material at the cap. For curved caps (NURBS / BSpline
  exits - e.g. a hole through a filleted block edge) the same thing
  happened, larger. New approach is topology-agnostic: locate the cap
  face adjacent to the cylinder's extremal-V wire edge, then clip an
  axially-padded ring with a half-space built from the cap. For planar
  caps the half-space is built from the cap's extracted `gp_Pln` (works
  for any orientation, including tilted); for non-planar caps we extrude
  an untrimmed face from the cap's underlying surface along the cylinder
  axis into a finite prism and clip with that. Either path validates the
  clipped volume strictly decreases and falls back to the legacy height-
  bounded ring if the clip degenerates. Handles plane / cone / sphere /
  torus / NURBS / BSpline caps uniformly without classifying the surface
  type.
- **Push/Pull direction on chamfer / fillet / cylinder side faces.** The
  arrow + extrusion direction used the UV-midpoint surface normal, which
  for a curved face is the surface tangent perpendicular at that one
  point - sloped for a cone, twisted for a torus. Looked like the
  direction "followed the polygon clicked" instead of a stable axis. Now
  detects `Geom_ConicalSurface` / `Geom_ToroidalSurface` /
  `Geom_CylindricalSurface` / `Geom_SurfaceOfRevolution` and uses the
  surface's natural rotation axis as the push/pull direction, sign-
  corrected so positive distance still pushes outward. Flat faces are
  unchanged. Mirrored in both the arrow display
  (`Application::beginPushPull`) and the executed extrusion
  (`PushPullOp`) so they agree.
- **Items-panel visibility checkbox didn't actually hide.** Toggling the
  per-body eye checkbox set the document flag but didn't mark meshes
  dirty, so the renderer kept drawing the now-hidden body. Same bug on
  the per-sketch checkbox. Both now mark dirty and rebuild on the next
  frame.
- **Items-panel scroll jitter under multi-select.** The "auto-scroll to
  newly-selected row" code re-issued `SetScrollHereY(0.5)` for every
  selected row whose id differed from the last frame's primary selection
  → all selected rows took turns scrolling themselves into view, twitching
  in the user's intended scroll direction. Auto-scroll now only fires
  when the selection contains exactly one body (which is the case where
  it actually matters - viewport-driven picks bringing a row into view).
- **Edit Diameter popup wasn't draggable.** The popup re-anchored its
  position every frame and carried `ImGuiWindowFlags_NoMove`, so any drag
  attempt was undone immediately. Now anchors only on first appearance
  (`ImGuiCond_Appearing`), drops `NoMove`, and gets a title bar so the
  drag affordance is obvious. Confirm / Cancel buttons unchanged.
- **New-folder popup got stuck on screen.**
  `ImGui::SetKeyboardFocusHere()` was called every frame, hijacking
  focus back to the input field continuously and starving the
  Create / Cancel buttons. Now fires only on the first frame the popup
  opens.

### Internal / refactor

- Deleted ~240 lines of dead code in `ResizeCylindricalOp.cpp` left over
  from an abandoned chamfer-detection approach (`detectCap`, `CapInfo`,
  `makeRevolvedFill`). The current cap-following implementation
  supersedes it. Cleaned up ~14 OpenCASCADE includes that were only
  needed by the removed code.
- New `core/Verbose.{h,cpp}` exposes a process-global verbose flag set
  by `main` from the CLI. `ResizeCylindricalOp` and friends now use a
  `MZLOG(...)` macro that no-ops unless the flag is set, so normal
  launches don't spam stderr.

## [0.2.3] - 2026-05-29

A polish release: clearer tool semantics, a proper close-project flow, an
auto-update check, a `--safe-mode` recovery flag, and a fix to the Windows
CI that was rebuilding OpenCASCADE from scratch on every push (~1.6 h per
build → minutes).

### Added

- **`--safe-mode` CLI flag** (aliases: `--safe-graphics`, `--low-graphics`).
  Brings the app up with rendering forced to known-safe defaults (MSAA off,
  mesh quality Low, default lights), autosave off, auto-open-last-project
  off, and update-check off. The safe values are written to the settings
  file, so subsequent normal launches stay recovered. Use it if a saved
  high-quality setting crashes the app at startup or a complex
  auto-opened project hangs a lower-core machine. `--help` / `-h` prints
  the available options. Works identically on Linux AppImage and the
  installed Windows build.
- **File → Close Project.** Prompts to save if there are unsaved changes
  (unless autosave is on, in which case it saves quietly first), then
  clears the document, history, selection, and project path to leave you
  at an empty viewport.
- **Settings → Open last project on launch.** When on, Materializr
  reopens whichever project you had open the last time you quit. Using
  File → Close Project before quitting clears the stored path, so the
  next launch starts empty.
- **Settings → Check for updates on launch.** Default on. Hits the GitHub
  releases API at startup and pops a small "newer release available"
  dialog with a one-click link to the release page when applicable.
  Off in `--safe-mode`; can be turned off in Settings for offline /
  portable use (the Help → Check for Updates manual path still works).
- **"Extrude From"** appears in **Face Operations** as well as the
  sketch-region tools. On a sketch it extrudes the region into a new body
  (unchanged); on a body face it extrudes that face's silhouette along
  its normal into a new body. Push/Pull remains the in-place
  modify-the-body tool; Extrude always creates a separate body.
- **Troubleshooting docs** in `docs/usage.md` covering rendering-induced
  crashes, with `--safe-mode` as the easy recovery path and the
  hand-edit / file-delete fallback for everything else.

### Changed

- **Boolean Ops (Union / Subtract / Intersect)** now only appear in the
  toolbar when at least two bodies are selected. With a single body
  picked they can't do anything, so showing them was just noise.
- **Push / Pull vs. Extrude semantics tightened.** Push/Pull modifies the
  body that owns the picked face / region. Extrude always creates a
  separate body. The Extrude plugin's redundant face-extrude button +
  "Extrude Face" palette command are gone - Push/Pull is the polished
  in-place tool, and "Extrude From" handles the new-body case.
- **"Extrude Sketch" button label → "Extrude From"** since the same
  button now also extrudes from a face.
- **Settings → Apply also closes the dialog** (previously it just
  persisted and kept the dialog open).

### Fixed

- **Windows CI was rebuilding OpenCASCADE from scratch on every push**
  (~1.6 h per build) because the `x-gha` vcpkg binary-cache backend was
  silently removed upstream and the workflow's `clear;x-gha,readwrite`
  was a no-op. Switched to a NuGet-on-GitHub-Packages binary cache. The
  first build after this fix still pays the cold OCCT compile but writes
  the binaries to the repo's NuGet feed; subsequent builds restore them
  in a few minutes. Permissions for the workflow now include
  `packages: write` so the cache writes are allowed.

### Removed

- **Offset Face** is gone. Its implementation was the same OCCT call
  (`BRepOffsetAPI_MakeThickSolid::MakeThickSolidByJoin`) as Shell, with
  the picked face in the "face to remove" list - meaning it hollowed the
  body rather than offsetting a single face. Even if it were
  reimplemented to do what its name implied (move one face along its
  normal), that's exactly Push/Pull's job. Op file, plugin file,
  force-link entry, and CMakeLists entries all removed.
- **Toolbar `Extrude` button on `HasFaces` context + "Extrude Face"
  palette command** removed; Push/Pull covers the modify-in-place case
  and "Extrude From" covers the make-a-new-body case.

## [0.2.2] - 2026-05-29

Incremental polish on top of 0.2.1 plus the first batch of contributions
from R4stl1n landing back upstream.

### Added

- **Interactive Shell tool with thickness popup.** Picks up the existing
  `ShellOp` (hollow a body, remove the picked face) and wraps it in the
  same popup-with-live-preview pattern as push/pull and edit-diameter.
  Defaults to 1.0 mm with a slider that scrubs 0.1–20 mm; Enter / Apply
  commits, Esc reverts. Replaces the prior one-shot "always 1 mm" plugin
  button.
- **Configurable rendering settings** (from R4stl1n): the Settings panel
  grew a Rendering section with ambient-light slider, headlight (light
  follows camera) toggle, fill-light toggle, multisample anti-aliasing
  selector (Off / 2x / 4x / 8x), and a mesh-quality / OCCT-deflection
  control. Tames the harsh single-direction shadows and lets you trade
  detail for performance on heavier models.
- **Subtract sketch tool** (from R4stl1n): an extrude-cut with a red
  preview tied to the source body the sketch was drawn on. Lives on the
  sketch region toolbar so a region click can drive it directly without
  having to enter the body's face flow.
- **"Buy us a Coffee" button** in the About dialog. Proceeds are split
  between stevebushwa and R4stl1n - stevebushwa just runs the page.
  Coloured in the BMC brand yellow so it reads as a separate "support"
  action rather than another navigation button.

### Changed

- **Application.cpp slimmed by ~31 %** (2,698 → 1,851 lines). All
  interactive-op state machines (Fillet/Chamfer + Edit, Edit Diameter,
  Shell, Extrude, Push/Pull) moved into a new
  `Application_InteractiveOps.cpp`, mirroring the existing
  `Application_Viewport.cpp` / `Application_Dialogs.cpp` split. Pure
  mechanical relocation - no behaviour changes.
- **Slimmed Fillet and Chamfer plugin files** (from R4stl1n): the
  duplicate interactive paths that were shadowed by the inline app-level
  code got removed. `FilletPlugin.cpp` 165 → 56 lines,
  `ChamferPlugin.cpp` 169 → 56 lines.
- `Toolbar::renderGeneralSection` removed (dead method, defined but
  never called; its body was an intentional no-op).

## [0.2.1] - 2026-05-29

CI hotfix: the v0.2.0 Linux Build workflow couldn't execute
`scripts/build-appimage.sh` because the file lacked its executable bit in
the repo (locally I'd been invoking it through `bash`, which masked it).
Nothing else changes - this is the same code as 0.2.0 with a chmod
correction so the published AppImages actually build.

## [0.2.0] - 2026-05-29

Two new editability features on top of the 0.1.1 polish: previously-applied
fillets and chamfers are re-editable by clicking their faces, and bodies that
are essentially solid cylinders or tubes can be resized by diameter on the
cylindrical face itself. A failed attempt at fixing the sketch rotate popup
ended up making the popup disappear entirely - the underlying 15° drag-snap
still works, the type-in path is gone until the next release.

### Added

- **Edit Fillet / Edit Chamfer by clicking the face.** When the selected face
  was generated by a `FilletOp` or `ChamferOp` in the current session's
  history, a new button appears in the Face Operations toolbar. Clicking it
  re-opens the existing radius/distance editor with the value pre-filled,
  drag handle and live preview reused from the create flow, Apply re-runs
  via `History::editStep` so any downstream ops re-execute, Esc cancels.
- **Edit Diameter on any closed cylindrical face or its circular edge.**
  Pick the inner face of a hole, the outer face of a tube or solid cylinder,
  a cylindrical boss, or just one of the circular edges that bound such a
  face. Typing a new diameter live-rebuilds the body via a ring (frustum)
  boolean: the changed annular volume is fused into the body when adding
  material, cut from it when removing. Face pick edits both end edges
  together → stays a cylinder. Single-edge pick edits just that end → makes
  a cone / funnel from a previously straight feature. The resulting top and
  bottom caps are post-processed with `ShapeUpgrade_UnifySameDomain` so the
  ring's planar caps merge cleanly with the body's existing caps instead of
  leaving hairline seams. Confirm pushes a `ResizeCylindricalOp` to history;
  Esc reverts.

### Fixed

- **Sketch rotate-angle popup hover-flicker** - ported from a nested
  Begin/End floating window to a real `OpenPopup` / `BeginPopup` at top
  scope, which kills the flicker but at the cost of the popup not showing.
  See known issues.

### Known issues

- **Sketch rotate-angle popup doesn't appear after the rotate drag.** The
  15° drag snap commits as soon as you release the mouse - there's no
  type-in refinement. Likely caused by the popup's parent viewport's
  `WindowPadding=0` / `NoTitleBar` style state interacting with ImGui's
  popup focus rules. Queued to be reworked in 0.3.0 as a separate floating
  window outside the viewport scope.
- **Fillets / Chamfers / Diameter edits from reopened projects aren't
  editable.** The current save format throws away each op's parameters
  (radius, edges, etc.) and reloads them as generic snapshot replays, so
  the face-edit hooks return "no owning op." Edits work within the session
  they were created; reopening a project resets the editable parameter
  surface. Queued to be lifted in 0.3.0 by extending the save format to
  round-trip `FilletOp` / `ChamferOp` / `ResizeCylindricalOp` parameters
  alongside their result shapes.
- The carryover from 0.1.1 - push/pull ARM artifacting and ortho-view
  entry rotation - are still deferred.

## [0.1.1] - 2026-05-28

A "polish + missing-feature" release. Most work is in interaction: gizmos for
operations that were previously click-twice or hidden, live measurement readouts
during drags, and a measure tool. A handful of geometry and persistence bugs
were tracked down along the way, including one data-loss case in undo replay.

### Added

- **Measure tool** (Object / Edge / Line modes) reachable from the no-selection
  and sketch toolbars. Object measures the combined bbox of every selected body
  (clicking a face counts as picking its body); Edge sums the lengths of every
  selected edge; Line is a two-click point-to-point distance drawn as a purple
  line in the viewport that lives in 3D - orbiting moves it correctly.
- **Sketch Move/Rotate gizmo** rendered on the selection centroid in Select
  mode. Axis arrows (red X, green Y in the sketch plane) and a centre dot for
  free move snap to the active grid step; the rotate ring snaps to 15° while
  dragging. After a rotate drag, a popup lets you type an exact angle. The
  standalone sketch "Rotate" toolbar button has been retired in favour of the
  gizmo ring.
- **Sketch box-select** - click and drag from empty space in Select mode draws
  a rectangle and selects every sketch element whose screen-space projection
  lands inside. Ctrl preserves existing selection.
- **Double-click a sketch line** to select its entire connected chain (lines
  sharing endpoints, transitively). Double-clicking empty space still selects
  every element.
- **Push/Pull face arrow** - selecting a face and choosing Push/Pull now draws
  an arrow along the face normal, with a popup to type the distance and a live
  mm readout while dragging the arrow.
- **Fillet / Chamfer drag handle** on the picked edge - drag perpendicular to
  the edge to set the radius / distance, with a live measurement, alongside the
  existing value popup + slider.
- **Multi-body rotate panel** - three axis sliders + text entry + Apply/Reset/
  Close for rotating large multi-body selections. Works around the live-rotate
  gizmo being too slow on heavy selections without a renderer refactor.
- **Context-aware Ctrl+A** - nothing selected → select every body; an edge
  selected → every edge on that body; in sketch → the whole sketch.
- **3DS Max-style ViewCube** with a rotation ring around it (replaces the older
  navigation buttons).
- **Trackpad navigation mode** in Settings for laptop use.
- **Click-and-drag multi-object box select** in 3D, with Ctrl to extend.
- **Adaptive view clipping** - near/far planes scale with orbit distance so
  distant geometry and the grid no longer vanish at far zoom.
- **Sketch-face grid** now matches the host face's bounds and centroid, instead
  of always rendering a fixed 100 × 100 mm patch at the origin.
- **Grid emphasis** - every 100 lines gets a heavier weight in addition to the
  10-line emphasis.

### Changed

- **STEP import/export** now applies a Z-up → Y-up rotation around X, matching
  Materializr's world convention; export inverts the rotation so a STEP round
  trip is a no-op.
- **Move gizmo on a multi-body selection** moves every selected body, not just
  the one the gizmo is anchored to. The drag caches its pivot at start so the
  motion doesn't jolt as bodies translate beneath the renderer.
- **Sketch transforms (Copy / Mirror / Rotate)** can be invoked with nothing
  selected and will operate on the whole sketch.
- **Sketch on face** centres the face in the viewport on entry and restores the
  prior camera on exit; the camera save/restore is preserved across sketch
  enter/leave round trips.
- **Camera "up" preservation** when aligning to a sketch face via projection,
  so face-orientated views don't surprise-flip.
- **Documentation** split out of README into `docs/` (architecture, building,
  features, getting-started, usage) and the Help menu picks them up.

### Fixed

- **Critical: undo replay was deleting unselected bodies** when applied as a
  batched in-session op. `ReplayOp` now distinguishes "project reload" (where
  bodies not in the snapshot should be removed) from "in-session batch" (where
  they must not), via a `fromReload` flag.
- **Grid drifting vertically at far zoom** - the depth bias was a constant in
  NDC, so its world-space size grew with depth. Now it's a fraction of the ray
  length to the near point.
- **Sketch element drag** - clicking and holding a selected point or line
  translates the whole selection by the cursor delta each frame (was per-point
  only).
- **Sketch double-click selects everything** instead of being a no-op.
- **Multi-edge select** - Ctrl-clicking edges now extends the selection
  correctly (`SelectionManager::findEntry` matches by `IsSame()` on the shape).
- **No more jolt** when panning or orbiting during an extrude / push-pull /
  sketch placement - input projections are skipped while the camera is being
  dragged.
- **Copy offset** - duplicated sketch geometry now lands exactly on the
  original (was offset).
- **Far-zoom disappearance** of distant parts (same root cause as the grid
  drift; clip planes now adapt to orbit distance).
- **Sketch face grid** is centred on the face centroid rather than the origin.
- **Ortho view entry** retains the user's view orientation more sensibly
  (still has a known case noted below).

### Known issues

- **Sketch rotate-angle popup glitches on hover** - the small "Rotation (deg)"
  panel that appears after a rotate-gizmo drag flickers and becomes unclickable
  when the cursor is over it. The 15° drag snap works fine; only the type-in
  refinement is affected. Esc reverts and exits. To be fixed by porting the
  popup to true ImGui popup semantics (`OpenPopup` / `BeginPopup`) in a
  follow-up.
- **Push/pull multi-target preview artifacting on ARM** - visible on aarch64
  builds, not reproducible on x86_64. Deferred until a reliable repro path is
  found.
- **Ortho view entry rotates counter-clockwise** relative to expectation in
  some camera states. Exit is clean. Deferred for a separate pass.

## [0.1.0] - Initial release

Initial Materializr release. Parametric 3D CAD on OCCT with sketches, extrude,
push/pull, fillet, chamfer, transforms, plugin system, project save/load,
ViewCube, settings, Linux AppImage and Windows packaging.
