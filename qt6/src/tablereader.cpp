#include "tablereader.h"

#include "xlsreader.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <QXmlStreamReader>

#include <private/qzipreader_p.h>

#include <cmath>
#include <memory>

using namespace Qt::StringLiterals;

namespace {

// The strings pandas treats as missing by default.
bool isMissing(const QString &s)
{
    static const QSet<QString> values{
        u""_s, u"#N/A"_s, u"#N/A N/A"_s, u"#N/A!"_s, u"#NA"_s, u"-1.#IND"_s, u"-1.#QNAN"_s, u"-NaN"_s,
        u"-nan"_s, u"1.#IND"_s, u"1.#QNAN"_s, u"<NA>"_s, u"N/A"_s, u"NA"_s, u"NULL"_s,
        u"NaN"_s, u"None"_s, u"n/a"_s, u"nan"_s, u"null"_s};
    return values.contains(s);
}

QVariant textCell(const QString &s)
{
    return isMissing(s) ? QVariant() : QVariant(s);
}

struct RawRow {
    int number = 0;
    QList<QVariant> cells;
};

Table buildTable(const QList<RawRow> &raw, int headerRow)
{
    Table table;
    bool haveHeader = false;
    for (const RawRow &row : raw) {
        if (row.number < headerRow)
            continue;
        const bool blank = std::all_of(row.cells.cbegin(), row.cells.cend(),
                                       [](const QVariant &v) { return !v.isValid(); });
        if (blank)
            continue;
        if (!haveHeader) {
            for (const QVariant &v : row.cells) {
                // Every column gets a name of its own.
                const QString given = cellText(v).trimmed();
                const QString base = given.isEmpty() ? u"Column %1"_s.arg(table.columns.size() + 1) : given;
                QString name = base;
                for (int i = 2; table.columns.contains(name); ++i)
                    name = u"%1 (%2)"_s.arg(base).arg(i);
                table.columns << name;
            }
            haveHeader = true;
            continue;
        }
        for (qsizetype i = table.columns.size(); i < row.cells.size(); ++i) {
            if (row.cells[i].isValid())
                throw Error(u"Row %1 has more values than there are column names."_s.arg(row.number));
        }
        QList<QVariant> cells = row.cells;
        cells.resize(table.columns.size());
        table.rows << cells;
        table.fileRows << row.number;
    }
    if (!haveHeader)
        throw Error(u"The file is empty."_s);
    return table;
}

QList<RawRow> readCsv(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Error(u"Cannot open %1: %2"_s.arg(path, file.errorString()));

    QStringDecoder decoder(QStringDecoder::Utf8);
    QString text = decoder(file.readAll());
    if (decoder.hasError())
        throw Error(u"%1 is not UTF-8 text. In Excel, save it as \"CSV UTF-8\"."_s.arg(path));
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);

    QList<RawRow> rows;
    RawRow row{1, {}};
    QString field;
    bool quoted = false;
    int line = 1;
    const auto endField = [&] {
        row.cells << textCell(field);
        field.clear();
    };
    const auto endRow = [&] {
        endField();
        rows << row;
        row = RawRow{line, {}};
    };

    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == u'"' && i + 1 < text.size() && text[i + 1] == u'"') {
                field += c;
                ++i;
            } else if (c == u'"') {
                quoted = false;
            } else {
                if (c == u'\n')
                    ++line;
                field += c;
            }
        } else if (c == u'"' && field.isEmpty()) {
            quoted = true;
        } else if (c == u',') {
            endField();
        } else if (c == u'\n' || c == u'\r') {
            if (c == u'\r' && i + 1 < text.size() && text[i + 1] == u'\n')
                ++i;
            ++line;
            endRow();
        } else {
            field += c;
        }
    }
    if (quoted)
        throw Error(u"%1 has a quoted value that is never closed."_s.arg(path));
    if (!field.isEmpty() || !row.cells.isEmpty())
        endRow();
    return rows;
}

// The built-in date and time formats, and custom ones with a date part.
bool isDateFormat(int id, const QHash<int, QString> &custom)
{
    if (custom.contains(id)) {
        static const QRegularExpression literals(uR"("[^"]*"|\[[^\]]*\]|\\.|_.|\*.)"_s);
        static const QRegularExpression dateParts(u"[dmyhs]"_s, QRegularExpression::CaseInsensitiveOption);
        return QString(custom[id]).remove(literals).contains(dateParts);
    }
    return (id >= 14 && id <= 22) || (id >= 45 && id <= 47);
}

