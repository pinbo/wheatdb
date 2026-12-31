#pragma once

#include "chartdata.h"
#include "design.h"
#include "pedigree.h"
#include "search.h"
#include "sql.h"
#include "fieldmodel.h"
#include "tablereader.h"
#include "userdata.h"

#include <QHash>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

struct CrossRecord {
    QString crossCode;
    QString female;
    QString male;
    QString crossType;
    QString resultingDesignation;
    QString filialGeneration = QStringLiteral("F1");
    QString backcrossGeneration;
    int seedsHarvested = 0;
    QString notes;
};

struct TrialInfo {
    QString code;
    QString name;
    int harvestYear = 0;
    QString season;
    QString type;
    QString locationCode;
    QString locationName;
    QString environment = QStringLiteral("Field");
};


struct Trait {
    qint64 id = 0;
    QString code;
    QString name;
    QString unit;
    bool isText = false;
    QVariant min;
    QVariant max;
    double weight = 0; // in the selection index
    QString ontologyId; // in T3/BreedBase, such as CO_321:0001218

    bool outOfRange(double value) const;
};

struct ObservedValue {
    QVariant value;
    bool outlier = false;
};

// All plots of a trial with their current trait values.
struct TrialGrid {
    // plot id, barcode, entry, designation, pedigree, check, rep, block, range, pass, plot number
    Rows plots;
    QStringList extraColumns;           // kept from imported files
    QHash<qint64, QVariantMap> extras; // their values, by plot id
    QList<Trait> traits; // those with data in this trial
    QHash<std::pair<qint64, qint64>, ObservedValue> values; // key: plot id, trait id
};

struct AnalysisEntry {
    qint64 germplasmId = 0;
    QString designation;
    QString stage;
    bool check = false;
    int plots = 0;
    QString species;
    QList<double> means; // one per trait, NaN if not measured
};

struct Analysis {
    QList<Trait> traits;
    QList<Fit> fits; // one per trait
    QList<AnalysisEntry> entries;
    QList<double> efficiency; // of the field correction in %, one per trait, NaN without
    QList<QList<PlotValue>> trialMeans;   // per trait, the mean of an entry in a trial (the block), before they are combined
    QSet<std::pair<int, int>> trialChecks; // entry and trial where it was a check. Trials are numbered as asked for
    QStringList notes;
    int outliers = 0; // values left out
};

struct AnalysisModel {
    enum Terms { FromDesign, LinesOnly, Reps, RepsAndBlocks };
    Terms terms = FromDesign;
    FieldCorrection correction = FieldCorrection::None;
    std::function<bool(int, int)> progress = {}; // done, total; false stops the analysis
};
AnalysisModel::Terms termsOfDesign(const QString &design); // the experimental design of a trial

// Everything about one trait: the analysis of variance, and what the model says about each plot.
struct TraitAnalysis {
    struct Row {
        QString source;
        double df, ss, ms, f, p; // NaN if there is none
    };
    struct Plot {
        QString barcode, designation;
        int rep, range, pass;
        bool check;
        double value, fieldEffect, residual;
        double standardized; // residual in standard deviations
    };
    QList<Row> anova;                    // without field correction
    FieldFit field;                      // one trial with field correction
    double lsd = 0, correctedLsd = 0;
    QList<Plot> plots;                   // of one trial
    QStringList notes;
};

// Something in the data that may be a mistake.
struct DataIssue {
    enum Kind { OutOfRange, Unusual, MissingValues, SamePosition, Replication, SimilarNames };
    Kind kind;
    QString trial, plot, line, trait, value, problem;
    qint64 trialId = 0, plotId = 0, traitId = 0; // of a value that can be changed
    qint64 lineId = 0, otherLineId = 0;          // two lines that may be the same
    QString item, details;                       // to recognize it, once accepted

    static QString kindName(Kind kind);
};

// Two names that only differ in case, spaces, punctuation or O and 0 give the same text. Hyphens between
// numbers count, because A1-1 and A-11 are different selections.
QString plainName(const QString &designation);

