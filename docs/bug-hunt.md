# The bug hunter

Ordinary tests check what somebody thought of. The bug hunter builds random parts and checks
rules that must hold for every one of them. It runs on your own computer, nothing on GitHub.

| Tool | What it does | Where |
|---|---|---|
| `hunt` | random parts out of all steps of the app, checked against the rules below | Linux, macOS, Windows |
| `hunt projects` | the sketches of a folder of real projects, to compare two versions | Linux, macOS, Windows |
| `tools/hunt_clicker.py` | uses the real program with mouse and keyboard, at random | Linux |

## Run it

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON
cmake --build build --target hunt -j$(nproc)
build/tests/hunt --minutes 10            # all rules, on all cores
build/tests/hunt --help                  # the rules, and the other options
```

On Windows it does one part at a time, and a crash ends the hunt (it says which part it was).

A find looks like this. The actions that do not matter have been left out already:

```
### turn: a body is another one after moving or turning it
   extrude 20x10x25 at 30,45 with a draft
   turn by 180 about x, body 1 with its sketch 1
   before: ...
   after: ...
   again: hunt --check turn --seed 1063 --show
```

The last line does the same part again, step by step, with the time each step takes and the
messages of the app. A number
gives the same part on every computer, but only until somebody changes `tests/hunt`. A find
that is worth keeping becomes a test.

The rules:

| Name | What must hold |
|---|---|
| `reopen` | saving and opening on the way makes no difference to what comes after |
| `saved` | a saved project opens as the same part, and Apply on each step keeps it |
| `undo` | undoing everything and redoing it gives the same part |
| `noop` | Apply without a change changes nothing |
| `toggle` | a step switched off and on again gives the same part |
| `back` | a value changed and changed back gives the same part |
| `refuse` | what is refused changes nothing, and no step leaves a faulty body |
| `start` | no step damages the body it started from, the one Undo brings back |
| `turn` | a body that is moved or turned stays the same body |
| `slide` | a flat face that slides in its plane (Move Face) takes nothing away: no hole, no boss |

## The loop

For a person as well as for an agent. One find at a time.

1. **Hunt.** `hunt --minutes 10`. Take the find that somebody is most likely to run into.
2. **Is it real?** Do it again with `--show`, then by hand in the program, and in the last
   release too. The bug hunter does what the app does with its own code (`tests/hunt/World.cpp`),
   and that code can be wrong. If it is, mend it there. If the find is right but does not
   matter, write it into the list below, with the reason.
3. **Why?** Find the cause before changing anything. Then look for the same mistake elsewhere.
4. **Mend it, with a test** in `tests/`. Run the test without the change as well: it has to fail.
5. **Did it break something else?** All tests (`ctest`), the same seed again, and
   `hunt projects` before and after the change:

   ```sh
   build-old/tests/hunt projects ~/projects --out old.txt
   build/tests/hunt projects ~/projects --against old.txt
   ```

   Look at every line that differs. A different result is not always a wrong one: when a
   sketch is followed that was left behind before, the part is another one.
6. **Again from 1,** with new seeds. Stop when three runs of ten minutes find nothing new.

Now and then, and before a release, also the program itself:

```sh
tools/hunt_clicker.py build/materializr --minutes 20 --projects ~/projects
```

Each find leaves the last actions, the log, a picture and the recovered project in
`hunt_clicker/`.

**Real projects are private.** Never commit them, and do not put their names or pictures into
an issue. Build the same thing from scratch instead.

## A new step

`test_hunt_knows_every_step` runs with the other tests and fails when the app has a step the
bug hunter does not know. In `tests/hunt/Steps.cpp`:

1. Write a function that makes the step on a given body, with random values from `dice`, and
   says in `what` what it does. Give back `nullptr` when it is not possible on this body.

   ```cpp
   Step shell(World& w, int body, Dice& dice, std::string& what) {
       int number = 0;
       const auto flat = faces(w.doc->getBody(body), true);
       const TopoDS_Face* open = any(flat, dice, &number);
       if (!open) return nullptr;
       const int wall = 1 + dice.below(2);
       auto op = std::make_unique<ShellOp>();
       op->setBody(body);
       op->setThickness(wall);
       op->addFaceToRemove(*open);
       what = text("shell body %d, wall %d, open at face %d", body, wall, number);
       return op;
   }
   ```

2. Add it to `stepKinds()`, with what can be changed about it in the History panel, if
   anything. That is what the `back` rule and the random changes use.
3. Run `hunt --minutes 10`. New steps nearly always have something.

A sketch that the app would draw on a face needs `setSourceBody(body)`, or it does not go along
when the body is moved, and the `turn` rule reports it.

Set it up as the app does: the same calls as its controller or plugin, in the same order. If a
step cannot be made with random values, it goes into `notInTheTable()` with the reason.

## Known finds

Open, somebody should mend them. Take the entry out with the change that does:

- An engraving on the second arm of a swept body can be refused when the body is turned by 90
  degrees or more, and can come back frozen after a reopen.
- A chamfer can jump to the edge on the other side when Ruled of the loft under it is
  switched there and back.
- Move Face does not always come back when a join before it is switched off and on.
- Push/Pull on a block with a pinched face, and a fillet next to it: the fillet does not come
  back when the Push/Pull is switched off and on (`toggle`, seed 2030011).

Harmless, nothing to do:

- Push/Pull inwards on the round end of a ruled loft leaves a rim that gets infinitely thin.
  The kernel calls the body faulty; its volume is right.
- Differences in the last digits after a twist (Move Face) or a thread.
- A Shell that cannot follow a moved face pauses, with a banner; the face move stays. Redo
  then stops at that Shell (`undo`).
- `no end after 60 seconds`: Move Face, Remove Feature and threads are slow on some bodies.
  A fault only when a simple part does it.