QVariant excelNumber(double value, bool isDate, bool date1904)
{
    if (isDate) {
        // Kept as text so that a date in a numeric column is reported, not stored as a serial number.
        const QDateTime epoch(date1904 ? QDate(1904, 1, 1) : QDate(1899, 12, 30), QTime(0, 0), QTimeZone::UTC);
        return epoch.addMSecs(qRound64(value * 86400.0) * 1000).toString(u"yyyy-MM-dd HH:mm:ss"_s);
    }
    if (value == std::floor(value) && std::abs(value) < 9e15)
        return qint64(value);
    return value;
}

QString chosenSheet(const QStringList &names, const QString &wanted, const QString &path)
{
    if (names.isEmpty())
        throw Error(u"%1 has no worksheet."_s.arg(path));
    if (!wanted.isEmpty() && !names.contains(wanted))
        throw Error(u"%1 has no sheet \"%2\"."_s.arg(path, wanted));
    return wanted.isEmpty() ? names.first() : wanted;
}

QList<RawRow> readXls(const QString &path, const QString &sheet)
{
    const XlsWorkbook book(path);
    const QHash<int, QString> formats = book.customFormats();
    QMap<int, RawRow> rows;
    for (const XlsWorkbook::Cell &cell : book.cells(chosenSheet(book.sheetNames(), sheet, path))) {
        RawRow &row = rows[cell.row];
        row.number = cell.row + 1;
        if (cell.column >= row.cells.size())
            row.cells.resize(cell.column + 1);
        row.cells[cell.column] = cell.value.typeId() == QMetaType::Double
            ? excelNumber(cell.value.toDouble(), isDateFormat(cell.format, formats), book.date1904())
            : cell.value.typeId() == QMetaType::QString ? textCell(cell.value.toString()) : cell.value;
    }
    return rows.values();
}

// ---- xlsx ----

class Workbook {
public:
    explicit Workbook(const QString &path) : m_path(path), m_zip(path)
    {
        if (!m_zip.isReadable() || m_zip.fileInfoList().isEmpty())
            throw Error(u"%1 is not a readable .xlsx workbook."_s.arg(path));
    }

    QStringList sheetNames()
    {
        locateSheets();
        return m_names;
    }

    QList<RawRow> sheet(const QString &name)
    {
        locateSheets();
        const QString part = m_parts.value(m_names.indexOf(chosenSheet(m_names, name, m_path)));
        readSharedStrings();
        readStyles();
        return readSheet(part);
    }

private:
    QByteArray part(const QString &name, bool required = true)
    {
        const QByteArray data = m_zip.fileData(name);
        if (data.isEmpty() && required)
            throw Error(u"%1 is not a valid .xlsx workbook (%2 is missing)."_s.arg(m_path, name));
        return data;
    }

    void check(const QXmlStreamReader &xml, const QString &name) const
    {
        if (xml.hasError())
            throw Error(u"%1 is damaged (%2: %3)."_s.arg(m_path, name, xml.errorString()));
    }

    void locateSheets()
    {
        QStringList ids, names;
        QXmlStreamReader book(part(u"xl/workbook.xml"_s));
        while (!book.atEnd()) {
            if (book.readNext() != QXmlStreamReader::StartElement)
                continue;
            if (book.name() == "workbookPr"_L1) {
                const auto v = book.attributes().value("date1904"_L1);
                m_date1904 = v == "1"_L1 || v == "true"_L1;
            } else if (book.name() == "sheet"_L1) {
                names << book.attributes().value("name"_L1).toString();
                ids << QString();
                for (const auto &a : book.attributes()) {
                    if (a.name() == "id"_L1 && !a.namespaceUri().isEmpty())
                        ids.last() = a.value().toString();
                }
            }
        }
        check(book, u"workbook.xml"_s);

        QHash<QString, QString> targets;
        QXmlStreamReader rels(part(u"xl/_rels/workbook.xml.rels"_s));
        while (!rels.atEnd()) {
            if (rels.readNext() == QXmlStreamReader::StartElement && rels.name() == "Relationship"_L1
                && rels.attributes().value("Type"_L1).endsWith("/worksheet"_L1)) {
                const QString target = rels.attributes().value("Target"_L1).toString();
                targets.insert(rels.attributes().value("Id"_L1).toString(),
                               target.startsWith(u'/') ? target.mid(1) : u"xl/"_s + target);
            }
        }
        check(rels, u"workbook.xml.rels"_s);
        for (qsizetype i = 0; i < ids.size(); ++i) {
            if (targets.contains(ids[i])) {
                m_names << names[i];
                m_parts << targets[ids[i]];
            }
        }
    }

