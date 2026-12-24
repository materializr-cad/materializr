#pragma once
// Speed log: one JSON line per event so slow devices can be measured
// without a computer attached. Off by default; when off every method is a
// single bool test, which is the whole cost budget for the main loop. Pure
// data and file work - no GL, no SDL, no app code - so it is testable
// headless. Times are ns from platformTicksNs() and are passed in, never
// read here.

#include <cstdint>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace materializr {

enum class PerfActivity { None, Camera, Sketch };
enum class PerfSpan { Open, Import };
enum class PerfResult { Ok, Failed, Cancelled };

// Memory snapshot. -1 means the platform could not tell; the key is then
// left out of the line rather than written as a misleading zero.
struct PerfMemory { int usedMb = -1, peakMb = -1; };

struct PerfDevice { std::string version, platform, renderer, gl; double refreshHz = 0; };

struct PerfScene {
    int viewW = 0, viewH = 0, windowW = 0, windowH = 0, msaa = 0, bodies = 0, steps = 0;
    std::string meshQuality, layout;
    bool operator==(const PerfScene&) const;
};

// One main-loop pass. probeReady is when the first glFinish of a probe frame
// returned; probed says the frame actually ran one.
struct PerfFrame {
    uint64_t loopStart = 0, pollStart = 0, pollEnd = 0, probeReady = 0, workEnd = 0, swapStart = 0, swapEnd = 0;
    bool waited = false, heavy = false, probed = false;
    PerfActivity activity = PerfActivity::None;
};

// What the log needs to know about the document at frame time.
struct PerfState {
    uint64_t session = 0;       // changes on every tab switch
    unsigned revision = 0;      // moves when a history change really landed
    int steps = 0;              // History::stepCount()
    bool toolActive = false;    // a history change is a preview
    bool pending = false;       // something is still being computed or meshed
    std::string step;           // typeId of the current step, may be empty
};

class PerfLog {
public:
    using MemoryFn = std::function<PerfMemory()>;
    // Stops with the last time seen, so an ordinary exit still writes the
    // open batch instead of losing it.
    ~PerfLog();
    // Calls stop() first and resets all state, so a second recording
    // replaces the old file instead of appending to it.
    bool start(const std::string& path, const PerfDevice&, uint64_t nowNs, MemoryFn);
    void stop(uint64_t nowNs);
    void flush(uint64_t nowNs);                             // export: writes the open batches
    bool active() const;
    bool wantProbe() const;                                 // ask directly before beginFrame()
    void frame(const PerfFrame&, const PerfScene&, const PerfState&);   // after every swap
    void begin(PerfSpan, uint64_t startNs, uint64_t nowNs);
    void end(PerfResult, uint64_t nowNs);
    void editConfirmed(uint64_t nowNs);                     // a background edit starts at confirmation, not at the tap
    void editAbandoned();
    void interrupt(uint64_t nowNs);                         // tab switch, background, error

private:
    struct Batch {
        bool open = false;
        uint64_t firstNs = 0;
        unsigned long count = 0;
        std::vector<double> frameMs, workMs, swapMs, probeCpuMs, probeGpuMs;
    };

    void writeLine(const std::string& body, uint64_t nowNs);
    void writeBatch(Batch& b, const char* activity, uint64_t nowNs);
    void expireBatches(uint64_t loopStartNs, uint64_t nowNs);
    void doInterrupt(uint64_t nowNs);
    void closeEdits(const char* result, uint64_t nowNs);
    void writeEdit(const char* result, uint64_t nowNs);
    void writeSpan(const char* spanName, const char* result, uint64_t nowNs);
    void resetAll();

    bool m_active = false;
    std::ofstream m_file;
    uint64_t m_startNs = 0;
    uint64_t m_lastNow = 0;
    MemoryFn m_memory;

    // Frame batches, one per activity, so camera and sketch never mix.
    Batch m_camera, m_sketch;
    PerfActivity m_lastActivity = PerfActivity::None;  // what wantProbe() schedules against
    // The frame after a heavy pass does not count either: the pass changed
    // what the frame did, so its timing belongs to neither group.
    bool m_prevHeavy = false;
    bool m_prevInterrupted = false;
    bool m_havePrev = false;
    uint64_t m_prevSwapEnd = 0;
    unsigned long m_excluded = 0;   // probe frame plus the next two

    PerfScene m_scene;
    bool m_haveScene = false;

    // Edit tracking: the revision at the last frame, and the open edit if any.
    unsigned m_revision = 0;
    bool m_editOpen = false;
    uint64_t m_editStart = 0;
    uint64_t m_confirmAt = 0;        // when editConfirmed() fired
    bool m_confirmSet = false;       // own flag: the time can legitimately be 0
    // The next frame can still show a change that belongs to work that was
    // just closed; that change is not a new edit.
    bool m_absorbChange = false;
    bool m_skipLanding = false;      // a confirmed edit was interrupted before it landed
    int m_editCount = 0;
    bool m_mixed = false;
    std::string m_step;

    uint64_t m_session = 0;
    bool m_haveSession = false;
    bool m_noFrameSinceBegin = false;

    // Open span (open/import): running, started at startNs. end(Ok) is
    // deferred until the result is on screen; a failure writes at once.
    bool m_spanOpen = false;
    PerfSpan m_spanKind = PerfSpan::Open;
    uint64_t m_spanStart = 0;
    bool m_spanEndedOk = false;
};

double perfPercentile(std::vector<double> values, double p);

} // namespace materializr
