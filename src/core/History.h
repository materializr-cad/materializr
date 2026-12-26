#pragma once
#include <vector>
#include <memory>
#include <set>
#include "Operation.h"
#include "../modeling/MateSolver.h"
#include "../modeling/Sketch.h"
#include "Document.h"

#include <functional>
namespace materializr { class EventBus; }

class History {
public:
    History();
    ~History() = default;

    void setEventBus(materializr::EventBus* bus) { m_eventBus = bus; }
    // Called when a pushOperation is declined because the target body has
    // a Thread step (threads-last discipline). The app shows a toast.
    void setThreadsLastDeclineCallback(std::function<void()> cb) {
        m_threadsLastDecline = std::move(cb);
    }

    // Add a new operation (executes it and pushes to stack)
    bool pushOperation(std::unique_ptr<Operation> op, Document& doc);

    // Add an operation whose effect is already applied to the document.
    // Used for ops where the live mutation happened externally (e.g. sketch
    // edits performed by the SketchTool); the op snapshots before/after so
    // undo/redo can swap between them without re-running the original action.
    // The Document-taking overload is the one to call: it re-places mates.
    // The bare form cannot, and it is the INTERACTIVE commit path (gizmo
    // drags, live op previews, dialogs), so leaving it unable to solve meant
    // the feature's headline behaviour did not hold for the way users
    // actually move bodies. Kept only for callers with no Document in scope.
    void pushExecuted(std::unique_ptr<Operation> op);
    void pushExecuted(std::unique_ptr<Operation> op, Document& doc);


    // Undo/Redo
    bool canUndo() const;
    bool canRedo() const;
    bool undo(Document& doc);
    bool redo(Document& doc);

    // Undo floor: forbid undo from crossing at or below this step index. Set
    // while a sketch is open so NO undo path (menu, History panel, Ctrl+Z, the
    // plugin command) can roll the document back past sketch entry into the host
    // body - undoing the body while the live sketch renders against it crashes
    // (SIGABRT, heap corruption). canUndo() honours it, so the Undo buttons also
    // grey out at the floor. -1 = no floor.
    // The step editStep() last hard-failed on (reset to -1 at each call) -
    // lets the sketch-edit cascade DISABLE the un-followable step, retry, and
    // tell the user WHICH feature needs re-applying instead of reverting the
    // whole edit with a guess of a message (#53).
    int lastEditFailStep() const { return m_lastEditFailStep; }
    // Optional "give up" test for a TRANSACTIONAL editStep, asked after every
    // replayed step: true rolls the model back to exactly where it was and the
    // edit returns false with lastEditAborted() set (and no fail step). Lets
    // an in-sketch cascade stop a rebuild that is running over its time budget
    // and leave it for sketch Finish. Ignored by non-transactional edits.
    void setEditAbort(std::function<bool()> abort) { m_editAbort = std::move(abort); }
    bool lastEditAborted() const { return m_lastEditAborted; }
    void setUndoFloor(int step) { m_undoFloor = step; }
    void clearUndoFloor() { m_undoFloor = -1; }

    // History navigation
    int stepCount() const;
    int currentStep() const; // index of last executed step
    const Operation* getStep(int index) const;

    // Monotonic counter bumped by every mutating call (push/undo/redo/edit/
    // remove/replay/enable/clear/dropRedoTail). Lets callers memoize anything
    // derived from the op list - e.g. the sketch↔body link map, which used to
    // be rebuilt (full history walk + captureDiff per op) EVERY FRAME by the
    // Properties panel's link hint. A spurious bump only invalidates a cache;
    // a missed one would serve stale data, so mutators bump unconditionally,
    // even when the action ends up a no-op.
    unsigned revision() const { return m_revision; }

    // Tells whether the applied steps are still what they were when the project
    // was saved or read: compare a mark taken then with one of now. The number of
    // steps is not enough: an edited step, one that is switched off, or another
    // step after an undo leave it the same. Undo and redo bring the old mark back,
    // and so does a refused or cancelled edit.
    struct ContentMark {
        int position = -1;
        unsigned long long step = 0;   // serial() of the last applied step
        unsigned edits = 0;
        bool operator==(const ContentMark& o) const {
            return position == o.position && step == o.step && edits == o.edits;
        }
        bool operator!=(const ContentMark& o) const { return !(*this == o); }
    };
    ContentMark contentMark() const;

    // While this lives, a rebuild only follows a step that already counts (the
    // bodies of an edited sketch), so it is no edit of its own.
    class FollowGuard {
    public:
        explicit FollowGuard(History& h) : m_history(h), m_edits(h.m_edits) {}
        ~FollowGuard() { m_history.m_edits = m_edits; }
        FollowGuard(const FollowGuard&) = delete;
        FollowGuard& operator=(const FollowGuard&) = delete;
    private:
        History& m_history;
        unsigned m_edits;
    };

