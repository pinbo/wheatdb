#pragma once

#include "database.h"

// How a line did in the trials it shared with the checks. Only differences within trials are used, so good and
// bad years or places do not matter.
struct CheckComparison {
    struct InTrial {
        int trial = 0; // as in the analysis
        double mean = 0, checks = 0;
        QList<int> checkEntries;
        int rank = 0, ranked = 0; // among all lines of the trial, 1 is the best (or highest without an index weight)
    };
    struct Row {
        int entry = 0;
        QList<InTrial> trials;
        double mean = 0, checks = 0; // over these trials
        double difference = 0, percent = 0, p = 0; // NaN if unavailable. P is of a paired t-test over trials
        int higher = 0; // trials in which the line was higher than the checks
    };
    QList<Row> rows;       // lines that were in a trial with a check
    int without = 0;       // lines with data that were not
    bool sameChecks = true; // in all trials
};

// The checks are the lines marked as such in each trial, or the given entries in all trials. A check is compared
// with the other checks.
CheckComparison compareWithChecks(const Analysis &analysis, qsizetype trait, const QSet<int> &checks = {});
