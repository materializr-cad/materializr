// Projects and exports in a folder with letters of other alphabets. On Windows the
// file window gives UTF-8 names, and only a program whose code page is UTF-8 can open
// them: packaging/windows/utf8.manifest, which this test is linked with as well.
#include "test_tmp_path.h"
#include "core/Document.h"
#include "io/BrepIO.h"
#include "io/ObjExport.h"
#include "io/ProjectIO.h"
#include <BRepPrimAPI_MakeBox.hxx>
#include <gtest/gtest.h>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace materializr;

namespace {
// J u-umlaut rgen, three Cyrillic letters, two Chinese ones
const char* kFolder = "J\xc3\xbcrgen \xd0\x98\xd0\xbc\xd1\x8f \xe6\x9d\x8e\xe5\x9b\x9b";
const char* kName = "Gr\xc3\xb6\xc3\x9f" "e 2";
} // namespace

TEST(UnicodePaths, SaveOpenAndExport) {
    // The real name, whatever the code page is.
    const fs::path dir = fs::path(mzrtest::tmpPath("mzr_unicode")) / fs::u8path(kFolder);
    fs::remove_all(dir);
    fs::create_directories(dir);
    // The name as the app gets it from the file window.
    const std::string base = mzrtest::tmpPath("mzr_unicode") + "/" + kFolder + "/" + kName;

    Document doc;
    doc.addBody(BRepPrimAPI_MakeBox(10, 10, 10).Shape(), "Box");
    const auto saved = ProjectIO::save(base + ".mzr", doc);
    ASSERT_TRUE(saved.success) << saved.errorMessage;
    EXPECT_TRUE(fs::exists(dir / fs::u8path(std::string(kName) + ".mzr"))) << "under its own name";

    Document back;
    const auto loaded = ProjectIO::load(base + ".mzr", back);
    ASSERT_TRUE(loaded.success) << loaded.errorMessage;
    EXPECT_EQ(back.getAllBodyIds().size(), 1u);

    // One writer of our own, and one of OpenCASCADE.
    EXPECT_TRUE(ObjExport::exportFile(base + ".obj", doc).success);
    EXPECT_TRUE(BrepIO::exportFile(base + ".brep", doc).success);
    EXPECT_TRUE(fs::exists(dir / fs::u8path(std::string(kName) + ".obj")));
    EXPECT_TRUE(fs::exists(dir / fs::u8path(std::string(kName) + ".brep")));
    Document imported;
    EXPECT_TRUE(BrepIO::import(base + ".brep", imported).success);

    fs::remove_all(fs::path(mzrtest::tmpPath("mzr_unicode")));
}
