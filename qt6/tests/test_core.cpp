#include "aiclient.h"
#include "assistant.h"
#include "comparison.h"
#include "database.h"
#include "fieldbookapp.h"
#include "keystore.h"
#include "linereport.h"
#include "report.h"
#include "rrunner.h"
#include "settings.h"
#include "filter.h"
#include "labels.h"
#include "pictures.h"
#include "trialimport.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <cmath>

using namespace Qt::StringLiterals;

static Rows rowsOf(const std::function<void(const RowSink &)> &list)
{
    Rows rows;
    list([&rows](const QVariantList &row) { rows << row; });
    return rows;
}

// Easier to read with ' for ", and ~ for " inside a text.
static QByteArray json(QByteArray text)
{
    return text.replace("~", "\\\"").replace('\'', '"');
}

// Answers each request with the next of these texts, and keeps what was asked.
class FakeService : public QTcpServer {
public:
    QList<QByteArray> answers, requests;

    FakeService()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = nextPendingConnection();
            auto data = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::readyRead, this, [this, socket, data] {
                *data += socket->readAll();
                const qsizetype end = data->indexOf("\r\n\r\n");
                static const QRegularExpression length(u"content-length: (\\d+)"_s, QRegularExpression::CaseInsensitiveOption);
                if (end < 0 || data->size() < end + 4 + length.match(QString::fromUtf8(data->first(end))).captured(1).toInt())
                    return;
                requests << *data;
                data->clear();
                if (answers.isEmpty())
                    return; // never answers
                const QByteArray answer = answers.takeFirst();
                // In two parts, which may split a letter
                socket->write(answer.first(answer.size() / 2));
                socket->flush();
                QTimer::singleShot(20, socket, [socket, answer] {
                    socket->write(answer.mid(answer.size() / 2));
                    socket->disconnectFromHost();
                });
            });
        });
    }
    QString url() const { return u"http://127.0.0.1:%1/v1"_s.arg(serverPort()); }
    static QByteArray http(const QByteArray &status, const QByteArray &body)
    {
        return "HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    }
};

class TestCore : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    int m_count = 0;

    QString newPath(const QString &suffix) { return m_dir.filePath(QString::number(++m_count) + suffix); }

    // A table with an unbalanced experiment: 4 varieties, 3 sites, 3 reps, one value missing. The same as in R.
    void fillFactorial(Database &db)
    {
        const UserTable t{u"My \"trial\" %1"_s, {{u"Plot"_s, UserColumn::Text, false, true}, {u"Variety"_s}, {u"Site"_s, UserColumn::Whole},
                                                 {u"Rep"_s, UserColumn::Whole}, {u"y?"_s, UserColumn::Number}, {u"Double"_s, UserColumn::Number},
                                                 {u"Sown"_s, UserColumn::Date}}};
        db.createUserTable(t);
        for (int i = 0; i < 36; ++i) {
            const int v = i % 4 + 1, site = i / 4 % 3 + 1, rep = i / 12 + 1;
            if (i == 5 || i == 17 || i == 30)
                continue;
            const double y = 50 + 3 * v + 5 * (site == 2) - 2 * (rep == 3) + 1.5 * (v == 4 && site == 3) + (i * 37 % 11) / 4.0;
            const bool blank = i == 18;
            db.saveUserRow(t, 0, {u"P%1"_s.arg(i), u"V%1"_s.arg(v), site, rep, blank ? QVariant() : QVariant(y), blank ? QVariant() : QVariant(2 * y),
                                  u"2024-01-05"_s});
        }
    }

    QString csv(const QByteArray &content)
    {
        const QString path = newPath(u".csv"_s);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size())
            qFatal("cannot write test file");
        return path;
    }

    static TrialInfo trial()
    {
        TrialInfo t;
        t.code = u"T1"_s;
        t.name = u"Trial"_s;
        t.harvestYear = 2026;
        t.season = u"Winter"_s;
        t.type = u"Yield Trial"_s;
        t.locationCode = u"BSH"_s;
        t.locationName = u"Bushland"_s;
        return t;
    }

    static QVariant value(const QString &dbPath, const QString &sql)
    {
        QVariant result;
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(u"QSQLITE"_s, u"check"_s);
            db.setDatabaseName(dbPath);
            db.open();
            QSqlQuery query(sql, db);
            if (query.next())
                result = query.value(0);
        }
        QSqlDatabase::removeDatabase(u"check"_s);
        return result;
    }

    // Current value of a trait, by plot barcode.
    static double observed(Database &db, const QString &barcode, const QString &trait)
    {
        const TrialGrid grid = db.trialGrid(1);
        for (const Trait &t : grid.traits) {
            for (const QVariantList &p : grid.plots) {
                if (t.code == trait && p[1] == barcode)
                    return grid.values.value({p[0].toLongLong(), t.id}).value.toDouble();
            }
        }
        return -1;
    }

