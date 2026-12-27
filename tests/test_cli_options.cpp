// What the program is started with. A double-click on a project, or "Open with", starts it
// with the file's path; that path was ignored, and the user got an empty "Untitled".
#include "app/CliOptions.h"

#include <gtest/gtest.h>

using materializr::CliOptions;
using materializr::parseArgs;

namespace {
template <int N> CliOptions parse(const char* const (&argv)[N]) { return parseArgs(N, argv); }
} // namespace

TEST(CliOptions, AProjectFileIsOpened) {
    const auto o = parse({"materializr", "/home/a/My phone/bracket.mzr"});
    ASSERT_EQ(o.files.size(), 1u);
    EXPECT_EQ(o.files[0], "/home/a/My phone/bracket.mzr");
}

TEST(CliOptions, SeveralFilesKeepTheirOrder) {
    const auto o = parse({"materializr", "b.mzr", "--x11", "a.materializr"});
    ASSERT_EQ(o.files.size(), 2u);
    EXPECT_EQ(o.files[0], "b.mzr");
    EXPECT_EQ(o.files[1], "a.materializr");
    EXPECT_TRUE(o.forceX11);
}

TEST(CliOptions, TheValueOfAnOptionIsNotAFile) {
    const auto o = parse({"materializr", "--log", "/tmp/x.log", "--ui-scale", "1.5", "p.mzr"});
    ASSERT_EQ(o.files.size(), 1u);
    EXPECT_EQ(o.files[0], "p.mzr");
    EXPECT_STREQ(o.logPath, "/tmp/x.log");
    EXPECT_FLOAT_EQ(o.uiScale, 1.5f);
}

TEST(CliOptions, OptionsItDoesNotKnowAreNotFiles) {
    const auto o = parse({"materializr", "-psn_0_12345", "--something", ""});
    EXPECT_TRUE(o.files.empty());
}
