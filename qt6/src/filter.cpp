#include "filter.h"

#include <QStringList>

using namespace Qt::StringLiterals;

namespace {

bool matchesOne(const QString &cell, const QString &filter)
{
    if (filter.isEmpty())
        return true;
    bool cellIsNumber = false;
    const double value = cell.toDouble(&cellIsNumber);

    const qsizetype dots = filter.indexOf(".."_L1);
    if (dots > 0) {
        bool lowOk = false, highOk = false;
        const double low = filter.first(dots).toDouble(&lowOk);
        const double high = filter.sliced(dots + 2).toDouble(&highOk);
        if (lowOk && highOk)
            return cellIsNumber && value >= low && value <= high;
    }

    for (const QString &op : {u">="_s, u"<="_s, u"!="_s, u">"_s, u"<"_s, u"="_s}) {
        if (!filter.startsWith(op))
            continue;
        const QString operand = filter.sliced(op.size()).trimmed();
        bool isNumber = false;
        const double number = operand.toDouble(&isNumber);
        if (op == "="_L1) {
            return isNumber && cellIsNumber ? value == number
                                            : cell.trimmed().compare(operand, Qt::CaseInsensitive) == 0;
        }
        if (op == "!="_L1) {
            if (operand.isEmpty())
                return !cell.trimmed().isEmpty();
            return isNumber && cellIsNumber ? value != number : !cell.contains(operand, Qt::CaseInsensitive);
        }
        if (operand.isEmpty())
            return true; // still being typed
        if (!isNumber || !cellIsNumber)
            return false;
        return op == ">="_L1 ? value >= number : op == "<="_L1 ? value <= number
             : op == ">"_L1  ? value > number  : value < number;
    }
    return cell.contains(filter, Qt::CaseInsensitive);
}

} // namespace

bool matchesFilter(const QString &cell, const QString &filter)
{
    if (filter.trimmed().isEmpty())
        return true;
    const QStringList choices = filter.split(u'|');
    bool any = false;
    for (const QString &choice : choices) {
        if (choice.trimmed().isEmpty())
            continue;
        any = true;
        if (matchesOne(cell, choice.trimmed()))
            return true;
    }
    return !any;
}