private slots:
    void pedigree()
    {
        QCOMPARE(buildPedigree(u"A"_s, u"B"_s, u"Single Cross"_s), u"A / B"_s);
        QCOMPARE(buildPedigree(u"A"_s, u"B"_s, u"Three-Way Cross"_s), u"A // B"_s);
        QCOMPARE(buildPedigree(u"A"_s, u"B"_s, u"Backcross"_s, u"BC1F1"_s), u"A*2 / B"_s);
        QCOMPARE(buildPedigree(u"A"_s, u"B"_s, u"Backcross"_s, u"BC2"_s), u"A*3 / B"_s);
        QCOMPARE(buildPedigree(u"A"_s, u"B"_s, u"Backcross"_s), u"A* / B"_s);
        QCOMPARE(buildPedigree(u"A"_s, u"B"_s, u"Wheat x Maize DH"_s), u"A / B (DH)"_s);
        QCOMPARE(buildPedigree(u"A"_s, u"B"_s, u"Self/Selection"_s), u"A (Sel)"_s);
    }

    void sqlSplitting()
    {
        QCOMPARE(splitSql(u"-- a; b\nSELECT ';''--';/* ; */ SELECT 2"_s),
                 (QStringList{u"SELECT ';''--'"_s, u"SELECT 2"_s}));
    }

    void csvParsing()
    {
        const Table t = readTable(csv("\xEF\xBB\xBF" "a,b\r\n\"x, \"\"y\"\"\",NA\r\n\r\n007,2.5\r\n"));
        QCOMPARE(t.columns, (QStringList{u"a"_s, u"b"_s}));
        QCOMPARE(t.rows.size(), 2);
        QCOMPARE(t.at(0, u"a"_s).toString(), u"x, \"y\""_s);
        QVERIFY(!t.at(0, u"b"_s).isValid());
        QCOMPARE(t.at(1, u"a"_s).toString(), u"007"_s);
        QCOMPARE(t.fileRows[1], 4);
    }

    void fieldBookAndMarkers() // made-up data
    {
        Database db(newPath(u".sqlite"_s));
        TrialInfo t = trial();
        const QString book = csv(
            "plot_barcode,entry_number,designation,pedigree,germplasm_type,is_check,rep,block,range_row,pass_col,"
            "HD_DOY,HT_CM,GY_BUAC,TW_LBBU,TKW_G,WSMV_1_9\n"
            "AYT-101,1,Check A,,Cultivar,1,1,1,1,1,120,82,102.4,60.1,34.2,3\n"
            "AYT-102,2,Line 1,Check A / Line X,Breeding Line,0,1,1,1,2,122,85,98.7,59.4,33.0,4\n"
            "AYT-103,3,Line 2,Check A // Line 1,DH Line,0,1,1,1,3,119,79,107.9,60.8,35.6,2\n"
            "AYT-201,2,Line 1,Check A / Line X,Breeding Line,0,2,2,2,1,123,86,96.2,59.0,32.7,4\n"
            "AYT-202,3,Line 2,Check A // Line 1,DH Line,0,2,2,2,2,118,80,109.3,61.0,35.1,2\n"
            "AYT-203,1,Check A,,Cultivar,1,2,2,2,3,121,83,100.8,60.3,34.0,3\n");
        QCOMPARE(db.importFieldBook(book, t), 6);
        QCOMPARE(db.importKasp(csv("designation,marker_name,allele_call\nCheck A,Rht-B1b_KASP,T\n"
                                   "Check A,Wsm2_KASP,+\nLine 1,Wsm2_KASP,-\nLine 2,Fhb7_KASP,+\n")), 4);
        QCOMPARE(db.trialGrid(1).plots.size(), 6);
        QCOMPARE(db.trialGrid(1).traits.size(), 6);
        QCOMPARE(observed(db, u"AYT-101"_s, u"GY_BUAC"_s), 102.4);
        QCOMPARE(rowsOf([&](const RowSink &sink) { db.markerCalls(sink, u"Fhb7"_s); }).size(), 1);
        QCOMPARE(db.trials().size(), 1);
    }

    void failedImportChangesNothing()
    {
        Database db(newPath(u".sqlite"_s));
        const QString file = csv("plot_barcode,designation,rep,range_row,pass_col,GY_BUAC\n"
                                 "P1,L1,1,1,1,80\nP2,L2,1,1,2,abc\n");
        try {
            db.importFieldBook(file, trial());
            QFAIL("expected an error");
        } catch (const Error &e) {
            QCOMPARE(e.message(), u"Row 3: GY_BUAC is not a number: \"abc\""_s);
        }
        QVERIFY(db.trials().isEmpty());
        QVERIFY(db.designations().isEmpty());
    }

    void winterSurvivalIsStored()
    {
        const QString path = newPath(u".sqlite"_s);
        Database db(path);
        db.importFieldBook(csv("plot_barcode,designation,rep,range_row,pass_col,WINT_SURV\n"
                               "P1,L1,1,1,1,95\n"), trial());
        QCOMPARE(value(path, u"SELECT value_numeric FROM observations"_s).toDouble(), 95.0);
    }

    void reimportReplacesValues()
    {
        const QString path = newPath(u".sqlite"_s);
        Database db(path);
        const QByteArray header = "plot_barcode,designation,rep,range_row,pass_col,GY_BUAC,HT_CM\n";
        db.importFieldBook(csv(header + "P1,L1,1,1,1,90,85\nP2,L2,1,1,2,70,80\n"), trial());
        {
            QSqlDatabase other = QSqlDatabase::addDatabase(u"QSQLITE"_s, u"other"_s);
            other.setDatabaseName(path);
            QVERIFY(other.open());
            QSqlQuery query(other);
            QVERIFY(query.exec(u"INSERT INTO observations (plot_id, trait_id, value_numeric, observer) "
                               u"SELECT 1, trait_id, 50, 'JZ' FROM traits WHERE trait_code = 'GY_BUAC'"_s));
        }
        QSqlDatabase::removeDatabase(u"other"_s);

        // Lower yield for P1, blank height, and P2 is not in the file.
        const QString corrected = csv(header + "P1,L1,1,1,1,60,\n");
        db.importFieldBook(corrected, trial());
        db.importFieldBook(corrected, trial());
        QCOMPARE(observed(db, u"P1"_s, u"GY_BUAC"_s), 60.0);
        QCOMPARE(observed(db, u"P1"_s, u"HT_CM"_s), 85.0);
        QCOMPARE(observed(db, u"P2"_s, u"GY_BUAC"_s), 70.0);
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM observations"_s).toInt(), 5);
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM observations WHERE observer = 'JZ'"_s).toInt(), 1);

        // A failed import must not remove the old values.
        QVERIFY_THROWS_EXCEPTION(Error, db.importFieldBook(csv(header + "P1,L1,1,1,1,55,bad\n"), trial()));
        QCOMPARE(observed(db, u"P1"_s, u"GY_BUAC"_s), 60.0);
    }

    void crosses()
    {
        Database db(newPath(u".sqlite"_s));
        CrossRecord c;
        c.crossCode = u"26X-001"_s;
        c.female = u"TAM 205"_s;
        c.male = u"TAM 204"_s;
        c.crossType = u"Single Cross"_s;
        c.resultingDesignation = u"TX26-X001-F1"_s;
        QCOMPARE(db.recordCross(c), u"TAM 205 / TAM 204"_s);
        QCOMPARE(db.germplasm(u"X001"_s).constFirst()[6].toString(), u"TAM 205"_s);

        c.resultingDesignation = u"OTHER"_s; // the cross code is a duplicate
        QVERIFY_THROWS_EXCEPTION(Error, db.recordCross(c));
        QCOMPARE(db.designations().size(), 3);
        c.female.clear();
        QVERIFY_THROWS_EXCEPTION(Error, db.recordCross(c));
    }

    void backups()
    {
        Database db(newPath(u".sqlite"_s));
        const QString copy = db.backup();
        QCOMPARE(value(copy, u"SELECT COUNT(*) FROM traits"_s).toInt(), 22);
        QCOMPARE(value(copy, u"PRAGMA integrity_check"_s).toString(), u"ok"_s);
    }

    void upgradesOldDatabase()
    {
        const QString dir = newPath(u"old"_s);
        QVERIFY(QDir().mkpath(dir));
        const QString path = dir + u"/master_wheat.sqlite"_s;
        {
            QSqlDatabase old = QSqlDatabase::addDatabase(u"QSQLITE"_s, u"old"_s);
            old.setDatabaseName(path);
            QVERIFY(old.open());
            QFile schema(QStringLiteral(SCHEMA_FILE));
            QVERIFY(schema.open(QIODevice::ReadOnly));
            QSqlQuery query(old);
            for (const QString &sql : splitSql(QString::fromUtf8(schema.readAll())))
                QVERIFY(query.exec(sql));
            QVERIFY(query.exec(u"INSERT INTO germplasm (designation) VALUES ('Old line')"_s));
        }
        QSqlDatabase::removeDatabase(u"old"_s);
        {
            Database db(path);
            QCOMPARE(db.germplasm(u"Old"_s, {}, u"Active"_s).size(), 1);
        }
        Database again(path); // already upgraded: no second backup
        QCOMPARE(QDir(dir + u"/Backups"_s).entryList({u"*.sqlite"_s}).size(), 1);
        QCOMPARE(value(path, u"SELECT data_type FROM traits WHERE trait_code = 'WINT_SURV'"_s).toString(), u"NUMERIC"_s);
    }

    void distributions()
    {
        // Published table values.
        QVERIFY(std::abs(tQuantile975(1) - 12.706) < 0.001);
        QVERIFY(std::abs(tQuantile975(10) - 2.2281) < 0.0001);
        QVERIFY(std::abs(tQuantile975(120) - 1.9799) < 0.0001);
        QVERIFY(std::abs(fTestP(3.3258, 5, 10) - 0.05) < 0.0001);
        QVERIFY(std::abs(fTestP(6.9266, 2, 12) - 0.01) < 0.0001);
    }

    void rcbdAnalysis()
    {
        // 3 entries x 3 blocks, checked against the textbook sums of squares.
        const double y[3][3] = {{10, 12, 11}, {14, 15, 16}, {17, 18, 16}};
        QList<PlotValue> values;
        double total = 0;
        for (int e = 0; e < 3; ++e)
            for (int b = 0; b < 3; ++b) {
                values << PlotValue{e, b, y[e][b]};
                total += y[e][b];
            }
        const Fit fit = fitEntries(values, 3, 3);
        double ssT = 0, ssE = 0, ssB = 0;
        for (int i = 0; i < 3; ++i) {
            const double em = (y[i][0] + y[i][1] + y[i][2]) / 3, bm = (y[0][i] + y[1][i] + y[2][i]) / 3;
            ssE += 3 * (em - total / 9) * (em - total / 9);
            ssB += 3 * (bm - total / 9) * (bm - total / 9);
            for (int b = 0; b < 3; ++b)
                ssT += (y[i][b] - total / 9) * (y[i][b] - total / 9);
            QVERIFY(std::abs(fit.means[i] - em) < 1e-9);
        }
        const double ms = (ssT - ssE - ssB) / 4;
        QCOMPARE(fit.errorDf, 4);
        QVERIFY(std::abs(fit.errorMs - ms) < 1e-9);
        QVERIFY(std::abs(fit.f - ssE / 2 / ms) < 1e-9);
        QVERIFY(std::abs(fit.heritability - (1 - 2 * ms / ssE)) < 1e-9);
        QVERIFY(std::abs(fit.lsd - 2.77645 * std::sqrt(2 * ms / 3)) < 1e-4);
    }

    void unbalancedMeansAreAdjusted()
    {
        // Exactly additive data: entry 0 is a check, entries 1 and 2 appear once, in a poor and a good block.
        const QList<PlotValue> values{{0, 0, 50}, {0, 1, 70}, {1, 0, 55}, {2, 1, 71}};
        const Fit fit = fitEntries(values, 3, 2);
        QVERIFY(std::abs(fit.means[0] - 60) < 1e-9);
        QVERIFY(std::abs(fit.means[1] - 65) < 1e-9);
        QVERIFY(std::abs(fit.means[2] - 61) < 1e-9);
        QVERIFY(!fitEntries({{0, 0, 1}, {1, 1, 2}}, 2, 2).connected);
    }

    void designs()
    {
        DesignSpec s;
        s.entries = 30;
        s.checks = {0, 1};
        for (int type = 0; type < 4; ++type) {
            s.type = DesignSpec::Type(type);
            const QList<PlannedPlot> plots = makeDesign(s);
            QSet<int> numbers;
            QSet<std::pair<int, int>> positions;
            QMap<int, int> uses;
            for (const PlannedPlot &p : plots) {
                numbers.insert(p.number);
                positions.insert({p.range, p.pass});
                ++uses[p.entry];
                QVERIFY(p.pass >= 1 && p.pass <= s.plotsPerRange);
            }
            QCOMPARE(numbers.size(), plots.size());
            QCOMPARE(positions.size(), plots.size());
            QCOMPARE(uses.size(), 30);
            for (int e = 0; e < 30; ++e) {
                const int expected = type == DesignSpec::Unreplicated ? 1
                    : type == DesignSpec::Augmented ? (e < 2 ? 4 : 1) : 3;
                QCOMPARE(uses[e], expected);
            }
        }
        // Alpha-lattice, 7 blocks of 5: no pair of entries meets twice.
        s.type = DesignSpec::Alpha;
        s.entries = 35;
        QMap<std::pair<int, int>, QList<int>> blocks;
        for (const PlannedPlot &p : makeDesign(s))
            blocks[{p.rep, p.block}] << p.entry;
        QSet<std::pair<int, int>> pairs;
        for (const QList<int> &b : std::as_const(blocks)) {
            QCOMPARE(b.size(), 5);
            for (int x : b)
                for (int y : b)
                    if (x < y) {
                        QVERIFY(!pairs.contains({x, y}));
                        pairs.insert({x, y});
                    }
        }
        s.type = DesignSpec::Augmented;
        s.checks.clear();
        QVERIFY_THROWS_EXCEPTION(Error, makeDesign(s));
    }

    void breedingCycle()
    {
        Database db(newPath(u".sqlite"_s));
        CrossRecord c;
        c.crossCode = db.nextCrossCode();
        c.female = u"A"_s;
        c.male = u"B"_s;
        c.crossType = u"Single Cross"_s;
        c.resultingDesignation = u"X1"_s;
        db.recordCross(c);
        QVERIFY(db.nextCrossCode().endsWith("-002"_L1));

        // Derive lines, run a trial, analyse, advance.
        QCOMPARE(db.deriveLines({db.germplasmId(u"X1"_s)}, 3, {}, u"Preliminary yield trial"_s), 3);
        const Rows lines = db.germplasm(u"X1-"_s);
        QCOMPARE(lines.size(), 3);
        QCOMPARE(lines[0][3].toString(), u"F2"_s);
        QCOMPARE(lines[0][8].toString(), u"A / B"_s);

        TrialInfo t = trial();
        DesignSpec design;
        design.entries = 4;
        design.checks = {3};
        const QList<qint64> ids{lines[0][0].toLongLong(), lines[1][0].toLongLong(), lines[2][0].toLongLong(),
                                db.germplasmId(u"A"_s)};
        const qint64 trialId = db.createTrial(t, design, ids);
        QVERIFY_THROWS_EXCEPTION(Error, db.createTrial(t, design, ids));
        qint64 yield = 0;
        for (const Trait &tr : db.traits())
            if (tr.code == "GY_BUAC"_L1)
                yield = tr.id;
        for (const QVariantList &p : db.trialGrid(trialId).plots)
            db.setObservation(p[0].toLongLong(), yield,
                              QString::number(50 + 10 * p[2].toInt() + p[6].toInt() + p[8].toInt() * p[2].toInt() % 3));
        QVERIFY_THROWS_EXCEPTION(Error, db.setObservation(1, yield, u"abc"_s));
        const Analysis a = db.analyse({trialId});
        QCOMPARE(a.entries.size(), 4);
        QCOMPARE(a.traits.size(), 1);
        QCOMPARE(a.fits[0].errorDf, 6);
        const QList<double> index = selectionIndex(a);
        for (qsizetype i = 0; i < 4; ++i)
            for (qsizetype j = 0; j < 4; ++j)
                QCOMPARE(index[i] < index[j], a.entries[i].means[0] < a.entries[j].means[0]);
        db.setOutlier(1, yield, true);
        QCOMPARE(db.analyse({trialId}).fits[0].count, 11);

        db.setStage({ids[0], ids[1]}, u"Advanced yield trial"_s, {});
        QCOMPARE(db.germplasm(QString(), u"Advanced yield trial"_s).size(), 2);
        QVERIFY_THROWS_EXCEPTION(Error, db.remove(u"germplasm"_s, ids[0]));
        db.remove(u"trials"_s, trialId);
        QVERIFY(db.trials().isEmpty());
        QVERIFY(!rowsOf([&](const RowSink &sink) { db.history(sink, u"Advanced"_s); }).isEmpty());
    }

    void twoTrials()
    {
        // Trial 2 is 20 higher. Line C is only in trial 2 and must not benefit from it.
        Database db(newPath(u".sqlite"_s));
        const QByteArray header = "plot_barcode,designation,rep,range_row,pass_col,GY_BUAC\n";
        TrialInfo t = trial();
        db.importFieldBook(csv(header + "P1,A,1,1,1,50\nP2,B,1,1,2,60\n"), t);
        t.code = u"T2"_s;
        db.importFieldBook(csv(header + "Q1,A,1,1,1,70\nQ2,B,1,1,2,80\nQ3,C,1,1,3,75\n"), t);
        const Analysis a = db.analyse({1, 2});
        QMap<QString, double> means;
        for (const AnalysisEntry &e : a.entries)
            means[e.designation] = e.means[0];
        QVERIFY(std::abs(means[u"A"_s] - 60) < 1e-9);
        QVERIFY(std::abs(means[u"B"_s] - 70) < 1e-9);
        QVERIFY(std::abs(means[u"C"_s] - 65) < 1e-9);
    }

    // The expected numbers come from R (lm and mgcv::gam with REML) on tests/data/field_trials.csv, made-up trials
    // with field trends, lost plots and only some lines in common.
    void analysisOfVariance()
    {
        Database db(newPath(u".sqlite"_s));
        const Table all = readTable(QStringLiteral(TEST_DATA) + u"/field_trials.csv"_s);
        for (const QString code : {u"F1"_s, u"F2"_s, u"F3"_s}) {
            QByteArray text = "plot_barcode,designation,rep,range_row,pass_col,GY_BUAC\n";
            for (qsizetype i = 0; i < all.rows.size(); ++i) {
                if (all.at(i, u"trial"_s).toString() != code)
                    continue;
                QStringList cells;
                for (const QString &c : {u"barcode"_s, u"line"_s, u"rep"_s, u"range"_s, u"pass"_s, u"y"_s})
                    cells << all.at(i, c).toString();
                text += cells.join(u',').toUtf8() + '\n';
            }
            TrialInfo t = trial();
            t.code = code;
            db.importFieldBook(csv(text), t);
        }
        const auto near = [](double a, double b, double relative = 1e-6) { return std::abs(a - b) <= relative * std::abs(b); };
        const auto design = [&](qint64 id, const QString &name) { db.save(u"trials"_s, id, {{u"experimental_design"_s, name}}); };
        for (qint64 id : {1, 2, 3})
            design(id, u"RCBD"_s);
        const qint64 yield = db.measuredTraits({1}, false)[0].id;

        TraitAnalysis a = db.analyseTrait({1}, yield);
        QCOMPARE(a.anova.size(), 4);
        QCOMPARE(a.anova[0].source, u"Rep"_s);
        QVERIFY(a.anova[0].df == 2 && near(a.anova[0].ss, 592.3774486) && near(a.anova[0].p, 1.966016794e-04));
        QCOMPARE(a.anova[1].source, u"Line"_s);
        QVERIFY(a.anova[1].df == 15 && near(a.anova[1].ss, 2269.9271111) && near(a.anova[1].f, 5.937171892)
                && near(a.anova[1].p, 2.171459385e-05));
        QVERIFY(a.anova[2].df == 29 && near(a.anova[2].ms, 25.48830939));
        QVERIFY(a.anova[3].df == 46 && near(a.anova[3].ss, 592.3774486 + 2269.9271111 + 739.1609722));
        QCOMPARE(a.plots.size(), 47);
        double sum = 0;
        for (const TraitAnalysis::Plot &p : std::as_const(a.plots))
            sum += p.residual * p.residual;
        QVERIFY(near(sum, 739.1609722));

        // The model follows the design, unless another one is chosen.
        design(1, u"CRD"_s);
        QCOMPARE(db.analyseTrait({1}, yield).anova.size(), 3);
        QVERIFY(!db.analyse({1}).notes.isEmpty());
        AnalysisModel reps;
        reps.terms = AnalysisModel::Reps;
        QCOMPARE(db.analyseTrait({1}, yield, false, reps).anova.size(), 4);
        QVERIFY(db.analyse({1}).fits[0].errorDf == 31 && db.analyse({1}, {}, false, reps).fits[0].errorDf == 29);
        design(1, u"RCBD"_s);
        QCOMPARE(termsOfDesign(u"Alpha-lattice"_s), AnalysisModel::RepsAndBlocks);
        QCOMPARE(termsOfDesign(QString()), AnalysisModel::RepsAndBlocks);

        // Several trials: lines are tested against line x trial.
        a = db.analyseTrait({1, 2, 3}, yield);
        const QStringList sources{u"Trial"_s, u"Rep in trial"_s, u"Line"_s, u"Line × trial"_s, u"Error"_s, u"Total"_s};
        const QList<double> df{2, 5, 19, 26, 71, 123}, ss{6090.0828166, 1261.9890620, 5735.2092743, 772.5037088, 2037.7669931};
        QCOMPARE(a.anova.size(), 6);
        for (int i = 0; i < 6; ++i) {
            QCOMPARE(a.anova[i].source, sources[i]);
            QCOMPARE(a.anova[i].df, df[i]);
            QVERIFY(i == 5 || near(a.anova[i].ss, ss[i]));
        }
        QVERIFY(near(a.anova[2].f, 301.85311970 / 29.71168111) && near(a.anova[3].f, 1.035216178));

        // Field correction
        AnalysisModel field;
        field.correction = FieldCorrection::RangePass;
        a = db.analyseTrait({1}, yield, false, field);
        QVERIFY(a.field.fitted);
        QVERIFY(near(a.field.components[0].variance, 23.6647154, 1e-3) && near(a.field.components[1].variance, 2.0268358, 1e-3)
                && near(a.field.components[2].variance, 3.0797207, 1e-3));
        QVERIFY(near(a.field.f, 38.9522267, 1e-3) && near(a.correctedLsd, 3.91215343, 1e-3) && a.correctedLsd < a.lsd);
        const Analysis corrected = db.analyse({1, 2}, {}, false, field);
        QVERIFY(corrected.efficiency[0] > 100);
        QVERIFY(std::isnan(db.analyse({1, 2}).efficiency[0]));
        a = db.analyseTrait({2}, yield, false, field);
        QVERIFY(near(a.field.f, 11.3928341, 1e-3) && near(a.correctedLsd, 5.43037642, 1e-3));

        field.correction = FieldCorrection::Trend;
        a = db.analyseTrait({1}, yield, false, field); // only 4 passes
        QVERIFY(a.field.fitted && a.field.noTrend && a.field.components.size() == 3 && a.plots.size() == 47);
        QVERIFY(db.analyse({1}, {}, false, field).notes.join(u' ').contains(u"too few ranges"_s));
        a = db.analyseTrait({2}, yield, false, field);
        QVERIFY(a.field.fitted && !a.field.noTrend && near(a.correctedLsd, 4.126698, 2e-3) && near(a.field.components.last().variance, 3.89221, 5e-3));
        field.progress = [](int, int) { return false; };
        QVERIFY_THROWS_EXCEPTION(Error, db.analyse({1, 2, 3}, {}, false, field));

        // The table for other programs
        db.setOutlier(1, yield, true);
        const Rows table = rowsOf([&](const RowSink &sink) { db.plotTable({1, 2}, sink); });
        QCOMPARE(table[0].size(), 15);
        QCOMPARE(table[0].last().toString(), u"GY_BUAC"_s);
        qsizetype values = 0;
        for (const QVariantList &row : table)
            values += row.size() == 15 && row.last().typeId() == QMetaType::Double;
        QCOMPARE(values, table.size() - 2); // the names and the outlier
    }

    void runInR()
    {
        QVERIFY(rTemplates().size() > 5);
        for (const RTemplate &t : rTemplates())
            QVERIFY(!rTemplateText(t).isEmpty());
        QCOMPARE(rText(u"a\"b\\"_s), u"\"a\\\"b\\\\\""_s);
        if (findRscript().isEmpty())
            QSKIP("R is not installed");
        Database db(newPath(u".sqlite"_s));
        db.importFieldBook(csv("plot_barcode,designation,rep,range_row,pass_col,GY_BUAC\n"
                               "P1,\"A, \"\"x\"\"\",1,1,1,50.25\nP2,007,1,1,2,60\nP3,NA1,2,2,1,\n"), trial());
        const auto run = [&](const QString &script, bool stop = false) {
            RRunner r;
            QString text;
            bool good = false;
            QEventLoop loop;
            connect(&r, &RRunner::output, this, [&](const QString &s) { text += s; });
            connect(&r, &RRunner::finished, this, [&](bool ok, bool) { good = ok; loop.quit(); });
            r.start(plotInput(db, {1}, false, u"GY_BUAC"_s), script);
            if (stop)
                QTimer::singleShot(300, &r, &RRunner::stop);
            QTimer::singleShot(30000, &loop, &QEventLoop::quit);
            loop.exec();
            return std::tuple(good, text, r.plots().size(), r.resultFile().isEmpty() ? Table() : readTable(r.resultFile()));
        };
        const auto [good, text, plots, table] = run(u"cat(trait, sum(plots$GY_BUAC, na.rm = TRUE), nrow(with_trait()))\nplot(1)\nplot(2)\n"
                                                     u"result <- plots[c('line', 'rep')]"_s);
        QVERIFY2(good, qPrintable(text));
        QVERIFY(text.contains(u"GY_BUAC 110.25 2"_s));
        QCOMPARE(plots, 2);
        QCOMPARE(table.at(0, u"line"_s).toString(), u"A, \"x\""_s);
        QCOMPARE(table.at(1, u"line"_s).toString(), u"007"_s);
        const auto failed = run(u"result <- data.frame(a = 1)\nstop('oh no')"_s);
        QVERIFY(!std::get<0>(failed) && std::get<1>(failed).contains(u"oh no"_s) && std::get<3>(failed).rows.size() == 1);
        QVERIFY(!std::get<0>(run(u"Sys.sleep(20)"_s, true)));
    }

    void linesAgainstChecks()
    {
        // Three trials with different levels. X is 5, 7 and 6 above the check A; Y is only in the best trial.
        Database db(newPath(u".sqlite"_s));
        const QByteArray header = "plot_barcode,designation,is_check,rep,range_row,pass_col,GY_BUAC\n";
        TrialInfo t = trial();
        const auto add = [&](const QString &code, int year, const QByteArray &rows) {
            t.code = code;
            t.harvestYear = year;
            db.importFieldBook(csv(header + rows), t);
        };
        add(u"T1"_s, 2021, "P1,A,1,1,1,1,50\nP2,X,0,1,1,2,55\nP3,B,0,1,1,3,48\n");
        add(u"T2"_s, 2022, "Q1,A,1,1,1,1,30\nQ2,X,0,1,1,2,37\nQ3,B,0,1,1,3,20\n");
        add(u"T3"_s, 2023, "R1,A,1,1,1,1,90\nR2,X,0,1,1,2,96\nR3,Y,0,1,1,3,92\nR4,B,1,1,1,4,80\n");
        add(u"T4"_s, 2023, "S1,Y,0,1,1,1,10\nS2,Z,0,1,1,2,20\n"); // without checks
        const Analysis a = db.analyse({1, 2, 3, 4});
        const auto row = [&](const CheckComparison &c, const QString &name) {
            for (const CheckComparison::Row &r : c.rows) {
                if (a.entries[r.entry].designation == name)
                    return r;
            }
            return CheckComparison::Row{};
        };
        QSet<int> onlyA;
        for (int e = 0; e < a.entries.size(); ++e) {
            if (a.entries[e].designation == "A"_L1)
                onlyA << e;
        }
        CheckComparison c = compareWithChecks(a, 0, onlyA);
        QVERIFY(c.sameChecks);
        QCOMPARE(c.without, 2); // Z, and the check itself
        CheckComparison::Row x = row(c, u"X"_s);
        QCOMPARE(x.trials.size(), 3);
        QCOMPARE(x.difference, 6.0);
        QCOMPARE(x.higher, 3);
        QVERIFY(std::abs(x.percent - 100 * 188.0 / 170) < 1e-9);
        QVERIFY(std::abs(x.p - 0.009132611) < 1e-7); // t.test(c(5, 7, 6)) in R
        QCOMPARE(x.trials[0].rank, 1);
        const CheckComparison::Row y = row(c, u"Y"_s);
        QVERIFY(y.trials.size() == 1 && y.difference == 2 && std::isnan(y.p));
        c = compareWithChecks(a, 0); // B is a check in T3 only
        QVERIFY(!c.sameChecks);
        x = row(c, u"X"_s);
        QCOMPARE(x.trials[2].checks, 85.0);
        QCOMPARE(row(c, u"A"_s).trials.size(), 1); // against B in T3

        QCOMPARE(db.setCheck(1, db.germplasmId(u"B"_s), true), 1);
        QCOMPARE(row(compareWithChecks(db.analyse({1}), 0), u"X"_s).checks, 49.0);
        db.setCheck(1, db.germplasmId(u"B"_s), false);
        QCOMPARE(row(compareWithChecks(db.analyse({1}), 0), u"X"_s).checks, 50.0);
        const QString report = lineReport(db, db.germplasmId(u"X"_s));
        QVERIFY(report.contains(u"T1"_s) && report.contains(u"1 of 3"_s) && report.contains(u"3 of 3"_s));
        QVERIFY(lineReport(db, db.germplasmId(u"Z"_s)).contains(u"1 of 2"_s));
        db.save(u"germplasm"_s, 0, {{u"designation"_s, u"<b>&"_s}});
        QVERIFY(lineReport(db, db.germplasmId(u"<b>&"_s)).contains(u"&lt;b&gt;&amp;"_s));
    }

    void dataChecks()
    {
        QCOMPARE(plainName(u"UC-1O 5"_s), plainName(u"uc10-5"_s));
        QVERIFY(plainName(u"A1-1"_s) != plainName(u"A-11"_s));
        QVERIFY(plainName(u"X1-11"_s) != plainName(u"X11-1"_s));

        Database db(newPath(u".sqlite"_s));
        QByteArray text = "plot_barcode,designation,rep,range_row,pass_col,HT_CM,GY_BUAC\n";
        for (int rep = 1; rep <= 3; ++rep) {
            for (int line = 1; line <= 10; ++line) {
                const int height = 80 + line * 2 + rep + (line * rep) % 3; // 70 to 110
                const int pass = rep == 3 && line == 10 ? 9 : line;        // the same place as line 9
                text += QStringLiteral("P%1%2,L-%2,%1,%1,%3,%4,%5\n").arg(rep).arg(line).arg(pass)
                            .arg(rep == 2 && line == 4 ? u"140"_s : rep == 1 && line == 7 ? QString() : QString::number(height))
                            .arg(rep == 1 && line == 2 ? 999 : 60 + (line * 7 + rep * 3) % 5).toUtf8();
            }
        }
        text += "P999,l 1,1,4,1,90,60\n";
        db.importFieldBook(csv(text), trial());
        db.save(u"trials"_s, 1, {{u"experimental_design"_s, u"RCBD"_s}});
        QMap<int, QList<DataIssue>> found;
        const auto find = [&] {
            found.clear();
            for (const DataIssue &i : db.dataIssues({1}))
                found[i.kind] << i;
        };
        find();
        QCOMPARE(found[DataIssue::OutOfRange].size(), 1);
        QCOMPARE(found[DataIssue::OutOfRange][0].plot, u"P12"_s);
        QCOMPARE(found[DataIssue::Unusual].size(), 1);
        QCOMPARE(found[DataIssue::Unusual][0].plot, u"P24"_s);
        QCOMPARE(found[DataIssue::MissingValues].size(), 1);
        QCOMPARE(found[DataIssue::MissingValues][0].plot, u"P17"_s);
        QCOMPARE(found[DataIssue::SamePosition].size(), 1);
        QCOMPARE(found[DataIssue::Replication].size(), 1);
        QCOMPARE(found[DataIssue::Replication][0].line, u"l 1"_s);
        QCOMPARE(found[DataIssue::SimilarNames].size(), 1);

        // Accepted as they are, corrected, and marked as outlier
        db.acceptIssues(found[DataIssue::Unusual]);
        db.setOutlier(found[DataIssue::OutOfRange][0].plotId, found[DataIssue::OutOfRange][0].traitId, true);
        db.setObservation(found[DataIssue::MissingValues][0].plotId, found[DataIssue::MissingValues][0].traitId, u"97"_s);
        const DataIssue names = found[DataIssue::SimilarNames][0];
        const DataIssue unusual = found[DataIssue::Unusual][0];
        find();
        QCOMPARE(found[DataIssue::Unusual].size() + found[DataIssue::OutOfRange].size() + found[DataIssue::MissingValues].size(), 0);
        db.setObservation(unusual.plotId, unusual.traitId, u"150"_s); // another value is checked again
        find();
        QCOMPARE(found[DataIssue::Unusual].size(), 1);

        // Merging
        const qint64 keep = db.germplasmId(u"L-1"_s), gone = db.germplasmId(u"l 1"_s);
        QCOMPARE(QSet<qint64>({names.lineId, names.otherLineId}), QSet<qint64>({keep, gone}));
        db.save(u"germplasm"_s, gone, {{u"notes"_s, u"from B"_s}, {u"synonyms"_s, u"old"_s}});
        const qint64 child = db.save(u"germplasm"_s, 0, {{u"designation"_s, u"Child"_s}, {u"female_parent_id"_s, gone}});
        db.addSeedLot({{u"lot_barcode"_s, u"S1"_s}, {u"germplasm_id"_s, gone}, {u"harvest_year"_s, 2023}, {u"storage_location"_s, u"A"_s}}, 100);
        QVERIFY_THROWS_EXCEPTION(Error, db.mergeLines(child, gone));
        QVERIFY_THROWS_EXCEPTION(Error, db.mergeLines(keep, keep));
        QVERIFY(db.mergeLines(keep, gone).startsWith(u"1 plots, 1 seed lots, 0 crosses, 1 progeny"_s));
        QCOMPARE(db.germplasmId(u"l 1"_s), 0);
        const QVariantMap merged = db.record(u"germplasm"_s, keep);
        QCOMPARE(merged[u"synonyms"_s].toString(), u"l 1, old"_s);
        QCOMPARE(merged[u"notes"_s].toString(), u"from B"_s);
        QCOMPARE(db.record(u"germplasm"_s, child)[u"female_parent_id"_s].toLongLong(), keep);
        QCOMPARE(db.lineTrials({keep}).plots, 4);
        find();
        QCOMPARE(found[DataIssue::SimilarNames].size(), 0);
    }

    void unusualValuesInAugmentedTrial()
    {
        // 60 lines with one plot tell nothing about the error, which is that of the check. Only P999 is far off.
        Database db(newPath(u".sqlite"_s));
        QByteArray text = "plot_barcode,designation,rep,range_row,pass_col,HT_CM\n";
        for (int i = 0; i < 60; ++i)
            text += QStringLiteral("L%1,Line %1,1,1,%1,%2\n").arg(i + 100).arg(80 + (i * 13) % 30).toUtf8();
        const double noise[] = {-2, 1, 0, 2, -1, 1.5, -1.5, 0.5, -0.5, 0, 2.5, -2.5};
        for (int i = 0; i < 12; ++i)
            text += QStringLiteral("C%1,Check,1,2,%1,%2\n").arg(i + 100).arg(100 + noise[i]).toUtf8();
        db.importFieldBook(csv(text), trial());
        QCOMPARE(db.dataIssues({1}).size(), 0);
        db.importFieldBook(csv("plot_barcode,designation,is_check,rep,range_row,pass_col,HT_CM\nP999,Check,1,1,3,1,130\n"), trial());
        const QList<DataIssue> issues = db.dataIssues({1});
        QCOMPARE(issues.size(), 1);
        QCOMPARE(issues[0].plot, u"P999"_s);
        QVERIFY(issues[0].problem.contains(u"About 100"_s));
    }

    void aiAddresses()
    {
        QCOMPARE(aiAddress(u" http://localhost:11434/v1/ "_s, u"models"_s).toString(), u"http://localhost:11434/v1/models"_s);
        QCOMPARE(aiAddress(u"https://ai.example.com/v1/chat/completions"_s, u"models"_s).toString(), u"https://ai.example.com/v1/models"_s);
        QCOMPARE(aiAddress(u"localhost:1234/v1"_s, u"models"_s).scheme(), u"http"_s);
        QCOMPARE(aiAddress(u"ai.example.com/v1"_s, u"models"_s).scheme(), u"https"_s);
        QCOMPARE(aiAddress(u"http://192.168.1.5:11434/v1"_s, u"models"_s).port(), 11434);
        QVERIFY(isThisComputer(QUrl(u"http://[::1]:80/"_s)) && !isThisComputer(QUrl(u"http://192.168.1.5/"_s)));
        for (const QString &bad : {u"http://ai.example.com/v1"_s, u"http://localhost.example.com/v1"_s, u""_s, u"ftp://localhost/v1"_s})
            QVERIFY_THROWS_EXCEPTION(Error, aiAddress(bad, u"models"_s));
    }

    void aiAnswers()
    {
        FakeService server;
        AiClient client;
        QString error;
        int done = 0;
        QStringList names;
        connect(&client, &AiClient::finished, this, [&](const QString &e) { error = e; ++done; });
        connect(&client, &AiClient::models, this, [&](const QStringList &n) { names = n; });
        AiService service{u"test"_s, server.url(), u"wheat-1"_s, u"secret"_s};
        const auto ask = [&](const QByteArray &answer) {
            if (!answer.isEmpty())
                server.answers << answer;
            const int before = done;
            client.chat(service, u"rules"_s, u"höhe?"_s);
            return QTest::qWaitFor([&] { return done > before; }, 5000);
        };
        const QByteArray stream = "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"content\":\"<think>hm\"}}]}\n\n"
            ": keep-alive\n\ndata: {\"choices\":[{\"delta\":{\"content\":\"</think>\\n# Höhe größer\"}}]}\r\n\r\n"
            "data: {\"choices\":[{\"delta\":{\"content\":\" ok\"},\"finish_reason\":\"length\"}]}\n\n"
            "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":42}}\n\ndata: [DONE]\n\n";
        QVERIFY(ask(FakeService::http("200 OK", stream)));
        QCOMPARE(error, QString());
        QCOMPARE(client.text(), u"# Höhe größer ok"_s);
        QVERIFY(client.cutOff());
        QCOMPARE(client.tokensRead(), 42);
        const QByteArray sent = server.requests.last();
        QVERIFY(sent.startsWith("POST /v1/chat/completions "));
        QVERIFY(sent.contains("Bearer secret") && sent.contains("\"model\":\"wheat-1\"") && sent.contains("höhe?"));

        // All at once, from a service that does not know one of the options
        server.answers << FakeService::http("400 Bad Request", "{\"error\":{\"message\":\"unknown field stream_options\"}}");
        QVERIFY(ask(FakeService::http("200 OK", "{\"choices\":[{\"message\":{\"content\":\"Fine\"},\"finish_reason\":\"stop\"}]}")));
        QVERIFY(error.isEmpty() && client.text() == "Fine"_L1 && !client.cutOff());
        QVERIFY(!server.requests.last().contains("stream_options"));

        QVERIFY(ask(FakeService::http("401 Unauthorized", "{\"error\":{\"message\":\"bad key\"}}")));
        QVERIFY(error.contains(u"API key"_s) && error.contains(u"bad key"_s));
        QVERIFY(ask(FakeService::http("404 Not Found", "nothing")));
        QVERIFY(error.contains(u"/v1"_s));
        QVERIFY(ask(FakeService::http("200 OK", "data: {\"error\":{\"message\":\"overloaded\"}}\n\n")));
        QVERIFY(error.contains(u"overloaded"_s));
        QVERIFY(ask(FakeService::http("200 OK", "<html>hello</html>")));
        QVERIFY(!error.isEmpty());
        // The key does not follow to another address
        FakeService other;
        QVERIFY(ask("HTTP/1.1 302 Found\r\nLocation: " + other.url().toUtf8() + "\r\nContent-Length: 0\r\n\r\n"));
        QVERIFY(error.contains(u"another address"_s) && other.requests.isEmpty());

        server.answers << FakeService::http("200 OK", "{\"data\":[{\"id\":\"b\"},{\"id\":\"A\"}]}");
        const int before = done;
        client.listModels(service);
        QVERIFY(QTest::qWaitFor([&] { return done > before; }, 5000));
        QCOMPARE(names, (QStringList{u"A"_s, u"b"_s}));

        QTimer::singleShot(100, &client, &AiClient::stop); // no answer
        QVERIFY(ask({}));
        QCOMPARE(error, u"Stopped."_s);
        server.close();
        QVERIFY(ask({}));
        QVERIFY2(error.contains(u"running"_s), qPrintable(error));
        service.model.clear();
        QVERIFY_THROWS_EXCEPTION(Error, client.chat(service, {}, {}));
    }

    // Lines A-1 to A-6 in two years and two places. A-6 is the check, and Alpha has a synonym.
    void fillTrials(Database &db)
    {
        for (int t = 1; t <= 4; ++t) {
            QByteArray text = "plot_barcode,designation,is_check,rep,range_row,pass_col,GY_BUAC,HT_CM\n";
            for (int rep = 1; rep <= 2; ++rep) {
                for (int i = 1; i <= 6; ++i)
                    text += QStringLiteral("T%1-%2%3,A-%3,%4,%2,%2,%3,%5,%6\n").arg(t).arg(rep).arg(i).arg(i == 6 ? 1 : 0)
                                .arg(50 + 10 * t + 2 * i + (rep == 1 ? 1 : -1)).arg(80 + i).toUtf8();
            }
            TrialInfo info = trial();
            info.code = u"T%1"_s.arg(t);
            info.harvestYear = 2020 + (t + 1) / 2;
            info.locationCode = t % 2 ? u"BSH"_s : u"DAV"_s;
            info.locationName = t % 2 ? u"Bushland"_s : u"Davis"_s;
            db.importFieldBook(csv(text), info);
        }
        const qint64 id = db.germplasmId(u"A-3"_s);
        db.save(u"germplasm"_s, id, {{u"synonyms"_s, u"Old Red, X9"_s}, {u"accession_number"_s, u"PI 555"_s}, {u"pedigree_string"_s, u"P | Q"_s}});
    }

    void lookups()
    {
        Database db(newPath(u".sqlite"_s));
        const Database::KeepGoing go = [] { return true; };
        QVERIFY(lookupOverview(db).contains(u"no trials"_s));
        fillTrials(db);
        const QString overview = lookupOverview(db);
        QVERIFY(overview.contains(u"6 lines"_s) && overview.contains(u"2021 (2), 2022 (2)"_s) && overview.contains(u"GY_BUAC = Grain Yield (bu/ac)"_s));
        const auto run = [&](const QString &tool, const QByteArray &arguments) {
            return runLookup(db, tool, QJsonDocument::fromJson(arguments).object(), go);
        };
        const auto error = [&](const QString &tool, const QByteArray &arguments) {
            try {
                run(tool, arguments);
            } catch (const Error &e) {
                return e.message();
            }
            return QString();
        };
        QCOMPARE(lookupTools().size(), 7);
        for (const QJsonValue &t : lookupTools()) // all are known
            QVERIFY(!error(t["function"_L1]["name"_L1].toString(), "{}").startsWith(u"There is no tool"_s));

        LookupResult r = run(u"list_trials"_s, json("{'years':[2022],'locations':'davis'}"));
        QCOMPARE(r.tables[0].rows.size(), 1);
        QCOMPARE(r.tables[0].rows[0][0], u"T4"_s);
        QCOMPARE(run(u"list_trials"_s, json("{'years':['2021-2022']}")).tables[0].total, 4);
        QVERIFY(error(u"list_trials"_s, json("{'years':['soon']}")).contains(u"not a year"_s));

        // By synonym, and with a spelling mistake
        r = run(u"find_lines"_s, json("{'text':'old red'}"));
        QCOMPARE(r.tables[0].rows[0][0], u"A-3"_s);
        QCOMPARE(r.tables[0].rows[0][8], 4);
        QCOMPARE(r.tables[0].rows[0][9], u"2021, 2022"_s);
        QVERIFY(r.text.contains(u"P / Q"_s)); // the bar would end the cell
        r = run(u"find_lines"_s, json("{'text':'a 33'}"));
        QVERIFY(r.text.contains(u"similar"_s) && r.tables[0].rows[0][0] == u"A-3"_s);
        QVERIFY(error(u"find_lines"_s, json("{'text':'zzzzzzzz'}")).contains(u"No line"_s));

        r = run(u"line_details"_s, json("{'line':'PI 555'}"));
        QVERIFY(r.text.startsWith("# A-3"_L1) && r.text.contains(u"Synonyms: Old Red, X9"_s));
        QVERIFY(error(u"line_details"_s, json("{'line':'A-31'}")).contains(u"Similar names: A-1, A-3"_s));

        // A-5 is 60 to 90 +/- 1 plus 10, 3 above the mean of 7, and 2 below the check
        r = run(u"line_performance"_s, json("{'lines':['a-5'],'traits':['grain yield']}"));
        const LookupTable &each = r.tables[1], &summary = r.tables[0];
        QCOMPARE(each.rows.size(), 4);
        QCOMPARE(each.rows[0], (QVariantList{u"A-5"_s, u"Grain Yield (bu/ac)"_s, 2021, u"T1"_s, u"Bushland"_s, 70.0, 67.0, 3.0, 2, 6, 72.0, -2.0}));
        QCOMPARE(summary.rows.size(), 5); // all, two years, two places
        QCOMPARE(summary.rows[0][2], u"All"_s);
        QCOMPARE(summary.rows[0][4], 85.0);
        QCOMPARE(summary.rows[0][6], 3.0);
        QCOMPARE(summary.rows[0][8], u"4 of 4"_s);
        QCOMPARE(summary.rows[0][10], -2.0);
        QCOMPARE(summary.rows[2][4], 95.0); // 2022
        QCOMPARE(run(u"line_performance"_s, json("{'lines':['A-1','A-2'],'years':[2021]}")).tables[1].rows.size(), 8);
        QVERIFY(error(u"line_performance"_s, json("{'lines':['A-1'],'years':[1999]}")).contains(u"no trial"_s));
        QVERIFY(error(u"line_performance"_s, json("{'lines':['A-1'],'traits':['color']}")).contains(u"GY_BUAC"_s));

        r = run(u"trial_results"_s, json("{'locations':['Davis'],'order_by':'HT_CM','lines':'2'}"));
        QCOMPARE(r.tables[0].title, u"Line means"_s);
        QCOMPARE(r.tables[0].rows[0][1], u"A-6"_s);
        QCOMPARE(lineColumn(r.tables[0].columns), 1);
        QVERIFY(error(u"trial_results"_s, json("{'trials':['T9']}")).contains(u"No trial"_s));

        // Conditions as models write them
        r = run(u"extract_data"_s, json("{'rows':'plots','conditions':[{'field':'year','test':'>=','value':2022},{'field':'trait.GY_BUAC','test':'at_least','value':'90'}],'traits':['GY_BUAC']}"));
        QVERIFY(error(u"extract_data"_s, json("{'rows':'plots','conditions':[{'field':'color','test':'is','value':'x'}]}")).contains(u"trial.year"_s));
        QVERIFY(error(u"extract_data"_s, json("{'rows':'plots','conditions':[{'field':'trial.year','test':'like','value':'x'}]}")).contains(u"no test"_s));
        QVERIFY(r.hasSearch && !r.search.lines && r.search.conditions.size() == 2);
        QCOMPARE(r.tables[0].total, value(db.path(), u"SELECT COUNT(*) FROM observations o JOIN plots p USING (plot_id) JOIN trials t USING (trial_id) "
                                                     u"JOIN traits r USING (trait_id) WHERE harvest_year = 2022 AND trait_code = 'GY_BUAC' AND value_numeric >= 90"_s).toLongLong());
        QCOMPARE(r.tables[0].columns.last(), u"GY_BUAC (bu/ac)"_s);
        r = run(u"extract_data"_s, json("{'rows':'lines','conditions':[{'field':'line.designation','test':'is','value':['A-1','A-2','B-9']}]}"));
        QCOMPARE(r.tables[0].total, 2);
        QVERIFY(r.text.contains(u"Not in the database: B-9"_s));

        // Only reading, whatever the model asks for
        r = run(u"query"_s, json("{'sql':'SELECT designation, 1 AS n FROM germplasm ORDER BY 1;','title':'Names'}"));
        QCOMPARE(r.tables[0].columns, (QStringList{u"designation"_s, u"n"_s}));
        QCOMPARE(r.tables[0].total, 6);
        QCOMPARE(run(u"query"_s, json("{'sql':'SELECT designation FROM germplasm WHERE 0'}")).tables[0].columns.size(), 1);
        for (const char *bad : {"DELETE FROM plots", "PRAGMA query_only = OFF", "SELECT 1; DELETE FROM plots", "ATTACH 'x' AS y",
                                "WITH a AS (SELECT 1) DELETE FROM plots", "WITH a AS (SELECT 1) DELETE\nFROM plots", "WITH a AS (SELECT 1) UPDATE plots SET rep = 9",
                                "WITH a AS (SELECT 1) UPDATE OR IGNORE plots SET rep = 9", "", "SELECT nothing FROM nowhere"})
            QVERIFY2(!error(u"query"_s, QByteArray("{\"sql\":\"") + bad + "\"}").isEmpty(), bad);
        QCOMPARE(value(db.path(), u"SELECT COUNT(*) || '-' || MAX(rep) FROM plots"_s).toString(), u"48-2"_s);
#ifdef HAVE_SYSTEM_SQLITE
        QVERIFY_THROWS_EXCEPTION(Error, runLookup(db, u"query"_s, {{u"sql"_s, u"WITH RECURSIVE a(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM a) SELECT COUNT(*) FROM a"_s}},
                                                  [n = 0]() mutable { return ++n < 5; }));
#endif

        // Long results: the model gets a part, the file all
        Rows all;
        r = runLookup(db, u"query"_s, {{u"sql"_s, u"WITH RECURSIVE a(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM a WHERE n < 6000) SELECT n FROM a"_s}}, go,
                      [&](const QVariantList &row) { all << row; });
        QCOMPARE(all.size(), 6001);
        QCOMPARE(all[0][0], u"n"_s);
        QCOMPARE(r.tables[0].rows.size(), LookupTable::limit);
        QCOMPARE(r.tables[0].total, 6000);
        QVERIFY(r.text.size() < 2000 && r.text.contains(u"first 40 of 6000"_s));
    }

    void conversation()
    {
        const QString path = newPath(u".sqlite"_s);
        {
            Database db(path);
            fillTrials(db);
        }
        FakeService server;
        Assistant assistant(path);
        QString error;
        int done = 0;
        connect(&assistant, &Assistant::finished, this, [&](const QString &e) { error = e; ++done; });
        const AiService service{u"test"_s, server.url(), u"wheat-1"_s, {}};
        const auto ask = [&](const QString &question) {
            const int before = done;
            assistant.ask(service, question);
            return QTest::qWaitFor([&] { return done > before; }, 5000);
        };
        const auto stream = [](const QByteArray &events) { return FakeService::http("200 OK", events + "data: [DONE]\n\n"); };
        const auto request = [&](qsizetype i) {
            const QByteArray r = server.requests[i];
            return QJsonDocument::fromJson(r.mid(r.indexOf("\r\n\r\n") + 4)).object();
        };
        // Two calls in one answer, in pieces. The second does not work.
        server.answers << stream(
            json("data: {'choices':[{'delta':{'reasoning_content':'hm','tool_calls':[{'index':0,'id':'c1','type':'function','function':{'name':'find_lines','arguments':''}}]}}]}\n\n")
            + json("data: {'choices':[{'delta':{'tool_calls':[{'index':0,'function':{'arguments':'{~text~:'}}]}}]}\n\n")
            + json("data: {'choices':[{'delta':{'tool_calls':[{'index':0,'function':{'arguments':'~X9~}'}},{'index':1,'id':'c2','function':{'name':'query','arguments':'{~sql~:~DROP TABLE plots~}'}}]}}]}\n\n"))
            << stream(json("data: {'choices':[{'delta':{'content':'It is A-3, with 4 trials and 777.5 bu/ac.'}}]}\n\n"));
        QVERIFY(ask(u"What is X9?"_s));
        QCOMPARE(error, QString());
        QCOMPARE(assistant.steps().size(), 2);
        QCOMPARE(assistant.steps()[0].result.tables[0].rows[0][0], u"A-3"_s);
        QVERIFY(assistant.steps()[1].error.contains(u"SELECT"_s));
        QCOMPARE(assistant.warnings().size(), 1);
        QVERIFY(assistant.warnings()[0].contains(u"777.5"_s));
        QJsonArray messages = request(1)["messages"_L1].toArray();
        QCOMPARE(messages.size(), 5); // rules, question, calls, two results
        QVERIFY(messages[0]["content"_L1].toString().contains(u"Trials: 4"_s));
        QCOMPARE(messages[2]["tool_calls"_L1].toArray().size(), 2);
        QCOMPARE(messages[2]["reasoning_content"_L1].toString(), u"hm"_s);
        QCOMPARE(messages[3]["tool_call_id"_L1].toString(), u"c1"_s);
        QVERIFY(messages[4]["content"_L1].toString().startsWith("Error"_L1));
        QCOMPARE(request(0)["tools"_L1].toArray().size(), 7);

        // Calls without an index and with an object, all at once. The earlier question is still known.
        server.answers << FakeService::http("200 OK", json("{'choices':[{'message':{'content':null,'tool_calls':[{'function':{'name':'list_trials','arguments':{'years':[2021]}}},"
                                                      "{'function':{'name':'list_trials','arguments':'{'}}]}}]}"))
                       << stream(json("data: {'choices':[{'delta':{'content':'Two.'}}]}\n\n"));
        QVERIFY(ask(u"How many trials in 2021?"_s));
        QCOMPARE(error, QString());
        QCOMPARE(assistant.steps().size(), 4);
        QCOMPARE(assistant.steps()[2].result.tables[0].total, 2);
        QVERIFY(assistant.steps()[3].error.contains(u"JSON"_s));
        QCOMPARE(request(3)["messages"_L1].toArray().size(), 10);
        QVERIFY(assistant.warnings().isEmpty());

        // A failed question leaves no trace in the next one
        server.answers << FakeService::http("400 Bad Request", json("{'error':{'message':'wheat-1 does not support tools'}}"));
        QVERIFY(ask(u"Hello?"_s));
        QVERIFY(error.contains(u"function calling"_s));
        QTimer::singleShot(100, &assistant, &Assistant::stop); // no answer
        QVERIFY(ask(u"Are you there?"_s));
        QCOMPARE(error, u"Stopped."_s);
        // It never comes to an answer
        for (int i = 0; i <= Assistant::mostRounds; ++i)
            server.answers << stream(json("data: {'choices':[{'delta':{'tool_calls':[{'index':0,'id':'x','function':{'name':'list_trials','arguments':'{}'}}]}}]}\n\n"));
        const qsizetype first = server.requests.size();
        QVERIFY(ask(u"Again"_s));
        QVERIFY(error.contains(u"without coming to an answer"_s));
        QCOMPARE(request(first)["messages"_L1].toArray().size(), 12); // 11 of the first two questions
        QVERIFY(server.requests.last().contains("last look-up"));

        QString saved;
        connect(&assistant, &Assistant::saved, this, [&](const QString &, qint64 rows, const QString &e) { saved = e + QString::number(rows); });
        const QString file = newPath(u".csv"_s);
        assistant.saveRows({u"query"_s, {{u"sql"_s, u"SELECT plot_barcode, rep FROM plots"_s}}, {}, {}}, file);
        QVERIFY(QTest::qWaitFor([&] { return !saved.isEmpty(); }, 5000));
        QCOMPARE(saved, u"48"_s);
        QCOMPARE(readTable(file).columns, (QStringList{u"plot_barcode"_s, u"rep"_s}));
    }