// Sum of weight x standardised mean, NaN where a weighted trait is missing.
QList<double> selectionIndex(const Analysis &analysis);

// "F4" -> "F5", "BC1F1" -> "BC1F2", "DH0" -> "DH1". Unknown forms are returned unchanged.
QString nextGeneration(const QString &generation);

enum class MarkerMatch { Unknown, Unfavorable, Mixed, Favorable };
MarkerMatch matchAllele(const QString &call, const QString &favorable);

QString buildPedigree(const QString &female, const QString &male, const QString &crossType,
                      const QString &backcrossGeneration = {});

enum class PictureOf { Line, Plot, Trial, Row }; // Row: of a table of a generic database

struct Picture {
    qint64 id = 0;
    QString file;     // name in the folder of pictures
    QString original; // name when it was added
    QString date;     // yyyy-MM-dd, or empty
    QString note;
    bool ofPlot = false;
    QString line, plot, trial; // those that apply
    int year = 0;
    QString location;
};

struct NewPicture {
    PictureOf kind = PictureOf::Line;
    qint64 id = 0; // of the line, plot or trial
    QString file;
    QString date = {}; // if empty, from the camera or the file name
    QString note = {};
    QString table = {}; // of a row
};

class RowReader;

class Database {
public:
    // A generic database has only the tables that the user defines, see userTables().
    enum class Kind { Breeding, Generic };
    Kind kind() const { return m_kind; }
    using Progress = std::function<bool(int, int)>; // done, total; false stops
    static QString defaultPath();

    // Opens the database, creating it with the standard traits and markers if needed.
    explicit Database(const QString &path = defaultPath());
    // Switch to another file. If that fails, the current database stays open.
    void openExisting(const QString &path);
    void createNew(const QString &path, Kind kind = Kind::Breeding);
    // Copies everything with the pictures, then works in the copy. Returns how many files of pictures were missing.
    int saveAs(const QString &path, const Progress &progress = {});
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    QString path() const { return m_path; }

    void applySchema();
    QString backup(); // returns the path of the copy

    QString recordCross(const CrossRecord &cross); // returns the pedigree
    int importFieldBook(const QString &file, const TrialInfo &trial, QStringList *warnings = nullptr);
    // Imports a table with the column names of importFields(), and traits by code. With an id, all rows go
    // into that trial; otherwise into the trials named in the table, or in defaults. Existing plots are updated.
    struct ImportResult {
        int plots = 0;
        QStringList trials;
    };
    ImportResult importPlots(const Table &table, const QString &source, const TrialInfo &defaults, qint64 intoTrial = 0,
                             QStringList *warnings = nullptr, const QList<QVariantMap> &newTraits = {});
    // Everything in such a table that is wrong or worth a look, without importing it. importPlots() does the same
    // first, and throws an ImportError with the list if something must be fixed.
    QList<ImportProblem> checkPlots(const Table &table, const TrialInfo &defaults, qint64 intoTrial = 0,
                                    const QList<QVariantMap> &newTraits = {});
    // Imports a table with the column names of accessionFields(). Lines that are in the database get the
    // values they do not have yet; with overwrite, values in the file replace different ones as well.
    // Blank cells never change anything.
    struct AccessionResult {
        int added = 0;
        int existing = 0;
        int updated = 0;         // of the existing ones
        QStringList differences; // values that overwrite replaces and a merge keeps
    };
    AccessionResult importAccessions(const Table &table, const QString &source, bool overwrite,
                                     QStringList *warnings = nullptr);
    AccessionResult compareAccessions(const Table &table); // the same without changing anything
    // Imports trait values (columns named by trait code) into the plots with these barcodes, in any trial.
    // New traits that are in the table are added first. Rows with an unknown plot are skipped.
    struct PhenotypeResult {
        int plots = 0;
        int values = 0;
        int skipped = 0;
        QStringList trials;
    };
    PhenotypeResult importPhenotypes(const Table &table, const QString &source, const QList<QVariantMap> &newTraits,
                                     QStringList *warnings = nullptr);
    QList<ImportProblem> checkPhenotypes(const Table &table, const QList<QVariantMap> &newTraits); // see checkPlots()

