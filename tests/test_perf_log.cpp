// Tests for the speed log. A fake clock feeds every frame, so each number in
// the file is exact and no real time, window or GL context is involved.
#include "core/PerfLog.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

using materializr::PerfActivity;
using materializr::PerfDevice;
using materializr::PerfFrame;
using materializr::PerfLog;
using materializr::PerfMemory;
using materializr::PerfResult;
using materializr::PerfScene;
using materializr::PerfSpan;
using materializr::PerfState;
using materializr::perfPercentile;

namespace {

constexpr uint64_t MS = 1000000ull;

std::string readWholeFile(const std::string& path) {
    std::ifstream in(path);
    std::ostringstream os;
    os << in.rdbuf();
    return os.str();
}

int countIn(const std::string& text, const std::string& needle) {
    int n = 0;
    for (size_t p = text.find(needle); p != std::string::npos;
         p = text.find(needle, p + needle.size()))
        ++n;
    return n;
}

bool hasIn(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

// The first line containing the needle, or empty when none does.
std::string lineWith(const std::string& text, const std::string& needle) {
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        if (hasIn(line, needle)) return line;
        if (end == text.size()) break;
        start = end + 1;
    }
    return {};
}

// The number that follows a key such as "ms": , stopped at the next comma.
double valueAfterKey(const std::string& line, const std::string& key) {
    const size_t p = line.find(key);
    if (p == std::string::npos) return -1.0;
    return std::strtod(line.c_str() + p + key.size(), nullptr);
}

PerfDevice testDevice() {
    PerfDevice d;
    d.version = "1.8.1";
    d.platform = "TestOS";
    d.renderer = "TestGPU";
    d.gl = "OpenGL ES 3.0";
    d.refreshHz = 60.0;
    return d;
}

class PerfLogTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::string(::testing::TempDir()) + "mz_speedlog_test.txt";
        std::remove(path_.c_str());
        state_.session = 1;
        state_.steps = 3;
        scene_.viewW = 800;
        scene_.viewH = 600;
        scene_.windowW = 800;
        scene_.windowH = 600;
        scene_.msaa = 4;
        scene_.bodies = 2;
        scene_.steps = 3;
        scene_.meshQuality = "Medium";
        scene_.layout = "Classic";
    }

    void TearDown() override {
        if (log_.active()) log_.stop(clock_);
        std::remove(path_.c_str());
    }

    bool startRec() {
        return log_.start(path_, testDevice(), clock_,
                          [] { return PerfMemory{100, 200}; });
    }

    // One main-loop pass laid out from a base time. The helper never probes
    // unless a test fills probed in itself.
    PerfFrame frameAt(uint64_t baseNs, PerfActivity act, uint64_t periodMs,
                      uint64_t workMs) {
        PerfFrame f;
        f.loopStart = f.pollStart = f.pollEnd = baseNs;
        f.workEnd = f.swapStart = baseNs + workMs * MS;
        f.swapEnd = baseNs + periodMs * MS;
        f.activity = act;
        return f;
    }

    void send(const PerfFrame& f) {
        log_.frame(f, scene_, state_);
        clock_ = f.swapEnd;
    }

    void feed(int n, PerfActivity act, uint64_t periodMs, uint64_t workMs) {
        for (int i = 0; i < n; ++i) send(frameAt(clock_, act, periodMs, workMs));
    }

    uint64_t clock_ = 0;   // ns, stands in for platformTicksNs()
    std::string path_;
    PerfScene scene_;
    PerfState state_;
    PerfLog log_;
};

TEST_F(PerfLogTest, PercentileNearestRank) {
    std::vector<double> v(100);
    for (int i = 0; i < 100; ++i) v[i] = static_cast<double>(i + 1);
    EXPECT_DOUBLE_EQ(perfPercentile(v, 50.0), 50.0);
    EXPECT_DOUBLE_EQ(perfPercentile(v, 95.0), 95.0);
    EXPECT_DOUBLE_EQ(perfPercentile({}, 50.0), 0.0);
    const std::vector<double> one{42.0};
    EXPECT_DOUBLE_EQ(perfPercentile(one, 50.0), 42.0);
    EXPECT_DOUBLE_EQ(perfPercentile(one, 95.0), 42.0);
}

