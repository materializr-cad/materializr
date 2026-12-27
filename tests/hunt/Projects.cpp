// The sketches of real projects: each one that a step is built from is built again as it
// is, moved 3 mm to the side, and moved back. One line for each, to compare two versions
// of the app with the same folder.
#include "Hunt.h"

#include "core/SketchCascadeTarget.h"
#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace materializr;

namespace hunt {
namespace {

bool shift(World& w, int sketch, float by) {
    const auto live = w.doc->getSketch(sketch);
    const auto before = std::make_shared<Sketch>(*live);
    for (const auto& p : before->getPoints()) live->movePoint(p.id, {p.pos.x + by, p.pos.y});
    auto edit = std::make_unique<SketchEditOp>(live, before, std::make_shared<Sketch>(*live));
    edit->setSketchId(sketch);
    return w.hist->pushOperation(std::move(edit), *w.doc) && rebuildFromSketch(w, sketch);
}

std::string shortly(const Look& all) {
    std::string out;
    for (const BodyLook& b : all) {
        char text[90];
        std::snprintf(text, sizeof(text), " %.1f@%.1f,%.1f,%.1f", b.volume, b.centre[0], b.centre[1], b.centre[2]);
        out += text;
    }
    return out;
}

std::vector<std::string> lookAt(const std::string& path, double seconds) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    std::vector<std::string> out;
    World w;
    if (!open(w, path)) return {"does not open"};
    std::vector<int> sketches;
    for (const auto& [sketch, made] : w.links())
        if (w.doc->getSketch(sketch) && !w.doc->getSketch(sketch)->getPoints().empty()) sketches.push_back(sketch);
    for (int sketch : sketches) {
        if (std::chrono::steady_clock::now() > until) return out.push_back("time is up"), out;
        const Look before = look(w);
        const bool a = rebuildFromSketch(w, sketch);
        const Look again = look(w);
        const bool b = shift(w, sketch, 3);
        const Look moved = look(w);
        const bool c = shift(w, sketch, -3);
        const Look back = look(w);
        auto word = [](bool ok, bool equal) { return !ok ? "refused" : equal ? "same" : "CHANGED"; };
        out.push_back("sketch " + std::to_string(sketch) + ": again " + word(a, same(before, again)) +
                      ", back " + word(c, same(again, back)) + ", moved" +
                      (b ? shortly(moved) : std::string(" refused")));
    }
    return out;
}

} // namespace

int projects(const std::vector<std::string>& args) {
    std::string folder, out, against;
    double seconds = 60;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--out" && i + 1 < args.size()) out = args[++i];
        else if (args[i] == "--against" && i + 1 < args.size()) against = args[++i];
        else if (args[i] == "--seconds" && i + 1 < args.size()) seconds = std::atof(args[++i].c_str());
        else folder = args[i];
    }
    if (folder.empty()) return std::printf("hunt projects FOLDER [--out FILE] [--against FILE] [--seconds N]\n"), 2;
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::u8path(folder)))
        if (entry.path().extension() == ".mzr") files.push_back(entry.path());
    std::sort(files.begin(), files.end());

    std::map<std::string, std::string> old;
    if (!against.empty()) {
        std::ifstream in(std::filesystem::u8path(against));
        if (!in) return std::printf("cannot read %s\n", against.c_str()), 2;
        for (std::string line; std::getline(in, line);)
            if (const size_t tab = line.find('\t'); tab != std::string::npos) {
                const std::string rest = line.substr(tab + 1);
                old[line.substr(0, tab) + "\t" + rest.substr(0, rest.find(':'))] = rest;
            }
    }
    std::ofstream file;
    if (!out.empty()) file.open(std::filesystem::u8path(out));
    int lines = 0, different = 0;
    for (const auto& path : files) {
        const std::string name = path.filename().u8string();
        for (const std::string& line : lookAt(path.u8string(), seconds)) {
            ++lines;
            if (file) file << name << '\t' << line << std::endl;
            if (against.empty()) {
                std::printf("%s  %s\n", name.c_str(), line.c_str());
            } else if (const auto it = old.find(name + "\t" + line.substr(0, line.find(':')));
                       it != old.end() && it->second != line) {
                ++different;
                std::printf("%s\n   before: %s\n   now:    %s\n", name.c_str(), it->second.c_str(), line.c_str());
            }
            std::fflush(stdout);
        }
    }
    std::printf("%d projects, %d lines%s\n", static_cast<int>(files.size()), lines,
                against.empty() ? "" : (", " + std::to_string(different) + " different").c_str());
    return different ? 1 : 0;
}

} // namespace hunt
