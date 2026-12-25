#include "pedigree.h"

#include <QMap>
#include <QRegularExpression>

#include <algorithm>
#include <functional>
#include <numeric>

using namespace Qt::StringLiterals;

namespace {

// Removes a method note at the end and brackets around the whole text.
QString clean(const QString &text)
{
    static const QRegularExpression method(u"\\s*\\((DH|Sel)\\)$"_s, QRegularExpression::CaseInsensitiveOption);
    QString s = text.simplified();
    for (;;) {
        const QString before = s;
        s.remove(method);
        if (s.size() > 1 && (s.startsWith(u'(') || s.startsWith(u'['))) {
            int depth = 0;
            qsizetype i = 0;
            for (; i < s.size(); ++i) {
                if (s[i] == u'(' || s[i] == u'[')
                    ++depth;
                else if ((s[i] == u')' || s[i] == u']') && --depth == 0)
                    break;
            }
            if (i == s.size() - 1)
                s = s.sliced(1, s.size() - 2).trimmed();
        }
        if (s == before)
            return s;
    }
}

bool isUnknown(const QString &name)
{
    static const QSet<QString> names{u""_s, u"?"_s, u"-"_s, u"n/a"_s, u"na"_s, u"none"_s, u"unknown"_s};
    return names.contains(name.trimmed().toLower());
}

// "A*2" or "2*A" -> "A", dose 2.
int takeDose(QString &side)
{
    static const QRegularExpression after(u"^([^/]*[^/\\s*])\\s*\\*\\s*(\\d*)$"_s);
    static const QRegularExpression before(u"^(\\d+)\\s*\\*\\s*([^/]+)$"_s);
    if (const auto m = after.match(side); m.hasMatch()) {
        side = m.captured(1);
        return m.captured(2).toInt();
    }
    if (const auto m = before.match(side); m.hasMatch()) {
        side = m.captured(2);
        return m.captured(1).toInt();
    }
    return 1;
}

QString key(const QString &name)
{
    static const QRegularExpression slashSpaces(u"\\s*/\\s*"_s);
    return name.simplified().replace(slashSpaces, u"/"_s).toLower();
}

} // namespace

std::optional<CrossParts> splitPedigree(const QString &pedigree)
{
    const QString s = clean(pedigree);
    if (isUnknown(s))
        return {};
    // The highest-order slash outside brackets is the most recent cross.
    static const QRegularExpression slash(u"/(\\d+)/|//|/"_s);
    int depth = 0, best = 0;
    qsizetype bestStart = -1, bestLength = 0;
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] == u'(' || s[i] == u'[')
            ++depth;
        else if (s[i] == u')' || s[i] == u']')
            --depth;
        if (s[i] != u'/' || depth > 0)
            continue;
        const auto m = slash.match(s, i, QRegularExpression::NormalMatch,
                                   QRegularExpression::AnchorAtOffsetMatchOption);
        const int order = !m.captured(1).isEmpty() ? m.captured(1).toInt() : int(m.capturedLength());
        if (order >= best) {
            best = order;
            bestStart = i;
            bestLength = m.capturedLength();
        }
        i += m.capturedLength() - 1;
    }
    if (bestStart < 0)
        return {};
    CrossParts parts;
    parts.female = s.first(bestStart).trimmed();
    parts.male = s.sliced(bestStart + bestLength).trimmed();
    if (parts.female.isEmpty() || parts.male.isEmpty())
        return {};
    parts.femaleDose = takeDose(parts.female);
    parts.maleDose = takeDose(parts.male);
    return parts;
}

