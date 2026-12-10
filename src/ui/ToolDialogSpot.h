#pragma once
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

namespace materializr {

// Where tool dialogs open once the user has dragged one - see ui/ToolDialog.h. Kept apart
// from that header so Application.h can hold and persist it without pulling in ImGui
// internals.
struct ToolDialogSpot {
    bool  set = false;     // the user has dragged a dialog (or a saved spot was loaded)
    float rightOff = 0.f;  // dialog right edge - viewport right edge (<= 0)
    float topOff = 0.f;    // dialog top - viewport top
};
inline ToolDialogSpot& toolDialogSpot() { static ToolDialogSpot s; return s; }

// Sizes the user has dragged tool dialogs to (#234), per dialog, in logical px (x uiScale at use) so
// they survive a change of layout or scale. A dialog with no entry keeps sizing itself to its content.
struct ToolDialogSizes {
    std::map<std::string, std::pair<float, float>> bySize;
    int rev = 0;   // bumped on every change, so the app knows to write the settings again
};
inline ToolDialogSizes& toolDialogSizes() { static ToolDialogSizes s; return s; }

// "name=w,h;name=w,h" - what is written to the settings file.
inline std::string serializeToolDialogSizes() {
    std::string out;
    for (const auto& kv : toolDialogSizes().bySize) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "=%.0f,%.0f", kv.second.first, kv.second.second);
        if (!out.empty()) out += ';';
        out += kv.first + buf;
    }
    return out;
}
inline void parseToolDialogSizes(const std::string& text) {
    auto& m = toolDialogSizes().bySize;
    m.clear();
    size_t i = 0;
    while (i < text.size()) {
        size_t end = text.find(';', i);
        if (end == std::string::npos) end = text.size();
        const std::string item = text.substr(i, end - i);
        i = end + 1;
        const size_t eq = item.rfind('=');
        if (eq == std::string::npos || eq == 0) continue;
        float w = 0, h = 0;
        if (std::sscanf(item.c_str() + eq + 1, "%f,%f", &w, &h) != 2) continue;
        if (w < 100.0f || h < 60.0f || w > 4000.0f || h > 4000.0f) continue;
        m[item.substr(0, eq)] = {w, h};
    }
}

} // namespace materializr