TEST_F(PerfLogTest, StopWritesOneBatch) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(60, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"frames\""), 1);
    EXPECT_TRUE(hasIn(text, "\"activity\":\"camera\",\"frames\":60"));
    EXPECT_TRUE(hasIn(text, "\"frame_ms\":{\"n\":60,\"p50\":20.0"));
    EXPECT_TRUE(hasIn(text, "\"work_ms\":{\"n\":60,\"p50\":8.0"));
}

TEST_F(PerfLogTest, VerySlowFramesCount) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(7, PerfActivity::Camera, 400, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"frames\":7"));
    EXPECT_TRUE(hasIn(text, "\"frame_ms\":{\"n\":7,\"p50\":400.0"));
}

TEST_F(PerfLogTest, BatchEndsAt300Frames) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(301, PerfActivity::Camera, 20, 8);
    // The 300th frame closed the batch already; the file has the first line.
    std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"frames\""), 1);
    EXPECT_TRUE(hasIn(text, "\"frames\":300,"));
    log_.stop(clock_);
    text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"frames\""), 2);
    EXPECT_TRUE(hasIn(text, "\"frames\":1,"));
}

TEST_F(PerfLogTest, BatchEndsAfterTenSeconds) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(10, PerfActivity::Camera, 20, 8);
    feed(200, PerfActivity::None, 66, 8);   // over ten seconds pass here
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"frames\""), 1);
    EXPECT_TRUE(hasIn(text, "\"activity\":\"camera\",\"frames\":10"));
}

TEST_F(PerfLogTest, WaitedAndHeavyFramesDoNotCount) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(5, PerfActivity::Camera, 20, 8);
    PerfFrame waited = frameAt(clock_, PerfActivity::Camera, 20, 8);
    waited.waited = true;
    send(waited);
    feed(3, PerfActivity::Camera, 20, 8);
    PerfFrame heavy = frameAt(clock_, PerfActivity::Camera, 20, 8);
    heavy.heavy = true;
    send(heavy);
    send(frameAt(clock_, PerfActivity::Camera, 20, 8));   // after a heavy pass
    feed(2, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"frames\":10"));
}

TEST_F(PerfLogTest, CameraAndSketchAreSeparate) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(20, PerfActivity::Camera, 20, 8);
    feed(20, PerfActivity::Sketch, 20, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"frames\""), 2);
    EXPECT_TRUE(hasIn(text, "\"activity\":\"camera\",\"frames\":20"));
    EXPECT_TRUE(hasIn(text, "\"activity\":\"sketch\",\"frames\":20"));
}

TEST_F(PerfLogTest, ProbeSchedule) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    for (int i = 1; i <= 70; ++i) {
        const bool expectProbe = (i == 5 || i == 35 || i == 65);
        EXPECT_EQ(log_.wantProbe(), expectProbe) << "before frame " << i;
        send(frameAt(clock_, PerfActivity::Camera, 20, 8));
    }
}

TEST_F(PerfLogTest, ProbeFramesAreLeftOut) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(4, PerfActivity::Camera, 20, 8);
    ASSERT_TRUE(log_.wantProbe());
    PerfFrame f = frameAt(clock_, PerfActivity::Camera, 20, 8);
    f.probed = true;
    f.probeReady = f.pollEnd + 2 * MS;
    f.workEnd = f.pollEnd + 10 * MS;      // 8 ms of processor time
    f.swapStart = f.workEnd + 3 * MS;     // 3 ms left on the graphics chip
    send(f);
    feed(15, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"frames\":20"));
    EXPECT_TRUE(hasIn(text, "\"frame_ms\":{\"n\":17,"));
    EXPECT_TRUE(hasIn(text,
        "\"probe_cpu_ms\":{\"n\":1,\"p50\":8.0,\"p95\":8.0,\"max\":8.0}"));
    EXPECT_TRUE(hasIn(text,
        "\"probe_gpu_ms\":{\"n\":1,\"p50\":3.0,\"p95\":3.0,\"max\":3.0}"));
}

TEST_F(PerfLogTest, NoProbeNoKey) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(10, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_FALSE(hasIn(text, "probe_"));
}