PedigreeGraph::PedigreeGraph(const QList<LineRecord> &lines)
{
    for (const LineRecord &line : lines) {
        const int node = int(m_nodes.size());
        m_nodes << PedigreeNode{line.name, PedigreeNode::Line, line.id, line.info};
        m_byId.insert(line.id, node);
        m_byName.insert(key(line.name), node);
    }
    for (const LineRecord &line : lines) {
        const int node = m_byId[line.id];
        const int female = nodeOf(line.femaleId), male = nodeOf(line.maleId);
        const std::optional<CrossParts> parts = splitPedigree(line.pedigree);
        const bool selection = line.crossType == "Self/Selection"_L1;
        if ((female >= 0 && male >= 0) || (female >= 0 && (selection || !parts))
            || (male >= 0 && !parts)) {
            m_nodes[node].female = female >= 0 ? female : male;
            m_nodes[node].male = female >= 0 ? male : -1;
            if (parts && male >= 0 && key(parts->female) == key(m_nodes[female].name)
                && key(parts->male) == key(m_nodes[male].name)) {
                m_nodes[node].femaleDose = parts->femaleDose;
                m_nodes[node].maleDose = parts->maleDose;
            }
        } else {
            setParents(node, line.pedigree);
        }
    }
}

int PedigreeGraph::resolve(const QString &pedigree)
{
    const QString name = clean(pedigree);
    if (isUnknown(name))
        return -1;
    const auto known = m_byName.constFind(key(name));
    if (known != m_byName.cend())
        return *known;
    const bool cross = splitPedigree(name).has_value();
    const int node = int(m_nodes.size());
    m_nodes << PedigreeNode{name, cross ? PedigreeNode::Cross : PedigreeNode::Ancestor};
    m_byName.insert(key(name), node);
    if (cross)
        setParents(node, name);
    return node;
}

void PedigreeGraph::setParents(int node, const QString &pedigree)
{
    int female = -1, male = -1;
    const std::optional<CrossParts> parts = splitPedigree(pedigree);
    if (parts) {
        female = resolve(parts->female);
        male = resolve(parts->male);
    } else {
        female = resolve(pedigree);
    }
    m_nodes[node].female = female == node ? -1 : female;
    m_nodes[node].male = male == node ? -1 : male;
    if (parts) {
        m_nodes[node].femaleDose = parts->femaleDose;
        m_nodes[node].maleDose = parts->maleDose;
    }
}

QList<int> PedigreeGraph::parentsOf(int node) const
{
    QList<int> parents;
    if (m_nodes[node].female >= 0)
        parents << m_nodes[node].female;
    if (m_nodes[node].male >= 0 && m_nodes[node].male != m_nodes[node].female)
        parents << m_nodes[node].male;
    return parents;
}

QSet<int> PedigreeGraph::relatives(const QList<int> &start, bool ancestors, bool descendants) const
{
    QSet<int> found(start.cbegin(), start.cend());
    if (ancestors) {
        QList<int> queue = start;
        while (!queue.isEmpty()) {
            for (int parent : parentsOf(queue.takeLast())) {
                if (!found.contains(parent)) {
                    found.insert(parent);
                    queue << parent;
                }
            }
        }
    }
    if (descendants) {
        QHash<int, QList<int>> children;
        for (int i = 0; i < m_nodes.size(); ++i)
            for (int parent : parentsOf(i))
                children[parent] << i;
        QSet<int> below(start.cbegin(), start.cend());
        QList<int> queue = start;
        while (!queue.isEmpty()) {
            for (int child : children.value(queue.takeLast())) {
                if (!below.contains(child)) {
                    below.insert(child);
                    queue << child;
                }
            }
        }
        found.unite(below);
    }
    return found;
}

