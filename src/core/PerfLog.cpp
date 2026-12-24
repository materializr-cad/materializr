#include "PerfLog.h"
#include "BugReport.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace materializr {

namespace {

// Every number goes through a stream pinned to the classic locale, so a
// decimal-comma system locale cannot turn 20.0 into 20,0 in the file.
std::ostringstream lineStream() {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::fixed << std::setprecision(1);
    return os;
}

double nsToMs(uint64_t ns) { return static_cast<double>(ns) / 1e6; }
double nsToSec(uint64_t ns) { return static_cast<double>(ns) / 1e9; }

const char* spanKey(PerfSpan s) { return s == PerfSpan::Open ? "open" : "import"; }

// A group with n = 0 is left out; it is never written as 0 ms.
void addGroup(std::ostringstream& os, const char* key,
              const std::vector<double>& v) {
    if (v.empty()) return;
    os << ",\"" << key << "\":{\"n\":" << v.size()
       << ",\"p50\":" << perfPercentile(v, 50.0)
       << ",\"p95\":" << perfPercentile(v, 95.0)
       << ",\"max\":" << *std::max_element(v.begin(), v.end()) << "}";
}

void addMem(std::ostringstream& os, const PerfLog::MemoryFn& fn) {
    if (!fn) return;
    const PerfMemory m = fn();
    if (m.usedMb >= 0) os << ",\"mem_mb\":" << m.usedMb;
    if (m.peakMb >= 0) os << ",\"mem_peak_mb\":" << m.peakMb;
}

}   // namespace

bool PerfScene::operator==(const PerfScene& o) const {
    return viewW == o.viewW && viewH == o.viewH && windowW == o.windowW
        && windowH == o.windowH && msaa == o.msaa && bodies == o.bodies
        && steps == o.steps && meshQuality == o.meshQuality
        && layout == o.layout;
}

double perfPercentile(std::vector<double> values, double p) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const long long n = static_cast<long long>(values.size());
    // Nearest rank: ceil(p*n/100), so with fewer than 20 frames p95 is max.
    long long rank =
        static_cast<long long>(std::ceil(p * static_cast<double>(n) / 100.0));
    if (rank < 1) rank = 1;
    if (rank > n) rank = n;
    return values[static_cast<size_t>(rank - 1)];
}

PerfLog::~PerfLog() {
    if (m_active) stop(m_lastNow);
}

void PerfLog::resetAll() {
    m_camera = Batch{};
    m_sketch = Batch{};
    m_lastActivity = PerfActivity::None;
    m_prevHeavy = false;
    m_prevInterrupted = false;
    m_havePrev = false;
    m_prevSwapEnd = 0;
    m_excluded = 0;
    m_scene = PerfScene{};
    m_haveScene = false;
    m_revision = 0;
    m_editOpen = false;
    m_editStart = 0;
    m_confirmAt = 0;
    m_confirmSet = false;
    m_skipLanding = false;
    m_absorbChange = false;
    m_editCount = 0;
    m_mixed = false;
    m_step.clear();
    m_session = 0;
    m_haveSession = false;
    m_noFrameSinceBegin = false;
    m_spanOpen = false;
    m_spanKind = PerfSpan::Open;
    m_spanStart = 0;
    m_spanEndedOk = false;
}

bool PerfLog::start(const std::string& path, const PerfDevice& device,
                    uint64_t nowNs, MemoryFn memory) {
    stop(nowNs);
    resetAll();
    m_memory = memory;
    // A new recording replaces the old file instead of appending to it.
    m_file.open(path, std::ios::out | std::ios::trunc);
    if (!m_file.is_open()) return false;
    m_startNs = nowNs;
    m_lastNow = nowNs;
    m_active = true;
    std::ostringstream os = lineStream();
    os << "\"type\":\"start\",\"version\":\"" << bugreport::jsonEscape(device.version)
       << "\",\"platform\":\"" << bugreport::jsonEscape(device.platform)
       << "\",\"renderer\":\"" << bugreport::jsonEscape(device.renderer)
       << "\",\"gl\":\"" << bugreport::jsonEscape(device.gl)
       << "\",\"refresh_hz\":" << device.refreshHz;
    writeLine(os.str(), nowNs);
    return true;
}

