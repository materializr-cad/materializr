#include "IgesIO.h"
#include "../core/Document.h"

#include <IGESControl_Reader.hxx>
#include <IGESControl_Writer.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <BRepLib.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Compound.hxx>
#include <BRep_Builder.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <gp_Trsf.hxx>
#include <gp_Ax1.hxx>
#include <Interface_Static.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <Standard_Failure.hxx>
#include <Standard_ErrorHandler.hxx>

#include <algorithm>
#include <cmath>
#include <vector>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace materializr {

namespace {

// A solid of `shell` if it closes: every edge joins exactly two faces, or a face
// with itself. Two bodies that touch share edges of more; those are not one skin.
bool closedSolid(const TopoDS_Shell& shell, TopoDS_Solid& solid) {
    TopTools_IndexedMapOfShape edges;
    std::vector<int> uses(1, 0);
    for (TopExp_Explorer ex(shell, TopAbs_EDGE); ex.More(); ex.Next()) {
        const size_t k = static_cast<size_t>(edges.Add(ex.Current()));
        if (k >= uses.size()) uses.resize(k + 1, 0);
        ++uses[k];
    }
    for (int i = 1; i <= edges.Extent(); ++i)
        if (uses[i] != 2 && !BRep_Tool::Degenerated(TopoDS::Edge(edges(i)))) return false;
    BRepBuilderAPI_MakeSolid make(shell);
    if (!make.IsDone()) return false;
    solid = make.Solid();
    return BRepLib::OrientClosedSolid(solid);
}

// The faces sewn together. Closed skins go to `solids`, the rest to `open`.
// False if the sewing did not work.
bool sewFaces(const TopTools_IndexedMapOfShape& faces, std::vector<TopoDS_Shape>& solids,
              std::vector<TopoDS_Shape>& open) {
    try {
        OCC_CATCH_SIGNALS
        std::vector<TopoDS_Shell> shells;
        std::vector<TopoDS_Shape> single;
        BRepBuilderAPI_Sewing sewing(1e-3);
        for (int i = 1; i <= faces.Extent(); ++i) sewing.Add(faces(i));
        sewing.Perform();
        const TopoDS_Shape sewn = sewing.SewedShape();
        if (sewn.IsNull()) return false;
        for (TopExp_Explorer ex(sewn, TopAbs_SHELL); ex.More(); ex.Next())
            shells.push_back(TopoDS::Shell(ex.Current()));
        for (TopExp_Explorer ex(sewn, TopAbs_FACE, TopAbs_SHELL); ex.More(); ex.Next())
            single.push_back(ex.Current());
        std::vector<TopoDS_Shape> closed, rest;
        TopoDS_Solid solid;
        for (const TopoDS_Shell& shell : shells) {
            if (closedSolid(shell, solid)) closed.push_back(solid);
            else rest.push_back(shell);
        }
        for (const TopoDS_Shape& face : single) {   // a ball is one face, sewn to itself
            BRep_Builder builder;
            TopoDS_Shell shell;
            builder.MakeShell(shell);
            builder.Add(shell, face);
            if (closedSolid(shell, solid)) closed.push_back(solid);
            else rest.push_back(face);
        }
        solids.insert(solids.end(), closed.begin(), closed.end());
        open.insert(open.end(), rest.begin(), rest.end());
        return true;
    } catch (...) {
        return false;
    }
}

double volumeOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props);
    return props.Mass();
}

// The solids of one body: a skin inside another skin is a hollow of that one.
void joinHollows(std::vector<TopoDS_Shape>& solids) {
    if (solids.size() < 2 || solids.size() > 200) return;   // compares each with each
    std::sort(solids.begin(), solids.end(), [](const TopoDS_Shape& a, const TopoDS_Shape& b) {
        return volumeOf(a) > volumeOf(b); });
    std::vector<TopoDS_Shape> out;
    std::vector<TopoDS_Solid> skins;   // of each entry of `out`, without its hollows
    for (const TopoDS_Shape& shape : solids) {
        const TopoDS_Solid solid = TopoDS::Solid(shape);
        const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(TopExp_Explorer(solid, TopAbs_VERTEX).Current()));
        size_t in = 0;
        while (in < out.size() &&
               BRepClass3d_SolidClassifier(skins[in], at, 1e-4).State() != TopAbs_IN) ++in;
        if (in == out.size()) {
            out.push_back(solid);
            skins.push_back(solid);
        } else {
            BRep_Builder().Add(out[in], TopExp_Explorer(solid, TopAbs_SHELL).Current().Reversed());
        }
    }
    solids.swap(out);
}

