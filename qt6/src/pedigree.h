#pragma once

#include <QHash>
#include <QList>
#include <QPointF>
#include <QSet>
#include <QString>

#include <optional>

// The two sides of the last cross in a pedigree such as "A / B // C" or "A*2 / B".
struct CrossParts {
    QString female;
    QString male;
    int femaleDose = 1; // 2 for "A*2", 0 for "A*" (backcross, number unknown)
    int maleDose = 1;
};

// Understands /, //, /3/, ..., brackets, A*2 and 2*A, and a trailing (DH) or (Sel).
// Empty if the text is a single name.
std::optional<CrossParts> splitPedigree(const QString &pedigree);

struct PedigreeNode {
    enum Kind { Line, Ancestor, Cross }; // in the database, only named in a pedigree, unnamed cross
    QString name;
    Kind kind = Ancestor;
    qint64 id = 0; // germplasm id of a Line
    QString info;
    int female = -1; // node index; a selection has only this one
    int male = -1;
    int femaleDose = 1;
    int maleDose = 1;
};

class PedigreeGraph {
public:
    struct LineRecord {
        qint64 id = 0;
        QString name;
        QString pedigree;
        qint64 femaleId = 0;
        qint64 maleId = 0;
        QString crossType;
        QString info;
    };

    PedigreeGraph() = default;
    // Recorded parents are used where they exist, otherwise the pedigree text is read.
    explicit PedigreeGraph(const QList<LineRecord> &lines);

    const QList<PedigreeNode> &nodes() const { return m_nodes; }
    int nodeOf(qint64 germplasmId) const { return m_byId.value(germplasmId, -1); }

    // The start nodes with everything above and/or below them.
    QSet<int> relatives(const QList<int> &start, bool ancestors, bool descendants) const;

    // Column (generation, older on the left) and row of each node. No two nodes share a place.
    // Links that skip generations get a free place in each column they cross.
    struct Layout {
        QHash<int, QPointF> places;
        QHash<std::pair<int, int>, QList<QPointF>> bends; // by parent and child, from left to right
    };
    Layout layout(const QSet<int> &shown) const;

private:
    int resolve(const QString &pedigree);
    void setParents(int node, const QString &pedigree);
    QList<int> parentsOf(int node) const;

    QList<PedigreeNode> m_nodes;
    QHash<QString, int> m_byName;
    QHash<qint64, int> m_byId;
};