void PerfLog::stop(uint64_t nowNs) {
    if (!m_active) return;
    m_lastNow = nowNs;
    writeBatch(m_camera, "camera", nowNs);
    writeBatch(m_sketch, "sketch", nowNs);
    if (m_spanOpen) writeSpan(spanKey(m_spanKind), "unfinished", nowNs);
    // A background edit that was confirmed but never landed is the slow case
    // the reader must see, so it counts as an open edit here.
    closeEdits("unfinished", nowNs);
    m_file.close();
    m_active = false;
}

void PerfLog::flush(uint64_t nowNs) {
    if (!m_active) return;
    m_lastNow = nowNs;
    writeBatch(m_camera, "camera", nowNs);
    writeBatch(m_sketch, "sketch", nowNs);
}

bool PerfLog::active() const { return m_active; }

bool PerfLog::wantProbe() const {
    if (!m_active || m_lastActivity == PerfActivity::None) return false;
    const Batch& b =
        (m_lastActivity == PerfActivity::Camera) ? m_camera : m_sketch;
    // The 5th frame of a batch, then every 30th: 4 done means the next is 5.
    return b.open && b.count % 30UL == 4UL;
}

void PerfLog::frame(const PerfFrame& f, const PerfScene& scene,
                    const PerfState& st) {
    if (!m_active) return;
    m_lastNow = f.swapEnd;
    expireBatches(f.loopStart, f.swapEnd);

    // The open batches are written before the new scene line.
    if (!m_haveScene || !(scene == m_scene)) {
        writeBatch(m_camera, "camera", f.swapEnd);
        writeBatch(m_sketch, "sketch", f.swapEnd);
        std::ostringstream os = lineStream();
        os << "\"type\":\"scene\",\"view_px\":[" << scene.viewW << ","
           << scene.viewH << "],\"window_px\":[" << scene.windowW << ","
           << scene.windowH << "],\"msaa\":" << scene.msaa
           << ",\"mesh_quality\":\"" << bugreport::jsonEscape(scene.meshQuality)
           << "\",\"layout\":\"" << bugreport::jsonEscape(scene.layout)
           << "\",\"bodies\":" << scene.bodies << ",\"steps\":" << scene.steps;
        writeLine(os.str(), f.swapEnd);
        m_scene = scene;
        m_haveScene = true;
    }

    bool sessChanged = false;
    if (!m_haveSession) {
        m_session = st.session;
    } else if (st.session != m_session) {
        sessChanged = true;
        // An open can make its own tab: the first frame after begin() takes
        // the new session without an interruption.
        const bool silent = m_spanOpen && m_noFrameSinceBegin;
        m_session = st.session;
        if (!silent) doInterrupt(f.swapEnd);
    }
    m_haveSession = true;

    // A counted frame needs a drawn frame before it and no interrupt, wait
    // or heavy pass in between.
    const bool counts = f.activity != PerfActivity::None && !f.waited &&
                        !f.heavy && m_havePrev && !m_prevInterrupted &&
                        !m_prevHeavy;
    if (counts) {
        Batch& b =
            (f.activity == PerfActivity::Camera) ? m_camera : m_sketch;
        if (!b.open) {
            b.open = true;
            b.firstNs = f.loopStart;
        }
        ++b.count;
        m_lastActivity = f.activity;
        bool leftOut = false;
        if (f.probed) {
            // The queue is empty now, so this is processor time, and what
            // is left afterwards belongs to the graphics chip.
            b.probeCpuMs.push_back(nsToMs(f.workEnd - f.probeReady));
            b.probeGpuMs.push_back(nsToMs(f.swapStart - f.workEnd));
            m_excluded = 2;
            leftOut = true;
        } else if (m_excluded > 0) {
            --m_excluded;
            leftOut = true;
        }
        if (!leftOut) {
            b.frameMs.push_back(nsToMs(f.swapEnd - m_prevSwapEnd));
            b.workMs.push_back(
                nsToMs((f.pollStart - f.loopStart) + (f.workEnd - f.pollEnd)));
            b.swapMs.push_back(nsToMs(f.swapEnd - f.swapStart));
        }
        if (b.count >= 300UL)
            writeBatch(b, f.activity == PerfActivity::Camera ? "camera" : "sketch",
                       f.swapEnd);
    } else if (f.probed) {
        // A probe on a frame that does not count leaves no values, but the
        // frames around it are still disturbed.
        m_excluded = 2;
    }
    // Without this, a user who stops after the 4th frame leaves wantProbe()
    // true, and every idle frame would run glFinish.
    if (!counts) m_lastActivity = PerfActivity::None;

    const bool revChanged = st.revision != m_revision;
    m_revision = st.revision;
    const bool absorbed = m_absorbChange;
    m_absorbChange = false;
    if (revChanged && absorbed) m_skipLanding = false;
    if (revChanged && !absorbed && m_havePrev && !sessChanged &&
        !st.toolActive && st.steps > 0 && !m_spanOpen) {
        if (m_skipLanding) {
            m_skipLanding = false;
        } else if (m_editOpen) {
            // A change while an edit runs joins it; a heavy pass is the rest
            // of the same edit and does not raise the count.
            if (!f.heavy) ++m_editCount;
        } else {
            m_editOpen = true;
            m_editCount = 1;
            m_mixed = false;
            m_editStart = m_confirmSet
                              ? m_confirmAt
                              : (f.waited ? f.pollEnd : f.loopStart);
            m_step = st.step;
        }
        // Used once, also when the change joined a running edit: a later edit
        // must not start at this old time.
        m_confirmSet = false;
    }
    // Only frames from the edit onward can set mixed: a tool during the
    // background wait does not.
    if (m_editOpen && st.toolActive) m_mixed = true;

    if (m_spanOpen && m_spanEndedOk && !st.pending)
        writeSpan(spanKey(m_spanKind), "ok", f.swapEnd);
    if (m_editOpen && !st.pending) writeEdit("ok", f.swapEnd);

    m_prevHeavy = f.heavy;
    m_prevInterrupted = false;
    m_havePrev = true;
    m_prevSwapEnd = f.swapEnd;
    m_noFrameSinceBegin = false;
}

