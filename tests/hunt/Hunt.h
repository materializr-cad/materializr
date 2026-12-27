#pragma once
// The bug hunter: random parts from random steps, and rules that must hold for each of
// them. How to use it, and how to teach it a new step: docs/bug-hunt.md.
#include "core/Document.h"
#include "core/History.h"
#include "core/Operation.h"

#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace hunt {

// Numbers from a seed. The same on every platform, which the distributions of <random>
// are not.
class Dice {
public:
    explicit Dice(unsigned seed) : m_engine(seed) {}
    int below(int n) { return static_cast<int>(m_engine() % static_cast<unsigned>(n)); }
    bool maybe() { return below(2) == 1; }
    unsigned seed() { return static_cast<unsigned>(m_engine()); }
    template <class T> T oneOf(std::initializer_list<T> values) {
        return *(values.begin() + below(static_cast<int>(values.size())));
    }

private:
    std::mt19937 m_engine;
};

// A project without a window.
struct World {
    std::unique_ptr<Document> doc = std::make_unique<Document>();
    std::unique_ptr<History> hist = std::make_unique<History>();

    int applied() const { return hist->currentStep() + 1; }
    Operation* step(int i) const { return const_cast<Operation*>(hist->getStep(i)); }
    std::vector<int> bodies() const;             // ids, ascending
    std::map<int, std::set<int>> links() const;  // sketch -> bodies made from it
};

// ---- Steps.cpp: what can be done to a part ------------------------------------------

struct StepKind {
    std::string typeId;   // Operation::typeId()
    bool slow = false;    // only with --slow
    bool needsBody = true;
    // A step for `body` (-1 without a body), and in `what` a few words about it. Null when
    // it is not possible here, a Shell on a ball for instance.
    std::function<std::unique_ptr<Operation>(World&, int body, Dice&, std::string& what)> make;
    // Another value, as typed in the History panel. Empty when the step has none.
    std::function<std::string(Operation&, Dice&)> change;
};
const std::vector<StepKind>& stepKinds();
const StepKind* stepKind(const std::string& typeId);

// The step types that are not in stepKinds(), each with the reason.
const std::map<std::string, std::string>& notInTheTable();

// ---- World.cpp: doing it -------------------------------------------------------------

// One thing the user does. Has a seed of its own, so that leaving out one action does not
// change the others.
struct Action {
    enum Kind { AddStep, ChangeValue, EditSketch, MoveBody, Reopen } kind;
    unsigned seed;
};
std::vector<Action> partFor(unsigned seed, int actions);

enum class Answer { Done, Refused, Nothing };
struct Options {
    bool slow = false;
    bool show = false;   // print every action before it is done
    int actions = 10;
    int seconds = 60;    // for one part; longer counts as a hang
};
// `what` gets the action in words. Reopen does something only when `reopens` is set.
Answer act(World&, const Action&, const Options&, std::string& what, bool reopens = false);

// Moves or turns a body the way the app does: through its sketch if that can build it
// again, else as it stands. False when a step refuses.
bool moveBody(World&, int body, const gp_Trsf& motion, std::string& what);
// Builds everything again that was made from the sketch, as after an edit of it.
bool rebuildFromSketch(World&, int sketch);
// Ctrl+Z and Ctrl+Y as the app does them: after a change of a sketch, what was made from it
// is built again. History::undo() alone leaves the bodies and the sketch out of step.
bool undo(World&);
bool redo(World&);

bool reopen(World&);                          // save to a file and open it again
bool open(World&, const std::string& path);   // a project file, UTF-8 path

// What a part looks like, to compare two of them.
struct BodyLook {
    int id = -1, faces = 0;
    double volume = 0;
    double box[6] = {0, 0, 0, 0, 0, 0};
    double centre[3] = {0, 0, 0};
    std::string label;   // name, colour, folder, visible
};
using Look = std::vector<BodyLook>;
Look look(const World&);
enum class Compare { Everything, ShapesOnly };   // ShapesOnly: ids and labels may differ
bool same(const Look&, const Look&, Compare = Compare::Everything);
std::string describe(const Look&);
bool allValid(const World&);

// ---- Checks.cpp: what must hold ------------------------------------------------------

struct Finding {
    std::string title;   // empty: nothing found
    std::string story;   // the actions, and what was different
};
struct Check {
    std::string name, rule;
    std::function<Finding(const std::vector<Action>&, const Options&)> run;
};
const std::vector<Check>& checks();

// ---- Projects.cpp: the sketches of real projects ----------------------------------------

int projects(const std::vector<std::string>& args);

} // namespace hunt