    // The last import can be taken back, also after the program was closed.
    struct LastImport {
        QString what; // empty if there is none
        QString when;
        QStringList later; // changes made after it
    };
    LastImport lastImport();
    void undoLastImport(); // throws an Error if something later depends on the imported data

    // The extra information kept with plots, by column.
    struct KeptColumn {
        QString name;
        QString example;
        int values = 0;
        int numbers = 0; // of the values
    };
    QList<KeptColumn> keptColumns();
    // Makes kept columns the values of traits, given by code. A value stays with the plot as it is if the trait
    // needs a number and it is not one, or if the plot already has another value for the trait.
    struct KeptResult {
        int values = 0;
        int plots = 0;
        int stayed = 0;
    };
    KeptResult keptToTraits(const QHash<QString, QString> &traitOf, const QList<QVariantMap> &newTraits,
                            QStringList *warnings = nullptr);
    struct PlotPlace {
        qint64 id = 0;
        QString trial;
    };
    QHash<QString, PlotPlace> plotPlaces(); // by barcode
    int importKasp(const QString &file, QStringList *warnings = nullptr);
    enum class PlotOrder { Field, PlotNumber, Entry };
    // Everything a label can show, for a trial, or for the subset if the id is 0.
    Table labelData(qint64 trialId, PlotOrder order = PlotOrder::Field);

    // Lists for the tables. The first value of each row is the record id.
    // The long ones pass on every matching row, one at a time.
    void germplasm(const RowSink &sink, const QString &search, const QString &stage = {}, const QString &status = {});
    void crosses(const RowSink &sink, const QString &search);
    void inventory(const RowSink &sink, const QString &search, bool hideDepleted);
    void markerCalls(const RowSink &sink, const QString &search); // sorted by line
    void history(const RowSink &sink, const QString &search);
    Rows germplasm(const QString &search, const QString &stage = {}, const QString &status = {});
    Rows markersCalled(const QString &search); // name and favorable allele of the markers in markerCalls
    Rows trials();
    Rows locations();
    Rows locationList(); // as shown in the Locations tab
    Rows traitList();
    Rows markerList();

    // Everything about one line.
    Rows progeny(qint64 germplasmId);
    Rows performance(qint64 germplasmId);
    struct LineUse {
        QString trials, traits; // codes, with commas between
    };
    QHash<qint64, LineUse> lineUse(); // of all lines that were in a trial
    // One row for each line and trial: trial id, designation, year, trial, location, plots, then the mean of each
    // trait without outliers.
    struct LineTrials {
        QList<Trait> traits;
        Rows rows;
        qint64 lines = 0, trials = 0, plots = 0;
    };
    LineTrials lineTrials(const QList<qint64> &germplasmIds);
    Rows lineCrosses(qint64 germplasmId); // code, female, male, type, date, result
    Rows lineHistory(qint64 germplasmId); // time, action, details
    qint64 lineOfPlot(qint64 plotId);
    int setCheck(qint64 trialId, qint64 germplasmId, bool check); // all plots of the line in the trial, returns how many
    Rows genotypes(qint64 germplasmId);
    Rows seedOf(qint64 germplasmId);
    Rows seedTransactions(qint64 seedLotId);

    QStringList designations();
    QList<Trait> traits();
    qint64 germplasmId(const QString &designation); // 0 if there is none
    PedigreeGraph pedigrees();
    QList<qint64> entriesOf(qint64 trialId);
    QString nextCrossCode();
    QString nextLotBarcode();

    // Generic editing. An id of 0 inserts. Every change goes to the history.
    QVariantMap record(const QString &table, qint64 id);
    qint64 save(const QString &table, qint64 id, const QVariantMap &values);
    void remove(const QString &table, qint64 id);