PedigreeGraph::Layout PedigreeGraph::layout(const QSet<int> &shown) const
{
    QList<int> all(shown.cbegin(), shown.cend());
    std::sort(all.begin(), all.end());
    QHash<int, QList<int>> parents, children;
    for (int n : std::as_const(all)) {
        for (int p : parentsOf(n)) {
            if (shown.contains(p)) {
                parents[n] << p;
                children[p] << n;
            }
        }
    }

    // Generation: one more than the older parent. A circular pedigree is cut where it closes.
    QHash<int, int> layer;
    QSet<int> visiting;
    const std::function<int(int)> depthOf = [&](int n) {
        if (layer.contains(n))
            return layer[n];
        if (visiting.contains(n))
            return -1;
        visiting.insert(n);
        int depth = 0;
        for (int p : parents.value(n))
            depth = std::max(depth, depthOf(p) + 1);
        visiting.remove(n);
        return layer[n] = depth;
    };
    for (int n : std::as_const(all))
        depthOf(n);
    for (int n : std::as_const(all)) { // founders stand next to their first progeny
        if (!parents.contains(n) && children.contains(n)) {
            int first = INT_MAX;
            for (int c : std::as_const(children[n]))
                first = std::min(first, layer[c]);
            layer[n] = std::max(0, first - 1);
        }
    }

    // Give links that skip columns a placeholder node in each column between.
    QHash<std::pair<int, int>, QList<int>> placeholders;
    int nextId = int(m_nodes.size());
    const QHash<int, QList<int>> directParents = parents;
    for (int n : std::as_const(all)) {
        for (int p : directParents.value(n)) {
            if (layer[n] - layer[p] < 2)
                continue;
            parents[n].removeOne(p);
            children[p].removeOne(n);
            int previous = p;
            for (int c = layer[p] + 1; c < layer[n]; ++c) {
                const int id = nextId++;
                layer[id] = c;
                placeholders[{p, n}] << id;
                children[previous] << id;
                parents[id] << previous;
                previous = id;
            }
            children[previous] << n;
            parents[n] << previous;
        }
    }

    // Unrelated families are placed below each other.
    QHash<int, QPointF> places;
    QSet<int> done;
    double top = 0;
    for (int first : std::as_const(all)) {
        if (done.contains(first))
            continue;
        QMap<int, QList<int>> columns;
        QList<int> queue{first};
        done.insert(first);
        while (!queue.isEmpty()) {
            const int n = queue.takeFirst();
            columns[layer[n]] << n;
            for (int next : parents.value(n) + children.value(n)) {
                if (!done.contains(next)) {
                    done.insert(next);
                    queue << next;
                }
            }
        }

        QHash<int, double> y;
        for (const QList<int> &column : std::as_const(columns))
            for (qsizetype i = 0; i < column.size(); ++i)
                y[column[i]] = double(i);
        // Pull every node towards its relatives, keeping one row between neighbours.
        for (int round = 0; round < 24; ++round) {
            QList<int> order = columns.keys();
            if (round % 2)
                std::reverse(order.begin(), order.end());
            for (int c : std::as_const(order)) {
                QList<int> &column = columns[c];
                QHash<int, double> wanted;
                for (int n : std::as_const(column)) {
                    const QList<int> near = parents.value(n) + children.value(n);
                    double sum = 0;
                    for (int r : near)
                        sum += y[r];
                    wanted[n] = near.isEmpty() ? y[n] : sum / double(near.size());
                }
                std::stable_sort(column.begin(), column.end(), [&](int a, int b) { return wanted[a] < wanted[b]; });
                double last = 0, shift = 0;
                for (qsizetype i = 0; i < column.size(); ++i) {
                    y[column[i]] = i == 0 ? wanted[column[i]] : std::max(wanted[column[i]], last + 1);
                    last = y[column[i]];
                    shift += wanted[column[i]] - last;
                }
                for (int n : std::as_const(column))
                    y[n] += shift / double(column.size());
            }
        }
        double low = INFINITY, high = -INFINITY;
        for (double v : std::as_const(y)) {
            low = std::min(low, v);
            high = std::max(high, v);
        }
        for (auto it = y.cbegin(); it != y.cend(); ++it)
            places.insert(it.key(), QPointF(layer[it.key()], top + it.value() - low));
        top += high - low + 1.5;
    }

    Layout result;
    for (auto it = placeholders.cbegin(); it != placeholders.cend(); ++it) {
        for (int id : it.value())
            result.bends[it.key()] << places.take(id);
    }
    result.places = places;
    return result;
}
