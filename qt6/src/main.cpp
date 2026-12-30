#include "database.h"
#include "labels.h"
#include "mainwindow.h"
#include "settings.h"

#include <QApplication>
#include <QIcon>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QMessageBox>
#include <QTextStream>

#include <memory>

using namespace Qt::StringLiterals;

namespace {

constexpr auto usage = R"(usage: WheatDB [command] [options]

Wheat Breeding Database. With no command, the desktop app opens.

commands:
  gui           Open the desktop app
  init          Create master_wheat.sqlite with the schema, traits and markers
  backup        Save a timestamped copy of the database
  import-trial  Import an Excel/CSV field book
  import-kasp   Import KASP/SNP genotyping calls
  labels        Create a barcode label PDF for a trial

Commands use ~/BreedingDB/master_wheat.sqlite unless --db names another file.
Run "WheatDB <command> --help" for the options of a command.
)";

int runGui(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(u"WheatDB"_s);
    QApplication::setStyle(u"Fusion"_s);
#ifndef Q_OS_MACOS // there the application bundle has the icon
    QApplication::setWindowIcon(QIcon(u":/icon/wheatdb.png"_s));
#endif
    try {
        // Continue with the database used last.
        const QString last = recentDatabases().value(0, Database::defaultPath());
        QString problem;
        std::unique_ptr<Database> db;
        if (last != Database::defaultPath()) {
            try {
                if (!QFileInfo::exists(last))
                    throw Error(u"%1 was not found. Its drive may not be connected."_s.arg(last));
                db = std::make_unique<Database>(last);
            } catch (const std::exception &e) {
                problem = QString::fromUtf8(e.what());
            }
        }
        if (!db)
            db = std::make_unique<Database>();
        MainWindow window(*db);
        window.show();
        if (!problem.isEmpty()) {
            QMessageBox::warning(&window, u"WheatDB"_s, problem + u"\n\nThe default database was opened instead:\n"_s
                                                            + db->path());
        }
        return app.exec();
    } catch (const std::exception &e) {
        QMessageBox::critical(nullptr, u"WheatDB"_s, QString::fromUtf8(e.what()));
        return 1;
    }
}

QString required(const QCommandLineParser &parser, const QString &option)
{
    if (!parser.isSet(option))
        throw Error(u"--%1 is required (see --help)"_s.arg(option));
    return parser.value(option);
}

QString onlyArgument(const QCommandLineParser &parser, const QString &name)
{
    if (parser.positionalArguments().size() != 1)
        throw Error(u"Expected exactly one %1 (see --help)"_s.arg(name));
    return parser.positionalArguments().constFirst();
}

void needBreeding(const Database &db)
{
    if (db.kind() != Database::Kind::Breeding)
        throw Error(u"%1 is a generic database. This command needs a breeding database."_s.arg(db.path()));
}