    qint64 saveLocation(qint64 id, QVariantMap values);
    int importLocations(const QString &file); // new and updated locations
    void setStage(const QList<qint64> &germplasmIds, const QString &stage, const QString &status);
    int deriveLines(const QList<qint64> &parentIds, int perParent, const QString &generation,
                    const QString &stage);

    qint64 createTrial(const TrialInfo &trial, const DesignSpec &design,
                       const QList<qint64> &entryIds);
    TrialInfo trialInfo(qint64 trialId);
    TrialGrid trialGrid(qint64 trialId);
    void setObservation(qint64 plotId, qint64 traitId, const QString &text);
    void setOutlier(qint64 plotId, qint64 traitId, bool outlier);

    // Likely mistakes in these trials, and lines of the whole database with nearly the same name. Without those
    // that were accepted.
    QList<DataIssue> dataIssues(const QList<qint64> &trialIds, bool names = true);
    QString issueHint(const QStringList &trialCodes); // to show after an import, empty without issues
    void acceptIssues(const QList<DataIssue> &issues); // they are right, and not listed again unless they change
    // Moves everything of one line to another, and removes it. Its name becomes a synonym. Returns what was done.
    QString mergeLines(qint64 keepId, qint64 removeId);

    // Finding plots or lines. The result stays until the next search.
    QList<SearchField> searchFields(bool withDataOnly = false); // leaves out traits and markers without data
    QStringList searchSuggestions(const SearchField &field); // values in use
    struct SearchResult {
        bool lines = false;
        qint64 plotCount = 0, lineCount = 0, trialCount = 0;
        QList<Trait> traits;                       // those with values
        QList<std::pair<qint64, QString>> markers; // those in the conditions
        QStringList description;
        QStringList unknown;  // entries of a list that are not in the database
        bool byValue = false; // plots were chosen by their own trait values
    };
    SearchResult search(const Search &search);
    // Rows with these columns, then one for each marker and trait. Outliers are left out.
    // Plots: trial, year, location, barcode, plot number, entry, designation, pedigree, stage, check, rep, block,
    // range, pass. Lines: designation, pedigree, generation, stage, status, plots, trials, and means of traits.
    static constexpr int plotColumns = 14, lineColumns = 7;
    void foundRows(const SearchResult &found, const RowSink &sink);
    QList<qint64> foundLines(const SearchResult &found, const QList<qint64> *ids = nullptr);

    // Plots that analysis, charts and labels can be limited to: all found, or those of the rows with these ids.
    struct Subset {
        qint64 plots = 0;
        QString description;
        bool byValue = false;
    };
    void setSubset(const SearchResult &found, const QList<qint64> *ids = nullptr);
    const Subset &subset() const { return m_subset; }
    QSet<qint64> subsetTrials();

    // Of all traits, or only of those given.
    Analysis analyse(const QList<qint64> &trialIds, const QList<qint64> &traitIds = {}, bool subsetOnly = false,
                     const AnalysisModel &model = {});
    TraitAnalysis analyseTrait(const QList<qint64> &trialIds, qint64 traitId, bool subsetOnly = false,
                               const AnalysisModel &model = {});
    // For other programs: one row per plot without outliers. The first row has the column names; the traits
    // follow the last fixed column, pass.
    void plotTable(const QList<qint64> &trialIds, const RowSink &sink, bool subsetOnly = false);
    QList<Trait> measuredTraits(const QList<qint64> &trialIds, bool subsetOnly = false); // numeric, with values in these trials
    // Plots with their numeric values of these traits. Values marked as outliers are left out and counted.
    QList<ChartRecord> chartRecords(const QList<qint64> &trialIds, const QList<qint64> &traitIds, int *outliers = nullptr,
                                    bool subsetOnly = false);

