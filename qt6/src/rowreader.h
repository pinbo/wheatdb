#pragma once

#include "tablereader.h"

#include <QDate>

#include <cmath>

using namespace Qt::StringLiterals;

// Reads typed values from one row and names the row and column when they are wrong.
class RowReader {
public:
    // With a list, all problems are added to it, and reading goes on. Without, the first one throws an Error.
    RowReader(const Table &table, qsizetype row, QList<ImportProblem> *problems = nullptr)
        : m_table(table), m_row(row), m_problems(problems) {}

    int fileRow() const { return m_table.fileRows[m_row]; }
    QVariant value(const QString &column) const { return m_table.at(m_row, column); }

    QString requiredText(const QString &column) const
    {
        const QString s = optionalText(column);
        if (s.isEmpty())
            fail(column, u"is empty"_s);
        return s;
    }

    QString optionalText(const QString &column) const { return cellText(value(column)).trimmed(); }

    double real(const QString &column) const
    {
        const QVariant v = value(column);
        bool ok = false;
        const double d = v.typeId() == QMetaType::QString ? v.toString().trimmed().toDouble(&ok)
                                                          : v.toDouble(&ok);
        if (!ok || !std::isfinite(d))
            fail(column, u"is not a number: \"%1\""_s.arg(cellText(v)));
        return d;
    }

    qint64 integer(const QString &column) const
    {
        const QVariant v = value(column);
        if (!v.isValid()) {
            fail(column, u"is empty"_s);
            return 0;
        }
        const QString s = cellText(v).trimmed();
        if (s.compare("true"_L1, Qt::CaseInsensitive) == 0)
            return 1;
        if (s.compare("false"_L1, Qt::CaseInsensitive) == 0)
            return 0;
        return qint64(real(column));
    }

    QVariant optionalInteger(const QString &column, const QVariant &fallback = {}) const
    {
        return value(column).isValid() ? QVariant(integer(column)) : fallback;
    }

    // Yes or no, in the ways people write it.
    bool flag(const QString &column) const
    {
        const QString s = optionalText(column).toLower();
        static const QStringList yes{u"1"_s, u"true"_s, u"yes"_s, u"y"_s, u"x"_s, u"check"_s, u"control"_s, u"1.0"_s};
        static const QStringList no{QString(), u"0"_s, u"false"_s, u"no"_s, u"n"_s, u"entry"_s, u"test"_s, u"0.0"_s};
        if (!yes.contains(s) && !no.contains(s))
            fail(column, u"must be 1 or 0, or yes or no: \"%1\""_s.arg(s));
        return yes.contains(s);
    }

private:
    void fail(const QString &column, const QString &problem) const
    {
        const ImportProblem p{m_table.fileRows[m_row], {}, m_table.nameInFile(column), problem};
        if (!m_problems)
            throw Error(p.text());
        *m_problems << p;
    }

    const Table &m_table;
    qsizetype m_row;
    QList<ImportProblem> *m_problems;
};

// Dates come as text in several forms. T3 writes the English name of the month, as in 2021-October-05.
inline QDate readDate(const QString &text)
{
    const QString day = text.section(u' ', 0, 0);
    for (const QString &format : {u"yyyy-M-d"_s, u"yyyy/M/d"_s, u"M/d/yyyy"_s, u"yyyyMMdd"_s, u"yyyy-MMMM-d"_s, u"yyyy-MMM-d"_s}) {
        if (const QDate date = QDate::fromString(day, format); date.isValid())
            return date;
    }
    return {};
}
