#pragma once

#include "database.h"

// The plots of a trial, numbered for the statistics.
struct Database::TrialData {
    struct Plot {
        int entry, rep, repGroup, range, pass; // repGroup: 0, 1, ... in this trial
        QString barcode;
        bool check;
        qint64 id;
    };
    QString code, design;
    AnalysisModel::Terms terms;
    int reps = 0, blocks = 0; // blocks: those in the model
    bool splitReps = false;   // reps have several blocks, which the model leaves out
    QList<Plot> plots;
    QHash<qint64, QList<FieldPlot>> values; // by trait id
    QHash<qint64, QList<int>> plotOf;       // for each value
};