TEST_F(PerfLogTest, EditSettles) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    state_.step = "fillet";
    send(frameAt(clock_, PerfActivity::None, 20, 8));   // history changed
    feed(2, PerfActivity::None, 20, 8);                 // still computing
    state_.pending = false;
    send(frameAt(clock_, PerfActivity::None, 20, 8));   // result on screen
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 1);
    const std::string line = lineWith(text, "\"type\":\"edit\"");
    EXPECT_TRUE(hasIn(line, "\"result\":\"ok\""));
    EXPECT_TRUE(hasIn(line, "\"ms\":80.0"));
    EXPECT_TRUE(hasIn(line, "\"edits\":1"));
    EXPECT_TRUE(hasIn(line, "\"mixed\":false"));
    EXPECT_TRUE(hasIn(line, "\"step\":\"fillet\""));
}

TEST_F(PerfLogTest, JoinedEditsAreMixed) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    state_.revision = 2;                                  // joins the edit
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    state_.pending = false;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    log_.stop(clock_);
    const std::string line = lineWith(readWholeFile(path_), "\"type\":\"edit\"");
    EXPECT_TRUE(hasIn(line, "\"edits\":2"));
    EXPECT_TRUE(hasIn(line, "\"mixed\":true"));
}

TEST_F(PerfLogTest, ToolDuringEditIsMixed) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    state_.toolActive = true;                             // tool during span
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    state_.toolActive = false;
    state_.pending = false;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    log_.stop(clock_);
    const std::string line = lineWith(readWholeFile(path_), "\"type\":\"edit\"");
    EXPECT_TRUE(hasIn(line, "\"edits\":1"));
    EXPECT_TRUE(hasIn(line, "\"mixed\":true"));
}

TEST_F(PerfLogTest, PreviewIsNotAnEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.toolActive = true;
    for (int i = 0; i < 50; ++i) {
        state_.revision++;
        send(frameAt(clock_, PerfActivity::None, 20, 8));
    }
    state_.toolActive = false;
    state_.revision++;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 1);
}

TEST_F(PerfLogTest, BackgroundEditStartsAtConfirm) {
    ASSERT_TRUE(startRec());
    log_.editConfirmed(clock_);                           // confirmation at 0 s
    feed(1, PerfActivity::None, 20, 8);
    state_.toolActive = true;
    feed(58, PerfActivity::None, 1000, 100);              // computed in background
    state_.toolActive = false;
    state_.revision = 1;
    state_.pending = true;
    send(frameAt(clock_, PerfActivity::None, 1000, 100)); // history changed ~58 s
    state_.pending = false;
    send(frameAt(clock_, PerfActivity::None, 1000, 100)); // result on screen
    log_.stop(clock_);
    const std::string line = lineWith(readWholeFile(path_), "\"type\":\"edit\"");
    const double ms = valueAfterKey(line, "\"ms\":");
    EXPECT_GE(ms, 59900.0);
    EXPECT_LE(ms, 60200.0);
    EXPECT_TRUE(hasIn(line, "\"edits\":1"));
    EXPECT_TRUE(hasIn(line, "\"mixed\":false"));   // the wait does not set it
}

TEST_F(PerfLogTest, WaitIsLeftOut) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    // One pass with every timestamp different: 3 ms of polling, 50 ms of
    // waiting, 10 ms of work, 6 ms of swap inside a 70 ms period.
    PerfFrame waited = frameAt(clock_, PerfActivity::Camera, 0, 0);
    waited.pollStart = clock_ + 3 * MS;
    waited.pollEnd = clock_ + 53 * MS;
    waited.workEnd = clock_ + 63 * MS;
    waited.swapStart = clock_ + 64 * MS;
    waited.swapEnd = clock_ + 70 * MS;
    waited.waited = true;
    state_.revision = 1;
    send(waited);   // edit starts at pollEnd and settles on the same pass
    const std::string editLine =
        lineWith(readWholeFile(path_), "\"type\":\"edit\"");
    EXPECT_TRUE(hasIn(editLine, "\"ms\":17.0"));         // 70 - 53
    PerfFrame counted = frameAt(clock_, PerfActivity::Camera, 0, 0);
    counted.pollStart = clock_ + 3 * MS;
    counted.pollEnd = clock_ + 53 * MS;
    counted.workEnd = clock_ + 63 * MS;
    counted.swapStart = clock_ + 64 * MS;
    counted.swapEnd = clock_ + 70 * MS;
    send(counted);   // after a counted frame: work 13 ms, swap 6 ms
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"work_ms\":{\"n\":1,\"p50\":13.0"));
    EXPECT_TRUE(hasIn(text, "\"swap_ms\":{\"n\":1,\"p50\":6.0"));
}

