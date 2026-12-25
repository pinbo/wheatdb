#pragma once

#include <QList>

// Value of one plot: which entry it is and which block it stands in.
struct PlotValue {
    int entry;
    int block;
    double value;
};

// Least-squares fit of value = entry + block + error. Unavailable numbers are NaN.
struct Fit {
    int count = 0;
    int errorDf = 0;
    bool connected = true; // false: blocks share no entries, so means are not adjusted
    QList<double> means;   // block-adjusted mean per entry
    double mean, min, max; // of the raw values
    double errorMs, cv, f, p, heritability, lsd;
    double errorSs = 0, blockOnlySs = 0; // left over with lines and blocks, and with blocks only
    int entries = 0, blocks = 0;         // with values
    QList<double> residuals, fieldEffects; // per value; effects of the block, as the difference from the average
};

Fit fitEntries(const QList<PlotValue> &values, int entryCount, int blockCount);

double fTestP(double f, double df1, double df2); // upper tail
double tQuantile975(double df);
