// A save that fails must leave the file that was there alone. It used to be
// emptied first, so a full disk or a read-only place took the saved project too.
#include "test_tmp_path.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using materializr::ProjectIO;

namespace {

std::string content(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

int bodies(const fs::path& p) {
    Document d;
    return ProjectIO::load(p.string(), d).success ? static_cast<int>(d.getAllBodyIds().size()) : -1;
}

struct SaveKeepsFile : ::testing::Test {
    fs::path dir = mzrtest::tmpPath("mzr_save_keeps_file");
    fs::path file = dir / "part.mzr";
    Document one, two;
    void SetUp() override {
        fs::remove_all(dir);
        fs::create_directories(dir);
        one.addBody(BRepPrimAPI_MakeBox(10, 10, 10).Shape(), "Box");
        two.addBody(BRepPrimAPI_MakeBox(20, 20, 20).Shape(), "Box");
        two.addBody(BRepPrimAPI_MakeSphere(5).Shape(), "Ball");
        ASSERT_TRUE(ProjectIO::save(file.string(), one).success);
    }
    void TearDown() override {
        std::error_code ec;
        fs::permissions(dir, fs::perms::owner_all, ec);
        fs::permissions(file, fs::perms::owner_all, ec);
        fs::remove_all(dir, ec);
    }
    int filesInDir() const {
        return static_cast<int>(std::distance(fs::directory_iterator(dir), fs::directory_iterator()));
    }
};

} // namespace

TEST_F(SaveKeepsFile, ReplacesTheOldOneAndLeavesNothingElse) {
    ASSERT_TRUE(ProjectIO::save(file.string(), two).success);
    EXPECT_EQ(bodies(file), 2);
    EXPECT_EQ(filesInDir(), 1);
}

TEST_F(SaveKeepsFile, AReadOnlyFileStaysAsItIs) {
    const std::string before = content(file);
    fs::permissions(file, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    fs::perm_options::remove);
#ifndef _WIN32
    if (::geteuid() == 0) GTEST_SKIP() << "root may write everywhere";
#endif
    const auto r = ProjectIO::save(file.string(), two);
    EXPECT_FALSE(r.success);
    EXPECT_FALSE(r.errorMessage.empty());
    EXPECT_EQ(content(file), before);
    EXPECT_EQ(filesInDir(), 1);
}

#ifndef _WIN32
// Runs in a child: the limit on the size of a file stands for a full disk.
template <class Fn> int inChild(Fn fn) {
    const pid_t pid = ::fork();
    if (pid == 0) ::_exit(fn());
    int status = 0;
    ::waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int saveWithRoomFor(rlim_t bytes, const fs::path& file, const Document& doc) {
    return inChild([&] {
        std::signal(SIGXFSZ, SIG_IGN);   // write() then fails, as on a full disk
        const rlimit lim{bytes, bytes};
        ::setrlimit(RLIMIT_FSIZE, &lim);
        return ProjectIO::save(file.string(), doc).success ? 0 : 1;
    });
}

TEST_F(SaveKeepsFile, AFullDiskLeavesTheOldOne) {
    const std::string before = content(file);
    EXPECT_EQ(saveWithRoomFor(300, file, two), 1);
    EXPECT_EQ(content(file), before);
    EXPECT_EQ(filesInDir(), 1);
}

// Less than one buffer: it reaches the disk only when the file is closed.
TEST_F(SaveKeepsFile, AFullDiskIsNoticedAtTheVeryEnd) {
    Document empty;
    const fs::path fresh = dir / "empty.mzr";
    EXPECT_EQ(saveWithRoomFor(10, fresh, empty), 1);
    EXPECT_FALSE(fs::exists(fresh));
    EXPECT_EQ(filesInDir(), 1);
}

TEST_F(SaveKeepsFile, ALinkStaysALinkAndRightsStay) {
    const fs::path link = dir / "link.mzr";
    fs::create_symlink(file, link);
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read);
    const auto rights = fs::status(file).permissions();
    ASSERT_TRUE(ProjectIO::save(link.string(), two).success);
    EXPECT_TRUE(fs::is_symlink(link));
    EXPECT_EQ(bodies(file), 2);
    EXPECT_EQ(fs::status(file).permissions(), rights);
}

TEST_F(SaveKeepsFile, WorksInAFolderThatTakesNoNewFile) {
    if (::geteuid() == 0) GTEST_SKIP() << "root may write everywhere";
    fs::permissions(dir, fs::perms::owner_read | fs::perms::owner_exec);
    ASSERT_TRUE(ProjectIO::save(file.string(), two).success);
    EXPECT_EQ(bodies(file), 2);
}
#endif
