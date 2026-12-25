#include "xlsreader.h"

#include "tablereader.h"

#include <QFile>
#include <QSet>
#include <QtEndian>

#include <bit>

using namespace Qt::StringLiterals;

namespace {

// All reads are checked, so a damaged file gives an error instead of a crash.
struct OutOfData {};

template <typename T>
T number(const QByteArray &data, qsizetype at)
{
    if (at < 0 || at + qsizetype(sizeof(T)) > data.size())
        throw OutOfData{};
    return qFromLittleEndian<T>(data.constData() + at);
}

double real(const QByteArray &data, qsizetype at)
{
    return std::bit_cast<double>(number<quint64>(data, at));
}

// Compressed number: an integer or the upper part of a double, optionally times 100.
double rkNumber(quint32 rk)
{
    const double value = rk & 2 ? double(qint32(rk) >> 2) : std::bit_cast<double>(quint64(rk & ~3u) << 32);
    return rk & 1 ? value / 100 : value;
}

enum RecordType {
    Formula = 0x06, Eof = 0x0A, DateMode = 0x22, FilePass = 0x2F, Continue = 0x3C, BoundSheet = 0x85,
    MulRk = 0xBD, Xf = 0xE0, Sst = 0xFC, LabelSst = 0xFD, Number = 0x203, Label = 0x204, BoolErr = 0x205,
    String = 0x207, Rk = 0x27E, Format = 0x41E, Bof = 0x809
};

struct Record {
    int type;
    QByteArray data;
};

Record nextRecord(const QByteArray &stream, qsizetype &at)
{
    Record record{number<quint16>(stream, at), {}};
    const int size = number<quint16>(stream, at + 2);
    if (at + 4 + size > stream.size())
        throw OutOfData{};
    record.data = stream.mid(at + 4, size);
    at += 4 + size;
    return record;
}

// Text that may continue in following records. Each of those starts with a new character width.
class TextReader {
public:
    explicit TextReader(const QList<QByteArray> &blocks) : m_blocks(blocks) {}

    quint8 byte()
    {
        nextBlockIfNeeded();
        return number<quint8>(m_blocks[m_block], m_at++);
    }
    quint16 word()
    {
        const quint16 low = byte();
        return quint16(low | byte() << 8);
    }
    quint32 dword()
    {
        const quint32 low = word();
        return low | quint32(word()) << 16;
    }
    void skip(quint32 count)
    {
        while (count > 0) {
            nextBlockIfNeeded();
            const quint32 step = quint32(std::min<qsizetype>(count, m_blocks[m_block].size() - m_at));
            m_at += step;
            count -= step;
        }
    }
    QString text(int length)
    {
        const quint8 flags = byte();
        bool wide = flags & 1;
        const int runs = flags & 8 ? word() : 0;
        const quint32 phonetic = flags & 4 ? dword() : 0;
        QString result;
        for (int i = 0; i < length; ++i) {
            if (m_at >= m_blocks[m_block].size()) {
                nextBlockIfNeeded();
                wide = byte() & 1;
            }
            result += QChar(wide ? word() : quint16(byte()));
        }
        skip(quint32(runs) * 4);
        skip(phonetic);
        return result;
    }

private:
    void nextBlockIfNeeded()
    {
        while (m_at >= m_blocks[m_block].size()) {
            if (m_block + 1 >= m_blocks.size())
                throw OutOfData{};
            ++m_block;
            m_at = 0;
        }
    }

    QList<QByteArray> m_blocks;
    qsizetype m_block = 0;
    qsizetype m_at = 0;
};

QString errorText(int code)
{
    static const QHash<int, QString> names{{0x00, u"#NULL!"_s}, {0x07, u"#DIV/0!"_s}, {0x0F, u"#VALUE!"_s},
                                           {0x17, u"#REF!"_s}, {0x1D, u"#NAME?"_s}, {0x24, u"#NUM!"_s},
                                           {0x2A, u"#N/A"_s}};
    return names.value(code, u"#ERROR"_s);
}

} // namespace

