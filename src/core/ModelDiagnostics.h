#pragma once
// A short text block of numbers about the open model, appended to the log that
// Help > Report a Bug attaches. In-app reports come from a bot account, so the
// reporter is never notified when we reply and almost never sends the project:
// whatever we can learn about "this solid looks wrong" has to be in the report.
//
// NUMBERS AND TYPES ONLY. No body, sketch or step names, no paths, no sketch
// geometry: the log is posted on a public issue. Never meshes anything itself (it
// reads triangulations the viewport already made), and stops at a time budget so
// a huge model cannot stall the dialog.
#include <string>

// Document and History are global classes (not in materializr::).
class Document;
class History;

namespace materializr {

// `loadedSavedBy` is the version that wrote the file this session opened ("" for a
// new or pre-tagging project); `resyncedAtLoad` says whether opening it replayed
// the model from its sketches.
std::string modelDiagnostics(const Document& doc, const History* history,
                             const std::string& loadedSavedBy, bool resyncedAtLoad);
} // namespace materializr
