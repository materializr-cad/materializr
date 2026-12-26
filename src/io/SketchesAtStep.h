#pragma once
#include "ProjectIO.h"
#include "../modeling/SketchRide.h"

#include <cstddef>
#include <map>
#include <memory>
#include <vector>

class Document;
class Operation;

namespace materializr {

class Sketch;

// Where the sketches of a project were when each of its steps was built.
//
// Opening a project runs no step. Each one takes its outline from the sketch it was built
// from, and that sketch can lie somewhere else by now: a move of the body took it along, or
// it was moved with its link to the body cut. The steps before that move were built from it
// at its old place, and nothing changed them since.
//
// at(i) puts every sketch where step i was built from it. at(number of steps), and the
// destructor, put them back where they are now.
class SketchesAtStep {
public:
    SketchesAtStep(const std::vector<ProjectHistoryStep>& steps, Document& doc);
    ~SketchesAtStep() { at(m_steps); }
    SketchesAtStep(const SketchesAtStep&) = delete;
    SketchesAtStep& operator=(const SketchesAtStep&) = delete;

    void at(size_t step);

    // Files up to 1.8.1-beta.2 do not say which sketches a move of a body took along, and
    // some have no old plane for a sketch that was moved. Tell the move, so that an undo
    // brings the sketches back and the next save says it.
    void completeMove(size_t step, Operation& op) const;

private:
    void findOldRides(const std::vector<ProjectHistoryStep>& steps);
    void findMissingPlanes(const std::vector<ProjectHistoryStep>& steps);

    struct Past { size_t before; std::shared_ptr<Sketch> sketch; };   // for the steps before `before`
    struct Moved {
        std::shared_ptr<Sketch> now;
        std::vector<Past> past;           // from the last move to the first
        const Sketch* shown = nullptr;
    };
    Document& m_doc;
    size_t m_steps = 0;
    std::map<int, Moved> m_moved;               // by sketch id
    std::map<size_t, SketchPlanes> m_oldRides;  // by step
    std::map<size_t, gp_Pln> m_planeMissing;    // by step: the plane it should have had
};

} // namespace materializr