// Group by group first: a file usually keeps the faces of a body together, and
// two bodies that touch must not become one. What stays open is tried together.
std::vector<TopoDS_Shape> joinFaces(const std::vector<TopoDS_Shape>& roots) {
    std::vector<TopoDS_Shape> out;
    TopTools_IndexedMapOfShape left;
    for (const TopoDS_Shape& root : roots) {
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(root, TopAbs_FACE, faces);
        std::vector<TopoDS_Shape> solids, open;
        if (faces.Extent() == 0) { out.push_back(root); continue; }   // curves, points
        if (!sewFaces(faces, solids, open)) open.assign(1, root);
        try { joinHollows(solids); } catch (...) {}
        out.insert(out.end(), solids.begin(), solids.end());
        for (const TopoDS_Shape& shape : open) TopExp::MapShapes(shape, TopAbs_FACE, left);
    }
    if (left.Extent() == 0) return out;
    std::vector<TopoDS_Shape> open;
    if (!sewFaces(left, out, open))
        for (int i = 1; i <= left.Extent(); ++i) open.push_back(left(i));
    out.insert(out.end(), open.begin(), open.end());
    return out;
}

} // namespace

ImportResult IgesIO::import(const std::string& filePath, Document& doc) {
    ImportResult result;

    // OCCT can throw Standard_Failure / std::bad_alloc on malformed or adversarial
    // IGES geometry (during TransferRoots / shape handling). Catch it so a bad
    // import is a graceful error rather than an uncaught exception that aborts the
    // whole process (an instant crash, notably on Android) - mirrors StepIO::import.
    try {
    OCC_CATCH_SIGNALS // convert an OCCT kernel fault on a crafted file into the catch below
    IGESControl_Reader reader;
    IFSelect_ReturnStatus status = reader.ReadFile(filePath.c_str());

    if (status != IFSelect_RetDone) {
        result.errorMessage = "Failed to read IGES file: " + filePath;
        switch (status) {
            case IFSelect_RetError:
                result.errorMessage += " (read error)";
                break;
            case IFSelect_RetFail:
                result.errorMessage += " (read failure)";
                break;
            case IFSelect_RetVoid:
                result.errorMessage += " (file is empty)";
                break;
            default:
                result.errorMessage += " (unknown error)";
                break;
        }
        return result;
    }

    // Bound the work before the (synchronous, UI-thread) transfer: a crafted file
    // with a huge root/entity count would otherwise drive unbounded allocation and
    // time, and the per-sub-shape importCount could in theory overflow. 100k is far
    // beyond any real IGES model.
    const Standard_Integer kMaxEntities = 100000;
    if (reader.NbRootsForTransfer() > kMaxEntities) {
        result.errorMessage = "IGES file has too many entities to import";
        return result;
    }

    // Transfer all roots
    Standard_Integer nbRoots = reader.TransferRoots();
    if (nbRoots == 0) {
        result.errorMessage = "No shapes found in IGES file.";
        return result;
    }

    int importCount = 0;

    // Disk Z-up → scene Y-up, the StepIO convention. IGES skipped this for
    // years ("i don't think anyone even noticed it was sideways" - Steve),
    // which left IGES imports lying down relative to STEP imports (#46).
    gp_Trsf zUpToYUp;
    zUpToYUp.SetRotation(gp_Ax1(gp_Pnt(0.0, 0.0, 0.0), gp_Dir(1.0, 0.0, 0.0)),
                         -M_PI * 0.5);

    // Most IGES files hold loose surfaces and no solids, our own exports too:
    // every face came in as a body of its own, without a volume (#294). Join
    // them where their edges meet, and make a solid of each closed skin.
    std::vector<TopoDS_Shape> roots;
    bool anySolid = false;
    TopTools_IndexedMapOfShape looseFaces;
    for (Standard_Integer i = 1; i <= reader.NbShapes(); ++i) {
        roots.push_back(reader.Shape(i));
        if (TopExp_Explorer(roots.back(), TopAbs_SOLID).More()) anySolid = true;
        TopExp::MapShapes(roots.back(), TopAbs_FACE, looseFaces);
    }
    const int kMaxFacesToJoin = 20000;   // sewing is slow on more
    if (!anySolid && looseFaces.Extent() <= kMaxFacesToJoin) roots = joinFaces(roots);

    // Iterate over transferred shapes
    for (const TopoDS_Shape& root : roots) {
        if (importCount >= kMaxEntities) {
            result.errorMessage = "IGES file produced too many bodies to import";
            return result;
        }
        TopoDS_Shape shape = root;
        try {
            BRepBuilderAPI_Transform xf(shape, zUpToYUp, /*copy=*/true);
            if (xf.IsDone() && !xf.Shape().IsNull()) shape = xf.Shape();
        } catch (...) {}

        // Explore for solids first
        bool foundSolids = false;
        for (TopExp_Explorer explorer(shape, TopAbs_SOLID); explorer.More(); explorer.Next()) {
            const TopoDS_Solid& solid = TopoDS::Solid(explorer.Current());
            ++importCount;
            std::string name = "Imported_" + std::to_string(importCount);
            doc.addBody(solid, name);
            foundSolids = true;
        }

        // If no solids, try shells
        if (!foundSolids) {
            bool foundShells = false;
            for (TopExp_Explorer explorer(shape, TopAbs_SHELL); explorer.More(); explorer.Next()) {
                const TopoDS_Shell& shell = TopoDS::Shell(explorer.Current());
                ++importCount;
                std::string name = "Imported_" + std::to_string(importCount);
                doc.addBody(shell, name);
                foundShells = true;
            }

            // If no shells, try faces
            if (!foundShells) {
                for (TopExp_Explorer explorer(shape, TopAbs_FACE); explorer.More(); explorer.Next()) {
                    const TopoDS_Face& face = TopoDS::Face(explorer.Current());
                    ++importCount;
                    std::string name = "Imported_" + std::to_string(importCount);
                    doc.addBody(face, name);
                }
            }
        }
    }

    if (importCount == 0) {
        // If no specific sub-shapes found, add the top-level shapes directly
        for (Standard_Integer i = 1; i <= reader.NbShapes(); ++i) {
            TopoDS_Shape shape = reader.Shape(i);
            if (!shape.IsNull()) {
                ++importCount;
                std::string name = "Imported_" + std::to_string(importCount);
                doc.addBody(shape, name);
            }
        }
    }

    result.success = true;
    result.bodiesImported = importCount;
    return result;
    } catch (const Standard_Failure& e) {
        result.success = false;
        result.errorMessage = std::string("IGES import failed: ") + e.GetMessageString();
    } catch (const std::exception& e) {
        result.success = false;
        result.errorMessage = std::string("IGES import failed: ") + e.what();
    } catch (...) {
        result.success = false;
        result.errorMessage = "IGES import failed: unrecognized error";
    }
    return result;
}

