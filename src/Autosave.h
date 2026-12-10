// Annotation autosave: each slide's annotations live in the app's data folder
// (%LOCALAPPDATA%\WSILabs\OpenScope\annotations on Windows, or data\annotations
// next to the exe in portable mode; see AppPaths.h), keyed by
// the slide's content rather than its path, so a renamed or moved slide
// still finds them and slides on read-only shares work. Export is for
// sharing; this is just so nothing is lost.
//
// The file is the wsi-viewer layer document (it keeps layers, their
// settings and locks) plus an "openscope" member with the slide's last path.
#pragma once

#include <QString>

class AnnotationModel;

namespace autosave {

// Identity of a slide: a hash of its size and its first and last MiB (for a
// folder, e.g. DICOM: its files' names and sizes). Empty if unreadable.
QString slideKey(const QString& slidePath);
QString folder();
QString fileFor(const QString& key);
// The slide's saved annotations: fileFor(key) or, in portable mode, a file
// saved in the per-user folder before the app went portable. Empty if none.
QString savedFile(const QString& key);

// How many annotations the slide's saved file holds; -1 when there's no
// saved file (or it can't be read).
int savedCount(const QString& key);
// Writes the model's annotations for the slide with this key (removes the
// file when there are none); `slidePath` is recorded as a hint. Returns
// false and sets `error` on failure.
bool save(const AnnotationModel& m, const QString& key, const QString& slidePath, QString* error);
// Loads the slide's saved annotations into `m` (which should be empty).
// Returns false if there were none or they couldn't be read (`error` set
// only for the latter).
bool restore(AnnotationModel& m, const QString& key, QString* error);

}  // namespace autosave
