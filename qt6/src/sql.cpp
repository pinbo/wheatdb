#include "sql.h"

#include <QLocale>
#include <QRegularExpression>

#include <algorithm>

using namespace Qt::StringLiterals;

QStringList splitSql(const QString &script)
{
    QStringList statements;
    QString current;
    QChar quote;
    for (qsizetype i = 0; i < script.size(); ++i) {
        const QChar c = script[i];
        if (!quote.isNull()) {
            if (c == quote)
                quote = QChar();
            current += c;
        } else if (c == u'-' && QStringView(script).sliced(i).startsWith("--"_L1)) {
            const qsizetype end = script.indexOf(u'\n', i);
            i = end < 0 ? script.size() : end - 1;
        } else if (c == u'/' && QStringView(script).sliced(i).startsWith("/*"_L1)) {
            const qsizetype end = script.indexOf("*/"_L1, i + 2);
            i = end < 0 ? script.size() : end + 1;
            current += u' ';
        } else if (c == u';') {
            // The commands inside a trigger also end with semicolons.
            static const QRegularExpression trigger(u"^\\s*CREATE\\s+(TEMP\\s+|TEMPORARY\\s+)?TRIGGER\\b"_s,
                                                    QRegularExpression::CaseInsensitiveOption);
            static const QRegularExpression end(u";\\s*END\\s*$"_s, QRegularExpression::CaseInsensitiveOption);
            if (trigger.match(current).hasMatch() && !end.match(current).hasMatch()) {
                current += c;
                continue;
            }
            if (!current.trimmed().isEmpty())
                statements << current.trimmed();
            current.clear();
        } else {
            if (c == u'\'' || c == u'"')
                quote = c;
            current += c;
        }
    }
    if (!current.trimmed().isEmpty())
        statements << current.trimmed();
    return statements;
}

QString sqlWithValues(const QString &sql, const QVariantList &values)
{
    const auto literal = [](const QVariant &v) -> QString {
        if (v.isNull())
            return u"NULL"_s;
        switch (v.typeId()) {
        case QMetaType::Bool: return v.toBool() ? u"1"_s : u"0"_s;
        case QMetaType::Int:
        case QMetaType::UInt:
        case QMetaType::LongLong:
        case QMetaType::ULongLong: return v.toString();
        case QMetaType::Double: return QString::number(v.toDouble(), 'g', QLocale::FloatingPointShortest);
        case QMetaType::QByteArray: return u"X'%1'"_s.arg(QString::fromLatin1(v.toByteArray().toHex()));
        default: return u'\'' + v.toString().replace(u'\'', u"\'\'"_s) + u'\'';
        }
    };
    QString result;
    QChar quote;
    qsizetype next = 0;
    for (const QChar c : sql) {
        if (!quote.isNull()) {
            if (c == quote)
                quote = QChar();
        } else if (c == u'\'' || c == u'"') {
            quote = c;
        } else if (c == u'?' && next < values.size()) {
            result += literal(values[next++]);
            continue;
        }
        result += c;
    }
    return result;
}

QString tidySql(const QString &sql)
{
    QStringList lines = sql.split(u'\n');
    while (!lines.isEmpty() && lines.first().trimmed().isEmpty())
        lines.removeFirst();
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    const auto indent = [](const QString &line) {
        return std::find_if(line.cbegin(), line.cend(), [](QChar c) { return !c.isSpace(); }) - line.cbegin();
    };
    qsizetype common = -1;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (lines[i].trimmed().isEmpty() || (i == 0 && indent(lines[i]) == 0))
            continue;
        common = common < 0 ? indent(lines[i]) : std::min<qsizetype>(common, indent(lines[i]));
    }
    for (QString &line : lines)
        line.remove(0, std::min<qsizetype>(std::max<qsizetype>(common, 0), indent(line)));
    return lines.join(u'\n');
}

namespace {

QString firstWord(const QString &sql)
{
    static const QRegularExpression word(u"^\\s*(\\w+)"_s);
    return word.match(sql).captured(1).toUpper();
}

} // namespace

bool isReadingSql(const QString &sql)
{
    static const QStringList reading{u"SELECT"_s, u"PRAGMA"_s, u"EXPLAIN"_s, u"VALUES"_s};
    static const QRegularExpression changing(u"\\b(INSERT|UPDATE|DELETE|REPLACE)\\s+(INTO|FROM|OR|\\w+\\s+SET)\\b"_s,
                                             QRegularExpression::CaseInsensitiveOption);
    const QString word = firstWord(sql);
    return reading.contains(word) || (word == "WITH"_L1 && !changing.match(sql).hasMatch());
}

bool changesRows(const QString &sql)
{
    static const QStringList words{u"INSERT"_s, u"UPDATE"_s, u"DELETE"_s, u"REPLACE"_s, u"WITH"_s};
    return words.contains(firstWord(sql)) && !isReadingSql(sql);
}

QString refusedSql(const QString &sql)
{
    static const QStringList control{u"BEGIN"_s, u"COMMIT"_s, u"END"_s, u"ROLLBACK"_s, u"SAVEPOINT"_s, u"RELEASE"_s};
    const QString word = firstWord(sql);
    if (control.contains(word)) {
        return u"%1 is not needed here. All commands of a run belong together: afterwards you can keep or undo "
               u"their changes."_s.arg(word);
    }
    if (word == "PRAGMA"_L1) {
        // With a value in brackets, these only read.
        static const QStringList reading{
            u"table_info"_s, u"table_xinfo"_s, u"table_list"_s, u"index_list"_s, u"index_info"_s, u"index_xinfo"_s,
            u"foreign_key_list"_s, u"foreign_key_check"_s, u"integrity_check"_s, u"quick_check"_s};
        static const QRegularExpression pragma(u"^\\s*PRAGMA\\s+(?:\\w+\\s*\\.\\s*)?(\\w+)\\s*([=(]?)"_s,
                                               QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch match = pragma.match(sql);
        if (!match.captured(2).isEmpty() && !reading.contains(match.captured(1).toLower()))
            return u"PRAGMA %1 would change a setting that the program relies on. Reading settings is possible."_s
                .arg(match.captured(1));
    }
    return {};
}

qint64 SqlLog::add(const QString &sql, const QVariantList &values, bool byUser)
{
    const auto same = m_same.constFind(sql);
    if (m_inTransaction && !byUser && same != m_same.cend() && *same >= m_first) {
        ++m_records[size_t(*same - m_first)].times;
        return *same;
    }
    if (m_records.size() >= limit) {
        m_records.pop_front();
        ++m_first;
    }
    SqlRecord record;
    record.when = QDateTime::currentDateTime();
    record.sql = sql;
    record.values = values;
    record.byUser = byUser;
    m_records.push_back(record);
    const qint64 number = m_first + qint64(m_records.size()) - 1;
    if (m_inTransaction && !byUser)
        m_same.insert(sql, number);
    return number;
}

void SqlLog::finish(qint64 number, double ms, qint64 rows, const QString &error)
{
    if (number < m_first || number >= m_first + qint64(m_records.size()))
        return;
    SqlRecord &record = m_records[size_t(number - m_first)];
    record.ms += ms;
    if (rows >= 0)
        record.rows = std::max<qint64>(record.rows, 0) + rows;
    if (!error.isEmpty())
        record.error = error;
}

void SqlLog::setInTransaction(bool on)
{
    m_inTransaction = on;
    m_same.clear();
}

void SqlLog::clear()
{
    m_first += qint64(m_records.size());
    m_records.clear();
    m_same.clear();
}