    // The part of revision() that came from pushes that were refused, so
    // revision() - refusedRevisions() moves only when a push really landed
    // or another mutator ran. The speed log uses it: a cancelled or failed
    // operation is not a finished edit.
    unsigned refusedRevisions() const { return m_refusedRevisions; }

    // Thread-last reflow support: if `op` plans to touch a body that the
    // trailing Thread steps modified, returns the index those threads start
    // at (where the op should be inserted); -1 = no reflow needed.
    int reflowInsertionIndex(const Operation& op) const;
    // Insertion index for the SHELL auto-reflow: a face transform (moveface)
    // on a SHELLED body corrupts - the loft engine can't do cavities - but is
    // perfectly computable the other way round: apply it to the pre-shell
    // solid, then re-run the shell on the moved body ("the order flipped").
    // Unlike threads (multi-second recompute → user-discipline refusal), a
    // shell re-execute is sub-second, so it reflows automatically. -1 = no
    // shell touches the op's bodies / op isn't a face transform.
    int shellReflowIndex(const Operation& op) const;
    // True if a Thread step in the applied history modified this body.
    // Interactive ops (push/pull, resize, …) check this at BEGIN to refuse
    // up front - their per-frame preview would otherwise run a boolean
    // against the thread's thousands of faces every frame and freeze,
    // never reaching the commit-time refusal in pushOperation.
    bool isBodyThreaded(int bodyId) const;
    // True if a Shell step in the applied history modified this body - the
    // face-op UI uses it to explain that the drag preview stays put on a
    // hollow body (the transform applies pre-shell on release).
    bool isBodyShelled(int bodyId) const;
    // Insert `op` at `index`, executing it against the state rolled back to
    // just before `index`, then replay the displaced steps (the threads
    // re-cut parametrically on the new geometry). Returns false only if the
    // INSERTED op itself fails (history left as it was); a displaced step
    // failing to re-execute suspends with lastReplayFailure(), same as
    // editStep.
    bool insertStepAndReplay(int index, std::unique_ptr<Operation> op,
                             Document& doc);

    // Edit a historical step's parameters and replay. Editing a step ABOVE
    // the current index (e.g. one suspended by a failed recompute) rolls
    // forward to it instead of refusing; a successful edit also auto-retries
    // a failure-suspended tail.
    //
    // `transactional`: snapshot the whole model (bodies + sketches) before
    // replaying and, if any downstream op fails, restore it completely so the
    // edit either fully applies or leaves the model exactly as it was - never a
    // half-built state. Pass true from one-shot Apply-Changes paths; leave false
    // for per-frame previews (the snapshot copy isn't free).
    // `skipSteps`: optional set of currently-enabled step indices to undo
    // during rollback as usual, then skip during forward replay. Lets the
    // sketch-edit cascade retry around failing downstream steps without
    // mutating the live document via setStepEnabled() mid-cascade (#257).
    bool editStep(int index, Document& doc, bool transactional = false,
                  const std::set<int>* skipSteps = nullptr);

    // After an inline sketch-dimension edit at `editedStep` (e.g. a circle's
    // diameter typed in its history-step properties), carry the new value into
    // every LATER sketchedit snapshot of the SAME sketch. Each sketchedit step
    // is a full snapshot, so without this the next step's snapshot overwrites
    // the edit on replay before a downstream extrude/pushpull ever reads it.
    // Call BEFORE editStep. No-op when the step recorded no inline value edits.
    void propagateSketchValueEdits(int editedStep, Document& doc);

    // Index of the step that most recently failed to recompute during an
    // editStep replay / redo (its result vanished from the viewport and it
    // sits above the current index). -1 = none. The UI uses this to explain
    // what happened instead of leaving steps silently missing.
    int lastReplayFailure() const { return m_failedReplayAt; }
    // currentStep() cannot identify an undo that skipped disabled steps.
    int lastUndoneStep() const { return m_lastUndoneStep; }
    // A successful redo may only consume disabled steps without executing any.
    int lastRedoneStep() const { return m_lastRedoneStep; }
    // Mark a step as failed-to-recompute AFTER the replay returned - used by
    // the async thread re-cut when the worker's result lands null (the new
    // geometry can't take the thread). Shows the same explainer banner.
    void suspendStep(int idx) { m_failedReplayAt = idx; }

    // Remove a step entirely (delete that operation), rebuilding the model in
    // place. Returns false and leaves the model unchanged if removing the step
    // makes a later, dependent operation fail (a conflict).
    bool removeStep(int index, Document& doc);

    // Breakpoint: suppress all steps after this index
    void setBreakpoint(int index); // -1 = no breakpoint
    int getBreakpoint() const;

    // Replay: re-execute all enabled steps from scratch
    bool replayAll(Document& doc);

    // Enable/disable a single step, rebuilding the model IN PLACE (no
    // doc.clear()) so base/imported bodies that no operation recreates - e.g.
    // the starting box a lone push/pull modifies - are preserved. Returns false
    // if the rebuild left a dependent step unable to recompute (recorded via
    // lastReplayFailure()); the model is still valid, just partial. This is the
    // toggle the history/properties UI should call - NOT replayAll, whose
    // doc.clear() would delete non-operation base bodies.
    bool setStepEnabled(int index, bool enabled, Document& doc);