TEST_F(PerfLogTest, HeavyFollowUpIsOneEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    state_.revision = 2;
    PerfFrame heavy = frameAt(clock_, PerfActivity::None, 20, 8);
    heavy.heavy = true;
    send(heavy);   // the rest of the same edit, it does not raise the count
    state_.pending = false;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    log_.stop(clock_);
    const std::string line = lineWith(readWholeFile(path_), "\"type\":\"edit\"");
    EXPECT_TRUE(hasIn(line, "\"edits\":1"));
    EXPECT_TRUE(hasIn(line, "\"mixed\":false"));
}

TEST_F(PerfLogTest, AbandonedEditIsForgotten) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.editConfirmed(clock_);
    log_.editAbandoned();
    clock_ += 60000 * MS;                                // time passes, no edit
    state_.revision = 1;
    send(frameAt(clock_, PerfActivity::None, 20, 8));    // one frame long
    log_.stop(clock_);
    const std::string line = lineWith(readWholeFile(path_), "\"type\":\"edit\"");
    EXPECT_TRUE(hasIn(line, "\"ms\":20.0"));
}

TEST_F(PerfLogTest, OpenWritesBeginThenResult) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.begin(PerfSpan::Open, clock_, clock_);
    for (int i = 0; i < 3; ++i) {
        state_.revision++;
        state_.pending = true;
        send(frameAt(clock_, PerfActivity::None, 20, 8));
    }
    log_.end(PerfResult::Ok, clock_);
    send(frameAt(clock_, PerfActivity::None, 20, 8));    // still pending
    state_.pending = false;
    send(frameAt(clock_, PerfActivity::None, 20, 8));    // result on screen
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"type\":\"begin\",\"span\":\"open\""));
    EXPECT_EQ(countIn(text, "\"type\":\"open\""), 1);
    EXPECT_TRUE(hasIn(lineWith(text, "\"type\":\"open\""), "\"result\":\"ok\""));
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 0);
}

TEST_F(PerfLogTest, FailedOpenHasNoEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.begin(PerfSpan::Open, clock_, clock_);
    state_.revision = 1;
    state_.pending = true;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    log_.end(PerfResult::Failed, clock_);
    state_.steps = 0;
    state_.revision = 2;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(lineWith(text, "\"type\":\"open\""), "\"result\":\"failed\""));
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 0);
}

TEST_F(PerfLogTest, UnfinishedOpenIsVisible) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.begin(PerfSpan::Open, clock_, clock_);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(lineWith(text, "\"type\":\"open\""), "\"result\":\"unfinished\""));
}

TEST_F(PerfLogTest, InterruptEndsSpanAndChain) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    send(frameAt(clock_, PerfActivity::None, 20, 8));   // an edit is open
    log_.interrupt(clock_);
    clock_ += 5000 * MS;                                 // five seconds away
    feed(5, PerfActivity::Camera, 20, 8);                // first pass back: no count
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(lineWith(text, "\"type\":\"edit\""), "\"result\":\"interrupted\""));
    const std::string frames = lineWith(text, "\"activity\":\"camera\"");
    EXPECT_TRUE(hasIn(frames, "\"max\":20.0"));          // the gap stays out
}

TEST_F(PerfLogTest, OpenIntoNewTabIsNotInterrupted) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.begin(PerfSpan::Open, clock_, clock_);
    state_.session = 2;                                  // the open made its own tab
    send(frameAt(clock_, PerfActivity::None, 20, 8));    // first pass after begin
    log_.end(PerfResult::Ok, clock_);
    state_.pending = false;
    send(frameAt(clock_, PerfActivity::None, 20, 8));   // result on screen
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(lineWith(text, "\"type\":\"open\""), "\"result\":\"ok\""));
    EXPECT_FALSE(hasIn(text, "interrupted"));
}

