#pragma once

#include <QFileInfo>

// QSaveFile follows symlinks. Missing paths have no canonical name, so
// compare their absolute names instead of treating two empty names as equal.
inline bool sameFile(const QString &first, const QString &second) {
    const QFileInfo a(first), b(second);
    const QString canonical = a.canonicalFilePath();
    return a.absoluteFilePath() == b.absoluteFilePath()
        || (!canonical.isEmpty() && canonical == b.canonicalFilePath());
}
