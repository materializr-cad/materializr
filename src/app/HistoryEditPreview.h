#pragma once
#include "../core/Document.h"
#include "../core/History.h"
#include <optional>

namespace materializr {

// The THIRD preview model: live-editing a step that is ALREADY on History.
//
// Neither of the others fits an existing fillet whose radius is being dragged.
// PreviewModel::SnapshotBody restores one body and runs a transient op - but a
// committed fillet has downstream steps (a chamfer stacked on it, a cut through
// it) that must recompute too, or they flicker out for the length of the drag.
// PreviewModel::LiveOp toggles an UNRECORDED instance - but this op is already
// recorded, and its parameter is the very thing being dragged.
//
// So the preview IS the real replay: mutate the step's parameter in place and
// call History::editStep(). That buys correct downstream geometry, but a
// replay re-runs every step with the values the History panel shows NOW -
// also values the user typed but not applied - so "going back" by replaying
// would let those waiting values into the model.
//
// Instead begin() saves COMPLETE copies of everything the drag can move: the
// whole document state (Document::saveState) and every step (History::
// saveSteps). restore() puts the copies back and re-executes NOTHING, so a
// Cancel gives back exactly what was there before the drag - waiting panel
// values included - no matter how many frames ran since. replay() restores
// the same way after a frame the steps refuse, which also keeps ops that
// succeeded mid-replay from keeping resolution state pointing at discarded
// geometry (the wedge-until-reload bug).
class HistoryEditPreview {
public:
    // Save the document state and every step. Call BEFORE the first preview
    // replay. restore() works any number of times afterwards.
    void begin(Document& doc, History& hist);

    bool active() const { return m_active; }
    const History::SavedSteps& savedSteps() const { return m_steps; }

    // Replay the edited step. On failure the saved state is restored for you
    // and this returns false - so a caller that gets `false` knows the model
    // is back at its pre-edit state, not stranded mid-replay.
    bool replay(int stepIndex, Document& doc, History& hist);

    // Put the saved document state and the saved steps back. False and
    // nothing changed when there is no save, or the step list is no longer
    // the one that was saved (a step was added or removed mid-session).
    bool restore(Document& doc, History& hist);

    // Free the saved copies.
    void clear();

private:
    bool m_active = false;
    std::optional<Document::State> m_state;
    History::SavedSteps m_steps;
};

} // namespace materializr