void PerfLog::begin(PerfSpan kind, uint64_t startNs, uint64_t nowNs) {
    // A second begin during a load does nothing. A load that only waits for
    // its result on screen gives way to the new one.
    if (!m_active || (m_spanOpen && !m_spanEndedOk)) return;
    m_lastNow = nowNs;
    if (m_spanOpen) writeSpan(spanKey(m_spanKind), "interrupted", nowNs);
    closeEdits("interrupted", nowNs);
    m_spanOpen = true;
    m_spanKind = kind;
    m_spanStart = startNs;
    m_spanEndedOk = false;
    m_noFrameSinceBegin = true;
    std::ostringstream os = lineStream();
    os << "\"type\":\"begin\",\"span\":\"" << spanKey(kind) << "\"";
    writeLine(os.str(), nowNs);
}

void PerfLog::end(PerfResult result, uint64_t nowNs) {
    if (!m_active || !m_spanOpen) return;
    m_lastNow = nowNs;
    if (result == PerfResult::Ok) {
        // Deferred until the result is on screen.
        m_spanEndedOk = true;
        return;
    }
    writeSpan(spanKey(m_spanKind),
              result == PerfResult::Failed ? "failed" : "cancelled", nowNs);
    m_absorbChange = true;
}

void PerfLog::editConfirmed(uint64_t nowNs) {
    if (!m_active) return;
    m_lastNow = nowNs;
    m_confirmAt = nowNs;
    m_confirmSet = true;
    m_skipLanding = false;
}