void XlsWorkbook::damaged() const
{
    throw Error(u"%1 is damaged or not a complete .xls workbook."_s.arg(m_path));
}

XlsWorkbook::XlsWorkbook(const QString &path) : m_path(path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Error(u"Cannot open %1: %2"_s.arg(path, file.errorString()));
    try {
        m_data = workbookStream(file.readAll());
        readGlobals();
    } catch (const OutOfData &) {
        damaged();
    }
    if (m_names.isEmpty())
        throw Error(u"%1 has no worksheet."_s.arg(path));
}

// An .xls file is a small file system. This returns the file "Workbook" inside it.
QByteArray XlsWorkbook::workbookStream(const QByteArray &file) const
{
    constexpr quint32 endOfChain = 0xFFFFFFFE;
    const int sectorShift = number<quint16>(file, 30);
    const int miniShift = number<quint16>(file, 32);
    if ((sectorShift != 9 && sectorShift != 12) || miniShift != 6)
        damaged();
    const qsizetype sectorSize = qsizetype(1) << sectorShift;
    const auto sector = [&](quint32 n) {
        const qsizetype at = (qsizetype(n) + 1) * sectorSize;
        if (at >= file.size())
            throw OutOfData{};
        return file.mid(at, sectorSize);
    };

    // Sectors that hold the allocation table: 109 in the header, more in a chain.
    QList<quint32> tableSectors;
    for (int i = 0; i < 109; ++i)
        tableSectors << number<quint32>(file, 76 + i * 4);
    quint32 next = number<quint32>(file, 68);
    const quint32 extra = number<quint32>(file, 72);
    for (quint32 i = 0; i < extra && next < endOfChain - 2; ++i) {
        const QByteArray block = sector(next);
        for (qsizetype at = 0; at + 4 < sectorSize; at += 4)
            tableSectors << number<quint32>(block, at);
        next = number<quint32>(block, sectorSize - 4);
    }
    QByteArray table;
    for (quint32 n : std::as_const(tableSectors)) {
        if (n < endOfChain - 2)
            table += sector(n);
    }
    const auto chain = [&](quint32 start, const QByteArray &links, const auto &read) {
        QByteArray data;
        QSet<quint32> seen;
        for (quint32 n = start; n < endOfChain - 2; n = number<quint32>(links, qsizetype(n) * 4)) {
            if (seen.contains(n))
                throw OutOfData{};
            seen << n;
            data += read(n);
        }
        return data;
    };

    const QByteArray directory = chain(number<quint32>(file, 48), table, sector);
    const quint32 miniLimit = number<quint32>(file, 56);
    QByteArray miniStream;
    bool excel95 = false;
    for (qsizetype at = 0; at + 128 <= directory.size(); at += 128) {
        QString name;
        const int length = number<quint16>(directory, at + 64) / 2 - 1;
        for (int i = 0; i < std::min(length, 31); ++i)
            name += QChar(number<quint16>(directory, at + i * 2));
        const int type = number<quint8>(directory, at + 66);
        const quint32 start = number<quint32>(directory, at + 116);
        const quint32 size = number<quint32>(directory, at + 120);
        if (type == 5) {
            miniStream = chain(start, table, sector);
        } else if (type == 2 && name == "Workbook"_L1) {
            if (size >= miniLimit)
                return chain(start, table, sector).left(size);
            const QByteArray miniTable = chain(number<quint32>(file, 60), table, sector);
            return chain(start, miniTable, [&](quint32 n) { return miniStream.mid(qsizetype(n) * 64, 64); })
                .left(size);
        } else if (type == 2 && name == "Book"_L1) {
            excel95 = true;
        }
    }
    throw Error((excel95 ? u"%1 is in the Excel 95 format. Save it as .xlsx in Excel and try again."_s
                         : u"%1 is not an Excel workbook, or it is protected with a password."_s).arg(m_path));
}

