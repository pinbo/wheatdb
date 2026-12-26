// The table for long lists: with only some rows on the screen, filters, sorting and export must give the
// same result as with all of them.
#include "fieldmap.h"
#include "widgets.h"

#include <QDialog>
#include <QDropEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QScrollBar>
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
    void droppedFiles()
    {
        QTemporaryDir folder;
        const auto file = [&](const QString &name) {
            QFile f(folder.filePath(name));
            if (!f.open(QIODevice::WriteOnly))
                qFatal("cannot write test file");
            return f.fileName();
        };
        const QString csv = file(u"a.CSV"_s), other = file(u"b.csv"_s), text = file(u"c.txt"_s);
        QWidget window;
        QLineEdit name(&window); // takes text itself
        QLineEdit outside;
        QStringList got, all;
        acceptFiles(&window, u"Drop"_s, oneSpreadsheet(), [&](const QStringList &files) { got += files; });
        acceptFiles(&window, u"Drop all"_s, {{u"txt"_s}, true, true}, [&](const QStringList &files) { all += files; });
        window.show();
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        using Position = QPointF;
#else
        using Position = QPoint;
#endif
        // Returns whether the files were taken
        const auto drag = [](QWidget &onto, const QStringList &paths) {
            QMimeData data;
            QList<QUrl> urls;
            for (const QString &path : paths)
                urls << QUrl::fromLocalFile(path);
            data.setUrls(urls);
            QDragEnterEvent enter(Position(5, 5), Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton, Qt::NoModifier);
            enter.ignore();
            QApplication::sendEvent(&onto, &enter);
            const bool taken = enter.isAccepted();
            QDropEvent drop(QPointF(5, 5), Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton, Qt::NoModifier);
            if (taken)
                QApplication::sendEvent(&onto, &drop);
            QApplication::processEvents();
            return taken;
        };
        QVERIFY(drag(window, {csv}));
        QVERIFY(drag(name, {other})); // not as text
        QCOMPARE(got, (QStringList{csv, other}));
        QVERIFY(name.text().isEmpty());
        for (const QLabel *hint : window.findChildren<QLabel *>())
            QVERIFY(hint->isHidden());
        got.clear();
        QVERIFY(!drag(window, {csv, other})); // only one is possible
        QVERIFY(!drag(window, {csv, text}));
        drag(outside, {csv});
        QVERIFY(got.isEmpty() && all.isEmpty());
        QVERIFY(drag(window, {text, folder.path()}));
        QCOMPARE(all, (QStringList{text, folder.path()}));
        // Not behind another window that waits for an answer
        QDialog question;
        question.setModal(true);
        question.show();
        QVERIFY(!drag(window, {csv}));
        question.close();
        QVERIFY(drag(window, {csv}));
        QCOMPARE(got, QStringList{csv});
    }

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

    void fieldMap()
    {
        const auto field = [](int ranges, int passes) { // starts at range 2 and pass 170
            QList<FieldMap::Plot> plots;
            for (int r = 0; r < ranges; ++r) {
                for (int p = 0; p < passes; ++p)
                    plots << FieldMap::Plot{r + 2, p + 170, u"Line"_s, u"1"_s, u"1"_s, {}, {}};
            }
            return plots;
        };
        FieldMap map;
        map.resize(900, 600);
        map.show();
        for (const auto &[ranges, passes] : {std::pair(3, 4), std::pair(43, 11), std::pair(12, 150), std::pair(200, 300)}) {
            map.setPlots(field(ranges, passes));
            const QRectF first = map.plotRect(ranges + 1, 170), last = map.plotRect(2, 169 + passes);
            QVERIFY(map.isFit());
            QVERIFY(first.left() >= 0 && first.top() > 0 && first.left() < 120); // no empty columns before it
            QVERIFY(map.viewport()->rect().toRectF().contains(last));
            QVERIFY(first.top() < last.top() || ranges == 1); // range 1 is at the bottom

            // Zooming in keeps the plot under the pointer in place.
            const QPointF pointer = map.plotRect(ranges / 2 + 2, 170 + passes / 2).center();
            while (map.canZoomIn())
                map.zoomBy(1.4, pointer);
            const QRectF large = map.plotRect(ranges / 2 + 2, 170 + passes / 2);
            QVERIFY(!map.isFit() && large.width() > 300 && large.height() > 130);
            if (ranges > 10 && passes > 10)
                QVERIFY(large.adjusted(-2, -2, 2, 2).contains(pointer));
            // The last plot can be scrolled into view.
            map.horizontalScrollBar()->setValue(map.horizontalScrollBar()->maximum());
            map.verticalScrollBar()->setValue(map.verticalScrollBar()->maximum());
            QVERIFY(map.viewport()->rect().toRectF().contains(map.plotRect(2, 169 + passes)));

            map.setPlots(field(ranges, passes)); // another trait of the same trial
            QVERIFY(!map.isFit());
            for (int i = 0; i < 40 && !map.isFit(); ++i)
                map.zoomBy(1 / 1.4);
            QVERIFY(map.isFit());
            QCOMPARE(map.plotRect(ranges + 1, 170), first);
        }
        map.resize(500, 400); // still the whole field
        QTRY_VERIFY(map.viewport()->rect().toRectF().contains(map.plotRect(2, 469)));
        map.setPlots({});
        map.zoomBy(2);
        QVERIFY(!map.canZoomIn() && !map.grab().isNull());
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