    // Pictures are files in a folder beside the database. Those of a line or a trial include those of its plots.
    // Removed ones are moved to a folder inside it, so that backups still find them.
    QString pictureFolder() const;
    QString pictureFile(const QString &name) const; // full path, empty if it is missing
    QList<Picture> pictures(PictureOf kind, qint64 id, const QString &table = {}); // the table of a row
    QHash<qint64, int> linePictures(); // number by line, with those of its plots
    QHash<qint64, int> plotPictures(qint64 trialId);
    struct AddedPictures {
        int added = 0, duplicates = 0;
        QStringList problems;
    };
    AddedPictures addPictures(const QList<NewPicture> &pictures, const Progress &progress = {});
    void changePicture(qint64 id, const QString &date, const QString &note);
    void removePictures(const QList<qint64> &ids);
    // For a table of a generic database: whether its rows can have pictures, how many they have, and the names in the
    // key columns by which the files of pictures are matched to rows.
    bool canHavePictures(const QString &table);
    QHash<qint64, int> rowPictures(const QString &table);
    QHash<QString, qint64> rowNames(const UserTable &table); // -1 if several rows have the name

    qint64 addSeedLot(const QVariantMap &values, double weight);
    void adjustSeed(qint64 seedLotId, double change, const QString &reason);

    // The tables of a generic database, also those made with SQL commands. Rows are found by their number (rowid).
    QStringList userTables();
    UserTable userTable(const QString &name);
    qint64 userRowCount(const QString &table);
    void createUserTable(const UserTable &table);
    void changeUserTable(const QString &name, const UserTable &table); // keeps the rows, or throws an Error if they do not fit
    void deleteUserTable(const QString &name);
    void userRows(const UserTable &table, const RowSink &sink); // the number, then the values
    QVariantList userRow(const UserTable &table, qint64 id);
    qint64 saveUserRow(const UserTable &table, qint64 id, const QVariantList &values); // an id of 0 adds a row
    void deleteUserRows(const UserTable &table, const QList<qint64> &ids);
    // Imports a file whose columns have the names of the table's. The table is made if there is none with its name, and
    // columns it does not have yet are added. Rows with a known key are updated, and blank cells change nothing.
    struct UserImportResult {
        int added = 0, updated = 0, unchanged = 0;
        QStringList newColumns;
    };
    UserImportResult importUserRows(const Table &file, const UserTable &table, const QString &source);
    QList<ImportProblem> checkUserRows(const Table &file, const UserTable &table); // everything that prevents it

    // Data for charts, analyses, R and the assistant: the tables, and views made with SQL commands.
    QStringList dataSources();
    QList<DataColumn> dataColumns(const QString &table, bool chosenRows);
    qint64 dataRowCount(const QString &table, bool chosenRows);
    UserData userData(const DataChoice &choice, const QStringList &columns);
    void chooseRows(const QString &table, const QList<qint64> &ids); // kept until the database is closed
    QString chosenTable() const { return m_chosenTable; }            // empty if no rows are chosen
    DataChoice &dataChoice() { return m_choice; }

    // Finding rows of a table by conditions. Views have no numbered rows, so they cannot be searched.
    struct TableSearch {
        UserTable table;
        QString where; // for SQL, with these values
        QVariantList values;
        qint64 count = 0, all = 0;
        QStringList unknown; // entries of lists that are not in the table
    };
    QList<SearchField> tableSearchFields(const UserTable &table);
    QStringList tableSuggestions(const QString &table, const SearchField &field); // values in use
    TableSearch searchTable(const Search &search);
    void foundTableRows(const TableSearch &found, const RowSink &sink); // the number, then the values

    SqlLog &sqlLog() { return m_log; }
    Rows tableColumns(); // table, column and type

