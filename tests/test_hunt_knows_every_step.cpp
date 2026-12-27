// The bug hunter (tests/hunt, docs/bug-hunt.md) is only worth as much as the steps it knows.
// This fails when the app has a step that it does not.
#include "hunt/Hunt.h"

#include "modeling/OperationFactory.h"

#include <gtest/gtest.h>

using namespace hunt;

TEST(HuntKnowsEveryStep, TheAppHasNoOther) {
    for (const std::string& typeId : OperationFactory::typeIds()) {
        const bool known = stepKind(typeId) != nullptr, excused = notInTheTable().count(typeId) != 0;
        EXPECT_TRUE(known || excused)
            << "The bug hunter does not know the step \"" << typeId << "\". Add it to stepKinds() in\n"
            << "tests/hunt/Steps.cpp: a function that makes the step with random values, and what\n"
            << "the History panel can change. docs/bug-hunt.md, \"A new step\", has an example.";
        EXPECT_FALSE(known && excused) << typeId << " is in both lists of tests/hunt/Steps.cpp";
    }
    for (const StepKind& kind : stepKinds())
        EXPECT_NE(OperationFactory::create(kind.typeId), nullptr) << kind.typeId << " is gone from the app";
}

// An entry that never gets a step done hunts nothing.
TEST(HuntKnowsEveryStep, EachOneCanBeDone) {
    Options options;
    for (const StepKind& kind : stepKinds()) {
        bool done = false;
        for (unsigned seed = 1; seed <= 400 && !done; ++seed) {
            World w;
            std::string what;
            Dice dice(seed);
            // Something to work on: two bodies, one with a hole.
            for (const char* start : {"extrude", "primitive", "extrude"}) {
                const auto bodies = w.bodies();
                auto op = stepKind(start)->make(w, bodies.empty() ? -1 : bodies.front(), dice, what);
                if (op) w.hist->pushOperation(std::move(op), *w.doc);
            }
            if (w.bodies().empty()) continue;
            auto op = kind.make(w, w.bodies().front(), dice, what);
            if (!op) continue;
            EXPECT_EQ(op->typeId(), kind.typeId);
            EXPECT_FALSE(what.empty()) << kind.typeId << " does not say what it does";
            done = w.hist->pushOperation(std::move(op), *w.doc);
        }
        EXPECT_TRUE(done) << kind.typeId << " was never done in 400 parts";
    }
}

// The same number is the same part, or no find could be looked at again.
TEST(HuntKnowsEveryStep, ASeedIsAlwaysTheSamePart) {
    auto build = [](unsigned seed) {
        World w;
        std::string what, story;
        for (const Action& action : partFor(seed, 6)) {
            act(w, action, Options{}, what);
            story += what + "\n";
        }
        return story + describe(look(w));
    };
    for (unsigned seed : {1u, 2u, 3u}) EXPECT_EQ(build(seed), build(seed)) << "seed " << seed;
}
