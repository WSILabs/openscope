// How each slide is turned for viewing, remembered per slide (View > Rotate
// Right / Left), by its autosave key (autosave::slideKey). Only a slide
// turned differently from its default (Slide::defaultRotation) is stored.
#pragma once

#include <QSettings>
#include <QString>
#include <QVariantMap>

namespace viewrotation {

// The rotation to show the slide with `key` at: the one saved for it, else
// `defaultRotation`. Degrees clockwise. Safe from worker threads.
inline int forSlide(const QString& key, int defaultRotation) {
    const QVariantMap saved = QSettings().value("view/rotations").toMap();
    return !key.isEmpty() && saved.contains(key) ? saved.value(key).toInt() : defaultRotation;
}

inline void save(const QString& key, int rotation, int defaultRotation) {
    if (key.isEmpty()) return;
    QSettings st;
    QVariantMap saved = st.value("view/rotations").toMap();
    if (rotation == defaultRotation) saved.remove(key);
    else saved.insert(key, rotation);
    if (saved.isEmpty()) st.remove("view/rotations");
    else st.setValue("view/rotations", saved);
}

}  // namespace viewrotation