int runCommand(const QString &command, QStringList arguments)
{
    QTextStream out(stdout);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({u"db"_s, u"Database file (default: %1)"_s.arg(Database::defaultPath()), u"file"_s,
                      Database::defaultPath()});
    arguments.removeAt(1); // the command itself

    if (command == "init"_L1) {
        parser.process(arguments);
        Database db(parser.value(u"db"_s));
        db.applySchema();
        out << "[OK] Database initialized with standard wheat traits & markers at: " << db.path() << '\n';
    } else if (command == "backup"_L1) {
        parser.process(arguments);
        if (!QFileInfo::exists(parser.value(u"db"_s)))
            throw Error(u"Database not found at %1. Run 'init' first."_s.arg(parser.value(u"db"_s)));
        Database db(parser.value(u"db"_s));
        out << "[OK] Safe online backup saved to: " << db.backup() << '\n';
    } else if (command == "import-trial"_L1) {
        parser.addPositionalArgument(u"file"_s, u"Path to .xlsx, .xls or .csv field book"_s);
        parser.addOptions({
            {u"code"_s, u"Unique trial code, e.g. 2026_AYT_LOC1 (required)"_s, u"code"_s},
            {u"name"_s, u"Trial description (required)"_s, u"name"_s},
            {u"year"_s, u"Harvest year (required)"_s, u"year"_s},
            {u"season"_s, u"Season label"_s, u"season"_s, u"Winter 2025-2026"_s},
            {u"type"_s, u"Trial type"_s, u"type"_s, u"Yield Trial"_s},
            {u"loc-code"_s, u"Location code (required)"_s, u"code"_s},
            {u"loc-name"_s, u"Location name (required)"_s, u"name"_s},
        });
        parser.process(arguments);
        const QString file = onlyArgument(parser, u"file"_s);
        TrialInfo trial;
        trial.code = required(parser, u"code"_s);
        trial.name = required(parser, u"name"_s);
        bool ok = false;
        trial.harvestYear = required(parser, u"year"_s).toInt(&ok);
        if (!ok)
            throw Error(u"--year must be a whole number"_s);
        trial.season = parser.value(u"season"_s);
        trial.type = parser.value(u"type"_s);
        trial.locationCode = required(parser, u"loc-code"_s);
        trial.locationName = required(parser, u"loc-name"_s);
        Database db(parser.value(u"db"_s));
        needBreeding(db);
        QStringList warnings;
        const int count = db.importFieldBook(file, trial, &warnings);
        for (const QString &w : std::as_const(warnings))
            QTextStream(stderr) << "warning: " << w << '\n';
        out << "[OK] Imported " << count << " plots into " << trial.code << '\n';
    } else if (command == "import-kasp"_L1) {
        parser.addPositionalArgument(u"file"_s, u"Path to KASP .csv, .xlsx or .xls"_s);
        parser.process(arguments);
        const QString file = onlyArgument(parser, u"file"_s);
        Database db(parser.value(u"db"_s));
        needBreeding(db);
        QStringList warnings;
        const int count = db.importKasp(file, &warnings);
        for (const QString &w : std::as_const(warnings))
            QTextStream(stderr) << "warning: " << w << '\n';
        out << "[OK] Imported " << count << " KASP marker calls\n";
    } else if (command == "labels"_L1) {
        parser.addPositionalArgument(u"trial_code"_s, u"Trial code to print"_s);
        parser.addOptions({
            {u"thermal"_s, u"Labels for a 2x1 inch roll instead of a sheet"_s},
            {u"design"_s, u"A design saved in the app"_s, u"name"_s},
            {u"replace"_s, u"Replace a script or data file that was changed"_s},
            {{u"o"_s, u"output"_s}, u"Output PDF filename"_s, u"pdf"_s, u"trial_labels.pdf"_s},
        });
        parser.process(arguments);
        const QString code = onlyArgument(parser, u"trial_code"_s);
        const QString pdf = parser.value(u"output"_s);
        Database db(parser.value(u"db"_s));
        needBreeding(db);
        LabelDesign design = LabelDesign::standard();
        if (parser.isSet(u"design"_s)) {
            const QJsonObject saved = savedChoices(u"labelDesigns"_s);
            const QString name = parser.value(u"design"_s);
            if (!saved.contains(name))
                throw Error(u"There is no label design named %1."_s.arg(name));
            design = LabelDesign::fromJson(saved[name].toObject());
        } else if (parser.isSet(u"thermal"_s)) {
            design.sheet = false;
            design.width = 2;
            design.qrSize = 0.5;
        }
        qint64 trialId = 0;
        for (const QVariantList &t : db.trials()) {
            if (t[1].toString() == code)
                trialId = t[0].toLongLong();
        }
        if (!trialId)
            throw Error(u"There is no trial %1."_s.arg(code));
        const Table data = db.labelData(trialId);
        const LabelFiles files(design, code, data, pdf);
        if (const QStringList old = files.changedFiles(); !old.isEmpty() && !parser.isSet(u"replace"_s))
            throw Error(u"%1 exists with other content. Use --replace, or another output name."_s.arg(old.join(u", "_s)));
        files.write();
        out << "[OK] Generated " << data.rows.size() << " labels: " << files.pdf << ", " << files.script << ", "
            << files.data << '\n';
    } else {
        const bool help = command == "--help"_L1 || command == "-h"_L1;
        QTextStream(help ? stdout : stderr) << usage;
        return help ? 0 : 2;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2 || qstrcmp(argv[1], "gui") == 0)
        return runGui(argc, argv);

    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(u"WheatDB"_s);
    try {
        return runCommand(QString::fromLocal8Bit(argv[1]), app.arguments());
    } catch (const std::exception &e) {
        QTextStream(stderr) << "error: " << QString::fromUtf8(e.what()) << '\n';
        return 1;
    }
}
