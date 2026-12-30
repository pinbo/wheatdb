#pragma once

#include "database.h"

QStringList pictureSuffixes(); // of the files that can be added on this system

// When a picture was taken, as the camera or the file name says. Empty if neither does.
QString pictureDate(const QString &file, const QString &name);

// Finds the plot in names such as PLOT123_1.jpg. The rest after the plot name must not start with a letter or digit.
class PlotNames {
public:
    explicit PlotNames(const QHash<QString, Database::PlotPlace> &places) : PlotNames(places.keys()) {}
    explicit PlotNames(const QStringList &names); // also of other things than plots
    QString plotOf(const QString &fileName) const; // barcode, empty if there is none

private:
    QHash<QString, QString> m_names; // as they are in file names
};
