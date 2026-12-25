#pragma once

#include "statistics.h"

#include <QString>

// Correction for differences within the field, on top of reps and blocks.
enum class FieldCorrection {
    None,
    RangePass, // each range and each pass has an effect
    Trend      // also a smooth trend over the field
};

struct FieldPlot {
    int line = 0, block = 0; // block: rep, or rep x block
    double value = 0;
    int range = 0, pass = 0; // 0 if unknown
};

struct VarianceComponent {
    QString source;
    double variance = 0;
    double effectiveDf = 0;
};

struct FieldFit : Fit {
    bool fitted = false; // false: not enough data or no positions, see problem
    QString problem;
    bool noTrend = false; // a trend was asked for, but there are fewer than 5 ranges or passes
    double lineDf = 0;
    double deviance = 0; // -2 log REML likelihood, up to a constant
    QList<VarianceComponent> components; // the last one is the error
};

// Linear mixed model: lines and blocks are fixed, field effects are random with variances from REML.
// Means are for the average position in the field. LSD uses the average standard error of a difference.
FieldFit fitField(const QList<FieldPlot> &plots, int lineCount, int blockCount, FieldCorrection correction);