void PerfLog::editAbandoned() {
    if (!m_active) return;
    m_confirmSet = false;
    m_skipLanding = false;
}

void PerfLog::interrupt(uint64_t nowNs) {
    if (!m_active) return;
    m_lastNow = nowNs;
    doInterrupt(nowNs);
}

void PerfLog::writeLine(const std::string& body, uint64_t nowNs) {
    std::ostringstream os = lineStream();
    os << "{\"t\":" << nsToSec(nowNs - m_startNs) << "," << body << "}\n";
    m_file << os.str();
    // Flushed per line: a crash loses at most the frames since the last one.
    m_file.flush();
}

void PerfLog::writeBatch(Batch& b, const char* activity, uint64_t nowNs) {
    if (!b.open || b.count == 0) {
        b = Batch{};
        return;
    }
    std::ostringstream os = lineStream();
    os << "\"type\":\"frames\",\"activity\":\"" << activity
       << "\",\"frames\":" << b.count;
    addGroup(os, "frame_ms", b.frameMs);
    addGroup(os, "work_ms", b.workMs);
    addGroup(os, "swap_ms", b.swapMs);
    addGroup(os, "probe_cpu_ms", b.probeCpuMs);
    addGroup(os, "probe_gpu_ms", b.probeGpuMs);
    addMem(os, m_memory);
    writeLine(os.str(), nowNs);
    b = Batch{};
}

void PerfLog::expireBatches(uint64_t loopStartNs, uint64_t nowNs) {
    if (m_camera.open && m_camera.count > 0 &&
        loopStartNs - m_camera.firstNs >= 10000000000ull)
        writeBatch(m_camera, "camera", nowNs);
    if (m_sketch.open && m_sketch.count > 0 &&
        loopStartNs - m_sketch.firstNs >= 10000000000ull)
        writeBatch(m_sketch, "sketch", nowNs);
}

void PerfLog::closeEdits(const char* result, uint64_t nowNs) {
    if (m_editOpen) writeEdit(result, nowNs);
    if (!m_confirmSet) return;
    m_confirmSet = false;
    m_editStart = m_confirmAt;
    m_editCount = 1;
    writeEdit(result, nowNs);
}

void PerfLog::doInterrupt(uint64_t nowNs) {
    // The background result can still land later. Its start is gone by then,
    // so it must not show up as a fast edit.
    m_skipLanding = m_skipLanding || m_confirmSet;
    if (m_spanOpen) writeSpan(spanKey(m_spanKind), "interrupted", nowNs);
    closeEdits("interrupted", nowNs);
    m_absorbChange = true;
    // The frame after an interrupt does not count: the gap is not a frame.
    m_prevInterrupted = true;
}

void PerfLog::writeEdit(const char* result, uint64_t nowNs) {
    std::ostringstream os = lineStream();
    os << "\"type\":\"edit\",\"result\":\"" << result
       << "\",\"ms\":" << nsToMs(nowNs - m_editStart)
       << ",\"edits\":" << m_editCount
       << ",\"mixed\":" << ((m_mixed || m_editCount > 1) ? "true" : "false")
       << ",\"step\":\"" << bugreport::jsonEscape(m_step) << "\"";
    addMem(os, m_memory);
    writeLine(os.str(), nowNs);
    m_editOpen = false;
    m_editCount = 0;
    m_mixed = false;
    m_step.clear();
}

void PerfLog::writeSpan(const char* spanName, const char* result,
                        uint64_t nowNs) {
    std::ostringstream os = lineStream();
    os << "\"type\":\"" << spanName << "\",\"result\":\"" << result
       << "\",\"ms\":" << nsToMs(nowNs - m_spanStart);
    addMem(os, m_memory);
    writeLine(os.str(), nowNs);
    m_spanOpen = false;
    m_spanEndedOk = false;
}

}   // namespace materializr