    // Text of <si> or <is>: every <t> except phonetic hints.
    static QString richText(QXmlStreamReader &xml)
    {
        QString text;
        while (xml.readNextStartElement()) {
            if (xml.name() == "t"_L1)
                text += xml.readElementText();
            else if (xml.name() == "r"_L1)
                text += richText(xml);
            else
                xml.skipCurrentElement();
        }
        return text;
    }

    void readSharedStrings()
    {
        QXmlStreamReader xml(part(u"xl/sharedStrings.xml"_s, false));
        if (!xml.readNextStartElement())
            return;
        while (xml.readNextStartElement()) {
            if (xml.name() == "si"_L1)
                m_strings << richText(xml);
            else
                xml.skipCurrentElement();
        }
        check(xml, u"sharedStrings.xml"_s);
    }

    void readStyles()
    {
        QXmlStreamReader xml(part(u"xl/styles.xml"_s, false));
        if (!xml.readNextStartElement())
            return;
        QHash<int, QString> custom;
        while (xml.readNextStartElement()) {
            if (xml.name() == "numFmts"_L1) {
                while (xml.readNextStartElement()) {
                    custom.insert(xml.attributes().value("numFmtId"_L1).toInt(),
                                  xml.attributes().value("formatCode"_L1).toString());
                    xml.skipCurrentElement();
                }
            } else if (xml.name() == "cellXfs"_L1) {
                while (xml.readNextStartElement()) {
                    m_dateStyles << isDateFormat(xml.attributes().value("numFmtId"_L1).toInt(), custom);
                    xml.skipCurrentElement();
                }
            } else {
                xml.skipCurrentElement();
            }
        }
        check(xml, u"styles.xml"_s);
    }

    QVariant numberCell(const QString &raw, int style) const
    {
        if (raw.isEmpty())
            return {};
        bool ok = false;
        const double d = raw.toDouble(&ok);
        if (!ok)
            return textCell(raw);
        return excelNumber(d, m_dateStyles.value(style), m_date1904);
    }

    QVariant readCell(QXmlStreamReader &xml) const
    {
        const QString type = xml.attributes().value("t"_L1).toString();
        const int style = xml.attributes().value("s"_L1).toInt();
        QString value;
        QString inlineText;
        while (xml.readNextStartElement()) {
            if (xml.name() == "v"_L1)
                value = xml.readElementText();
            else if (xml.name() == "is"_L1)
                inlineText = richText(xml);
            else
                xml.skipCurrentElement();
        }
        if (type == "s"_L1)
            return value.isEmpty() ? QVariant() : textCell(m_strings.value(value.toInt()));
        if (type == "inlineStr"_L1)
            return textCell(inlineText);
        if (type == "b"_L1)
            return value == "1"_L1;
        if (type == "str"_L1 || type == "e"_L1 || type == "d"_L1)
            return textCell(value);
        return numberCell(value, style);
    }

    // "AB12" -> 27
    static int columnIndex(QStringView ref)
    {
        int col = 0;
        for (const QChar c : ref) {
            if (c < u'A' || c > u'Z')
                break;
            col = col * 26 + (c.unicode() - u'A' + 1);
        }
        return col - 1;
    }

    QList<RawRow> readSheet(const QString &name)
    {
        constexpr int maxColumns = 16384; // Excel's own limit
        QList<RawRow> rows;
        QXmlStreamReader xml(part(name));
        while (!xml.atEnd()) {
            if (xml.readNext() != QXmlStreamReader::StartElement || xml.name() != "row"_L1)
                continue;
            RawRow row;
            const int given = xml.attributes().value("r"_L1).toInt();
            row.number = given > 0 ? given : (rows.isEmpty() ? 1 : rows.last().number + 1);
            while (xml.readNextStartElement()) {
                if (xml.name() != "c"_L1) {
                    xml.skipCurrentElement();
                    continue;
                }
                int col = columnIndex(xml.attributes().value("r"_L1));
                if (col < 0)
                    col = int(row.cells.size());
                const QVariant value = readCell(xml);
                if (col >= maxColumns)
                    throw Error(u"%1 has an invalid cell reference."_s.arg(m_path));
                if (col >= row.cells.size())
                    row.cells.resize(col + 1);
                row.cells[col] = value;
            }
            rows << row;
        }
        check(xml, name);
        return rows;
    }