    // Everything the interactive edit flows can move in the step list, saved
    // whole when the session BEGINS and put back when it reverts (see
    // HistoryEditPreview). The drag previews run editStep NON-transactionally
    // per frame, which re-resolves every op against preview geometry and lets
    // values waiting in the panel into the model; restoreSteps() writes the
    // saved copies back INTO the steps already in the list, so their addresses
    // stay (the suppressed-step lists and the thread re-cut hold raw pointers)
    // and nothing re-executes.
    struct SavedSteps {
        // The step pointers in order: sameSteps() compares them to spot a
        // list that changed under the session (a step added or removed).
        std::vector<const Operation*> steps;
        std::vector<std::unique_ptr<Operation>> clones;
        int currentIndex = -1;
        int failedReplayAt = -1;
        int lastEditFailStep = -1;
        unsigned edits = 0;
        // Every sketch a step holds that may be out of the document (a
        // deleted one), with its contents by value. Deduplicated by object.
        struct HeldSketch {
            std::shared_ptr<materializr::Sketch> sketch;
            materializr::Sketch contents;
        };
        std::vector<HeldSketch> held;
    };

    SavedSteps saveSteps() const;
    // True when the list holds the same step objects in the same order as the
    // save - the precondition for restoreSteps().
    bool sameSteps(const SavedSteps& s) const;
    // Puts the saved copies back with copyFrom, restores the numbers and the
    // held sketch contents, and bumps revision(). False and NOTHING changed
    // when sameSteps() is not so. Callable many times with the same save.
    bool restoreSteps(const SavedSteps& s);

    // Clear history
    void clear();

    // Drop any steps past the current index (the redo tail). Used after load so a
    // reopened project never starts below the tip with a phantom redo stack
    // (which would, e.g., block autosave). No-op when already at the tip.
    void dropRedoTail();

    // Access operations for UI
    const std::vector<std::unique_ptr<Operation>>& operations() const;

private:
    bool editStepImpl(int index, Document& doc, bool transactional,
                      const std::set<int>* skipSteps);

    std::vector<std::unique_ptr<Operation>> m_operations;
    int m_currentIndex = -1;
    int m_breakpoint = -1;
    // Mates re-place after any history change. Held across calls, not created
    // per solve: the cached base geometry is what keeps a repeat solve from
    // compounding on its own output.
    materializr::MateSolver m_mateSolver;

    // Re-place mated bodies after geometry changed. One helper rather than
    // reset()+solve() scattered across every entry point: the paths that
    // rebuild from history were repeatedly forgotten, which left mates stale
    // until some unrelated later push, and that later solve then ran against
    // obsolete cached geometry. `regenerated` means the document was rebuilt,
    // so cached bases are stale and must be dropped.
    void resolveMates(Document& doc, bool regenerated);

    // Drop the failed-step mark when steps [first, last] just ran without a failure
    // and it is one of them, or when it is past the last step.
    void clearReplayFailureIfRan(int first, int last);

    // Switch several steps on or off in ONE rebuild: roll back to the earliest
    // applied one, flip the flags, re-execute forward in place. The batch form
    // of setStepEnabled, for an op that owns a set of steps (see
    // Operation::suppressedSteps). Returns the first step that could not
    // recompute afterwards (-1 = all fine); that step is skipped, not undone.
    int flipSteps(const std::vector<int>& indices, bool enabled, Document& doc);
    // Index of `op` in the list, -1 if it is not there.
    int indexOf(const Operation* op) const;
    // Applies / lifts `owner`'s suppressed steps. Applying also pulls in any
    // later step that can no longer rebuild without them (a fillet on the cut
    // that just went), so nothing is left half-built behind an error banner.
    void suppressStepsOf(Operation& owner, Document& doc);
    void restoreStepsOf(Operation& owner, Document& doc);
    int m_undoFloor = -1;   // see setUndoFloor(): floor for in-sketch undo
    int m_lastEditFailStep = -1; // see lastEditFailStep()
    std::function<bool()> m_editAbort; // see setEditAbort()
    bool m_lastEditAborted = false;
    unsigned m_revision = 0; // see revision()
    unsigned m_edits = 0;    // edits of steps already in the list, see contentMark()
    unsigned m_refusedRevisions = 0; // see refusedRevisions()
    bool pushOperationImpl(std::unique_ptr<Operation> op, Document& doc);
    // Step that failed to recompute during the last editStep/redo replay;
    // cleared by manual undo, by a successful retry, or by clear().
    int m_failedReplayAt = -1;
    int m_lastUndoneStep = -1;
    int m_lastRedoneStep = -1;
    materializr::EventBus* m_eventBus = nullptr;
    std::function<void()> m_threadsLastDecline;
};