void XlsWorkbook::readGlobals()
{
    qsizetype at = 0;
    if (nextRecord(m_data, at).type != Bof)
        damaged();
    while (at < m_data.size()) {
        const Record record = nextRecord(m_data, at);
        const QByteArray &d = record.data;
        switch (record.type) {
        case Eof:
            return;
        case FilePass:
            throw Error(u"%1 is protected with a password. Remove the password in Excel and try again."_s.arg(m_path));
        case DateMode:
            m_date1904 = number<quint16>(d, 0) == 1;
            break;
        case BoundSheet:
            if (number<quint8>(d, 5) == 0) { // a worksheet, not a chart
                TextReader reader({d.mid(7)});
                m_offsets << number<quint32>(d, 0);
                m_names << reader.text(number<quint8>(d, 6));
            }
            break;
        case Format: {
            TextReader reader({d.mid(4)});
            m_formats.insert(number<quint16>(d, 0), reader.text(number<quint16>(d, 2)));
            break;
        }
        case Xf:
            m_cellFormats << number<quint16>(d, 2);
            break;
        case Sst: {
            QList<QByteArray> blocks{d};
            while (at < m_data.size() && number<quint16>(m_data, at) == Continue)
                blocks << nextRecord(m_data, at).data;
            TextReader reader(blocks);
            reader.skip(4);
            const quint32 count = reader.dword();
            for (quint32 i = 0; i < count; ++i) {
                const int length = reader.word();
                m_strings << reader.text(length);
            }
            break;
        }
        default:
            break;
        }
    }
}

QList<XlsWorkbook::Cell> XlsWorkbook::cells(const QString &sheet) const
{
    const qsizetype index = m_names.indexOf(sheet);
    if (index < 0)
        throw Error(u"%1 has no sheet \"%2\"."_s.arg(m_path, sheet));
    QList<Cell> cells;
    const auto add = [&](int row, int column, int style, const QVariant &value) {
        cells << Cell{row, column, m_cellFormats.value(style), value};
    };
    try {
        qsizetype at = m_offsets[index];
        if (nextRecord(m_data, at).type != Bof)
            damaged();
        int depth = 1; // charts inside the sheet are sections of their own
        while (depth > 0) {
            const Record record = nextRecord(m_data, at);
            const QByteArray &d = record.data;
            if (record.type == Bof)
                ++depth;
            else if (record.type == Eof)
                --depth;
            if (depth != 1)
                continue;
            const auto word = [&](int position) { return int(number<quint16>(d, position)); };
            switch (record.type) {
            case Number:
                add(word(0), word(2), word(4), real(d, 6));
                break;
            case Rk:
                add(word(0), word(2), word(4), rkNumber(number<quint32>(d, 6)));
                break;
            case MulRk:
                for (int i = 0; 4 + i * 6 + 6 <= d.size() - 2; ++i)
                    add(word(0), word(2) + i, word(4 + i * 6), rkNumber(number<quint32>(d, 6 + i * 6)));
                break;
            case LabelSst:
                add(word(0), word(2), word(4), m_strings.value(number<quint32>(d, 6)));
                break;
            case Label: {
                TextReader reader({d.mid(8)});
                add(word(0), word(2), word(4), reader.text(word(6)));
                break;
            }
            case BoolErr:
                add(word(0), word(2), word(4),
                    number<quint8>(d, 7) ? QVariant(errorText(number<quint8>(d, 6)))
                                         : QVariant(number<quint8>(d, 6) != 0));
                break;
            case Formula: {
                QVariant value;
                if (word(12) != 0xFFFF)
                    value = real(d, 6);
                else if (const int kind = number<quint8>(d, 6); kind == 1)
                    value = number<quint8>(d, 8) != 0;
                else if (kind == 2)
                    value = errorText(number<quint8>(d, 8));
                else
                    value = QString(); // text follows in a String record
                add(word(0), word(2), word(4), value);
                break;
            }
            case String:
                if (!cells.isEmpty()) {
                    QList<QByteArray> blocks{d.mid(2)};
                    while (at < m_data.size() && number<quint16>(m_data, at) == Continue)
                        blocks << nextRecord(m_data, at).data;
                    TextReader reader(blocks);
                    cells.last().value = reader.text(word(0));
                }
                break;
            default:
                break;
            }
        }
    } catch (const OutOfData &) {
        damaged();
    }
    return cells;
}