TEST_F(PerfLogTest, SessionChangeIsNotAnEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.session = 2;
    state_.revision = 1;
    send(frameAt(clock_, PerfActivity::None, 20, 8));
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 0);
    EXPECT_FALSE(hasIn(text, "interrupted"));
}

TEST_F(PerfLogTest, SecondRecordingStartsClean) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(1, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    state_.revision = 1;
    ASSERT_TRUE(startRec());                             // same path replaces it
    send(frameAt(clock_, PerfActivity::None, 20, 8));   // first pass of the new one
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"start\""), 1);
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 0);
    log_.stop(clock_);
}

TEST_F(PerfLogTest, SceneWritesOnlyOnChange) {
    ASSERT_TRUE(startRec());
    send(frameAt(clock_, PerfActivity::None, 20, 8));   // first pass writes scene
    send(frameAt(clock_, PerfActivity::None, 20, 8));   // same scene: nothing
    scene_.bodies = 4;
    send(frameAt(clock_, PerfActivity::None, 20, 8));   // changed scene
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"scene\""), 2);
}

TEST_F(PerfLogTest, DestructorWritesTheBatch) {
    {
        PerfLog local;
        ASSERT_TRUE(local.start(path_, testDevice(), clock_,
                                [] { return PerfMemory{100, 200}; }));
        uint64_t c = clock_;
        auto push = [&](PerfActivity act) {
            const PerfFrame f = frameAt(c, act, 20, 8);
            local.frame(f, scene_, state_);
            c = f.swapEnd;
        };
        push(PerfActivity::None);
        for (int i = 0; i < 20; ++i) push(PerfActivity::Camera);
    }   // the destructor stops with the last time seen and writes the batch
    const std::string line = lineWith(readWholeFile(path_), "\"activity\":\"camera\"");
    EXPECT_TRUE(hasIn(line, "\"frames\":20"));
}

TEST_F(PerfLogTest, NumbersUseAPoint) {
    struct CommaNum : std::numpunct<char> {
        char do_decimal_point() const override { return ','; }
    };
    const std::locale saved = std::locale();
    std::locale::global(std::locale(saved, new CommaNum));
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(5, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    std::locale::global(saved);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"p50\":20.0"));
    EXPECT_FALSE(hasIn(text, "20,0"));
}

TEST_F(PerfLogTest, StringsAreEscaped) {
    PerfDevice d = testDevice();
    d.renderer = "A\"B\\C";
    ASSERT_TRUE(log_.start(path_, d, clock_,
                           [] { return PerfMemory{100, 200}; }));
    log_.stop(clock_);
    EXPECT_TRUE(hasIn(readWholeFile(path_), R"("renderer":"A\"B\\C")"));
}

TEST_F(PerfLogTest, IdleFramesAreNotProbed) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(4, PerfActivity::Camera, 20, 8);
    ASSERT_TRUE(log_.wantProbe());
    feed(1, PerfActivity::None, 20, 8);   // the user stopped moving
    EXPECT_FALSE(log_.wantProbe());
}

TEST_F(PerfLogTest, OpenWaitsForItsEnd) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.begin(PerfSpan::Open, clock_, clock_);
    feed(2, PerfActivity::None, 20, 8);   // nothing pending, but still loading
    EXPECT_EQ(countIn(readWholeFile(path_), "\"type\":\"open\""), 0);
    log_.end(PerfResult::Failed, clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"open\""), 1);
    EXPECT_TRUE(hasIn(text, "\"result\":\"failed\""));
}

TEST_F(PerfLogTest, UnfinishedEditIsVisible) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    feed(1, PerfActivity::None, 20, 8);
    log_.stop(clock_);
    const std::string line = lineWith(readWholeFile(path_), "\"type\":\"edit\"");
    EXPECT_TRUE(hasIn(line, "\"result\":\"unfinished\""));
}

