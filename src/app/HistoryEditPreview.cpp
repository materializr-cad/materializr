#include "HistoryEditPreview.h"

namespace materializr {

void HistoryEditPreview::begin(Document& doc, History& hist) {
    clear();
    m_state = doc.saveState();
    m_steps = hist.saveSteps();
    m_active = true;
}

bool HistoryEditPreview::replay(int stepIndex, Document& doc, History& hist) {
    // A step came or went during the drag: the copies do not fit any more, so
    // let editStep undo a refused frame itself.
    if (!hist.sameSteps(m_steps))
        return hist.editStep(stepIndex, doc, /*transactional=*/true);
    if (hist.editStep(stepIndex, doc)) return true;
    restore(doc, hist);
    return false;
}

bool HistoryEditPreview::restore(Document& doc, History& hist) {
    if (!m_active || !m_state) return false;
    // The copies describe the steps as they were at begin(). A list that
    // changed under the session makes them unusable: change nothing.
    if (!hist.sameSteps(m_steps)) return false;
    doc.restoreState(*m_state);
    hist.restoreSteps(m_steps);
    return true;
}

void HistoryEditPreview::clear() {
    m_state.reset();
    m_steps = History::SavedSteps{};
    m_active = false;
}

} // namespace materializr