#ifdef Q_OS_WIN // elsewhere it would touch the keychain of the user
    void keys()
    {
        const QString id = u"test-of-wheatdb"_s;
        storeKey(id, u"kéy"_s);
        QCOMPARE(storedKey(id), u"kéy"_s);
        storeKey(id, {});
        QCOMPARE(storedKey(id), QString());
        storeKey(id, {});
    }
#endif

    void pictures()
    {
        const QString home = newPath(u"pictures"_s);
        QVERIFY(QDir().mkpath(home + u"/new/sub"_s));
        const auto draw = [&](const QString &name, int shade, const char *format = "JPG", const QByteArray &date = {}) {
            QImage image(64, 48, QImage::Format_RGB32);
            image.fill(QColor(shade, 120, 40));
            const QString path = home + u"/new/"_s + name;
            if (!image.save(path, format))
                qFatal("cannot write the picture");
            if (!date.isEmpty()) { // as a comment, which is found like the text of a camera
                QFile file(path);
                if (!file.open(QIODevice::ReadWrite))
                    qFatal("cannot change the picture");
                QByteArray data = file.readAll();
                const qsizetype size = date.size() + 2;
                data.insert(2, QByteArray("\xff\xfe") + char(size >> 8) + char(size & 255) + date);
                file.seek(0);
                file.write(data);
            }
            return path;
        };
        const QString path = home + u"/a.sqlite"_s;
        Database db(path);
        db.importFieldBook(csv("plot_barcode,designation,rep,range_row,pass_col,GY_BUAC\n"
                               "P1,Line/A,1,1,1,50\nP12,B,1,1,2,60\nP1-2,B,2,2,1,55\n"), trial());
        const qint64 a = db.germplasmId(u"Line/A"_s), b = db.germplasmId(u"B"_s);
        const QHash<QString, Database::PlotPlace> places = db.plotPlaces();
        const qint64 p1 = places[u"P1"_s].id;

        // Dates, from the camera first
        const QString spike = draw(u"IMG_1.jpg"_s, 10, "JPG", "2026:06:02 10:00:00 2026:05:01 09:30:00");
        QCOMPARE(pictureDate(spike, u"IMG_20240101.jpg"_s), u"2026-05-01"_s);
        const QString plain = draw(u"P1_2026-05-20-10-11-12.jpg"_s, 20);
        QCOMPARE(pictureDate(plain, u"P1_2026-05-20-10-11-12.jpg"_s), u"2026-05-20"_s);
        QCOMPARE(pictureDate(plain, u"DSC20269999.jpg"_s), QString());
        QCOMPARE(pictureDate(plain, u"IMG_20250611_1.jpg"_s), u"2025-06-11"_s);

        // Adding to a line, a plot and a trial
        QFile text(home + u"/new/fake.jpg"_s);
        QVERIFY(text.open(QIODevice::WriteOnly) && text.write("not a picture") > 0);
        text.close();
        Database::AddedPictures added = db.addPictures({{PictureOf::Line, a, spike, {}, u" Spikes "_s}, {PictureOf::Line, a, spike},
                                                        {PictureOf::Plot, p1, plain}, {PictureOf::Trial, 1, draw(u"field.png"_s, 30, "PNG"), u"2026-04-01"_s},
                                                        {PictureOf::Line, a, text.fileName()}, {PictureOf::Line, a, home + u"/none.jpg"_s}});
        QCOMPARE(added.added, 3);
        QCOMPARE(added.duplicates, 1);
        QCOMPARE(added.problems.size(), 2);
        QVERIFY(QFile::exists(spike)); // a copy was made
        QCOMPARE(db.pictureFolder(), home + u"/a_pictures"_s);
        QList<Picture> list = db.pictures(PictureOf::Line, a); // the newest first
        QCOMPARE(list.size(), 2);
        QVERIFY(list[0].ofPlot && list[0].plot == u"P1"_s && list[0].trial == u"T1"_s && list[0].year == 2026);
        QCOMPARE(list[0].location, u"Bushland"_s);
        QCOMPARE(list[1].note, u"Spikes"_s);
        QCOMPARE(list[1].date, u"2026-05-01"_s);
        QVERIFY(list[1].file.startsWith(u"Line_A_"_s) && list[1].file.endsWith(u".jpg"_s));
        QCOMPARE(QImageReader(db.pictureFile(list[1].file)).size(), QSize(64, 48));
        QCOMPARE(db.pictures(PictureOf::Trial, 1).size(), 2);
        QCOMPARE(db.pictures(PictureOf::Plot, p1).size(), 1);
        QCOMPARE(db.linePictures(), (QHash<qint64, int>{{a, 2}}));
        QCOMPARE(db.plotPictures(1), (QHash<qint64, int>{{p1, 1}}));
        db.changePicture(list[1].id, u"2026-05-03"_s, {});
        QCOMPARE(db.pictures(PictureOf::Line, a)[1].date, u"2026-05-03"_s);
        QVERIFY(db.pictures(PictureOf::Line, a)[1].note.isEmpty());

        // Names of plots at the start of file names
        const PlotNames names(places);
        QCOMPARE(names.plotOf(u"P1.jpg"_s), u"P1"_s);
        QCOMPARE(names.plotOf(u"p12_3.JPG"_s), u"P12"_s);
        QCOMPARE(names.plotOf(u"P1-2 spike.jpg"_s), u"P1-2"_s);
        QCOMPARE(names.plotOf(u"P1-3.jpg"_s), u"P1"_s);
        QVERIFY(names.plotOf(u"P123.jpg"_s).isEmpty() && names.plotOf(u"IMG_P1.jpg"_s).isEmpty());
        const PlotNames same({{u"A/1"_s, {1, u"T"_s}}, {u"a:1"_s, {2, u"T"_s}}, {u"B/1"_s, {3, u"T"_s}}});
        QVERIFY(same.plotOf(u"A_1.jpg"_s).isEmpty()); // either of two
        QCOMPARE(same.plotOf(u"B_1.jpg"_s), u"B/1"_s);

        // Stopping leaves nothing behind
        const auto fileCount = [](const QString &folder) { return QDir(folder).entryList(QDir::Files).size(); };
        QCOMPARE(fileCount(db.pictureFolder()), 3);
        const QString more = draw(u"more.jpg"_s, 40), last = draw(u"last.jpg"_s, 50);
        QVERIFY_THROWS_EXCEPTION(Error, db.addPictures({{PictureOf::Line, b, more}, {PictureOf::Line, b, last}},
                                                       [](int done, int) { return done < 1; }));
        QCOMPARE(fileCount(db.pictureFolder()), 3);
        QVERIFY(db.pictures(PictureOf::Line, b).isEmpty());

        // A backup finds the pictures, also after they were removed
        const QString backup = db.backup();
        const QString file = list[1].file;
        db.removePictures({list[1].id});
        QCOMPARE(db.pictures(PictureOf::Line, a).size(), 1);
        QCOMPARE(fileCount(db.pictureFolder()), 2);
        QCOMPARE(fileCount(db.pictureFolder() + u"/Removed"_s), 1);
        {
            Database old(backup);
            QCOMPARE(old.pictures(PictureOf::Line, a).size(), 2);
            QVERIFY(!old.pictureFile(file).isEmpty());
            QCOMPARE(old.saveAs(home + u"/restored.sqlite"_s), 0);
            QCOMPARE(fileCount(home + u"/restored_pictures"_s), 3);
            QCOMPARE(old.pictureFile(file), home + u"/restored_pictures/"_s + file);
        }

        // Save As takes the pictures along, or changes nothing
        QVERIFY_THROWS_EXCEPTION(Error, db.saveAs(home + u"/b.sqlite"_s, [](int done, int) { return done < 1; }));
        QVERIFY(!QFile::exists(home + u"/b.sqlite"_s) && !QDir(home + u"/b_pictures"_s).exists());
        QCOMPARE(db.path(), path);
        QVERIFY(QFile::remove(db.pictureFile(db.pictures(PictureOf::Plot, p1)[0].file)));
        QCOMPARE(db.saveAs(home + u"/b.sqlite"_s), 1); // one is missing
        QCOMPARE(fileCount(home + u"/b_pictures"_s), 1);
        QCOMPARE(fileCount(home + u"/a_pictures"_s), 1); // the old ones stay

        // A line that is merged gives its pictures away, a deleted trial takes them along
        QCOMPARE(db.addPictures({{PictureOf::Line, b, more}}).added, 1);
        db.mergeLines(a, b);
        QCOMPARE(db.pictures(PictureOf::Line, a).size(), 2);
        db.remove(u"trials"_s, 1);
        QCOMPARE(db.pictures(PictureOf::Line, a).size(), 1);
        QCOMPARE(fileCount(home + u"/b_pictures"_s), 1);
        db.remove(u"germplasm"_s, a);
        QCOMPARE(fileCount(home + u"/b_pictures"_s), 0);
        QCOMPARE(fileCount(home + u"/b_pictures/Removed"_s), 2); // the third file was missing

#ifdef Q_OS_MACOS // pictures of iPhones become JPEG
        const qint64 c = db.save(u"germplasm"_s, 0, {{u"designation"_s, u"C"_s}});
        const QString tiff = home + u"/new/x.tiff"_s;
        QCOMPARE(QProcess::execute(u"/usr/bin/sips"_s, {u"-s"_s, u"format"_s, u"tiff"_s, more, u"--out"_s, tiff}), 0);
        QCOMPARE(db.addPictures({{PictureOf::Line, c, tiff}, {PictureOf::Line, c, tiff}}).duplicates, 1);
        QVERIFY(db.pictures(PictureOf::Line, c)[0].file.endsWith(u".jpg"_s));
#endif
    }

    void reportOfResults()
    {
        Database db(newPath(u".sqlite"_s));
        QByteArray text = "plot_barcode,designation,is_check,rep,range_row,pass_col,GY_BUAC,HT_CM\n";
        for (int rep = 1; rep <= 2; ++rep) {
            for (int i = 1; i <= 12; ++i)
                text += QStringLiteral("P%1%2,Line|%2,%3,%1,%1,%2,%4,%5\n").arg(rep).arg(i).arg(i == 12 ? 1 : 0)
                            .arg(60 + i * 2.125 + (i * rep) % 3 - (i == 12 ? 40 : 0)).arg(90 + i % 4 + rep).toUtf8();
        }
        db.importFieldBook(csv(text), trial());
        qint64 yield = 0;
        for (const Trait &t : db.traits()) {
            if (t.code == "GY_BUAC"_L1)
                yield = t.id;
        }
        ReportScope scope{{1}, false, yield, 3, true};
        const QString results = reportResults(db, scope);
        QVERIFY(results.contains(u"The best 3 of 12 lines by Grain Yield, and the checks"_s));
        QVERIFY(results.contains(u"| 1 | Line/11 |"_s) && results.contains(u"| 12 | Line/12 | check |"_s));
        QVERIFY(!results.contains(u"Line/5 "_s));
        QVERIFY(results.contains(u"### Compared with the checks"_s) && results.contains(u"### Analysis of variance"_s));
        QCOMPARE(results.count(u"### "_s), 7);
        const Analysis a = db.analyse({1});
        QVERIFY(results.contains(QString::number(a.fits[0].lsd, 'f', 2)));
        for (const QString &row : results.split(u'\n')) { // cells of all tables are complete
            if (row.startsWith(u"| "_s))
                QVERIFY(row.count(u'|') >= 7 || row.contains(u"Line"_s));
        }
        QVERIFY(reportRequest(u"Use 100%1 %2"_s, results).contains(u"Use 100%1 %2"_s));
        scope.trials.clear();
        QVERIFY_THROWS_EXCEPTION(Error, reportResults(db, scope));
    }

    void numbersNotInResults()
    {
        const QString results = u"| UC-105 | 9388.42 | -1.68 | 12.345 | 7502 | 2023-05-10 |"_s;
        const auto unknown = [&](const QString &text) { return unknownNumbers(text, results, u"Pick 40 lines"_s); };
        QCOMPARE(unknown(u"UC-105 yielded 9,388 or 9388.4 kg, 1.7 below, 12.35 and 12.3, 7,502. In 2023, 3 of 40 lines."_s), QStringList());
        QCOMPARE(unknown(u"It yielded 9,389 kg, and 12.4% or 87.5."_s), (QStringList{u"9,389"_s, u"12.4"_s, u"87.5"_s}));
        QCOMPARE(unknown(u"AB12XY0345 and UC-777, on 2023-06-30."_s), QStringList());
    }

    void fieldBookApp()
    {
        Database db(newPath(u".sqlite"_s));
        TrialInfo info = trial();
        info.code = u"A/B 1"_s;
        db.importFieldBook(csv("plot_barcode,designation,rep,range_row,pass_col,HT_CM\nP1,\"X, 1\",1,1,1,90\nP2,Y,1,1,2,95\n"), info);
        QList<Trait> chosen;
        for (const Trait &t : db.traits()) {
            if (QStringList{u"HD_DOY"_s, u"HT_CM"_s, u"YR_SEV"_s}.contains(t.code))
                chosen << t;
        }
        QTemporaryDir dir;
        const FieldBookFiles files = writeFieldBookFiles(db.trialGrid(1), info.code, chosen, dir.path());
        QVERIFY(files.field.endsWith(u"/A_B_1_field.csv"_s));
        QVERIFY(writeFieldBookFiles(db.trialGrid(1), info.code, chosen, dir.path()).traits.endsWith(u"_traits_2.trt"_s));
        const Table field = readTable(files.field);
        QCOMPARE(field.at(0, u"plot_barcode"_s).toString(), u"P1"_s);
        QCOMPARE(field.at(0, u"designation"_s).toString(), u"X, 1"_s);
        QFile traits(files.traits);
        QVERIFY(traits.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(traits.readAll());
        QVERIFY(text.startsWith(u"\"trait\",\"format\",\"defaultValue\",\"minimum\""_s));
        QVERIFY(text.contains(u"\"HD_DOY\",\"date\",\"\",\"\",\"\",\"Heading Date\""_s));
        QVERIFY(text.contains(u"\"YR_SEV\",\"percent\""_s) && text.contains(u"\"HT_CM\",\"numeric\""_s));

        // As written by the app: one row per value, with repeated heights, an unknown trait and an unknown plot
        const QSet<QString> barcodes{u"P1"_s, u"P2"_s};
        const Table database = readTable(csv(
            "\"plot_barcode\",\"trait\",\"value\",\"timestamp\",\"person\",\"location\",\"number\"\n"
            "\"P1\",\"HD_DOY\",\"2024-04-10\",\"2024-04-10 09:12:33-0700\",\"A B\",\"\",\"1\"\n"
            "\"P1\",\"HT_CM\",\"100\",\"2024-05-10 09:00:00-0700\",\"A B\",\"\",\"1\"\n"
            "\"P1\",\"HT_CM\",\"103\",\"2024-05-10 09:01:00-0700\",\"A B\",\"\",\"2\"\n"
            "\"P2\",\"HT_CM\",\"tall\",\"2024-05-10 09:02:00-0700\",\"A B\",\"\",\"1\"\n"
            "\"P2\",\"HD_DOY\",\"105\",\"2024-04-14 09:02:00-0700\",\"A B\",\"\",\"1\"\n"
            "\"P9\",\"HT_CM\",\"88\",\"2024-05-10 09:03:00-0700\",\"A B\",\"\",\"1\"\n"
            "\"P1\",\"smell\",\"3\",\"2024-05-10 09:03:00-0700\",\"A B\",\"\",\"1\"\n"));
        FieldBookResults r = readFieldBookResults(database, db.traits(), barcodes);
        QCOMPARE(r.unknownTraits, QStringList{u"smell"_s});
        QCOMPARE(r.repeated, 1);
        QCOMPARE(r.problems.size(), 1);
        QCOMPARE(r.table.rows.size(), 3);
        QCOMPARE(r.table.at(0, u"HD_DOY"_s).toDouble(), 101.0); // 2024 is a leap year
        QCOMPARE(r.table.at(0, u"HT_CM"_s).toDouble(), 101.5);
        QCOMPARE(readFieldBookResults(database, db.traits(), barcodes, RepeatedValues::Latest).table.at(0, u"HT_CM"_s).toDouble(), 103.0);
        const Database::PhenotypeResult done = db.importPhenotypes(r.table, u"app"_s, {});
        QVERIFY(done.plots == 2 && done.values == 3 && done.skipped == 1);
        const TrialGrid grid = db.trialGrid(1);
        for (const Trait &t : grid.traits) {
            if (t.code == "HT_CM"_L1)
                QCOMPARE(grid.values.value({grid.plots[0][0].toLongLong(), t.id}).value.toDouble(), 101.5);
        }
        // One row per plot
        r = readFieldBookResults(readTable(csv("plot_barcode,range,rep,HD_DOY,HT_CM\nP1,1,1,2023-04-10,99\nP2,1,1,,NA\n")), db.traits(), barcodes);
        QCOMPARE(r.traits, (QStringList{u"HD_DOY"_s, u"HT_CM"_s}));
        QVERIFY(r.unknownTraits.isEmpty() && r.table.rows.size() == 1);
        QCOMPARE(r.table.at(0, u"HD_DOY"_s).toDouble(), 100.0);
        QVERIFY_THROWS_EXCEPTION(Error, readFieldBookResults(readTable(csv("a,HT_CM\nZ,1\n")), db.traits(), barcodes));
    }

    void traitInOneOfTwoTrials()
    {
        Database db(newPath(u".sqlite"_s));
        const QByteArray header = "plot_barcode,designation,rep,range_row,pass_col,GY_BUAC";
        TrialInfo t = trial();
        db.importFieldBook(csv(header + ",HT_CM\nP1,A,1,1,1,50,80\nP2,B,1,1,2,60,90\nP3,A,2,2,1,51,82\nP4,B,2,2,2,63,91\n"), t);
        const Fit alone = db.analyse({1}).fits[1];
        t.code = u"T2"_s;
        db.importFieldBook(csv(header + "\nQ1,A,1,1,1,70\nQ2,B,1,1,2,80\n"), t);
        const Analysis both = db.analyse({1, 2});
        QCOMPARE(both.traits[1].code, u"HT_CM"_s);
        QCOMPARE(both.fits[1].errorDf, alone.errorDf);
        QCOMPARE(both.fits[1].lsd, alone.lsd);
    }

    void plotsStayInTheirTrial()
    {
        Database db(newPath(u".sqlite"_s));
        const QString file = csv("plot_barcode,designation,rep,range_row,pass_col,GY_BUAC\nP1,A,1,1,1,50\n");
        db.importFieldBook(file, trial());
        TrialInfo other = trial();
        other.code = u"T1_filled"_s;
        QVERIFY_THROWS_EXCEPTION(Error, db.importFieldBook(file, other));
        QCOMPARE(db.trials().size(), 1);
        QCOMPARE(db.importFieldBook(file, db.trialInfo(1)), 1);
        QCOMPARE(db.trialInfo(1).locationName, u"Bushland"_s);
    }

    void seedLedger()
    {
        Database db(newPath(u".sqlite"_s));
        const qint64 line = db.save(u"germplasm"_s, 0, {{u"designation"_s, u"L"_s}});
        const qint64 lot = db.addSeedLot({{u"lot_barcode"_s, db.nextLotBarcode()}, {u"germplasm_id"_s, line},
                                          {u"harvest_year"_s, 2026}, {u"storage_location"_s, u"Cold"_s}}, 100);
        db.adjustSeed(lot, -30.5, u"Planting"_s);
        QCOMPARE(rowsOf([&](const RowSink &sink) { db.inventory(sink, {}, true); })[0][5].toDouble(), 69.5);
        QVERIFY_THROWS_EXCEPTION(Error, db.adjustSeed(lot, -80, u"Too much"_s));
        db.adjustSeed(lot, -69.5, u"Planting"_s);
        QVERIFY(rowsOf([&](const RowSink &sink) { db.inventory(sink, {}, true); }).isEmpty());
        QCOMPARE(db.seedTransactions(lot).size(), 3);
    }

    void importWarnings()
    {
        Database db(newPath(u".sqlite"_s));
        const QString file = csv("plot_barcode,designation,rep,range_row,pass_col,GY_BUAC\nP1,L1,1,1,1,900\n");
        QStringList warnings;
        db.importFieldBook(file, trial(), &warnings);
        QCOMPARE(warnings.size(), 1);
        qint64 yield = db.trialGrid(1).traits[0].id;
        db.setOutlier(1, yield, true);
        db.importFieldBook(file, trial()); // the same value keeps its mark
        QVERIFY(db.trialGrid(1).values.value({1, yield}).outlier);
        warnings.clear();
        QCOMPARE(db.importKasp(csv("designation,marker_name,allele_call\nL1,M,T\nnobody,M,T\n"), &warnings), 1);
        QCOMPARE(warnings.size(), 1);
    }

    void columnFilters()
    {
        QVERIFY(matchesFilter(u"TAM 205"_s, u"tam"_s));
        QVERIFY(matchesFilter(u"TAM 205"_s, u"jagger | tam"_s));
        QVERIFY(!matchesFilter(u"TAM 205"_s, u"!=tam"_s));
        QVERIFY(matchesFilter(u"TAM 205"_s, u"=tam 205"_s));
        QVERIFY(!matchesFilter(u"TAM 205"_s, u"=tam"_s));
        QVERIFY(matchesFilter(u"102.4"_s, u">100"_s));
        QVERIFY(!matchesFilter(u"9.5"_s, u">=10"_s)); // as numbers, not as text
        QVERIFY(matchesFilter(u"85"_s, u"80..90"_s));
        QVERIFY(!matchesFilter(u""_s, u"80..90"_s));
        QVERIFY(!matchesFilter(u""_s, u"<5"_s));
        QVERIFY(matchesFilter(u""_s, u"="_s));
        QVERIFY(!matchesFilter(u""_s, u"!="_s));
        QVERIFY(matchesFilter(u"x"_s, u">"_s));
        QVERIFY(matchesFilter(u"x"_s, u" | "_s));
    }

    void pedigreeText()
    {
        const auto check = [](const QString &text, const QString &female, const QString &male, int fd = 1, int md = 1) {
            const auto p = splitPedigree(text);
            return p && p->female == female && p->male == male && p->femaleDose == fd && p->maleDose == md;
        };
        QVERIFY(check(u"A / B"_s, u"A"_s, u"B"_s));
        QVERIFY(check(u"TAM 205 / Kronos // TAM 204"_s, u"TAM 205 / Kronos"_s, u"TAM 204"_s));
        QVERIFY(check(u"A/B//C/3/D/E"_s, u"A/B//C"_s, u"D/E"_s));
        QVERIFY(check(u"A/B//C/D"_s, u"A/B"_s, u"C/D"_s));
        QVERIFY(check(u"TAM 205*2 / PI 418587"_s, u"TAM 205"_s, u"PI 418587"_s, 2));
        QVERIFY(check(u"PI 1/3*TAM 111"_s, u"PI 1"_s, u"TAM 111"_s, 1, 3));
        QVERIFY(check(u"A* / B"_s, u"A"_s, u"B"_s, 0));
        QVERIFY(check(u"A / B (DH)"_s, u"A"_s, u"B"_s));
        QVERIFY(check(u"C/(A//B)"_s, u"C"_s, u"(A//B)"_s));
        QVERIFY(!splitPedigree(u"TAM 111"_s));
        QVERIFY(!splitPedigree(u"N/A"_s));
        QVERIFY(!splitPedigree(u"A /"_s));
    }

    void pedigreeGraph()
    {
        using R = PedigreeGraph::LineRecord;
        const PedigreeGraph g({R{1, u"X"_s, u"a / B // C"_s}, R{2, u"A"_s, {}}, R{3, u"Y"_s, u"X*2 / C"_s},
                               R{4, u"Y-1"_s, u"X*2 / C"_s, 3, 0, u"Self/Selection"_s}, R{5, u"Alone"_s, {}},
                               R{6, u"Loop1"_s, u"Loop2 / A"_s}, R{7, u"Loop2"_s, u"Loop1 / A"_s},
                               R{8, u"Own"_s, u"Own"_s}});
        QCOMPARE(g.nodes().size(), 8 + 3); // plus B, C and the cross A / B
        const PedigreeNode x = g.nodes()[g.nodeOf(1)];
        QCOMPARE(g.nodes()[x.female].kind, PedigreeNode::Cross);
        QCOMPARE(g.nodes()[x.female].female, g.nodeOf(2)); // linked to the line, ignoring case
        QCOMPARE(g.nodes()[g.nodeOf(3)].femaleDose, 2);
        QCOMPARE(g.nodes()[g.nodeOf(4)].female, g.nodeOf(3));
        QCOMPARE(g.nodes()[g.nodeOf(4)].male, -1);
        QCOMPARE(g.nodes()[g.nodeOf(8)].female, -1);

        QCOMPARE(g.relatives({g.nodeOf(4)}, true, false).size(), 7);
        QCOMPARE(g.relatives({g.nodeOf(1)}, false, true).size(), 3);
        QSet<int> all;
        for (int i = 0; i < g.nodes().size(); ++i)
            all.insert(i);
        const auto layout = g.layout(all);
        const auto places = layout.places; // must also finish for the circular pedigree
        QCOMPARE(places.size(), all.size());
        for (int i : all) {
            for (int j : all)
                QVERIFY(i == j || places[i].x() != places[j].x() || std::abs(places[i].y() - places[j].y()) > 0.999);
        }
        QVERIFY(places[g.nodeOf(4)].x() > places[g.nodeOf(3)].x());
        QVERIFY(places[g.nodeOf(3)].x() > places[g.nodeOf(1)].x());
        // C is a parent of X and, one generation later, of Y: that link goes around the box of X.
        const int c = g.nodes()[g.nodeOf(3)].male;
        const auto bends = layout.bends.value({c, g.nodeOf(3)});
        QCOMPARE(bends.size(), 1);
        for (const QPointF &p : places)
            QVERIFY(p.x() != bends[0].x() || std::abs(p.y() - bends[0].y()) > 0.999);
    }

    void locationRecords()
    {
        Database db(newPath(u".sqlite"_s));
        const QByteArray header = "Name,Abbreviation,Country Code,Country Name,Program,Type,Latitude,Longitude,"
                                  "Altitude,NOAA Station ID\n";
        QCOMPARE(db.importLocations(csv(header + "Bushland,BSH,usa,United States,TAM,Farm,35.19,-102.06,1170,"
                                                 "GHCND:USC00411267\nLab,LAB,,,,Lab,,,,\n")), 2);
        Rows rows = db.locationList();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].mid(1), (QVariantList{u"Bushland"_s, u"BSH"_s, u"USA"_s, u"United States"_s, u"TAM"_s,
                                              u"Farm"_s, 35.19, -102.06, 1170.0, u"GHCND:USC00411267"_s}));
        // Again with one change and a blank, which keeps the old value.
        db.importLocations(csv("Name,Abbreviation,Program,Altitude\nBushland,BSH,,1180\n"));
        rows = db.locationList();
        QCOMPARE(rows[0][5].toString(), u"TAM"_s);
        QCOMPARE(rows[0][6].toString(), u"Farm"_s);
        QCOMPARE(rows[0][9].toDouble(), 1180.0);
        QVERIFY_THROWS_EXCEPTION(Error, db.importLocations(csv("Name,Abbreviation,Latitude\nOK,OK,1\nBad,BAD,95\n")));
        QCOMPARE(db.locationList().size(), 2);
    }

    void switchingDatabases()
    {
        const QString first = newPath(u".sqlite"_s), second = m_dir.filePath(u"new folder/program.sqlite"_s);
        Database db(first);
        db.save(u"germplasm"_s, 0, {{u"designation"_s, u"L1"_s}});

        db.saveAs(second); // now working in the copy
        QCOMPARE(db.path(), QFileInfo(second).absoluteFilePath());
        db.save(u"germplasm"_s, 0, {{u"designation"_s, u"L2"_s}});
        QCOMPARE(db.designations().size(), 2);
        QVERIFY(QFileInfo(db.backup()).fileName().startsWith("program_"_L1));

        // Everything that must be refused leaves the current database open and the files as they were.
        const QString notes = csv("this is not a database, only some text that is long enough to be read\n");
        const QString foreign = newPath(u".sqlite"_s);
        {
            QSqlDatabase other = QSqlDatabase::addDatabase(u"QSQLITE"_s, u"foreign"_s);
            other.setDatabaseName(foreign);
            QVERIFY(other.open());
            QSqlQuery query(other);
            QVERIFY(query.exec(u"CREATE TABLE something (x)"_s));
        }
        QSqlDatabase::removeDatabase(u"foreign"_s);
        QVERIFY_THROWS_EXCEPTION(Error, db.openExisting(notes));
        QVERIFY_THROWS_EXCEPTION(Error, db.openExisting(foreign));
        QVERIFY_THROWS_EXCEPTION(Error, db.openExisting(m_dir.filePath(u"missing.sqlite"_s)));
        QVERIFY_THROWS_EXCEPTION(Error, db.createNew(first));
        QVERIFY_THROWS_EXCEPTION(Error, db.saveAs(first));
        QCOMPARE(value(foreign, u"SELECT COUNT(*) FROM sqlite_master"_s).toInt(), 1);
        QCOMPARE(db.designations().size(), 2);

        db.openExisting(first);
        QCOMPARE(db.designations(), QStringList{u"L1"_s});
        db.createNew(newPath(u".sqlite"_s));
        QVERIFY(db.designations().isEmpty());
        QCOMPARE(db.traits().size(), 22);
    }

    // tests/data/t3_trials was written by LibreOffice: dates, formulas, long texts, three sheets.
    void excelFiles()
    {
        const QString old = QStringLiteral(TEST_DATA "/t3_trials.xls"), current = QStringLiteral(TEST_DATA "/t3_trials.xlsx");
        QCOMPARE(sheetNames(old), (QStringList{u"Trials"_s, u"Long text"_s, u"Titled"_s}));
        QCOMPARE(sheetNames(current), sheetNames(old));
        for (const auto &[sheet, header] : {std::pair(u"Trials"_s, 1), std::pair(u"Long text"_s, 1), std::pair(u"Titled"_s, 3)}) {
            QCOMPARE(likelyHeaderRow(old, sheet), header);
            const Table a = readTable(old, sheet, header), b = readTable(current, sheet, header);
            QCOMPARE(a.columns, b.columns);
            QCOMPARE(a.fileRows, b.fileRows);
            QCOMPARE(a.rows.size(), b.rows.size());
            for (qsizetype r = 0; r < a.rows.size(); ++r) {
                for (qsizetype c = 0; c < a.columns.size(); ++c) {
                    if (a.rows[r][c].typeId() == QMetaType::Double) // .xlsx keeps 15 digits here
                        QVERIFY(std::abs(a.rows[r][c].toDouble() - b.rows[r][c].toDouble()) < 1e-9);
                    else
                        QCOMPARE(a.rows[r][c], b.rows[r][c]);
                }
            }
        }
        const Table trials = readTable(old);
        QCOMPARE(trials.at(0, u"Grain Yield"_s).toDouble(), 81.75);
        QCOMPARE(trials.at(0, u"my score"_s).toString(), u"low"_s);
        QCOMPARE(trials.at(2, u"accession_name"_s).toString(), u"UC-G\u00fcero"_s);
        QCOMPARE(trials.at(0, u"planting_date"_s).toString().left(10), u"2023-11-15"_s);
        QCOMPARE(readTable(old, u"Titled"_s, 3).columns, (QStringList{u"Barcode"_s, u"Line"_s, u"Rep"_s, u"Rep (2)"_s}));

        // Cut-off or damaged files give an error, never a crash.
        QFile file(old);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray whole = file.readAll();
        const QString broken = newPath(u".xls"_s);
        for (int i = 0; i < 400; ++i) {
            QByteArray data = i % 2 ? whole.left(whole.size() * i / 400) : whole;
            for (int k = 0; k < 20 && i % 2 == 0; ++k)
                data[(i * 7919LL + k * 104729LL) % data.size()] = char(i * 31 + k * 17);
            QFile out(broken);
            QVERIFY(out.open(QIODevice::WriteOnly) && out.write(data) == data.size());
            out.close();
            try {
                readTable(broken);
            } catch (const Error &) {
            }
        }
    }

    void trialTemplates()
    {
        Database db(newPath(u".sqlite"_s));
        const Table file = readTable(QStringLiteral(TEST_DATA "/t3_trials.xls"));
        ImportTemplate t = suggestTemplate(file.columns, db.traits());
        QCOMPARE(t.columns[u"plot_barcode"_s], u"plot_name"_s);
        QCOMPARE(t.columns[u"designation"_s], u"accession_name"_s);
        QCOMPARE(t.columns[u"range_row"_s], u"row_number"_s);
        QCOMPARE(t.columns[u"pass_col"_s], u"col_number"_s);
        QCOMPARE(t.columns[u"trial_code"_s], u"trial_name"_s);
        QCOMPARE(t.others[u"Grain Yield"_s], u"GY_BUAC"_s);
        t = ImportTemplate::fromJson(t.toJson());
        QVERIFY(t.fits(file.columns));
        QVERIFY(!t.fits({u"plot_name"_s}));

        TrialInfo defaults;
        defaults.season = u"Winter"_s;
        QStringList warnings;
        const auto result = db.importPlots(applyTemplate(file, t), u"t3"_s, defaults, 0, &warnings);
        QCOMPARE(result.plots, 16);
        QCOMPARE(result.trials, (QStringList{u"YT24_Davis"_s, u"YT24_Tulelake"_s}));
        QCOMPARE(warnings.size(), 2); // two new locations
        const QString path = db.path();
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM plots WHERE is_check = 1"_s).toInt(), 4);
        QCOMPARE(value(path, u"SELECT planting_date FROM trials WHERE trial_code = 'YT24_Davis'"_s).toString(), u"2023-11-15"_s);
        QCOMPARE(value(path, u"SELECT harvest_year FROM trials"_s).toInt(), 2024);
        // Lines are numbered in order when there is no entry column, the same in every rep.
        QCOMPARE(value(path, u"SELECT GROUP_CONCAT(entry_number) FROM plots WHERE trial_id = 1"_s).toString(), u"1,2,3,4,1,2,3,4"_s);
        QCOMPARE(observed(db, u"YT24_Davis-101"_s, u"GY_BUAC"_s), 81.75);

        const TrialGrid grid = db.trialGrid(1);
        QVERIFY(grid.extraColumns.contains(u"seedlot_name"_s));
        QVERIFY(!grid.extraColumns.contains(u"field_size"_s)); // blank in the whole file
        QCOMPARE(grid.plots[0][10].toString(), u"101"_s);

        // Results later, from a file with other columns and without the lines.
        Table later = readTable(csv("Plot,Yield,Note\n101,90,lodged\n102,91,\n"));
        ImportTemplate second;
        second.columns.insert(u"plot_number"_s, u"Plot"_s);
        second.others.insert(u"Yield"_s, u"GY_BUAC"_s);
        QCOMPARE(db.importPlots(applyTemplate(later, second), u"later"_s, {}, 1).plots, 2);
        QCOMPARE(observed(db, u"YT24_Davis-101"_s, u"GY_BUAC"_s), 90.0);
        QCOMPARE(db.trialGrid(1).plots.size(), 8);
        QCOMPARE(value(path, u"SELECT range_row FROM plots WHERE plot_barcode = 'YT24_Davis-101'"_s).toInt(), 1);
        const QVariantMap extra = db.trialGrid(1).extras[1];
        QCOMPARE(extra[u"Note"_s].toString(), u"lodged"_s);
        QCOMPARE(extra[u"seedlot_name"_s].toString(), u"LOT-1"_s);

        // One name for trials in two places is a mistake. Nothing is imported then.
        later = readTable(csv("trial_name,location,year,plot_name,accession_name\nX,A,2025,x1,L1\nX,B,2025,x2,L2\n"));
        QVERIFY_THROWS_EXCEPTION(Error, db.importPlots(applyTemplate(later, suggestTemplate(later.columns, {})), u"x"_s, defaults));
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM trials"_s).toInt(), 2);
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM locations WHERE location_code IN ('A', 'B')"_s).toInt(), 0);
    }

    void accessionImport()
    {
        Database db(newPath(u".sqlite"_s));
        const QString path = db.path();
        db.save(u"germplasm"_s, 0, {{u"designation"_s, u"L1"_s}}); // only the name, as after a trial import
        db.save(u"germplasm"_s, 0, {{u"designation"_s, u"L2"_s}, {u"species"_s, u"Triticum durum"_s},
                                    {u"synonyms"_s, u"old2, x2"_s}, {u"notes"_s, u"mine"_s}});
        const auto read = [&](const QByteArray &text) {
            const Table file = readTable(csv(text));
            return applyTemplate(file, suggestTemplate(file.columns, {}, accessionFields()), accessionFields());
        };
        const QByteArray header = "accession_name,species_name,population_name,organization_name(s),synonym(s),variety(s),"
                                  "country_of_origin(s),notes(s),accession_number(s),purdy_pedigree,filial_generation,donor(s)\n";
        const Table table = read(header + "L1,Triticum sp.,Pop,UC Davis,22.46,V1,USA,note,PI 1,A/B,F5,Joe\n"
                                          "L2,Triticum aestivum,,UC Davis,\"X2, new2\",,,theirs,,,,Ann\n"
                                          "L3,,,,old2,,,,,,,\n");
        QCOMPARE(table.columns.first(2), (QStringList{u"designation"_s, u"species"_s}));
        QVERIFY(table.columns.contains(u"extra:donor(s)"_s));

        const auto before = db.compareAccessions(table);
        QCOMPARE(before.added, 1);
        QCOMPARE(before.existing, 2);
        QCOMPARE(before.differences.size(), 3); // species, synonyms and notes of L2
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM germplasm"_s).toInt(), 2); // nothing written

        const auto of = [&](const QString &column, const QString &line) {
            return value(path, u"SELECT %1 FROM germplasm WHERE designation = '%2'"_s.arg(column, line)).toString();
        };
        QStringList warnings;
        const auto merged = db.importAccessions(table, u"a.xls"_s, false, &warnings);
        QCOMPARE(merged.added, 1);
        QCOMPARE(merged.updated, 2);
        QCOMPARE(warnings.size(), 1); // L3 has a synonym of L2
        QCOMPARE(of(u"species"_s, u"L1"_s), u"Triticum sp."_s); // the default is not information
        QCOMPARE(of(u"population || organization || variety_name || country_of_origin || accession_number"_s, u"L1"_s),
                 u"PopUC DavisV1USAPI 1"_s);
        QCOMPARE(of(u"pedigree_string || filial_generation"_s, u"L1"_s), u"A/BF5"_s);
        QCOMPARE(of(u"extra_data"_s, u"L1"_s), u"{\"donor(s)\":\"Joe\"}"_s);
        QCOMPARE(of(u"species"_s, u"L2"_s), u"Triticum durum"_s);
        QCOMPARE(of(u"synonyms"_s, u"L2"_s), u"old2, x2, new2"_s);
        QCOMPARE(of(u"notes"_s, u"L2"_s), u"mine"_s);
        QCOMPARE(of(u"organization"_s, u"L2"_s), u"UC Davis"_s);
        QCOMPARE(of(u"species"_s, u"L3"_s), u"Triticum aestivum"_s);
        QCOMPARE(db.importAccessions(table, u"a.xls"_s, false).updated, 0); // again: nothing left to do
        QCOMPARE(db.germplasm(u"new2"_s).size(), 1); // synonyms can be searched

        db.importAccessions(table, u"a.xls"_s, true);
        QCOMPARE(of(u"species"_s, u"L2"_s), u"Triticum aestivum"_s);
        QCOMPARE(of(u"synonyms"_s, u"L2"_s), u"X2, new2"_s);
        QCOMPARE(of(u"notes"_s, u"L2"_s), u"theirs"_s);
        QCOMPARE(of(u"pedigree_string"_s, u"L1"_s), u"A/B"_s);
        QVERIFY(rowsOf([&](const RowSink &sink) { db.history(sink, u"mine → theirs"_s); }).size() == 1);

        // A mistake anywhere in the file imports nothing.
        QVERIFY_THROWS_EXCEPTION(Error, db.importAccessions(read("accession_name,notes\nL9,a\nL9,b\n"), u"x"_s, true));
        QCOMPARE(db.germplasmId(u"L9"_s), 0);
    }

    void traitColumns()
    {
        Database db(newPath(u".sqlite"_s));
        const QList<Trait> traits = db.traits();
        const TraitColumn yield = readTraitColumn(u"Grain yield - kg/ha|CO_321:0001218"_s);
        QCOMPARE(yield.name, u"Grain yield"_s);
        QCOMPARE(yield.unit, u"kg/ha"_s);
        QCOMPARE(yield.ontologyId, u"CO_321:0001218"_s);
        QCOMPARE(readTraitColumn(u"Plot - A"_s).name, u"Plot - A"_s);
        QCOMPARE(matchingTrait(u"Grain yield - kg/ha|CO_321:0001218"_s, traits), QString()); // not bu/ac
        QCOMPARE(matchingTrait(u"Grain yield|CO_321:0001218"_s, traits), QString());         // unit unknown
        QCOMPARE(matchingTrait(u"Grain Yield"_s, traits), u"GY_BUAC"_s);
        QCOMPARE(matchingTrait(u"Test weight - LB/BU|CO_321:0000009"_s, traits), u"TW_LBBU"_s);
        QCOMPARE(matchingTrait(u"Plant height|CO_321:0001301"_s, traits), u"HT_CM"_s);
        QCOMPARE(matchingTrait(u"Grain protein content - %|CO_321:0001205"_s, traits), u"PROT_PCT"_s);
        QCOMPARE(matchingTrait(u"Heading time - Julian date (JD)|CO_321:0001233"_s, traits), u"HD_DOY"_s);
        const QVariantMap trait = proposedTrait(u"Grain yield - kg/ha|CO_321:0001218"_s, false, {u"GRAIN_YIELD_KGHA"_s});
        QCOMPARE(trait[u"trait_code"_s].toString(), u"GRAIN_YIELD_KGHA_2"_s);
        QCOMPARE(trait[u"category"_s].toString(), u"Yield Component"_s);
        QCOMPARE(trait[u"unit"_s].toString(), u"kg/ha"_s);
    }

    void phenotypeImport()
    {
        Database db(newPath(u".sqlite"_s));
        const QString path = db.path();
        const auto read = [&](const QByteArray &text) {
            const Table file = readTable(csv(text));
            return applyTemplate(file, suggestTemplate(file.columns, db.traits()));
        };
        TrialInfo defaults;
        db.importPlots(read("trial_name,location,year,plot_name,accession_name,row_number,col_number\n"
                            "T1,A,2023,p1,L1,1,1\nT1,A,2023,p2,L2,1,2\nT2,A,2023,p3,L1,1,1\n"), u"t"_s, defaults);

        const QString yield = u"Grain yield - kg/ha|CO_321:0001218"_s;
        const QByteArray header = "plot_name,Plant height|CO_321:0001301," + yield.toUtf8() + "\n";
        const QVariantMap trait = proposedTrait(yield, false, {});
        Table table = readTable(csv(header + "p1,85,6920.5\np2,.,7000\np3,400,\np9,90,1\n"));
        ImportTemplate t = suggestTemplate(table.columns, db.traits());
        t.others.insert(yield, trait[u"trait_code"_s].toString());
        QStringList warnings;
        auto result = db.importPhenotypes(applyTemplate(table, t), u"p.xls"_s, {trait}, &warnings);
        QCOMPARE(result.plots, 3);
        QCOMPARE(result.values, 4);
        QCOMPARE(result.skipped, 1);
        QCOMPARE(result.trials, (QStringList{u"T1"_s, u"T2"_s}));
        QCOMPARE(warnings.size(), 2); // unknown plot, height of 400 cm
        QCOMPARE(observed(db, u"p1"_s, u"GRAIN_YIELD_KGHA"_s), 6920.5);
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM observations o JOIN plots p USING (plot_id) "
                             u"WHERE p.plot_barcode = 'p2'"_s).toInt(), 1); // "." is no value
        QCOMPARE(matchingTrait(yield, db.traits()), u"GRAIN_YIELD_KGHA"_s); // found by itself from now on
        QCOMPARE(value(path, u"SELECT range_row FROM plots WHERE plot_barcode = 'p1'"_s).toInt(), 1);

        // Again with a correction: replaced, not doubled. Blank cells keep what is there.
        result = db.importPhenotypes(read(header + "p1,86,\n"), u"p.xls"_s, {});
        QCOMPARE(result.values, 1);
        QCOMPARE(observed(db, u"p1"_s, u"HT_CM"_s), 86.0);
        QCOMPARE(observed(db, u"p1"_s, u"GRAIN_YIELD_KGHA"_s), 6920.5);
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM observations"_s).toInt(), 4);

        // Nothing is stored, not even the new trait, when the file is wrong.
        const qsizetype count = db.traits().size();
        const QVariantMap other = proposedTrait(u"Rust - %|CO_321:1"_s, false, {});
        table = readTable(csv("plot_barcode,RUST\np1,5\np2,tall\n"));
        QVERIFY_THROWS_EXCEPTION(Error, db.importPhenotypes(table, u"p"_s, {other}));
        table = readTable(csv("plot_barcode,RUST\nq1,5\n"));
        QVERIFY_THROWS_EXCEPTION(Error, db.importPhenotypes(table, u"p"_s, {other}));
        QCOMPARE(db.traits().size(), count);
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM observations"_s).toInt(), 4);
    }

    void seriesColumns()
    {
        const QString cover = u"Canopy Cover - UAS - %|day 100|COMP:0000041"_s;
        const TraitColumn day = readTraitColumn(cover);
        QCOMPARE(day.name, u"Canopy Cover - UAS, day 100"_s);
        QCOMPARE(day.unit, u"%"_s);
        QCOMPARE(day.ontologyId, u"COMP:0000041"_s);
        QCOMPARE(day.series, u"Canopy Cover - UAS - %"_s);
        QCOMPARE(readTraitColumn(u"Canopy ExGI - UAS - standard deviation|day 9|COMP:1"_s).name, u"Canopy ExGI - UAS, standard deviation, day 9"_s);
        const TraitColumn yield = readTraitColumn(u"YLD kg/ha = Grain yield - kg/ha|CO_321:0001218"_s);
        QCOMPARE(yield.name, u"Grain yield"_s);
        QCOMPARE(yield.unit, u"kg/ha"_s);
        QVERIFY(yield.series.isEmpty());
        const QVariantMap trait = proposedTrait(u"Canopy ExGI - UAS - standard deviation|day 100|COMP:1"_s, false, {});
        QCOMPARE(trait[u"trait_code"_s].toString(), u"CANOPY_EXGI_UAS_SD_DAY_100"_s);
        QCOMPARE(trait[u"category"_s].toString(), u"Imaging"_s);

        const QStringList columns{u"a"_s, cover, u"b"_s, u"Canopy Cover - UAS - %|day 101|COMP:0000042"_s, u"X - m|COMP:9"_s};
        const QList<ColumnLine> lines = columnLines(columns, true);
        QCOMPARE(lines.size(), 4);
        QCOMPARE(lines[1].columns, (QStringList{columns[1], columns[3]}));
        QCOMPARE(lines[1].label, u"Canopy Cover - UAS - % (2 columns)"_s);
        QCOMPARE(lines[0].label, columns[4]); // traits first
        QCOMPARE(lines[2].label, u"a"_s);
        QCOMPARE(lines[3].label, u"b"_s);
        QCOMPARE(columnLines(columns, false).size(), 5);
    }

    void keptColumns()
    {
        Database db(newPath(u".sqlite"_s));
        const QString path = db.path();
        const QString yield = u"Grain yield - kg/ha|CO_321:0001218"_s, rust = u"LR"_s;
        const Table file = readTable(csv("trial_name,location,year,plot_name,accession_name,row_number,col_number,"
                                         + yield.toUtf8() + ",LR,Farm\n"
                                         "T1,A,2023,p1,L1,1,1,6920.5,2,north\nT1,A,2023,p2,L2,1,2,7000,1HS,north\n"
                                         "T1,A,2023,p3,L3,1,3,#N/A!,0,\nT1,A,2023,p4,L4,1,4,5000,.,\n"));
        ImportTemplate t = suggestTemplate(file.columns, db.traits());
        db.importPlots(applyTemplate(file, t), u"t"_s, {});
        const auto extra = [&](const QString &plot) {
            return value(path, u"SELECT extra_data FROM plots WHERE plot_barcode = '%1'"_s.arg(plot)).toString();
        };
        const QList<Database::KeptColumn> kept = db.keptColumns();
        QCOMPARE(kept.size(), 3);
        for (const auto &k : kept) {
            QCOMPARE(k.values, k.name == u"Farm"_s ? 2 : 3);
            QCOMPARE(k.numbers, k.name == u"Farm"_s ? 0 : k.name == rust ? 2 : 3);
        }

        // Wrong uses change nothing.
        const QVariantMap newYield = proposedTrait(yield, false, {}), newRust = proposedTrait(rust, false, {});
        const QString yieldCode = newYield[u"trait_code"_s].toString(), rustCode = newRust[u"trait_code"_s].toString();
        const qsizetype traits = db.traits().size();
        QVERIFY_THROWS_EXCEPTION(Error, db.keptToTraits({{yield, yieldCode}, {rust, yieldCode}}, {newYield}));
        QVERIFY_THROWS_EXCEPTION(Error, db.keptToTraits({{yield, u"NONE"_s}}, {newYield}));
        QCOMPARE(db.traits().size(), traits);

        value(path, u"INSERT INTO observations (plot_id, trait_id, value_numeric, observer) SELECT plot_id, trait_id, 1, 'me' "
               u"FROM plots, traits WHERE plot_barcode = 'p4' AND trait_code = 'GY_BUAC' RETURNING 1"_s);
        QStringList warnings;
        auto done = db.keptToTraits({{yield, yieldCode}, {rust, rustCode}}, {newYield, newRust}, &warnings);
        QCOMPARE(done.values, 5);
        QCOMPARE(done.plots, 4);
        QCOMPARE(done.stayed, 1);
        QCOMPARE(warnings.size(), 1);
        QCOMPARE(observed(db, u"p1"_s, yieldCode), 6920.5);
        QCOMPARE(observed(db, u"p3"_s, rustCode), 0.0);
        QCOMPARE(extra(u"p1"_s), u"{\"Farm\":\"north\"}"_s);
        QVERIFY(extra(u"p2"_s).contains(u"1HS"_s)); // not lost
        QVERIFY(extra(u"p4"_s).isEmpty());
        QCOMPARE(db.measuredTraits({1}).size(), 3);

        // A value that differs from the one of the trait stays, the same one is not stored twice.
        value(path, u"UPDATE plots SET extra_data = '{\"y\":\"7000\"}' WHERE plot_barcode IN ('p1', 'p2') RETURNING 1"_s);
        done = db.keptToTraits({{u"y"_s, yieldCode}}, {});
        QCOMPARE(done.values, 0);
        QCOMPARE(done.stayed, 1);
        QCOMPARE(observed(db, u"p1"_s, yieldCode), 6920.5);
        QVERIFY(extra(u"p1"_s).contains(u"7000"_s));
        QVERIFY(extra(u"p2"_s).isEmpty());

        // New traits together with a trial: only those with values.
        Database other(newPath(u".sqlite"_s));
        t.others.insert(yield, yieldCode);
        const auto result = other.importPlots(applyTemplate(file, t), u"t"_s, {}, 0, nullptr, {newYield, newRust});
        QCOMPARE(result.plots, 4);
        QCOMPARE(other.traits().size(), traits + 1);
        QCOMPARE(observed(other, u"p2"_s, yieldCode), 7000.0);
    }

    void trialDates()
    {
        Database db(newPath(u".sqlite"_s));
        const QByteArray header = "trial_name,location,year,plot_name,accession_name,row_number,col_number,planting_date,harvest_date\n";
        const auto import = [&](const QByteArray &rows, QStringList *warnings = nullptr) {
            const Table file = readTable(csv(header + rows));
            db.importPlots(applyTemplate(file, suggestTemplate(file.columns, db.traits())), u"t"_s, {}, 0, warnings);
        };
        const auto dates = [&](const QString &trial) {
            return value(db.path(), u"SELECT COALESCE(planting_date, '') || ' ' || COALESCE(harvest_date, '') FROM trials "
                                    u"WHERE trial_code = '%1'"_s.arg(trial)).toString();
        };
        QStringList warnings;
        import("T1,A,2022,p1,L1,1,1,2021-October-05,2022-May-17\nT2,A,2022,p2,L1,1,1,2021-Oct-5,soon\n", &warnings);
        QCOMPARE(dates(u"T1"_s), u"2021-10-05 2022-05-17"_s);
        QCOMPARE(dates(u"T2"_s), u"2021-10-05 "_s);
        QCOMPARE(warnings.filter(u"not a date"_s).size(), 1);
        // Again: blank dates are filled in, the others stay.
        import("T2,A,2022,p2,L1,1,1,2021-November-01,2022-June-02\nT1,A,2022,p1,L1,1,1,,\n");
        QCOMPARE(dates(u"T1"_s), u"2021-10-05 2022-05-17"_s);
        QCOMPARE(dates(u"T2"_s), u"2021-10-05 2022-06-02"_s);
    }

    void listOfMistakes()
    {
        Database db(newPath(u".sqlite"_s));
        const auto read = [&](const QByteArray &text) {
            const Table file = readTable(csv(text));
            return applyTemplate(file, suggestTemplate(file.columns, db.traits()));
        };
        const QByteArray header = "trial_name,location,year,plot_name,accession_name,Replicate,planting_date,Plant Height\n";
        db.importPlots(read(header + "T0,A,2023,old,L1,1,,90\n"), u"t"_s, {});
        const Table bad = read(header + "T1,A,2023,p1,L1,1,soon,tall\n"  // 2: no date, no number
                                        "T1,B,2023,p2,,x,,400\n"         // 3: other location, no line, no rep, out of range
                                        "T1,A,2023,,L1,1,,.\n"           // 4: no plot
                                        "T1,A,2023,old,L1,1,,95\n"       // 5: in another trial
                                        ",A,2023,p5,L1,1,,96\n"          // 6: no trial
                                        "T1,A,2023,p1,L1,1,,85\n"        // 7: the plot of row 2
                                        "T2,,1023,p7,L1,1,,high\n");     // 8: no location, wrong year, no number
        const QList<ImportProblem> all = db.checkPlots(bad, {});
        QStringList errors, notes;
        for (const ImportProblem &p : all)
            (p.mustFix ? errors : notes) << p.text().section(u' ', 0, 2);
        QCOMPARE(errors.size(), 10);
        QCOMPARE(notes.size(), 3);
        QStringList rows;
        for (const ImportProblem &p : all) {
            if (p.mustFix)
                rows << QString::number(p.row);
        }
        QCOMPARE(rows.join(u' '), u"2 3 3 3 4 5 6 8 8 8"_s);
        QCOMPARE(all[1].column, u"Plant Height"_s); // as in the file
        QCOMPARE(all[1].plot, u"p1"_s);
        try {
            db.importPlots(bad, u"t"_s, {});
            QFAIL("imported a file with mistakes");
        } catch (const ImportError &e) {
            QCOMPARE(e.problems().size(), 13);
            QVERIFY(e.message().startsWith(u"10 mistakes"_s));
        }
        QCOMPARE(value(db.path(), u"SELECT COUNT(*) FROM plots"_s).toInt(), 1);
        QVERIFY(db.checkPlots(read(header + "T1,A,2023,p1,L1,1,2022-10-05,85\n"), {}).isEmpty());

        // Trait values, also of a trait that is not stored yet
        const QVariantMap trait = proposedTrait(u"Rust"_s, false, {});
        const Table values = readTable(csv("plot_barcode,RUST,HT_CM\nold,1HS,9\nnone,2,90\nold,3,x\n"));
        const QList<ImportProblem> found = db.checkPhenotypes(values, {trait});
        QCOMPARE(found.size(), 5);
        QCOMPARE(std::count_if(found.cbegin(), found.cend(), [](const ImportProblem &p) { return p.mustFix; }), 2);
        QVERIFY_THROWS_EXCEPTION(ImportError, db.importPhenotypes(values, u"p"_s, {trait}));
    }

    void undoImport()
    {
        Database db(newPath(u".sqlite"_s));
        const QString path = db.path();
        const auto read = [&](const QByteArray &text) {
            const Table file = readTable(csv(text));
            return applyTemplate(file, suggestTemplate(file.columns, db.traits()));
        };
        const auto content = [&] { // of all tables, exact to the last digit
            QStringList all;
            const QStringList tables = value(path, u"SELECT group_concat(name) FROM (SELECT name FROM sqlite_master WHERE type = 'table' "
                                                   u"AND name NOT LIKE 'sqlite%' AND name NOT IN ('change_log', 'import_undo') ORDER BY name)"_s).toString().split(u',');
            for (const QString &table : tables) {
                const QString columns = value(path, u"SELECT group_concat('quote(\"' || name || '\")', '||') FROM pragma_table_info('%1')"_s.arg(table)).toString();
                all << table + value(path, u"SELECT group_concat(r, ';') FROM (SELECT %1 AS r FROM %2 ORDER BY rowid)"_s.arg(columns, table)).toString();
            }
            return all;
        };
        QVERIFY(db.lastImport().what.isEmpty());
        QVERIFY_THROWS_EXCEPTION(Error, db.undoLastImport());
        const QStringList empty = content();
        const QByteArray header = "trial_name,location,year,plot_name,accession_name,row_number,col_number,Plant Height,Farm\n";
        db.importPlots(read(header + "T1,A,2023,p1,L1,1,1,85.123456789012345,x\nT1,A,2023,p2,L2,1,2,0.1,\n"), u"one"_s, {});
        const QStringList first = content();
        QVERIFY(first != empty);
        QVERIFY(db.lastImport().what.contains(u"one"_s));
        QVERIFY(db.lastImport().later.isEmpty());

        // An import that replaces values, adds a trait, a line and a trial
        const QVariantMap trait = proposedTrait(u"Rust"_s, false, {});
        Table more = read(header + "T1,A,2023,p1,L1,3,4,70,y\nT2,B,2024,p3,L3,1,1,80,\n");
        more.columns << u"RUST"_s;
        for (auto &row : more.rows)
            row << QVariant(2.5);
        db.importPlots(more, u"two"_s, {}, 0, nullptr, {trait});
        QVERIFY(content() != first);
        QVERIFY_THROWS_EXCEPTION(Error, db.importPlots(read(header + "T1,A,2023,p1,L1,x,4,70,y\n"), u"bad"_s, {}));
        QVERIFY(db.lastImport().what.contains(u"two"_s)); // a failed one does not count
        db.undoLastImport();
        QCOMPARE(content(), first);
        QVERIFY(db.lastImport().what.isEmpty()); // only one step
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM temp.sqlite_master WHERE type = 'trigger'"_s).toInt(), 0);

        // Kept columns and trait values
        db.keptToTraits({{u"Farm"_s, u"RUST"_s}}, {proposedTrait(u"Rust"_s, true, {})});
        db.undoLastImport();
        QCOMPARE(content(), first);
        db.importPhenotypes(readTable(csv("plot_barcode,HT_CM\np1,99\np2,98\n")), u"p"_s, {});
        db.undoLastImport();
        QCOMPARE(content(), first);
        db.importAccessions(readTable(csv("designation,species\nL1,Triticum durum\nL9,\n")), u"a"_s, true);
        db.undoLastImport();
        QCOMPARE(content(), first);

        // Later changes stay. Data that depend on the import prevent it.
        db.importPlots(read(header + "T3,A,2023,q1,L7,1,1,85,x\n"), u"three"_s, {});
        const qint64 plot = value(path, u"SELECT plot_id FROM plots WHERE plot_barcode = 'p2'"_s).toLongLong();
        const qint64 height = value(path, u"SELECT trait_id FROM traits WHERE trait_code = 'HT_CM'"_s).toLongLong();
        db.setObservation(plot, height, u"77"_s);
        QCOMPARE(db.lastImport().later.size(), 1);
        const qint64 added = value(path, u"SELECT plot_id FROM plots WHERE plot_barcode = 'q1'"_s).toLongLong();
        db.setObservation(added, height + 1, u"3"_s);
        const QStringList before = content();
        QVERIFY_THROWS_EXCEPTION(Error, db.undoLastImport());
        QCOMPARE(content(), before);
        value(path, u"DELETE FROM observations WHERE plot_id = %1 AND trait_id = %2 RETURNING 1"_s.arg(added).arg(height + 1));
        db.undoLastImport();
        QCOMPARE(observed(db, u"p2"_s, u"HT_CM"_s), 77.0);
        QCOMPARE(value(path, u"SELECT COUNT(*) FROM trials"_s).toInt(), 1);
    }

    void genericTables()
    {
        const QString path = newPath(u".sqlite"_s);
        Database db(newPath(u".sqlite"_s));
        QCOMPARE(db.kind(), Database::Kind::Breeding);
        db.createNew(path, Database::Kind::Generic);
        QCOMPARE(db.kind(), Database::Kind::Generic);
        QVERIFY(db.userTables().isEmpty());
        QVERIFY_THROWS_EXCEPTION(Error, db.applySchema());

        // Names that mean something in SQL or to Qt
        UserTable t{u"My \"odd\" 100%1 table"_s, {{u"id?"_s, UserColumn::Text, false, true}, {u"a:b"_s, UserColumn::Number},
                                              {u"say \"x\" 'y' %2"_s, UserColumn::Whole}, {u"select"_s, UserColumn::Date, true}}};
        db.createUserTable(t);
        QVERIFY_THROWS_EXCEPTION(Error, db.createUserTable(t));
        QCOMPARE(db.userTables(), QStringList{t.name});
        UserTable stored = db.userTable(t.name.toUpper());
        QCOMPARE(stored.name, t.name);
        QVERIFY(stored.changeable);
        QCOMPARE(stored.createSql(), t.createSql());
        QCOMPARE(stored.keyColumns(), QStringList{u"id?"_s});
        const qint64 id = db.saveUserRow(t, 0, {u"007"_s, 1.5, 3, u"2024-02-29"_s});
        QCOMPARE(db.userRow(t, id), (QVariantList{u"007"_s, 1.5, 3, u"2024-02-29"_s}));
        QVERIFY_THROWS_EXCEPTION(Error, db.saveUserRow(t, 0, {u"007"_s, 2, 3, u"2024-01-01"_s}));  // same key
        QVERIFY_THROWS_EXCEPTION(Error, db.saveUserRow(t, 0, {u"8"_s, 2, 3, {}}));                 // must be filled
        QVERIFY_THROWS_EXCEPTION(Error, db.saveUserRow(t, 0, {u"8"_s, 2, 3.5, u"2024-01-01"_s})); // not whole
        db.saveUserRow(t, id, {u"007"_s, {}, 4, u"2024-02-29"_s});
        QCOMPARE(db.userRow(t, id), (QVariantList{u"007"_s, QVariant(), 4, u"2024-02-29"_s}));
        QCOMPARE(db.userRowCount(t.name), 1);

        // Names that cannot be used
        for (const QString &name : {u""_s, u"change_log"_s, u"sqlite_x"_s, u" a"_s})
            QVERIFY_THROWS_EXCEPTION(Error, db.createUserTable({name, {{u"x"_s}}}));
        QVERIFY_THROWS_EXCEPTION(Error, db.createUserTable({u"t"_s, {{u"x"_s}, {u"X"_s}}}));
        QVERIFY_THROWS_EXCEPTION(Error, db.createUserTable({u"t"_s, {{u"rowid"_s}}}));
        QVERIFY_THROWS_EXCEPTION(Error, db.createUserTable({u"t"_s, {}}));
        QCOMPARE(db.userTables().size(), 1);

        // Other name, order, types, a new and a removed column. The rows stay.
        UserTable changed = db.userTable(t.name);
        changed.name = u"Samples"_s;
        changed.columns.removeAt(1);
        changed.columns[1].type = UserColumn::Number;
        changed.columns[1].name = u"Weight"_s;
        changed.columns.prepend({u"Note"_s});
        db.changeUserTable(t.name, changed);
        QCOMPARE(db.userTables(), QStringList{u"Samples"_s});
        changed = db.userTable(u"Samples"_s);
        QVERIFY(changed.changeable);
        QCOMPARE(changed.keyColumns(), QStringList{u"id?"_s});
        QCOMPARE(db.userRow(changed, id), (QVariantList{QVariant(), u"007"_s, 4.0, u"2024-02-29"_s}));
        // What does not fit changes nothing.
        UserTable wrong = changed;
        wrong.columns[0].required = true;
        QVERIFY_THROWS_EXCEPTION(Error, db.changeUserTable(u"Samples"_s, wrong));
        db.saveUserRow(changed, 0, {{}, u"A8"_s, 4, u"2024-03-01"_s});
        wrong = changed;
        wrong.columns[1].type = UserColumn::Whole;
        QVERIFY_THROWS_EXCEPTION(Error, db.changeUserTable(u"Samples"_s, wrong));
        wrong = changed;
        wrong.columns[1].key = false;
        wrong.columns[2].key = true;
        QVERIFY_THROWS_EXCEPTION(Error, db.changeUserTable(u"Samples"_s, wrong));
        QCOMPARE(db.userTable(u"Samples"_s).createSql(), changed.createSql());
        QCOMPARE(db.userRowCount(u"Samples"_s), 2);

        changed.columns[2].type = UserColumn::Text;
        db.changeUserTable(u"Samples"_s, changed);
        QCOMPARE(db.userRow(changed, id)[2], QVariant(u"4"_s)); // not 4.0

        // Copies, backups and opening again keep the kind. Other files are refused and stay as they are.
        db.saveAs(newPath(u".sqlite"_s));
        QCOMPARE(db.kind(), Database::Kind::Generic);
        QCOMPARE(db.userRowCount(u"Samples"_s), 2);
        db.openExisting(db.backup());
        QCOMPARE(db.kind(), Database::Kind::Generic);
        Database again(path);
        QCOMPARE(again.kind(), Database::Kind::Generic);
        const QString foreign = newPath(u".sqlite"_s);
        {
            QSqlDatabase other = QSqlDatabase::addDatabase(u"QSQLITE"_s, u"foreign2"_s);
            other.setDatabaseName(foreign);
            QVERIFY(other.open());
            QVERIFY(QSqlQuery(other).exec(u"CREATE TABLE something (x)"_s));
        }
        QSqlDatabase::removeDatabase(u"foreign2"_s);
        QVERIFY_THROWS_EXCEPTION(Error, Database{foreign});
        QCOMPARE(value(foreign, u"SELECT COUNT(*) FROM sqlite_master"_s).toInt(), 1);

        // Tables made with SQL commands
        const auto keep = [](const Database::ManualRun &) { return true; };
        db.runManually(u"CREATE TABLE mine (code VARCHAR(9) UNIQUE, n INT, w FLOAT); INSERT INTO mine VALUES ('a', 1, 2.5);"
                       u"CREATE VIEW both AS SELECT * FROM Samples"_s, [] { return true; }, keep);
        QCOMPARE(db.userTables(), (QStringList{u"mine"_s, u"Samples"_s}));
        const UserTable mine = db.userTable(u"mine"_s);
        QVERIFY(!mine.changeable);
        QVERIFY(!db.userTable(u"Samples"_s).changeable); // the view would break
        QCOMPARE(mine.columns[1].type, UserColumn::Whole);
        QCOMPARE(mine.columns[2].type, UserColumn::Number);
        db.saveUserRow(mine, 1, {u"a"_s, 2, 2.5});
        QCOMPARE(db.userRow(mine, 1)[1].toInt(), 2);
        db.deleteUserRows(mine, {1});
        QCOMPARE(db.userRowCount(u"mine"_s), 0);
        db.deleteUserTable(u"mine"_s);
        QCOMPARE(db.userTables(), QStringList{u"Samples"_s});
    }

    void columnTypes()
    {
        const Table t = readTable(csv("code,n,w,d,mostly,time,none,mixed\n"
                                      "007,1,1.5,2024-02-01,1,2024-02-01 10:30,,a\n010,2,2,2/3/2024,2,2024-02-01 11:30,NA,1\n"
                                      "011,-3,NA,2021-October-05,3,,.,2\n1,4,1,,4,,,3\n1,4,1,,5,,,4\n1,4,1,,6,,,5\n1,4,1,,7,,,\n"
                                      "1,4,1,,8,,,\n1,4,1,,9,,,\n1,4,1,,x,,,\n"));
        QList<int> types;
        for (int i = 0; i < t.columns.size(); ++i)
            types << likelyType(t, i);
        QCOMPARE(types, (QList<int>{UserColumn::Text, UserColumn::Whole, UserColumn::Number, UserColumn::Date, UserColumn::Whole,
                                    UserColumn::Text, UserColumn::Text, UserColumn::Text}));
        QCOMPARE(freeColumnName(u" a  b "_s, {u"A B"_s}), u"a b (2)"_s);
        QCOMPARE(freeColumnName(u"row_id"_s, {}), u"row_id (2)"_s);
    }

    // The numbers to compare with are from R (lm and drop1).
    void tableAnalysis()
    {
        Database db(newPath(u".sqlite"_s));
        db.createNew(newPath(u".sqlite"_s), Database::Kind::Generic);
        fillFactorial(db);
        QCOMPARE(db.dataSources(), QStringList{u"My \"trial\" %1"_s});
        DataChoice c{u"My \"trial\" %1"_s, false, {u"y?"_s}, u"Variety"_s, u"Site"_s, u"Rep"_s};
        const QStringList columns{u"y?"_s, u"Variety"_s, u"Site"_s, u"Rep"_s};
        const auto row = [](const ResultTable &t, const QString &source) {
            for (const QVariantList &r : t.rows) {
                if (r.contains(source))
                    return r;
            }
            return QVariantList();
        };
        const auto near = [](const QVariant &x, double y) { return std::abs(x.toDouble() - y) <= 6e-5 * std::max(1.0, std::abs(y)); };
        const UserData data = db.userData(c, columns);
        QCOMPARE(data.rows.size(), 33); // one has no value
        DataResult r = compareGroups(data, c);
        QStringList titles;
        for (const ResultTable &t : r.tables)
            titles << t.title;
        QCOMPARE(titles, (QStringList{u"Analysis of variance"_s, u"Means of Variety"_s, u"Means of Site"_s, u"Means of Variety × Site"_s, u"Statistics"_s}));
        const ResultTable anova = r.tables[0];
        QStringList sources;
        for (const QVariantList &x : anova.rows)
            sources << x[1].toString();
        QCOMPARE(sources, (QStringList{u"Rep"_s, u"Variety"_s, u"Site"_s, u"Variety × Site"_s, u"Error"_s, u"Total"_s}));
        QVariantList x = row(anova, u"Variety"_s);
        QCOMPARE(x[2].toInt(), 3);
        QVERIFY(near(x[3], 433.86) && near(x[5], 156.46));
        QCOMPARE(x[6].toString(), u"< 0.0001"_s);
        x = row(anova, u"Site"_s);
        QVERIFY(x[2].toInt() == 2 && near(x[3], 137.4) && near(x[5], 74.323));
        x = row(anova, u"Rep"_s);
        QVERIFY(x[2].toInt() == 2 && near(x[3], 27.112) && near(x[5], 14.666) && near(x[6], 0.0002));
        x = row(anova, u"Variety × Site"_s);
        QVERIFY(x[2].toInt() == 6 && near(x[3], 2.9749) && near(x[5], 0.53643) && near(x[6], 0.7737));
        x = row(anova, u"Error"_s);
        QVERIFY(x[2].toInt() == 18 && near(x[3], 16.6375));
        x = row(r.tables[1], u"V2"_s); // rows, mean, adjusted, letters
        QVERIFY(x[1].toInt() == 7 && near(x[2], 56.893) && near(x[3], 58.014));
        QCOMPARE(x[4].toString(), u"c"_s);
        QCOMPARE(r.tables[1].rows[0][0].toString(), u"V4"_s); // the highest first
        QVERIFY(near(row(r.tables[2], u"2"_s)[3], 63.046));
        QCOMPARE(r.tables[3].rows.size(), 12);
        x = r.tables[4].rows[0];
        QVERIFY(x[1].toInt() == 32 && near(x[2], 59.375) && near(x[3], 1.6192) && near(x[4], 0.97382) && near(x[6], 1.0179));

        // Reps with their own numbers in each site
        c.blockWithin = true;
        r = compareGroups(data, c);
        x = row(r.tables[0], u"Site"_s);
        QVERIFY(x[2].toInt() == 2 && near(x[3], 179.0198 - 46.72436) && near(x[5], 13.149) && near(x[6], 0.0064));
        x = row(r.tables[0], u"Rep in Site"_s);
        QVERIFY(x[2].toInt() == 6 && near(x[3], 46.72436 - 16.54108));
        x = row(r.tables[0], u"Variety"_s);
        QVERIFY(x[2].toInt() == 3 && near(x[3], 431.21));
        x = row(r.tables[0], u"Error"_s);
        QVERIFY(x[2].toInt() == 14 && near(x[3], 12.604));

        // Only one variety: the sites can still be compared with their reps
        UserData one = data;
        one.rows.removeIf([](const QVariantList &x) { return x[1].toString() != "V1"_L1; });
        r = compareGroups(one, c);
        QVERIFY(row(r.tables[0], u"Variety"_s).isEmpty());
        QVERIFY(r.notes.join(u' ').contains(u"has only one group"_s));
        x = row(r.tables[0], u"Site"_s);
        QVERIFY(x[2].toInt() == 2 && near(x[3], 50.6667) && near(x[5], 12.5793));

        // Nothing repeated, mistakes in the choice, one group
        c = {c.table, false, {u"y?"_s}, u"Plot"_s, {}, {}};
        const UserData plots = db.userData(c, {u"y?"_s, u"Plot"_s});
        r = compareGroups(plots, c);
        QVERIFY(r.notes.join(u' ').contains(u"no repeated rows"_s));
        QVERIFY(!row(r.tables[0], u"Plot"_s)[5].isValid());
        c.second = u"Plot"_s;
        QVERIFY_THROWS_EXCEPTION(Error, compareGroups(plots, c));
        c = {c.table, false, {u"y?"_s}, {}, {}, {}};
        QVERIFY_THROWS_EXCEPTION(Error, compareGroups(plots, c));
        QCOMPARE(meanLetters({10, 9, 8.5, 5}, 1.2), (QStringList{u"a"_s, u"ab"_s, u"b"_s, u"c"_s}));

        // Summary and correlations
        r = summarizeData(data, {u"y?"_s}, {}, {});
        x = r.tables[0].rows[0];
        QVERIFY(x[1].toInt() == 32 && x[2].toInt() == 1 && near(x[3], 59.375) && near(x[4], 4.5281));
        QVERIFY(near(x[7], 52.75) && near(x[8], 56.25) && near(x[9], 59.125) && near(x[10], 62.5) && near(x[11], 69.5));
        QCOMPARE(summarizeData(data, {u"y?"_s}, u"Variety"_s, u"Site"_s).tables[0].rows.size(), 12);
        r = correlateData(db.userData(c, {u"y?"_s, u"Double"_s}), {u"y?"_s, u"Double"_s});
        QCOMPARE(r.tables[0].rows, (Rows{{u"y?"_s, u"Double"_s, qsizetype(32), 1.0, u"< 0.0001"_s}}));
        QVERIFY_THROWS_EXCEPTION(Error, correlateData(data, {u"y?"_s}));
    }

    void chosenRows()
    {
        const QString path = newPath(u".sqlite"_s);
        Database db(newPath(u".sqlite"_s));
        db.createNew(path, Database::Kind::Generic);
        fillFactorial(db);
        const QString name = u"My \"trial\" %1"_s;
        db.chooseRows(name, {1, 2, 3, 40});
        QCOMPARE(db.dataRowCount(name, true), 3); // there is no row 40
        QCOMPARE(db.dataRowCount(name, false), 33);
        QCOMPARE(db.chosenTable(), name);
        QVERIFY(db.dataChoice().chosenRows);
        QCOMPARE(db.userData(db.dataChoice(), {u"Plot"_s}).ids, (QList<qint64>{1, 2, 3}));
        for (const DataColumn &c : db.dataColumns(name, true))
            QCOMPARE(c.values, 3);
        // Deleted rows and new names
        db.deleteUserRows(db.userTable(name), {2});
        QCOMPARE(db.dataRowCount(name, true), 2);
        UserTable t = db.userTable(name);
        t.name = u"Other"_s;
        db.changeUserTable(name, t);
        QCOMPARE(db.chosenTable(), u"Other"_s);
        QCOMPARE(db.dataRowCount(u"Other"_s, true), 2);
        // Views can be used as well, also their calculated columns
        db.runManually(u"CREATE VIEW \"Half x\" AS SELECT Variety, \"y?\" / 2 AS half, 'a' AS letter FROM Other"_s, {}, [](const auto &) { return true; });
        QVERIFY(db.chosenTable().isEmpty());
        QCOMPARE(db.dataSources(), (QStringList{u"Other"_s, u"Half x"_s}));
        QCOMPARE(db.userTables(), QStringList{u"Other"_s});
        const QList<DataColumn> columns = db.dataColumns(u"Half x"_s, false);
        QCOMPARE(columns.size(), 3);
        QVERIFY(!columns[0].isNumber() && columns[1].isNumber() && !columns[2].isNumber());
        QCOMPARE(db.userData({u"Half x"_s, false, {}, {}, {}, {}}, {u"half"_s}).rows.size(), 32);
        db.runManually(u"DROP VIEW \"Half x\""_s, {}, [](const auto &) { return true; });
        db.chooseRows(u"Other"_s, {1});
        db.deleteUserTable(u"Other"_s);
        QVERIFY(db.chosenTable().isEmpty() && !db.dataChoice().chosenRows);
    }

    void tableSearch()
    {
        Database db(newPath(u".sqlite"_s));
        db.createNew(newPath(u".sqlite"_s), Database::Kind::Generic);
        const QString name = u"Seed \"box\" %1"_s;
        UserTable t{name, {{u"Code"_s, UserColumn::Text, false, true}, {u"Note %2 \"x\"?"_s}, {u"Weight"_s, UserColumn::Number}, {u"Added"_s, UserColumn::Date}}};
        db.createUserTable(t);
        db.saveUserRow(t, 0, {u"007"_s, u"Red_1 100%"_s, 5, u"2024-01-05"_s});
        db.saveUserRow(t, 0, {u"8"_s, u"red x1"_s, 12.5, u"2024-03-01"_s});
        db.saveUserRow(t, 0, {u"9"_s, {}, {}, {}});
        db.saveUserRow(t, 0, {u"Ä-10"_s, u"blue"_s, 100, u"2023-12-31"_s});
        using C = SearchCondition;
        const auto ids = [&](const QList<C> &conditions, bool any = false) {
            Search search;
            search.table = name.toUpper();
            search.conditions = conditions;
            search.any = any;
            const Database::TableSearch found = db.searchTable(search);
            QList<qint64> rows;
            db.foundTableRows(found, [&](const QVariantList &row) { rows << row[0].toLongLong(); });
            return found.count == rows.size() && found.all == 4 ? rows : QList<qint64>{-1};
        };
        using L = QList<qint64>;
        const QString note = u"column.Note %2 \"x\"?"_s, code = u"column.Code"_s, weight = u"column.weight"_s, added = u"column.Added"_s;
        QCOMPARE(ids({}), (L{1, 2, 3, 4}));
        QCOMPARE(ids({{note, C::Contains, u"RED"_s}}), (L{1, 2}));
        QCOMPARE(ids({{note, C::Contains, u"d_1"_s}}), L{1});     // no wildcards
        QCOMPARE(ids({{note, C::Contains, u"0% | blue"_s}}), (L{1, 4}));
        QCOMPARE(ids({{note, C::NotContains, u"red"_s}}), (L{3, 4})); // a blank does not contain it either
        QCOMPARE(ids({{code, C::Is, u"7"_s}}), L());              // text stays as it is
        QCOMPARE(ids({{code, C::OneOf, u"007, 9\n55"_s}}), (L{1, 3}));
        QCOMPARE(ids({{code, C::NotOneOf, u"007;9"_s}}), (L{2, 4}));
        QCOMPARE(ids({{weight, C::AtLeast, u"12.5"_s}}), (L{2, 4})); // as numbers
        QCOMPARE(ids({{weight, C::Between, u"5..13"_s}}), (L{1, 2}));
        QCOMPARE(ids({{weight, C::OneOf, u"5.0, 100"_s}}), (L{1, 4}));
        QCOMPARE(ids({{weight, C::Blank, {}}}), L{3});
        QCOMPARE(ids({{added, C::AtLeast, u"1/5/2024"_s}}), (L{1, 2}));
        QCOMPARE(ids({{added, C::LessThan, u"2024-01-05"_s}}), L{4});
        QCOMPARE(ids({{added, C::Between, u"2024-01-31 to 2023-12-01"_s}}), (L{1, 4}));
        QCOMPARE(ids({{added, C::Is, u"2024/3/1"_s}}), L{2});
        QCOMPARE(ids({{note, C::Contains, u"red"_s}, {weight, C::MoreThan, u"10"_s}}), L{2});
        QCOMPARE(ids({{note, C::Contains, u"red"_s}, {weight, C::Blank, {}}}, true), (L{1, 2, 3}));
        QCOMPARE(ids({{u"any"_s, C::Contains, u"2024-03"_s}}), L{2});
        QCOMPARE(ids({{u"any"_s, C::Contains, u"100"_s}}), (L{1, 4}));
        QCOMPARE(ids({{u"any"_s, C::NotContains, u"red"_s}}), (L{3, 4}));
        for (const C &bad : {C{weight, C::AtLeast, u"heavy"_s}, C{added, C::Is, u"soon"_s}, C{added, C::Between, u"2024-01-01"_s}, C{u"column.Gone"_s, C::Is, u"1"_s},
                             C{code, C::Is, u" "_s}})
            QVERIFY_THROWS_EXCEPTION(Error, ids({bad}));
        Search search;
        search.table = name;
        search.any = true;
        search.conditions = {{code, C::OneOf, u"9, X1, x2"_s}, {weight, C::OneOf, u"5, 6"_s}};
        QCOMPARE(db.searchTable(search).unknown, (QStringList{u"X1"_s, u"x2"_s, u"6"_s}));
        const Search copy = searchFromJson(toJson(search));
        QVERIFY(copy.table == name && copy.any && copy.conditions.size() == 2 && copy.conditions[0].test == C::OneOf);
        const QList<SearchField> fields = db.tableSearchFields(t);
        QCOMPARE(fields.size(), 5);
        QCOMPARE(db.tableSuggestions(name, fields[2]), (QStringList{u"Red_1 100%"_s, u"blue"_s, u"red x1"_s}));
        QVERIFY(db.tableSuggestions(name, fields[0]).isEmpty() && db.tableSuggestions(name, fields[3]).isEmpty());
        QVERIFY(testsFor(fields[4]).contains(C::Between));
        QCOMPARE(testName(C::AtLeast, true), u"is on or after"_s);

        // Text that an SQL command put into a column for numbers is not a large number
        db.runManually(u"CREATE TABLE loose (n REAL); INSERT INTO loose VALUES (5), ('abc'), (50)"_s, {}, [](const auto &) { return true; });
        search = {false, {{u"column.n"_s, C::AtLeast, u"10"_s}}, u"loose"_s};
        QCOMPARE(db.searchTable(search).count, 1);

        // More columns than a function of SQLite takes
        UserTable wide{u"wide"_s, {}};
        for (int i = 0; i < 450; ++i)
            wide.columns << UserColumn{u"c%1"_s.arg(i)};
        db.createUserTable(wide);
        QVariantList row(450);
        row[449] = u"needle"_s;
        db.saveUserRow(wide, 0, row);
        db.saveUserRow(wide, 0, QVariantList(450, u"hay"_s));
        search = {false, {{u"any"_s, C::Contains, u"needle"_s}}, u"wide"_s};
        QCOMPARE(db.searchTable(search).count, 1);
    }

    void rowPictures()
    {
        const QString path = newPath(u".sqlite"_s);
        Database db(newPath(u".sqlite"_s));
        db.createNew(path, Database::Kind::Generic);
        UserTable t{u"Pots"_s, {{u"Pot"_s, UserColumn::Text, false, true}, {u"Height"_s, UserColumn::Number}}};
        db.importUserRows(readTable(csv("Pot,Height\nA/1,5\nA2,6\nA3,7\n")), t, u"one"_s);
        t = db.userTable(u"Pots"_s);
        QVERIFY(db.canHavePictures(u"Pots"_s));
        QVERIFY(db.pictures(PictureOf::Row, 1, u"Pots"_s).isEmpty());
        QStringList files;
        for (int i = 0; i < 3; ++i) {
            files << newPath(u".png"_s);
            QImage image(8, 8, QImage::Format_RGB32);
            image.fill(QColor(80 * i, 10, 10));
            QVERIFY(image.save(files.last()));
        }
        const auto picture = [&](qint64 id, int file) { return NewPicture{PictureOf::Row, id, files[file], u"2024-05-0"_s + QString::number(file + 1), {}, u"Pots"_s}; };
        QCOMPARE(db.addPictures({picture(1, 0), picture(1, 1), picture(2, 1), picture(1, 0)}).added, 3);
        QCOMPARE(db.userTables(), QStringList{u"Pots"_s}); // not one of the user
        QCOMPARE(db.rowPictures(u"pots"_s), (QHash<qint64, int>{{1, 2}, {2, 1}}));
        const QList<Picture> shown = db.pictures(PictureOf::Row, 1, u"Pots"_s);
        QCOMPARE(shown.size(), 2);
        QCOMPARE(shown[0].date, u"2024-05-02"_s);
        QVERIFY(shown[0].file.startsWith("A_1_"_L1));
        QVERIFY(QFileInfo::exists(db.pictureFile(shown[0].file)));
        db.changePicture(shown[0].id, {}, u"note"_s);
        QCOMPARE(db.pictures(PictureOf::Row, 1, u"Pots"_s).last().note, u"note"_s);
        // Files are matched by the key
        const QHash<QString, qint64> names = db.rowNames(t);
        QCOMPARE(names.value(u"A2"_s), 2);
        QCOMPARE(PlotNames(names.keys()).plotOf(u"a_1 front.jpg"_s), u"A/1"_s);

        // The import cannot be taken back under the pictures
        QVERIFY_THROWS_EXCEPTION(Error, db.undoLastImport());
        QCOMPARE(db.userRowCount(u"Pots"_s), 3);

        // They follow the table, and go with the rows
        t.name = u"Plants"_s;
        db.changeUserTable(u"Pots"_s, t);
        QCOMPARE(db.pictures(PictureOf::Row, 1, u"Plants"_s).size(), 2);
        const QString copy = newPath(u".sqlite"_s);
        QCOMPARE(db.saveAs(copy), 0);
        QCOMPARE(db.pictures(PictureOf::Row, 2, u"Plants"_s).size(), 1);
        QVERIFY(QFileInfo::exists(db.pictureFile(db.pictures(PictureOf::Row, 2, u"Plants"_s)[0].file)));
        db.deleteUserRows(db.userTable(u"Plants"_s), {1});
        QCOMPARE(db.rowPictures(u"Plants"_s), (QHash<qint64, int>{{2, 1}}));
        QVERIFY(!QFileInfo::exists(db.pictureFolder() + u'/' + shown[1].file));
        QVERIFY(!db.pictureFile(shown[1].file).isEmpty()); // in the folder Removed
        db.runManually(u"DELETE FROM Plants WHERE Pot = 'A2'"_s, {}, [](const auto &) { return true; });
        QVERIFY(db.rowPictures(u"Plants"_s).isEmpty());
        db.runManually(u"CREATE TABLE plain (x TEXT)"_s, {}, [](const auto &) { return true; });
        QVERIFY(!db.canHavePictures(u"plain"_s));
        QVERIFY_THROWS_EXCEPTION(Error, db.createUserTable({u"wheatdb_pictures"_s, {{u"x"_s}}}));
    }

    void tableLookups()
    {
        Database db(newPath(u".sqlite"_s));
        db.createNew(newPath(u".sqlite"_s), Database::Kind::Generic);
        QVERIFY(lookupOverview(db).contains(u"no tables"_s));
        fillFactorial(db);
        const QString overview = lookupOverview(db);
        QVERIFY(overview.contains(u"\"My \"trial\" %1\", 33 rows"_s) && overview.contains(u"\"y?\" (number)"_s));
        const auto go = [] { return true; };
        const QString name = u"my \"trial\" %1"_s; // in another case
        QCOMPARE(lookupTools(Database::Kind::Generic).size(), 5);
        LookupResult r = runLookup(db, u"table_columns"_s, {{u"table"_s, name}}, go);
        QCOMPARE(r.tables[0].rows.size(), 7);
        const QJsonObject all{{u"table"_s, name}, {u"columns"_s, u"Y?"_s}, {u"group"_s, u"variety"_s}, {u"block"_s, u"Rep"_s}};
        r = runLookup(db, u"compare_groups"_s, all, go);
        QCOMPARE(r.tables[0].title, u"Analysis of variance"_s);
        QVERIFY(r.text.contains(u"### Means of Variety"_s) && r.text.contains(u"| V4 |"_s));
        QJsonObject some = all;
        some.insert(u"where"_s, u"\"Site\" = 2 -- only this one"_s);
        r = runLookup(db, u"summarize"_s, some, go);
        QCOMPARE(r.tables[0].rows.size(), 4);
        qint64 values = 0;
        for (const QVariantList &row : std::as_const(r.tables[0].rows))
            values += row[2].toLongLong();
        QCOMPARE(values, 8); // of 9 rows
        Rows saved;
        runLookup(db, u"correlate"_s, {{u"table"_s, name}, {u"columns"_s, QJsonArray{u"y?"_s, u"Double"_s}}}, go, [&](const QVariantList &row) { saved << row; });
        QCOMPARE(saved.size(), 2);
        r = runLookup(db, u"query"_s, {{u"sql"_s, u"SELECT COUNT(*) AS n FROM \"My \"\"trial\"\" %1\""_s}}, go);
        QCOMPARE(r.tables[0].rows[0][0].toInt(), 33);
        const auto error = [&](const QString &tool, const QJsonObject &a) {
            try {
                runLookup(db, tool, a, go);
            } catch (const Error &e) {
                return e.message();
            }
            return QString();
        };
        QVERIFY(error(u"summarize"_s, {{u"table"_s, u"x"_s}}).contains(u"The tables are"_s));
        QVERIFY(error(u"summarize"_s, {{u"table"_s, name}, {u"columns"_s, u"Yield"_s}}).contains(u"y?"_s));
        QVERIFY(error(u"summarize"_s, {{u"table"_s, name}, {u"columns"_s, u"Variety"_s}}).contains(u"no numbers"_s));
        some.insert(u"where"_s, u"1); DELETE FROM \"My \"\"trial\"\" %1\"; SELECT (1"_s);
        QVERIFY(!error(u"summarize"_s, some).isEmpty());
        QVERIFY(error(u"find_lines"_s, {}).contains(u"no tool"_s));
        QCOMPARE(db.userRowCount(u"My \"trial\" %1"_s), 33);

        // For a report
        const QString report = tableReport(db, {u"My \"trial\" %1"_s, false, {u"y?"_s, u"Double"_s}, u"Variety"_s, {}, u"Rep"_s}, 25);
        QVERIFY(report.contains(u"### Summary"_s) && report.contains(u"### Analysis of variance"_s) && report.contains(u"### Correlations"_s));
        const QString few = tableReport(db, {u"My \"trial\" %1"_s, false, {u"y?"_s}, u"Plot"_s, {}, {}}, 10);
        QVERIFY(few.contains(u"The 10 highest and 5 lowest of 32"_s));
        QVERIFY_THROWS_EXCEPTION(Error, tableReport(db, {u"My \"trial\" %1"_s, false, {}, {}, {}, {}}, 25));
    }

    void tableInR()
    {
        for (const RTemplate &t : rTemplates(Database::Kind::Generic))
            QVERIFY(!rTemplateText(t).isEmpty());
        if (findRscript().isEmpty())
            QSKIP("R is not installed");
        Database db(newPath(u".sqlite"_s));
        db.createNew(newPath(u".sqlite"_s), Database::Kind::Generic);
        fillFactorial(db);
        const DataChoice c{u"My \"trial\" %1"_s, false, {u"y?"_s, u"Double"_s}, u"Variety"_s, u"Site"_s, u"Rep"_s};
        // All at the same time, as each waits for R
        struct Run {
            RRunner runner;
            QString text;
            bool good = false, done = false;
        };
        const auto start = [&](Run &run, const DataChoice &choice, const QString &script) {
            connect(&run.runner, &RRunner::output, this, [&run](const QString &s) { run.text += s; });
            connect(&run.runner, &RRunner::finished, this, [&run](bool ok, bool) { run.good = ok; run.done = true; });
            run.runner.start(tableInput(db, choice, u"y?"_s), script);
        };
        const auto script = [](const QString &file) { return rTemplateText({{}, file}); };
        Run own, anova, pca, blank;
        start(own, c, u"d <- with_value()\ncat(value, values, group, second, block, block_within, nrow(data), nrow(d), class(data$Sown), sum(d$y))\n"_s);
        start(anova, c, script(u"table_anova"_s));
        start(pca, c, script(u"table_pca"_s));
        start(blank, {c.table, false, {}, {}, {}, {}}, script(u"table_blank"_s));
        QVERIFY(QTest::qWaitFor([&] { return own.done && anova.done && pca.done && blank.done; }, 60000));
        QVERIFY2(own.good && own.text.contains(u"y? y? Double Variety Site Rep FALSE 33 32 Date 1900"_s), qPrintable(own.text));
        QVERIFY2(anova.good && anova.runner.plots().size() == 1, qPrintable(anova.text));
        const Table means = readTable(anova.runner.resultFile());
        QCOMPARE(means.rows.size(), 4);
        QCOMPARE(means.at(0, u"group"_s).toString(), u"V4"_s);
        QVERIFY2(pca.good, qPrintable(pca.text));
        QVERIFY2(blank.good, qPrintable(blank.text));
    }

    void genericImport()
    {
        Database db(newPath(u".sqlite"_s));
        const QString path = newPath(u".sqlite"_s);
        db.createNew(path, Database::Kind::Generic);
        const auto content = [&](const QString &table) {
            QStringList rows;
            db.userRows(db.userTable(table), [&](const QVariantList &row) {
                QStringList cells;
                for (const QVariant &v : row)
                    cells << cellText(v);
                rows << cells.join(u'|');
            });
            return rows;
        };
        UserTable t{u"Fridge"_s, {{u"Box"_s, UserColumn::Text, false, true}, {u"Slot"_s, UserColumn::Whole, false, true},
                                  {u"Weight"_s, UserColumn::Number}, {u"Added"_s, UserColumn::Date}}};
        // All mistakes at once
        const Table bad = readTable(csv("Box,Slot,Weight,Added\nA,1,heavy,soon\nA,1,2,2024-01-01\n,2.5,,\nA,2,1,2024-01-01 10:30\n,,,\nA,2,1,\nA,2,1,\n"));
        const QList<ImportProblem> problems = db.checkUserRows(bad, t);
        QStringList found;
        for (const ImportProblem &p : problems)
            found << QString::number(p.row) + p.column;
        QCOMPARE(found, (QStringList{u"2Weight"_s, u"2Added"_s, u"4Slot"_s, u"4Box"_s, u"5Added"_s, u"8"_s}));
        QVERIFY_THROWS_EXCEPTION(ImportError, db.importUserRows(bad, t, u"bad"_s));
        QVERIFY(db.userTables().isEmpty());

        // The first import makes the table.
        auto result = db.importUserRows(readTable(csv("Box,Slot,Weight,Added\nA,1,1.25,1/2/2024\n,,,\nA,2,NA,\n")), t, u"one"_s);
        QCOMPARE(result.added, 2);
        QCOMPARE(content(u"Fridge"_s), (QStringList{u"1|A|1|1.25|2024-01-02"_s, u"2|A|2||"_s}));
        QVERIFY(db.userTable(u"Fridge"_s).changeable);
        db.undoLastImport();
        QVERIFY(db.userTables().isEmpty());
        QVERIFY(db.lastImport().what.isEmpty());

        // The next one updates known rows, adds others and a column. Blank cells change nothing.
        db.importUserRows(readTable(csv("Box,Slot,Weight,Added\nA,1,1.25,1/2/2024\nA,2,7,\n")), t, u"one"_s);
        const QStringList before = content(u"Fridge"_s);
        t = db.userTable(u"Fridge"_s);
        UserTable wider = t;
        wider.columns << UserColumn{u"Owner 'x'"_s};
        const Table more = readTable(csv("Slot,Box,Weight,Owner 'x'\n1,A,1.5,Kim\n2,A,,\n1,B,3,Lee\n"));
        result = db.importUserRows(more, wider, u"two"_s);
        QCOMPARE(QList<int>({result.added, result.updated, result.unchanged}), QList<int>({1, 1, 1}));
        QCOMPARE(result.newColumns, QStringList{u"Owner 'x'"_s});
        QCOMPARE(content(u"Fridge"_s), (QStringList{u"1|A|1|1.5|2024-01-02|Kim"_s, u"2|A|2|7.0||"_s, u"3|B|1|3.0||Lee"_s}));
        QVERIFY(db.userTable(u"Fridge"_s).changeable);
        QVERIFY_THROWS_EXCEPTION(ImportError, db.importUserRows(readTable(csv("Box,Weight\nA,1\n")), t, u"no key"_s));
        db.undoLastImport();
        QCOMPARE(content(u"Fridge"_s), before);
        QCOMPARE(db.userTable(u"Fridge"_s).createSql(), t.createSql());

        // Values added later prevent it, and changing the table makes it impossible.
        db.importUserRows(more, wider, u"two"_s);
        db.saveUserRow(wider, 2, {u"A"_s, 2, 7, {}, u"Ann"_s});
        const QStringList later = content(u"Fridge"_s);
        QVERIFY_THROWS_EXCEPTION(Error, db.undoLastImport());
        QCOMPARE(content(u"Fridge"_s), later);
        wider = db.userTable(u"Fridge"_s);
        wider.columns[4].name = u"Owner"_s;
        db.changeUserTable(u"Fridge"_s, wider);
        QVERIFY(db.lastImport().what.isEmpty());
        QCOMPARE(content(u"Fridge"_s), later);

        db.importUserRows(readTable(csv("x\n1\n")), {u"Other"_s, {{u"x"_s, UserColumn::Whole}}}, u"three"_s);
        db.importUserRows(readTable(csv("x\n1\n2\n")), db.userTable(u"Other"_s), u"four"_s); // no key: all are added
        QCOMPARE(content(u"Other"_s), (QStringList{u"1|1"_s, u"2|1"_s, u"3|2"_s}));
        db.undoLastImport();
        QCOMPARE(content(u"Other"_s), QStringList{u"1|1"_s});

        // More columns than SQLite joins in one command
        QByteArray names = "id", first = "1", second = "1";
        UserTable wide{u"Wide"_s, {{u"id"_s, UserColumn::Whole, false, true}}};
        for (int i = 1; i < 700; ++i) {
            names += ",c" + QByteArray::number(i);
            first += ',' + QByteArray::number(i);
            second += ',' + QByteArray::number(i + 1);
            wide.columns << UserColumn{u"c%1"_s.arg(i), UserColumn::Whole};
        }
        db.importUserRows(readTable(csv(names + '\n' + first + '\n')), wide, u"wide"_s);
        const QStringList wideRows = content(u"Wide"_s);
        db.importUserRows(readTable(csv(names + '\n' + second + '\n')), wide, u"wide"_s);
        QVERIFY(content(u"Wide"_s) != wideRows);
        db.undoLastImport();
        QCOMPARE(content(u"Wide"_s), wideRows);
    }

    void chartStatistics()
    {
        const BoxStats s = boxStats({1, 2, 3, 4, 5, 6, 7, 8, 9, 40});
        QCOMPARE(s.q1, 3.25); // as R: quantile(x)
        QCOMPARE(s.median, 5.5);
        QCOMPARE(s.q3, 7.75);
        QCOMPARE(s.low, 1.0);
        QCOMPARE(s.high, 9.0);
        QCOMPARE(s.outside, (QList<double>{40}));
        QCOMPARE(boxStats({5}).median, 5.0);
        QCOMPARE(boxStats({}).count, 0);

        for (const QList<double> &values : {QList<double>{0.1, 0.2, 0.3, 0.7, 0.9, 1.1}, {5, 5, 5}, {104, 105, 109, 111, 120},
                                            {-3.5, 0, 12000.25, 9000, 8500}, {7}}) {
            for (int wanted : {0, 1, 7}) {
                const Bins bins = makeBins(values, wanted);
                QVERIFY(bins.count >= 1 && bins.count <= 60);
                for (double v : values) { // every value lies in its bin
                    const double from = bins.start + bins.of(v) * bins.width;
                    QVERIFY(v >= from - 1e-6 && v <= from + bins.width + 1e-6);
                }
            }
        }
        QCOMPARE(makeBins({104, 105, 109, 111, 120, 110, 111}).width, 2.0); // round and whole
        QCOMPARE(makeBins({1, 1, 2, 2, 2, 3, 3}).width, 1.0);
        QCOMPARE(niceTicks(1200, 13800, 6).size(), 6);

        const Trend t = fitTrend({1, 2, 3, 4, 5}, {2, 4, 5, 4, 5}); // as R: lm, cor.test
        QCOMPARE(t.slope, 0.6);
        QCOMPARE(t.intercept, 2.2);
        QVERIFY(std::abs(t.r - 0.7745967) < 1e-6);
        QVERIFY(std::abs(t.p - 0.1240271) < 1e-5);
        QVERIFY(std::isnan(fitTrend({1, 1, 1}, {1, 2, 3}).slope));
        QVERIFY(std::isnan(fitTrend({1, 2, 3}, {2, 2, 2}).r));
        QCOMPARE(fitTrend({1, 2, 3}, {2, 4, 6}).p, 0.0);

        QCOMPARE(niceTicks(0, 10, 5), (QList<double>{0, 2, 4, 6, 8, 10}));
        QCOMPARE(tickText(10000, 2000), u"10,000"_s);
        QCOMPARE(tickText(0.25, 0.05), u"0.25"_s);
        QStringList names{u"Rep 10"_s, u"Rep 2"_s, u"Rep 1"_s};
        sortNaturally(names);
        QCOMPARE(names, (QStringList{u"Rep 1"_s, u"Rep 2"_s, u"Rep 10"_s}));
    }

    void chartRecords()
    {
        Database db(newPath(u".sqlite"_s));
        db.importFieldBook(csv("plot_barcode,designation,rep,range_row,pass_col,is_check,GY_BUAC\n"
                               "a,L1,1,1,1,1,80\nb,L2,1,1,2,0,90\nc,L1,2,2,1,1,70\nd,L2,2,2,2,0,\n"), trial());
        qint64 trait = 0;
        for (const Trait &t : db.traits()) {
            if (t.code == u"GY_BUAC"_s)
                trait = t.id;
        }
        db.setOutlier(3, trait, true);
        int outliers = 0;
        const QList<ChartRecord> records = db.chartRecords({1}, {trait}, &outliers);
        QCOMPARE(records.size(), 4);
        QCOMPARE(outliers, 1);
        QCOMPARE(*records[0].values.find(trait), 80.0);
        QVERIFY(records[0].check);
        QVERIFY(records[2].values.isEmpty()); // outlier
        QVERIFY(records[3].values.isEmpty()); // blank
        QCOMPARE(groupName(records[2], GroupBy::Rep), u"Rep 2"_s);
        QCOMPARE(groupName(records[0], GroupBy::Block), u"(not recorded)"_s);
        QCOMPARE(groupName(records[0], GroupBy::Check), u"Checks"_s);
        QCOMPARE(groupName(records[1], GroupBy::Trial), u"T1"_s);
        QVERIFY(db.chartRecords({}, {trait}).isEmpty());
        QVERIFY(db.chartRecords({1}, {trait + 1})[0].values.isEmpty()); // only the traits asked for
        const QList<Trait> measured = db.measuredTraits({1});
        QVERIFY(measured.size() == 1 && measured[0].id == trait);
        const Analysis some = db.analyse({1}, {trait}), none = db.analyse({1}, {trait + 1});
        QVERIFY(some.traits.size() == 1 && some.outliers == 1 && some.fits[0].count == 2);
        QVERIFY(none.traits.isEmpty() && none.entries.size() == 2);
    }

    void labels()
    {
        Database db(newPath(u".sqlite"_s));
        const Table file = readTable(QStringLiteral(TEST_DATA "/t3_trials.xls"));
        db.importPlots(applyTemplate(file, suggestTemplate(file.columns, db.traits())), u"t3"_s, {});
        const Table data = db.labelData(1);
        QCOMPARE(data.rows.size(), 8);
        QCOMPARE(data.at(0, u"plot_barcode"_s).toString(), u"YT24_Davis-101"_s);
        QCOMPARE(data.at(0, u"seedlot_name"_s).toString(), u"LOT-1"_s);

        LabelDesign design = LabelDesign::standard();
        design.lines << LabelLine{u"Lot {seedlot_name} \"#x\" \\ {nothing}"_s};
        QCOMPARE(unknownFields(design, data.columns), QStringList{u"nothing"_s});
        QCOMPARE(LabelDesign::fromJson(design.toJson()).toJson(), design.toJson());
        for (LabelDesign size : labelSizes()) {
            size.qrSize = size.metric ? 5 : 0.2;
            size.check();
            const double width = size.width;
            size.setMetric(!size.metric);
            size.check();
            size.setMetric(!size.metric);
            QVERIFY(std::abs(size.width - width) < 1e-9);
        }
        LabelDesign wide = design;
        wide.columns = 4;
        QVERIFY_THROWS_EXCEPTION(Error, wide.check());

        // Margins on each side, and designs from before there were four
        QJsonObject old = design.toJson();
        for (const QString &name : {u"insetTop"_s, u"insetBottom"_s, u"insetLeft"_s, u"insetRight"_s, u"barWidth"_s})
            old.remove(name);
        old.insert(u"padding"_s, 0.1);
        const LabelDesign before = LabelDesign::fromJson(old);
        QCOMPARE(before.insetTop, 0.1);
        QCOMPARE(before.insetRight, 0.1);
        QCOMPARE(before.barWidth, 0.0);
        LabelDesign margins = design;
        margins.bars = true;
        margins.qr = false;
        margins.insetLeft = 0.5;
        margins.insetRight = 0.125;
        margins.barWidth = 2;
        margins.check();
        margins.setMetric(true);
        QVERIFY(std::abs(margins.insetLeft - 12.7) < 1e-9 && std::abs(margins.barWidth - 50.8) < 1e-9);
        margins.check();
        QVERIFY(std::abs(thinnestBar(margins, u"AB"_s) - 50.8 / 57) < 1e-9);
        QVERIFY(std::abs(thinnestBar(margins, u"1234"_s) - 50.8 / 57) < 1e-9);
        const QString text = labelScript(margins, u"T1"_s, u"x_data.csv"_s, 1, 0);
        QVERIFY(text.contains(u"#let inset-left = 12.7mm\n"_s) && text.contains(u"#let bar-width = 50.8mm\n"_s));
        margins.barWidth = 51.5;
        QVERIFY_THROWS_EXCEPTION(Error, margins.check());
        margins.barWidth = 0;
        margins.insetTop = 20;
        QVERIFY_THROWS_EXCEPTION(Error, margins.check());

        // Positions of the codes; the text gets the space that is left
        LabelDesign places; // 2.625 x 1 in, margins 0.06
        places.lines = design.lines;
        const auto near = [](double a, double b) { return std::abs(a - b) < 1e-6; };
        LabelLayout l = places.layout();
        QVERIFY(near(l.qr.right(), 2.565) && near(l.qr.top(), 0.06) && l.bars.isNull());
        QVERIFY(near(l.text.left(), 0.06) && near(l.text.right(), 1.965 - 3.0 / 72) && near(l.text.bottom(), 0.94));
        places.qrPlace = {0, 2, 0.1, -0.05};
        l = places.layout();
        QVERIFY(near(l.qr.left(), 0.16) && near(l.qr.bottom(), 0.89) && l.text.left() > l.qr.right());
        QCOMPARE(LabelDesign::fromJson(places.toJson()).toJson(), places.toJson());
        places.check();
        places.qrPlace.moveRight = -0.1;
        QVERIFY_THROWS_EXCEPTION(Error, places.check());
        places.bars = true;
        places.qrSize = 0.4;
        for (int qr = 0; qr < 9; ++qr) {
            for (int bars = 0; bars < 9; ++bars) {
                places.qrPlace = {qr % 3, qr / 3};
                places.barPlace = {bars % 3, bars / 3};
                places.barWidth = bars == 4 ? 1 : 0;
                l = places.layout();
                QVERIFY(!l.text.intersects(l.qr) && !l.text.intersects(l.bars));
                if (bars / 3 != 1) { // bars in the middle leave too little space above and below
                    places.check();
                    QVERIFY(!l.text.isEmpty());
                }
            }
        }
        places.qrPlace = {1, 0, 0, 0.3};
        places.barPlace = {1, 2};
        QVERIFY_THROWS_EXCEPTION(Error, places.check()); // on top of each other

        // A chosen place for the text
        LabelDesign texts; // QR code 0.6 at the top right
        texts.lines = design.lines;
        texts.textAuto = false;
        l = texts.layout();
        QVERIFY(near(l.textAnchor.x(), 0.06) && near(l.textAnchor.y(), 0.06));
        texts.textPlace = {2, 0, -0.2, 0.1};
        l = texts.layout();
        QVERIFY(near(l.textAnchor.x(), 1.965 - 3.0 / 72 - 0.2) && near(l.textAnchor.y(), 0.16));
        QVERIFY(!l.text.intersects(l.qr));
        texts.textPlace = {0, 2, -5, 5}; // stays between the margins
        l = texts.layout();
        QVERIFY(near(l.textAnchor.x(), 0.06) && near(l.textAnchor.y(), 0.94));
        texts.textWidth = 1;
        QCOMPARE(LabelDesign::fromJson(texts.toJson()).toJson(), texts.toJson());
        QVERIFY(labelScript(texts, u"T1"_s, u"x.csv"_s, 1, 0).contains(u"across: 0%, down: 100%, width: 1in)"_s));
        texts.textAuto = true;
        QVERIFY(near(texts.layout().text.width(), 1));

        const LabelFiles files(design, u"T1"_s, data, m_dir.filePath(u"my labels.pdf"_s), 2, 3);
        QVERIFY(files.changedFiles().isEmpty());
        if (QStandardPaths::findExecutable(u"typst"_s).isEmpty())
            QSKIP("typst is not installed");
        files.write();
        QFile pdf(files.pdf);
        QVERIFY(pdf.open(QIODevice::ReadOnly) && pdf.read(5) == "%PDF-");
        QVERIFY(files.changedFiles().isEmpty());
        QFile script(files.script);
        QVERIFY(script.open(QIODevice::Append) && script.write("// mine\n") > 0);
        script.close();
        QCOMPARE(files.changedFiles(), QStringList{files.script});
    }

    void smallRules()
    {
        QCOMPARE(nextGeneration(u"F4"_s), u"F5"_s);
        QCOMPARE(nextGeneration(u"BC1F1"_s), u"BC1F2"_s);
        QCOMPARE(nextGeneration(u"F5:6"_s), u"F5:6"_s);
        QCOMPARE(matchAllele(u"T:T"_s, u"T"_s), MarkerMatch::Favorable);
        QCOMPARE(matchAllele(u"T/C"_s, u"T"_s), MarkerMatch::Mixed);
        QCOMPARE(matchAllele(u"-"_s, u"+"_s), MarkerMatch::Unfavorable);
        QCOMPARE(matchAllele(u"T"_s, {}), MarkerMatch::Unknown);
    }

    void savedOrder()
    {
        const auto order = [](const QString &standard, const QString &saved) {
            return inSavedOrder(standard.split(u' '), saved.split(u' ', Qt::SkipEmptyParts)).join(u' ');
        };
        QCOMPARE(order(u"a b c"_s, {}), u"a b c"_s);
        QCOMPARE(order(u"a b c"_s, u"c a b"_s), u"c a b"_s);
        QCOMPARE(order(u"a b new c"_s, u"c b a"_s), u"c b new a"_s);
        QCOMPARE(order(u"new a b"_s, u"b gone a b"_s), u"new b a"_s);
    }

    void trialsOfLines()
    {
        QTemporaryDir dir;
        Database db(dir.filePath(u"a.sqlite"_s));
        TrialInfo one = trial(), two = trial();
        two.code = u"T2"_s;
        two.harvestYear = one.harvestYear + 1;
        db.importFieldBook(csv("plot_barcode,designation,rep,range_row,pass_col,GY_BUAC,HT_CM\nA1,L1,1,1,1,80,90\n"
                               "A2,L2,1,1,2,100,\nA3,L1,2,2,1,91,95\n"), one);
        db.importFieldBook(csv("plot_barcode,designation,rep,range_row,pass_col,HT_CM\nB1,L1,1,1,1,70\nB2,L3,1,1,2,\n"), two);
        db.save(u"germplasm"_s, 0, {{u"designation"_s, u"L4"_s}});
        const auto id = [&](const QString &name) { return db.germplasmId(name); };
        const auto use = db.lineUse();
        QCOMPARE(use[id(u"L1"_s)].trials, u"T2, "_s + one.code);
        QCOMPARE(use[id(u"L1"_s)].traits, u"GY_BUAC, HT_CM"_s);
        QCOMPARE(use[id(u"L2"_s)].traits, u"GY_BUAC"_s);
        QVERIFY(use[id(u"L3"_s)].trials == "T2"_L1 && use[id(u"L3"_s)].traits.isEmpty()); // planted, without data
        QVERIFY(!use.contains(id(u"L4"_s)));

        const auto text = [&](const QStringList &names) {
            QList<qint64> ids;
            for (const QString &name : names)
                ids << id(name);
            const auto found = db.lineTrials(ids);
            QStringList lines;
            for (const Trait &t : found.traits)
                lines << t.code;
            lines.sort();
            for (const QVariantList &row : found.rows) {
                QStringList cells{row[1].toString(), row[3].toString(), row[5].toString()};
                for (const QString &code : {u"GY_BUAC"_s, u"HT_CM"_s}) {
                    for (qsizetype i = 0; i < found.traits.size(); ++i) {
                        if (found.traits[i].code == code)
                            cells << row[6 + i].toString();
                    }
                }
                lines << cells.join(u'/');
            }
            return lines.join(u' ');
        };
        const QString first = one.code;
        QCOMPARE(text({u"L1"_s}), u"GY_BUAC HT_CM L1/T2/1//70 L1/%1/2/85.5/92.5"_s.arg(first));
        QCOMPARE(text({u"L3"_s, u"L2"_s}), u"GY_BUAC L2/%1/1/100 L3/T2/1/"_s.arg(first));
        QCOMPARE(text({u"L4"_s}), QString());
        QCOMPARE(text({}), QString());
        const qint64 plot = value(db.path(), u"SELECT plot_id FROM plots WHERE plot_barcode = 'A3'"_s).toLongLong();
        const qint64 trait = value(db.path(), u"SELECT trait_id FROM traits WHERE trait_code = 'GY_BUAC'"_s).toLongLong();
        db.setOutlier(plot, trait, true);
        QCOMPARE(text({u"L1"_s}), u"GY_BUAC HT_CM L1/T2/1//70 L1/%1/2/80/92.5"_s.arg(first));
    }

    void searching()
    {
        QTemporaryDir dir;
        Database db(dir.filePath(u"a.sqlite"_s));
        const QByteArray header = "plot_barcode,designation,pedigree,rep,range_row,pass_col,is_check,GY_BUAC,HT_CM\n";
        TrialInfo one = trial(), two = trial();
        two.code = u"T2"_s;
        two.harvestYear = 2025;
        two.locationCode = u"DAV"_s;
        two.locationName = u"Davis"_s;
        db.importFieldBook(csv(header + "A1,TAM_1,X/Y,1,1,1,1,80,90\nA2,Line 2,TAM_1/Z,1,1,2,0,100,\n"
                                        "A3,TAM_1,X/Y,2,2,1,1,90,95\nA4,Line 2,TAM_1/Z,2,2,2,0,60,85\n"), one);
        db.importFieldBook(csv(header + "B1,TAM_1,X/Y,1,1,1,1,70,80\nB2,TAMX1,,1,1,2,0,120,100\n"), two);
        db.save(u"germplasm"_s, 0, {{u"designation"_s, u"No plots"_s}});
        db.importKasp(csv("designation,marker_name,allele_call\nTAM_1,Wsm2_KASP,+\nLine 2,Wsm2_KASP,-\n"));
        using C = SearchCondition;
        const auto find = [&](bool lines, const QList<C> &conditions) {
            const auto found = db.search({lines, conditions});
            QStringList names;
            db.foundRows(found, [&](const QVariantList &row) { names << row[lines ? 1 : 4].toString(); });
            return names.join(u' ');
        };
        const QString yield = u"trait.GY_BUAC"_s, height = u"trait.HT_CM"_s, name = u"line.designation"_s;

        // Plots, sorted by year, trial and place
        QCOMPARE(find(false, {}), u"A1 A2 A3 A4 B1 B2"_s);
        QCOMPARE(find(false, {{name, C::Contains, u"tam_"_s}}), u"A1 A3 B1"_s); // _ is no wildcard
        QCOMPARE(find(false, {{name, C::Contains, u"X1 | line"_s}}), u"A2 A4 B2"_s);
        QCOMPARE(find(false, {{name, C::NotContains, u"line"_s}}), u"A1 A3 B1 B2"_s);
        QCOMPARE(find(false, {{name, C::OneOf, u"line 2\nTAMX1, Nobody"_s}}), u"A2 A4 B2"_s);
        QCOMPARE(db.search({false, {{name, C::OneOf, u"line 2\nTAMX1, Nobody"_s}}}).unknown, QStringList{u"Nobody"_s});
        QCOMPARE(find(false, {{name, C::NotOneOf, u"line 2;tam_1"_s}}), u"B2"_s);
        QCOMPARE(find(false, {{u"line.pedigree"_s, C::Blank, {}}}), u"B2"_s);
        QCOMPARE(find(false, {{u"line.pedigree"_s, C::IsNot, u"x/y"_s}}), u"A2 A4 B2"_s); // blank is not X/Y either
        QCOMPARE(find(false, {{u"trial.year"_s, C::OneOf, u"2025, 2020"_s}}), u"B1 B2"_s);
        QCOMPARE(find(false, {{u"trial.location"_s, C::Is, u"davis"_s}, {u"plot.check"_s, C::Is, u"no"_s}}), u"B2"_s);
        QCOMPARE(find(false, {{yield, C::AtLeast, u"90"_s}}), u"A2 A3 B2"_s);
        QCOMPARE(find(false, {{yield, C::MoreThan, u"90"_s}}), u"A2 B2"_s);
        QCOMPARE(find(false, {{yield, C::AtLeast, u"70"_s}, {height, C::LessThan, u"95"_s}}), u"A1 B1"_s);
        for (const QString &range : {u"70..90"_s, u"90 - 70"_s, u"70-90"_s, u"70 to 90"_s, u"70, 90"_s})
            QCOMPARE(find(false, {{yield, C::Between, range}}), u"A1 A3 B1"_s);
        QCOMPARE(find(false, {{yield, C::Between, u"-5..-1"_s}}), QString());
        QCOMPARE(find(false, {{height, C::Blank, {}}}), u"A2"_s);
        QCOMPARE(find(false, {{u"marker.Wsm2_KASP"_s, C::Is, u"+"_s}}), u"A1 A3 B1"_s);
        QCOMPARE(find(false, {{name, C::Is, u"x' OR 1=1 --"_s}}), QString());
        for (const C &bad : {C{yield, C::AtLeast, u"high"_s}, C{name, C::Contains, {}}, C{u"trait.NONE"_s, C::Blank, {}},
                             C{yield, C::Between, u"80"_s}})
            QVERIFY_THROWS_EXCEPTION(Error, db.search({false, {bad}}));

        // Lines, by the mean of their plots that meet the other conditions
        const auto lines = [&](const QList<C> &conditions) {
            QStringList list;
            db.foundRows(db.search({true, conditions}), [&](const QVariantList &row) {
                list << u"%1:%2:%3"_s.arg(row[1].toString(), row[6].toString(), row.size() > 8 ? row[8].toString() : QString());
            });
            return list.join(u' ');
        };
        QCOMPARE(lines({}), u"Line 2:2:80 No plots:0: TAMX1:1:120 TAM_1:3:80"_s);
        QCOMPARE(lines({{yield, C::MoreThan, u"80"_s}}), u"TAMX1:1:120"_s);
        QCOMPARE(lines({{yield, C::AtLeast, u"85"_s}, {u"trial.code"_s, C::Is, u"T1"_s}}), u"TAM_1:2:85"_s);
        QCOMPARE(lines({{u"trial.year"_s, C::Is, u"2025"_s}}), u"TAMX1:1:120 TAM_1:1:70"_s);
        QCOMPARE(lines({{yield, C::Blank, {}}}).left(8), u"No plots"_s);

        // An outlier does not count.
        const qint64 plotA2 = 2;
        db.setOutlier(plotA2, value(db.path(), u"SELECT trait_id FROM traits WHERE trait_code = 'GY_BUAC'"_s).toLongLong(), true);
        QCOMPARE(find(false, {{yield, C::AtLeast, u"100"_s}}), u"B2"_s);
        QCOMPARE(lines({{name, C::Is, u"Line 2"_s}}), u"Line 2:2:60"_s);
        db.setOutlier(plotA2, value(db.path(), u"SELECT trait_id FROM traits WHERE trait_code = 'GY_BUAC'"_s).toLongLong(), false);

        // The subset limits analysis, charts and labels.
        QList<qint64> trialIds;
        for (const QVariantList &t : db.trials())
            trialIds << t[0].toLongLong();
        const qint64 trait = db.measuredTraits(trialIds)[0].id;
        auto found = db.search({false, {}});
        db.setSubset(found);
        QCOMPARE(db.subset().plots, 6);
        const Analysis all = db.analyse(trialIds), same = db.analyse(trialIds, {}, true);
        QCOMPARE(same.entries.size(), all.entries.size());
        QCOMPARE(same.fits[0].mean, all.fits[0].mean);
        QCOMPARE(same.fits[0].lsd, all.fits[0].lsd); // QCOMPARE takes NaN as equal to NaN
        found = db.search({false, {{u"trial.code"_s, C::Is, u"T1"_s}, {u"plot.rep"_s, C::Is, u"1"_s}}});
        db.setSubset(found);
        QVERIFY(db.subset().plots == 2 && !db.subset().byValue && db.subsetTrials().size() == 1);
        QCOMPARE(db.chartRecords(trialIds, {trait}, nullptr, true).size(), 2);
        QCOMPARE(db.analyse(trialIds, {}, true).entries.size(), 2);
        QCOMPARE(db.measuredTraits({trialIds[1]}, true).size(), 0);
        QCOMPARE(db.labelData(0).rows.size(), 2);
        QCOMPARE(db.labelData(trialIds[0]).rows.size(), 4); // of a trial as before
        // Chosen rows
        found = db.search({true, {{u"trial.code"_s, C::Is, u"T1"_s}}});
        const QList<qint64> tam{db.germplasmId(u"TAM_1"_s)};
        db.setSubset(found, &tam);
        QCOMPARE(db.subset().plots, 2); // not the plot in T2
        QCOMPARE(db.foundLines(found).size(), 2);
        found = db.search({false, {{yield, C::AtLeast, u"1"_s}}});
        const QList<qint64> plots{1, 3, 5};
        db.setSubset(found, &plots);
        QVERIFY(db.subset().plots == 3 && db.subset().byValue);
        QCOMPARE(db.foundLines(found, &plots), tam);

        const auto fields = db.searchFields(true);
        QCOMPARE(std::count_if(fields.cbegin(), fields.cend(), [](const auto &f) { return f.level == SearchField::Trait; }), 2);
        QCOMPARE(std::count_if(fields.cbegin(), fields.cend(), [](const auto &f) { return f.level == SearchField::Marker; }), 1);

        // A file with the plots found, with the column names of the Search tab, can be imported.
        found = db.search({false, {}});
        QByteArray out = "trial_code,harvest_year,location,plot_barcode,plot_number,entry_number,designation,pedigree,stage,"
                         "is_check,rep,block,range_row,pass_col";
        for (const Trait &t : found.traits)
            out += ',' + t.code.toUtf8();
        QStringList exported;
        db.foundRows(found, [&](const QVariantList &row) {
            QStringList cells;
            for (const QVariant &v : row.sliced(1))
                cells << v.toString();
            exported << cells.join(u',');
        });
        const Table file = readTable(csv(out + '\n' + exported.join(u'\n').toUtf8() + '\n'));
        {
            Database other(dir.filePath(u"c.sqlite"_s));
            QStringList warnings, again;
            QCOMPARE(other.importPlots(applyTemplate(file, suggestTemplate(file.columns, other.traits())), u"file"_s, {}, 0,
                                       &warnings).plots, 6);
            other.foundRows(other.search({}), [&](const QVariantList &row) {
                QStringList cells;
                for (const QVariant &v : row.sliced(1))
                    cells << v.toString();
                again << cells.join(u',');
            });
            QCOMPARE(again, exported);
        }

        // Saved and read again
        const Search search{true, {{yield, C::Between, u"1..2"_s}, {name, C::NotBlank, {}}}};
        const Search copy = searchFromJson(toJson(search));
        QVERIFY(copy.lines && copy.conditions.size() == 2 && copy.conditions[0].test == C::Between
                && copy.conditions[0].value == u"1..2"_s && copy.conditions[1].field == name);
        db.createNew(dir.filePath(u"b.sqlite"_s));
        QCOMPARE(db.subset().plots, 0);
    }

    void manualSql()
    {
        QTemporaryDir dir;
        Database db(dir.filePath(u"a.sqlite"_s));
        const auto go = [] { return true; };
        const auto never = [](const Database::ManualRun &) -> bool { throw Error(u"asked"_s); };
        const auto lines = [&] { return db.designations().size(); };
        const auto fails = [&](const QString &sql, const QString &message) {
            try {
                db.runManually(sql, go, [](const Database::ManualRun &) { return true; });
            } catch (const Error &e) {
                if (!e.message().contains(message))
                    qWarning() << sql << e.message();
                return e.message().contains(message);
            }
            return false;
        };
        const QString backups = dir.filePath(u"Backups"_s);

        // Reading asks nothing and saves nothing.
        Database::ManualRun run = db.runManually(u"SELECT 1 AS a; WITH x AS (SELECT 'q;' AS b, 2.5, NULL) SELECT * FROM x -- c"_s, go, never);
        QVERIFY(run.commands == 2 && !run.changes && run.canReadAgain && run.columns.size() == 3);
        QCOMPARE(run.rows, (Rows{{u"q;"_s, 2.5, QVariant()}}));
        QVERIFY(!QFileInfo::exists(backups));

        // Changes are undone or kept as a whole.
        const QString add = u"INSERT INTO germplasm (designation) VALUES ('M1'), ('M2'); SELECT designation FROM germplasm"_s;
        run = db.runManually(add, go, [&](const Database::ManualRun &r) {
            bool blocked = false;
            try { db.designations(); } catch (const Error &) { blocked = true; } // nothing slips into the transaction
            return !(r.changedRows == 2 && r.structure.isEmpty() && r.rows.size() == 2 && blocked);
        });
        QVERIFY(run.changes && !run.kept && lines() == 0);
        QVERIFY(QFileInfo::exists(run.backup));
        run = db.runManually(add, go, [](const Database::ManualRun &) { return true; });
        QVERIFY(run.kept && run.backup.isEmpty() && lines() == 2);
        QCOMPARE(rowsOf([&](const RowSink &sink) { db.history(sink, u"M1"_s); }).size(), 1);

        // An error undoes the commands before it.
        QVERIFY(fails(u"DELETE FROM germplasm; SELECT * FROM missing"_s, u"Command 2 of 2: no such table"_s));
        QVERIFY(fails(u"DELETE FROM germplasm; COMMIT"_s, u"COMMIT is not needed"_s));
        QVERIFY(fails(u"PRAGMA foreign_keys = OFF"_s, u"setting"_s));
        QVERIFY(fails(u"PRAGMA user_version(9)"_s, u"setting"_s));
        QVERIFY(fails(u" /* nothing */ ; "_s, u"Type an SQL"_s));
        QCOMPARE(lines(), 2);
        QCOMPARE(db.runManually(u"PRAGMA table_info(plots)"_s, go, never).columns.first(), u"cid"_s);

        // Removing a table is reported.
        run = db.runManually(u"DROP TABLE media_files; CREATE TABLE mine (a)"_s, go, [](const Database::ManualRun &) { return false; });
        QVERIFY(run.structure.contains(u"table media_files (removed)"_s) && !run.structure.join(u' ').contains(u"mine"_s));
        QCOMPARE(db.runManually(u"SELECT * FROM media_files"_s, go, never).rows.size(), 0);

        // The text for a repeated reading cannot change anything, and the program can write afterwards.
        try { db.readManually(u"DELETE FROM germplasm"_s, go, [](const QVariantList &) {}); QFAIL("changed"); } catch (const Error &) {}
        QVERIFY(db.save(u"germplasm"_s, 0, {{u"designation"_s, u"M3"_s}}) > 0);
        QCOMPARE(lines(), 3);

        // Long commands can be stopped, also before they give a row.
        const QString numbers = u"WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n%1) "_s;
#ifdef HAVE_SYSTEM_SQLITE
        for (const QString &sql : {numbers.arg(QString()) + u"SELECT count(*) FROM n"_s,
                                   u"DELETE FROM germplasm; "_s + numbers.arg(QString()) + u"SELECT max(i) FROM n"_s}) {
            int calls = 0;
            try {
                db.runManually(sql, [&] { return ++calls < 5; }, [](const Database::ManualRun &) { return true; });
                QFAIL("not stopped");
            } catch (const Error &e) {
                QVERIFY(e.message().contains(u"Stopped."_s));
            }
        }
#endif
        QCOMPARE(lines(), 3);
        run = db.runManually(numbers.arg(u" WHERE i < 20000"_s) + u"SELECT i FROM n"_s, go, never);
        QVERIFY(run.moreRows && run.rows.size() == Database::rowLimit);
        QCOMPARE(rowsOf([&](const RowSink &sink) { db.readManually(run.lastQuery, go, sink); }).size(), 20000);
    }

    void sqlLog()
    {
        const QString trigger = u"CREATE TRIGGER t AFTER INSERT ON a BEGIN UPDATE a SET x = 1; DELETE FROM b; END"_s;
        QCOMPARE(splitSql(trigger + u"; SELECT 1"_s), (QStringList{trigger, u"SELECT 1"_s}));
        QCOMPARE(sqlWithValues(u"SELECT '?', ?, ?, ?, ?"_s, {u"O'Brien?"_s, 5, 2.5, QVariant()}),
                 u"SELECT '?', 'O''Brien?', 5, 2.5, NULL"_s);
        QCOMPARE(tidySql(u"\n    SELECT 1\n      FROM a\n  "_s), u"SELECT 1\n  FROM a"_s);
        QVERIFY(isReadingSql(u"with a as (select 1) select 1"_s) && !isReadingSql(u"WITH a AS (SELECT 1) DELETE FROM b"_s));

        QTemporaryDir dir;
        Database db(dir.filePath(u"a.sqlite"_s));
        db.sqlLog().clear();
        QVERIFY(db.sqlLog().records().empty());
        const qint64 id = db.save(u"germplasm"_s, 0, {{u"designation"_s, u"It's"_s}});
        db.deriveLines({id}, 50, u"F2"_s, u"F2"_s);
        const auto &records = db.sqlLog().records();
        const auto find = [&](const QString &start, qint64 times) {
            return std::any_of(records.cbegin(), records.cend(), [&](const SqlRecord &r) {
                return r.sql.simplified().startsWith(start) && r.times == times && r.error.isEmpty();
            });
        };
        QCOMPARE(records[0].rows, -1); // BEGIN
        db.runManually(u"UPDATE germplasm SET notes = 'a'"_s, [] { return true; }, [](const Database::ManualRun &) { return true; });
        QVERIFY(std::any_of(records.cbegin(), records.cend(), [](const SqlRecord &r) { return r.byUser && r.rows == 51; }));
        QVERIFY(find(u"BEGIN"_s, 1) && find(u"COMMIT"_s, 1) && find(u"INSERT INTO germplasm"_s, 1));
        QVERIFY(find(u"INSERT INTO germplasm"_s, 50)); // one entry for the same command
        QVERIFY(records.size() < 40);
        db.sqlLog().clear();
        for (int i = 0; i < 6000; ++i)
            db.nextCrossCode();
        QCOMPARE(records.size(), SqlLog::limit);
        QVERIFY(records.back().rows >= 0);
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