    QString m_path;
    QZipReader m_zip;
    QStringList m_names; // worksheets
    QStringList m_parts; // and the files that hold them
    QStringList m_strings;
    QList<bool> m_dateStyles;
    bool m_date1904 = false;
};

} // namespace

QVariant Table::at(qsizetype row, const QString &column) const
{
    const qsizetype col = columns.indexOf(column);
    return col < 0 ? QVariant() : rows[row][col];
}

void Table::requireColumns(const QStringList &names) const
{
    QStringList missing;
    for (const QString &name : names) {
        if (!columns.contains(name))
            missing << name;
    }
    if (!missing.isEmpty())
        throw Error(u"Missing required columns: %1"_s.arg(missing.join(u", "_s)));
}

namespace {

enum class FileKind { Csv, Xlsx, Xls };

// Decided by the content, because Excel files are often saved with the wrong ending.
FileKind fileKind(const QString &path)
{
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isFile())
        throw Error(path.isEmpty() ? u"No file selected."_s : u"File not found: %1"_s.arg(path));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Error(u"Cannot open %1: %2"_s.arg(path, file.errorString()));
    const QByteArray start = file.read(8);
    if (start.startsWith("PK"))
        return FileKind::Xlsx;
    if (start == QByteArray::fromHex("d0cf11e0a1b11ae1"))
        return FileKind::Xls;
    if (info.suffix().startsWith("xls"_L1, Qt::CaseInsensitive))
        throw Error(u"%1 is not an Excel workbook, although its name ends in .%2. "
                    u"Open it in Excel and save it as .xlsx."_s.arg(path, info.suffix()));
    return FileKind::Csv;
}

} // namespace

QStringList sheetNames(const QString &path)
{
    switch (fileKind(path)) {
    case FileKind::Xlsx: return Workbook(path).sheetNames();
    case FileKind::Xls: return XlsWorkbook(path).sheetNames();
    case FileKind::Csv: break;
    }
    return {};
}

static QList<RawRow> readRows(const QString &path, const QString &sheet)
{
    switch (fileKind(path)) {
    case FileKind::Xlsx: return Workbook(path).sheet(sheet);
    case FileKind::Xls: return readXls(path, sheet);
    case FileKind::Csv: break;
    }
    return readCsv(path);
}

Table readTable(const QString &path, const QString &sheet, int headerRow)
{
    return buildTable(readRows(path, sheet), headerRow);
}

int likelyHeaderRow(const QString &path, const QString &sheet)
{
    // Titles fill fewer cells than the column names do.
    int row = 1;
    qsizetype most = 0;
    for (const RawRow &raw : readRows(path, sheet)) {
        if (raw.number > 30)
            break;
        const qsizetype filled = std::count_if(raw.cells.cbegin(), raw.cells.cend(),
                                               [](const QVariant &v) { return v.isValid(); });
        if (filled > most) {
            most = filled;
            row = raw.number;
        }
    }
    return row;
}

QString csvLine(QStringList cells)
{
    for (QString &s : cells) {
        if (s.contains(u',') || s.contains(u'"') || s.contains(u'\n') || s.contains(u'\r'))
            s = u'"' + s.replace(u'"', "\"\""_L1) + u'"';
    }
    return cells.join(u',') + u'\n';
}

QString cellText(const QVariant &value)
{
    if (value.typeId() == QMetaType::Double)
        return formatReal(value.toDouble());
    return value.toString();
}

QString formatReal(double value)
{
    QString s = QString::number(value, 'g', QLocale::FloatingPointShortest);
    if (std::isfinite(value) && !s.contains(u'.') && !s.contains(u'e'))
        s += ".0"_L1;
    return s;
}

QString ImportProblem::text() const
{
    const QString what = column.isEmpty() ? problem : column + u' ' + problem;
    return row > 0 ? u"Row %1: %2"_s.arg(row).arg(what) : what;
}

static QString listOfProblems(const QList<ImportProblem> &problems)
{
    QStringList lines;
    for (const ImportProblem &p : problems) {
        if (p.mustFix)
            lines << p.text();
    }
    if (lines.size() == 1)
        return lines[0];
    const qsizetype count = lines.size();
    if (count > 10)
        lines = lines.first(10) << u"..."_s;
    return u"%1 mistakes in the file must be fixed first:\n"_s.arg(count) + lines.join(u'\n');
}

ImportError::ImportError(const QList<ImportProblem> &problems) : Error(listOfProblems(problems)), m_problems(problems) {}
