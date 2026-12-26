#pragma once
// Sketches that a move of a body took along, as text for a step's params: for each the
// document id and the plane it had before ("id x y z  nx ny nz  xx xy xz", by blanks).
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>

#include <cstdio>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace materializr {

using SketchPlanes = std::vector<std::pair<int, gp_Pln>>;

inline std::string sketchPlanesText(const SketchPlanes& planes) {
    std::string out;
    char b[40];
    for (const auto& [id, plane] : planes) {
        out += (out.empty() ? "" : " ") + std::to_string(id);
        const gp_Ax3& a = plane.Position();
        for (const gp_XYZ& v : {a.Location().XYZ(), a.Direction().XYZ(), a.XDirection().XYZ()})
            for (int i = 1; i <= 3; ++i) {
                std::snprintf(b, sizeof(b), " %.17g", v.Coord(i));
                out += b;
            }
    }
    return out;
}

// What can be read; a damaged entry ends the list.
inline SketchPlanes parseSketchPlanes(const std::string& text) {
    SketchPlanes out;
    std::istringstream in(text);
    int id = -1;
    while (in >> id) {
        double d[9];
        bool ok = true;
        for (double& v : d) ok = ok && static_cast<bool>(in >> v);
        if (!ok || id < 0) break;
        try {
            out.push_back({id, gp_Pln(gp_Ax3(gp_Pnt(d[0], d[1], d[2]), gp_Dir(d[3], d[4], d[5]),
                                             gp_Dir(d[6], d[7], d[8])))});
        } catch (...) { break; }   // no direction, or two along each other
    }
    return out;
}

} // namespace materializr