TEST_F(PerfLogTest, UnfinishedConfirmIsVisible) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.editConfirmed(clock_);           // a thread is being cut
    feed(5, PerfActivity::None, 1000, 8);
    log_.stop(clock_);
    const std::string line = lineWith(readWholeFile(path_), "\"type\":\"edit\"");
    EXPECT_TRUE(hasIn(line, "\"result\":\"unfinished\",\"ms\":5000.0"));
}

TEST_F(PerfLogTest, InterruptedConfirmDoesNotLandAsAFastEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.editConfirmed(clock_);
    feed(5, PerfActivity::None, 1000, 8);
    log_.interrupt(clock_);               // the app went to the background
    state_.revision = 1;
    feed(1, PerfActivity::None, 20, 8);   // the result lands
    std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 1);
    EXPECT_TRUE(hasIn(text, "\"result\":\"interrupted\",\"ms\":5000.0"));
    state_.revision = 2;                  // the next edit counts again
    feed(1, PerfActivity::None, 20, 8);
    text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 2);
}

TEST_F(PerfLogTest, ConfirmIsUsedOnce) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    feed(1, PerfActivity::None, 20, 8);   // an edit is running
    log_.editConfirmed(clock_);
    state_.revision = 2;                  // the confirmed one joins it
    feed(1, PerfActivity::None, 20, 8);
    state_.pending = false;
    feed(1, PerfActivity::None, 20, 8);
    clock_ += 60000 * MS;
    state_.revision = 3;
    state_.step = "later";
    feed(1, PerfActivity::None, 20, 8);
    log_.stop(clock_);
    const std::string line = lineWith(readWholeFile(path_), "\"step\":\"later\"");
    EXPECT_TRUE(hasIn(line, "\"ms\":20.0"));
}

TEST_F(PerfLogTest, SessionChangeInterruptsAnEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    feed(1, PerfActivity::None, 20, 8);
    state_.session = 2;                   // the user went to another tab
    state_.revision = 7;
    state_.pending = false;
    feed(1, PerfActivity::None, 20, 8);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"edit\""), 1);
    EXPECT_TRUE(hasIn(text, "\"result\":\"interrupted\""));
}

TEST_F(PerfLogTest, BatchIsWrittenBeforeTheNewScene) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(10, PerfActivity::Camera, 20, 8);
    scene_.bodies = 9;
    feed(1, PerfActivity::None, 20, 8);
    const std::string text = readWholeFile(path_);
    const size_t frames = text.find("\"type\":\"frames\"");
    const size_t scene = text.find("\"bodies\":9");
    ASSERT_NE(frames, std::string::npos);
    ASSERT_NE(scene, std::string::npos);
    EXPECT_LT(frames, scene);
}

TEST_F(PerfLogTest, BeginInterruptsAnEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    feed(1, PerfActivity::None, 20, 8);
    log_.begin(PerfSpan::Open, clock_, clock_);
    EXPECT_TRUE(hasIn(lineWith(readWholeFile(path_), "\"type\":\"edit\""),
                      "\"result\":\"interrupted\""));
}

TEST_F(PerfLogTest, SecondBeginDuringALoadDoesNothing) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.begin(PerfSpan::Open, clock_, clock_);
    feed(1, PerfActivity::None, 1000, 8);
    log_.begin(PerfSpan::Import, clock_, clock_);
    log_.end(PerfResult::Failed, clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"begin\""), 1);
    EXPECT_TRUE(hasIn(text, "\"type\":\"open\",\"result\":\"failed\",\"ms\":1000.0"));
}

TEST_F(PerfLogTest, BeginWhileTheLastOpenSettles) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.begin(PerfSpan::Open, clock_, clock_);
    log_.end(PerfResult::Ok, clock_);
    state_.pending = true;
    feed(1, PerfActivity::None, 1000, 8);
    log_.begin(PerfSpan::Import, clock_, clock_);
    log_.end(PerfResult::Failed, clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"type\":\"open\",\"result\":\"interrupted\""));
    EXPECT_TRUE(hasIn(text, "\"type\":\"begin\",\"span\":\"import\""));
    EXPECT_TRUE(hasIn(text, "\"type\":\"import\",\"result\":\"failed\""));
}