    // Commands typed by the user. Reading needs nothing else. From the first command that changes something,
    // the rest runs in a transaction, and keep decides whether the changes stay. Before the first change
    // after opening a database, a backup is saved. Everything is undone after an error.
    struct ManualRun {
        QString lastQuery;      // the last command that gave rows
        QStringList columns;    // and its result
        Rows rows;              // at most rowLimit
        bool moreRows = false;
        bool canReadAgain = false; // with readManually, as nothing was changed
        int commands = 0; // run
        qint64 changedRows = 0; // including those changed by triggers and links between tables
        QStringList structure;  // tables and other objects removed or changed
        bool changes = false;
        bool kept = false;
        QString backup;         // if one was saved
        double ms = 0;
    };
    static constexpr qsizetype rowLimit = 5000;
    using KeepGoing = std::function<bool()>; // called often, false stops the command
    ManualRun runManually(const QString &script, const KeepGoing &keepGoing,
                          const std::function<bool(const ManualRun &)> &keep);
    // Cannot change anything. The columns are passed on before the first row, also if there is none.
    void readManually(const QString &sql, const KeepGoing &keepGoing, const RowSink &sink,
                      const std::function<void(const QStringList &)> &columns = {});

private:
    // Returns the columns. Stops reading when sink returns false.
    QStringList manualStep(const QString &sql, const KeepGoing &keepGoing,
                           const std::function<bool(const QVariantList &)> &sink,
                           const std::function<void(const QStringList &)> &columnSink = {});
    QHash<QString, QString> structure(); // commands that made the tables and other objects, by name
    static QVariantList rowOf(const QSqlQuery &query, int columns);
    QSqlQuery run(const QString &sql, const QVariantList &values = {}, qint64 *logged = nullptr);
    QVariant scalar(const QString &sql, const QVariantList &values = {});
    Rows select(const QString &sql, const QVariantList &values = {});
    void each(const QString &sql, const QVariantList &values, const RowSink &sink);
    void transaction(const std::function<void()> &body); // may be nested
    // A transaction that records what it changes, for undoLastImport(). It must write to the change log.
    void importTransaction(const std::function<void()> &body);
    void watchTable(const QString &table); // for importTransaction()
    void noteStructure(const QString &table, const QString &column = {}); // made by the running import
    void forgetImport(const QString &table = {}); // the last one cannot be undone any more, if it changed this table
    enum class Mode { OpenOrCreate, Existing, New };
    void open(const QString &path, Mode mode, Kind newKind = Kind::Breeding);
    void makeGenericSchema();
    struct UserImport;
    UserImport readUserRows(const Table &file, const UserTable &table);
    void migrate(bool existing);
    void log(const QString &action, const QString &item, const QString &details = {});
    QStringList takePictures(const QString &condition, const QVariant &value); // removes the records, returns the files
    void putAway(const QStringList &files); // those without a record
    QString pictureTable() const { return m_kind == Kind::Generic ? QStringLiteral("wheatdb_pictures") : QStringLiteral("pictures"); }
    void forgetLostPictures(); // of rows that an SQL command deleted
    bool hasPictureTable(); // a generic database gets it with the first picture
    int copyPictures(const QString &database, const Progress &progress, QStringList *written);
    int storeValues(qint64 plotId, const Table &table, qsizetype row, const QList<Trait> &traits, bool firstRow,
                    QStringList *warnings);
    void checkTraits(const RowReader &row, const Table &table, const QList<Trait> &traits, QList<ImportProblem> &problems);
    QList<Trait> traitsOf(const Table &table, const QList<QVariantMap> &newTraits); // with those not stored yet
    AccessionResult readAccessions(const Table &table, bool overwrite, bool write, QStringList *warnings);
    QVariant findOrAddLocation(const QString &name, QStringList *warnings);
    QVariant locationId(const QString &code, const QString &name, const QString &environment);

    QString m_path;
    Kind m_kind = Kind::Breeding;
    QStringList m_watched; // triggers of the running import
    QString m_connection;
    QSqlDatabase m_db;
    bool m_inTransaction = false;
    bool m_waiting = false; // a command typed by the user is running, or waits for an answer
    QString m_backedUp;     // path of the database backed up before a change by hand
    struct TrialData;
    QList<TrialData> trialData(const QList<qint64> &trialIds, const QList<qint64> &traitIds, bool subsetOnly,
                               AnalysisModel::Terms terms, Analysis &result);
    SqlLog m_log;
    Subset m_subset;
    DataChoice m_choice;
    QString m_chosenTable;
};

QStringList foundColumns(const Database::SearchResult &found); // of the rows without the id
