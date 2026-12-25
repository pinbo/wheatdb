#include "design.h"

#include "tablereader.h"

#include <QRandomGenerator>

#include <algorithm>
#include <numeric>

using namespace Qt::StringLiterals;

namespace {

void shuffle(QList<int> &items, QRandomGenerator &random)
{
    for (qsizetype i = items.size() - 1; i > 0; --i)
        items.swapItemsAt(i, random.bounded(int(i) + 1));
}

QList<int> range(int count)
{
    QList<int> list(count);
    std::iota(list.begin(), list.end(), 0);
    return list;
}

} // namespace

QStringList DesignSpec::typeNames()
{
    return {u"Randomized complete block (RCBD)"_s, u"Augmented (replicated checks)"_s,
            u"Alpha-lattice"_s, u"Unreplicated, in list order"_s};
}

QString DesignSpec::description() const
{
    switch (type) {
    case Rcbd: return u"RCBD, %1 reps, seed %2"_s.arg(reps).arg(seed);
    case Augmented: return u"Augmented, %1 blocks, seed %2"_s.arg(blocks).arg(seed);
    case Alpha: return u"Alpha-lattice, %1 reps, block size %2, seed %3"_s.arg(reps).arg(blockSize).arg(seed);
    case Unreplicated: break;
    }
    return u"Unreplicated"_s;
}

QList<PlannedPlot> makeDesign(const DesignSpec &s)
{
    if (s.entries < 1)
        throw Error(u"Choose at least one entry."_s);
    if (s.plotsPerRange < 1)
        throw Error(u"Plots per range must be at least 1."_s);

    QRandomGenerator random(s.seed);
    struct Slot { int rep, block, entry; };
    QList<Slot> order;

    if (s.type == DesignSpec::Unreplicated) {
        for (int e = 0; e < s.entries; ++e)
            order << Slot{1, 0, e};
    } else if (s.type == DesignSpec::Rcbd) {
        if (s.reps < 2)
            throw Error(u"An RCBD needs at least 2 reps."_s);
        for (int rep = 1; rep <= s.reps; ++rep) {
            QList<int> entries = range(s.entries);
            shuffle(entries, random);
            for (int e : std::as_const(entries))
                order << Slot{rep, 0, e};
        }
    } else if (s.type == DesignSpec::Augmented) {
        QList<int> tests;
        for (int e = 0; e < s.entries; ++e) {
            if (!s.checks.contains(e))
                tests << e;
        }
        if (s.checks.isEmpty())
            throw Error(u"An augmented design needs at least one check."_s);
        if (s.blocks < 2 || tests.size() < s.blocks)
            throw Error(u"An augmented design needs at least 2 blocks and one new line per block."_s);
        shuffle(tests, random);
        for (int b = 0; b < s.blocks; ++b) {
            QList<int> entries = s.checks;
            for (qsizetype i = b; i < tests.size(); i += s.blocks)
                entries << tests[i];
            shuffle(entries, random);
            for (int e : std::as_const(entries))
                order << Slot{1, b + 1, e};
        }
    } else {
        // Rep r puts treatment (row j, column i) in block (i + r*j) mod s, which keeps
        // two entries from meeting twice when s is prime and not below the block size.
        const int blocks = s.blockSize > 0 ? (s.entries + s.blockSize - 1) / s.blockSize : 0;
        if (s.reps < 2 || s.blockSize < 2 || blocks < 2)
            throw Error(u"An alpha-lattice needs at least 2 reps, a block size of 2 or more, and at least 2 blocks per rep."_s);
        if (s.reps > blocks)
            throw Error(u"An alpha-lattice with %1 blocks per rep allows at most %1 reps. Use smaller blocks or fewer reps."_s.arg(blocks));
        QList<int> label = range(s.entries);
        shuffle(label, random);
        for (int rep = 0; rep < s.reps; ++rep) {
            QList<QList<int>> members(blocks);
            for (int t = 0; t < s.entries; ++t)
                members[(t % blocks + rep * (t / blocks)) % blocks] << label[t];
            QList<int> blockOrder = range(blocks);
            shuffle(blockOrder, random);
            for (int b = 0; b < blocks; ++b) {
                QList<int> entries = members[blockOrder[b]];
                shuffle(entries, random);
                for (int e : std::as_const(entries))
                    order << Slot{rep + 1, b + 1, e};
            }
        }
    }

    qsizetype largestRep = 0, count = 0;
    for (qsizetype i = 0; i < order.size(); ++i) {
        count = i > 0 && order[i].rep == order[i - 1].rep ? count + 1 : 1;
        largestRep = std::max(largestRep, count);
    }
    int hundred = 100;
    while (largestRep >= hundred)
        hundred *= 10;

    QList<PlannedPlot> plots;
    int rep = 0, inRep = 0, rangeNo = 0, position = 0;
    for (const Slot &slot : std::as_const(order)) {
        if (slot.rep != rep || position == s.plotsPerRange) { // each rep starts a new range
            if (slot.rep != rep)
                inRep = 0;
            rep = slot.rep;
            position = 0;
            ++rangeNo;
        }
        ++position;
        ++inRep;
        const int pass = s.serpentine && rangeNo % 2 == 0 ? s.plotsPerRange + 1 - position : position;
        plots << PlannedPlot{rep * hundred + inRep, rep, slot.block, rangeNo, pass, slot.entry};
    }
    return plots;
}