TEST_F(PerfLogTest, ProbeFramesAreLeftOutOfWorkAndSwap) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(4, PerfActivity::Camera, 20, 8);
    PerfFrame f = frameAt(clock_, PerfActivity::Camera, 20, 8);
    f.probed = true;
    f.probeReady = f.pollEnd;
    send(f);
    feed(15, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"work_ms\":{\"n\":17,"));
    EXPECT_TRUE(hasIn(text, "\"swap_ms\":{\"n\":17,"));
}

TEST_F(PerfLogTest, ProbeOnAnUncountedFrameDisturbsTheNextTwo) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    PerfFrame f = frameAt(clock_, PerfActivity::Camera, 20, 8);
    f.probed = true;
    f.waited = true;
    f.probeReady = f.pollEnd;
    send(f);
    feed(10, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "\"frames\":10,\"frame_ms\":{\"n\":8,"));
    EXPECT_FALSE(hasIn(text, "probe_"));
}

TEST_F(PerfLogTest, FlushWritesTheOpenBatch) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(10, PerfActivity::Camera, 20, 8);
    log_.flush(clock_);
    EXPECT_TRUE(log_.active());
    EXPECT_TRUE(hasIn(readWholeFile(path_), "\"activity\":\"camera\",\"frames\":10"));
}

TEST_F(PerfLogTest, CancelledIsNotFailed) {
    ASSERT_TRUE(startRec());
    log_.begin(PerfSpan::Import, clock_, clock_);
    log_.end(PerfResult::Cancelled, clock_);
    EXPECT_TRUE(hasIn(readWholeFile(path_),
                      "\"type\":\"import\",\"result\":\"cancelled\""));
}

TEST_F(PerfLogTest, MemoryIsWrittenWhenKnown) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(5, PerfActivity::Camera, 20, 8);
    log_.stop(clock_);
    EXPECT_TRUE(hasIn(lineWith(readWholeFile(path_), "\"type\":\"frames\""),
                      "\"mem_mb\":100,\"mem_peak_mb\":200"));
    ASSERT_TRUE(log_.start(path_, testDevice(), clock_, [] { return PerfMemory{}; }));
    log_.begin(PerfSpan::Open, clock_, clock_);
    log_.stop(clock_);
    EXPECT_FALSE(hasIn(readWholeFile(path_), "mem_"));
}

TEST_F(PerfLogTest, P95IsNotTheMaximum) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(99, PerfActivity::Camera, 20, 8);
    feed(1, PerfActivity::Camera, 500, 8);
    log_.stop(clock_);
    EXPECT_TRUE(hasIn(readWholeFile(path_),
        "\"frame_ms\":{\"n\":100,\"p50\":20.0,\"p95\":20.0,\"max\":500.0}"));
}

TEST_F(PerfLogTest, TimeCountsFromTheStart) {
    clock_ = 500000 * MS;
    ASSERT_TRUE(startRec());
    clock_ += 3000 * MS;
    log_.begin(PerfSpan::Open, clock_, clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_TRUE(hasIn(text, "{\"t\":0.0,\"type\":\"start\""));
    EXPECT_TRUE(hasIn(text, "{\"t\":3.0,\"type\":\"begin\""));
}

TEST_F(PerfLogTest, AnExpiredBatchKeepsTheTimesInOrder) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    feed(2, PerfActivity::Camera, 20, 8);
    clock_ += 11000 * MS;
    const PerfFrame f = frameAt(clock_, PerfActivity::None, 7000, 8);
    log_.begin(PerfSpan::Open, clock_, clock_ + 100 * MS);
    send(f);
    const std::string text = readWholeFile(path_);
    EXPECT_NEAR(valueAfterKey(lineWith(text, "\"type\":\"frames\""), "\"t\":"),
                18.1, 0.05);
}

TEST_F(PerfLogTest, AChangeFromAClosedSpanIsNotAnEdit) {
    for (const bool failed : {true, false}) {
        ASSERT_TRUE(startRec());
        feed(1, PerfActivity::None, 20, 8);
        log_.begin(PerfSpan::Open, clock_, clock_);
        state_.revision++;                // the load got part of the way
        if (failed) log_.end(PerfResult::Failed, clock_);
        else log_.interrupt(clock_);
        feed(1, PerfActivity::None, 20, 8);
        EXPECT_EQ(countIn(readWholeFile(path_), "\"type\":\"edit\""), 0) << failed;
        state_.revision++;                // the next edit counts again
        feed(1, PerfActivity::None, 20, 8);
        EXPECT_EQ(countIn(readWholeFile(path_), "\"type\":\"edit\""), 1) << failed;
    }
}

