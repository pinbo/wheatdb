// The table for long lists: with only some rows on the screen, filters, sorting and export must give the
// same result as with all of them.
#include "widgets.h"

#include <QLineEdit>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestTable : public QObject {
    Q_OBJECT

    const QStringList headers{u"Name"_s, u"Number"_s, u"Group"_s};

    static void rows(const RowSink &sink)
    {
        for (int i = 1; i <= 3000; ++i) {
            const int n = i * 7919 % 3001;
            sink({i, u"L-%1"_s.arg(i), n % 10 ? QVariant(n % 500) : QVariant(), i % 3 ? u"a"_s : u"b, \"c\""_s});
        }
    }
    static void filter(DataTable &table, int column, const QString &text)
    {
        QSignalSpy spy(&table, &DataTable::filtered);
        table.horizontalHeader()->findChildren<QLineEdit *>()[column]->setText(text);
        QVERIFY(spy.wait(2000));
    }
    static QStringList names(const DataTable &table, int column = 0)
    {
        QStringList list;
        for (int r = 0; r < table.rowCount(); ++r) {
            if (!table.isRowHidden(r))
                list << table.item(r, column)->text();
        }
        return list;
    }
    QByteArray saved(DataTable &table)
    {
        const QString path = m_dir.filePath(u"out.csv"_s);
        table.writeCsv(path);
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    QTemporaryDir m_dir;

private slots:
    void sameAsWholeList()
    {
        DataTable whole, part;
        whole.setSource(headers, rows, 5000);
        part.setSource(headers, rows, 100);
        QCOMPARE(whole.rowCount(), 3000);
        QCOMPARE(part.rowCount(), 100);
        QCOMPARE(part.totalRows(), 3000);
        QCOMPARE(part.countText(), u"3,000 rows, first 100 shown"_s);
        QCOMPARE(names(part), names(whole).first(100));
        QCOMPARE(saved(part), saved(whole));

        const auto same = [&] {
            QCOMPARE(part.matchingRows(), whole.shownRows());
            QCOMPARE(part.matchingIds(), whole.matchingIds());
            QCOMPARE(part.matchingIds().size(), part.matchingRows());
            QCOMPARE(names(part), names(whole).first(std::min<qsizetype>(100, whole.shownRows())));
            QCOMPARE(saved(part), saved(whole));
        };
        for (const auto &[column, text] : {std::pair(1, u">=450"_s), std::pair(2, u"=a"_s), std::pair(0, u"L-29"_s)}) {
            filter(whole, column, text);
            filter(part, column, text);
            same();
        }
        QVERIFY(part.matchingRows() > 0 && part.matchingRows() < 100);
        for (int column = 0; column < 3; ++column) {
            filter(whole, column, {});
            filter(part, column, {});
        }
        for (int click = 0; click < 6; ++click) { // each column up, then down
            emit whole.horizontalHeader()->sectionClicked(click / 2);
            emit part.horizontalHeader()->sectionClicked(click / 2);
            // Rows with equal values may come in another order.
            QCOMPARE(names(part, click / 2), names(whole, click / 2).first(100));
            QList<QByteArray> a = saved(part).split('\n'), b = saved(whole).split('\n');
            QCOMPARE(a.size(), 3002);
            for (int r = 0; r < 100; ++r)
                QVERIFY(a[r + 1].startsWith(part.item(r, 0)->text().toUtf8() + ','));
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
            QCOMPARE(a, b);
        }
    }

    void changes()
    {
        DataTable table;
        QSignalSpy filled(&table, &DataTable::filled);
        table.setSource(headers, rows, 100);
        filter(table, 2, u"=a"_s);
        QCOMPARE(filled.size(), 2);
        table.setSource(headers, rows, 100); // the filter stays when the list is read again
        QCOMPARE(table.matchingRows(), 2000);
        table.setRows(headers, {{1, u"x"_s, 1, u"a"_s}, {2, u"y"_s, 2, u"b"_s}});
        QCOMPARE(table.totalRows(), 2);
        QCOMPARE(table.countText(), u"1 of 2 rows"_s);
        filter(table, 2, {});
        table.selectRow(1);
        QCOMPARE(table.selectedIds(), QList<qint64>{2});
        const QString path = m_dir.filePath(u"selected.csv"_s);
        QCOMPARE(table.writeCsv(path, {}, true), 1);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll();
        QVERIFY(text.contains("y,2,b") && !text.contains("x,1,a"));
    }
};

QTEST_MAIN(TestTable)
#include "test_table.moc"