ExportResult IgesIO::exportFile(const std::string& filePath, const Document& doc) {
    ExportResult result;

    std::vector<int> allIds = doc.getAllBodyIds();
    if (allIds.empty()) {
        result.errorMessage = "No bodies to export.";
        return result;
    }

    IGESControl_Writer writer;

    // Scene Y-up → disk Z-up (+90° about X), matching StepIO::exportBodies -
    // see the import-side note (#46).
    gp_Trsf yUpToZUp;
    yUpToZUp.SetRotation(gp_Ax1(gp_Pnt(0.0, 0.0, 0.0), gp_Dir(1.0, 0.0, 0.0)),
                         M_PI * 0.5);

    int bodyCount = 0;
    for (int id : allIds) {
        if (doc.isBodyVisible(id)) {
            try {
                const TopoDS_Shape& shape = doc.getBody(id);
                if (!shape.IsNull()) {
                    TopoDS_Shape outShape = shape;
                    try {
                        BRepBuilderAPI_Transform xf(shape, yUpToZUp, /*copy=*/true);
                        if (xf.IsDone() && !xf.Shape().IsNull()) outShape = xf.Shape();
                    } catch (...) {}
                    writer.AddShape(outShape);
                    ++bodyCount;
                }
            } catch (const std::exception& e) {
                result.errorMessage = "Error accessing body ID " + std::to_string(id) +
                                      ": " + e.what();
                return result;
            }
        }
    }

    if (bodyCount == 0) {
        result.errorMessage = "No visible bodies to export.";
        return result;
    }

    writer.ComputeModel();

    if (!writer.Write(filePath.c_str())) {
        result.errorMessage = "Failed to write IGES file: " + filePath;
        return result;
    }

    result.success = true;
    return result;
}

} // namespace materializr
