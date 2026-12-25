#pragma once

#include <QList>
#include <QString>
#include <QStringList>

struct DesignSpec {
    enum Type { Rcbd, Augmented, Alpha, Unreplicated };
    Type type = Rcbd;
    int entries = 0;
    QList<int> checks;     // indices of the entries that are checks
    int reps = 3;          // RCBD and alpha-lattice
    int blocks = 4;        // augmented
    int blockSize = 5;     // alpha-lattice
    int plotsPerRange = 10;
    bool serpentine = true;
    quint32 seed = 1;

    static QStringList typeNames();
    QString description() const;
};

struct PlannedPlot {
    int number; // e.g. 101, 102, ... 201
    int rep;
    int block;  // 0: no blocks within the rep
    int range;
    int pass;
    int entry;  // index
};

// The same specification always gives the same layout. Throws Error if it is not possible.
QList<PlannedPlot> makeDesign(const DesignSpec &spec);