TEST_F(PerfLogTest, AnInterruptedEditDoesNotComeBack) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    feed(1, PerfActivity::None, 20, 8);
    log_.interrupt(clock_);
    state_.revision = 2;                  // its heavy part ran in the background
    state_.pending = false;
    feed(1, PerfActivity::None, 20, 8);
    EXPECT_EQ(countIn(readWholeFile(path_), "\"type\":\"edit\""), 1);
}

TEST_F(PerfLogTest, BeginClosesAConfirmedEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.editConfirmed(clock_);
    log_.begin(PerfSpan::Open, clock_, clock_);
    state_.revision = 1;
    log_.end(PerfResult::Ok, clock_);
    feed(1, PerfActivity::None, 20, 8);
    clock_ += 60000 * MS;
    state_.revision = 2;
    state_.step = "later";
    feed(1, PerfActivity::None, 20, 8);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"result\":\"interrupted\""), 1);
    EXPECT_TRUE(hasIn(lineWith(text, "\"step\":\"later\""), "\"ms\":20.0"));
}

TEST_F(PerfLogTest, StopWritesTheOpenAndTheConfirmedEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;
    state_.pending = true;
    feed(1, PerfActivity::None, 20, 8);
    log_.editConfirmed(clock_);
    feed(5, PerfActivity::None, 1000, 8);
    log_.stop(clock_);
    const std::string text = readWholeFile(path_);
    EXPECT_EQ(countIn(text, "\"type\":\"edit\",\"result\":\"unfinished\""), 2);
    EXPECT_TRUE(hasIn(text, "\"result\":\"unfinished\",\"ms\":5000.0"));
}

TEST_F(PerfLogTest, InterruptedConfirmCanLandMuchLater) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    log_.editConfirmed(clock_);
    log_.interrupt(clock_);
    feed(50, PerfActivity::None, 20, 8);  // back in the app, still computing
    state_.revision = 1;
    feed(1, PerfActivity::None, 20, 8);   // the result lands
    EXPECT_EQ(countIn(readWholeFile(path_), "\"type\":\"edit\""), 1);
}

// A thread cut that fails to land: the app calls editAbandoned() and the
// revision it reports does not move. The next edit must be there, with its
// own time. The app was in the background during the cut in the second round.
TEST_F(PerfLogTest, EditAfterAFailedLandingIsRecorded) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    for (int round = 1; round <= 2; ++round) {
        log_.editConfirmed(clock_);
        feed(5, PerfActivity::None, 1000, 8);
        if (round == 2) log_.interrupt(clock_);
        log_.editAbandoned();
        feed(3, PerfActivity::None, 20, 8);
        state_.revision = static_cast<unsigned>(round);
        state_.step = "real" + std::to_string(round);
        feed(1, PerfActivity::None, 20, 8);
        const std::string line =
            lineWith(readWholeFile(path_), "\"step\":\"" + state_.step + "\"");
        EXPECT_TRUE(hasIn(line, "\"result\":\"ok\",\"ms\":20.0")) << line;
    }
}

TEST_F(PerfLogTest, AnEmptyHistoryIsNotAnEdit) {
    ASSERT_TRUE(startRec());
    feed(1, PerfActivity::None, 20, 8);
    state_.revision = 1;                  // New project cleared the history
    state_.steps = 0;
    feed(1, PerfActivity::None, 20, 8);
    EXPECT_EQ(countIn(readWholeFile(path_), "\"type\":\"edit\""), 0);
}

TEST_F(PerfLogTest, StartFailsOnBadPath) {
    EXPECT_FALSE(log_.start("/no/such/folder/x", testDevice(), clock_,
                            [] { return PerfMemory{100, 200}; }));
    EXPECT_FALSE(log_.active());
    EXPECT_FALSE(log_.wantProbe());
}

}   // namespace
