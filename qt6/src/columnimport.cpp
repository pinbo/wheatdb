#include "columnimport.h"

#include "dialogs.h"
#include "problemsdialog.h"
#include "settings.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

// Uses of a column: "field:<key>", "trait:<code>", or one of these.
const QString useKeep = u"keep"_s;
const QString useIgnore = u"ignore"_s;
const QString useNew = u"new"_s;
const QString askNew = u"ask"_s; // opens the form for a new trait
const QString useMixed = u"mixed"_s; // the days of a series have different uses
const QString fieldPrefix = u"field:"_s;
const QString traitPrefix = u"trait:"_s;

QString choicesGroup(ColumnImportDialog::Kind kind)
{
    return kind == ColumnImportDialog::Accessions ? u"accessionColumns"_s : u"phenotypeColumns"_s;
}

} // namespace

ColumnImportDialog::ColumnImportDialog(Database &db, Kind kind, QWidget *parent)
    : QDialog(parent), m_db(db), m_kind(kind)
{
    setWindowTitle(kind == Accessions   ? u"Import Accession Information"_s
                   : kind == Phenotypes ? u"Import Phenotypes"_s : u"Make Traits from Kept Columns"_s);
    resize(900, 620);
    if (kind == Accessions) {
        m_fields = accessionFields();
    } else if (kind == Phenotypes) {
        for (const ImportField &field : importFields()) {
            if (field.key == "plot_barcode"_L1)
                m_fields << field;
        }
        m_fields[0].label = u"Plot name (barcode)"_s;
    }
    if (!m_fields.isEmpty())
        m_mainField = m_fields[0].key;
    attempt(this, u"Database Error"_s, [this] {
        if (m_kind != Accessions)
            m_traits = m_db.traits();
        if (m_kind == Phenotypes)
            m_places = m_db.plotPlaces();
        m_newTraits.setKnown(m_traits);
    });

    auto *intro = new QLabel(kind == Accessions
        ? u"Reads details of lines, such as a T3 accession file. If lines are already in the database, "
          u"you are asked whether to merge or overwrite."_s
        : kind == Kept
        ? u"These columns were kept with the plots when trials were imported. Only traits can be used in field maps, "
          u"charts and analyses. Choose which columns become traits. Their values move to the traits."_s
        : u"Reads trait values, such as a T3 phenotype file, and adds them to the plots with the same names. "
          u"One file can hold plots of several trials."_s);
    intro->setWordWrap(true);

    m_file = new QLineEdit;
    m_file->setReadOnly(true);
    m_file->setPlaceholderText(u"Choose an .xlsx, .xls or .csv file, or drag it here"_s);
    auto *browse = new QPushButton(u"Browse..."_s);
    browse->setAutoDefault(false);
    connect(browse, &QPushButton::clicked, this, &ColumnImportDialog::pickFile);
    m_sheet = new QComboBox;
    m_sheet->setMinimumWidth(120);
    connect(m_sheet, &QComboBox::activated, this, &ColumnImportDialog::load);
    m_headerRow = new QSpinBox;
    m_headerRow->setRange(1, 1000);
    m_headerRow->setToolTip(u"Rows above this one are skipped, such as a title."_s);
    connect(m_headerRow, &QSpinBox::valueChanged, this, &ColumnImportDialog::load);
    auto *fileBox = new QWidget;
    fileBox->setVisible(kind != Kept);
    auto *fileRow = new QHBoxLayout(fileBox);
    fileRow->setContentsMargins(0, 0, 0, 0);
    fileRow->addWidget(new QLabel(u"File:"_s));
    fileRow->addWidget(m_file, 1);
    fileRow->addWidget(browse);
    fileRow->addWidget(new QLabel(u"Sheet:"_s));
    fileRow->addWidget(m_sheet);
    fileRow->addWidget(new QLabel(u"Column names in row:"_s));
    fileRow->addWidget(m_headerRow);

    m_columns = new QTableWidget(0, 3);
    m_columns->setHorizontalHeaderLabels({kind == Kept ? u"Column"_s : u"Column in the file"_s, u"Example"_s, u"Use as"_s});
    m_columns->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_columns->setSelectionMode(QAbstractItemView::NoSelection);
    m_columns->verticalHeader()->hide();
    m_columns->verticalHeader()->setDefaultSectionSize(30);
    m_columns->setColumnWidth(0, 330);
    m_columns->setColumnWidth(1, kind == Kept ? 200 : 150);
    m_columns->horizontalHeader()->setStretchLastSection(true);

    m_everyDay = new QCheckBox(u"List each day of a series on its own line"_s);
    m_everyDay->hide();
    connect(m_everyDay, &QCheckBox::toggled, this, &ColumnImportDialog::showColumns);

    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_buttons->button(QDialogButtonBox::Ok)->setText(kind == Kept ? u"Make Traits"_s : u"Import"_s);
    m_check = m_buttons->addButton(u"Check File"_s, QDialogButtonBox::ActionRole);
    m_check->setAutoDefault(false);
    m_check->setVisible(kind == Phenotypes);
    m_check->setToolTip(u"Lists everything to fix or to look at, without importing"_s);
    connect(m_check, &QPushButton::clicked, this, [this] { check(true); });
    connect(m_buttons, &QDialogButtonBox::accepted, this, &ColumnImportDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(fileBox);
    layout->addWidget(m_columns, 1);
    layout->addWidget(m_everyDay);
    layout->addWidget(m_status);
    layout->addWidget(m_buttons);
    if (kind == Kept) {
        attempt(this, u"Database Error"_s, [this] {
            QList<QVariant> examples;
            for (const auto &column : m_db.keptColumns()) {
                if (column.values == 0)
                    continue;
                m_kept.insert(column.name, column);
                m_table.columns << column.name;
                examples << u"%1  (%2 values)"_s.arg(column.example).arg(column.values);
            }
            m_table.rows << examples;
            m_table.fileRows << 1;
        });
        suggestUses();
        showColumns();
        return;
    }
    updateStatus();
    acceptFiles(this, kind == Accessions ? u"Drop the accession file here"_s : u"Drop the phenotype file here"_s, oneSpreadsheet(),
                [this](const QStringList &files) { openFile(files.constFirst()); });
}

void ColumnImportDialog::pickFile()
{
    const QString last = appSettings().value(u"importFolder"_s).toString();
    const QString path = QFileDialog::getOpenFileName(
        this, m_kind == Accessions ? u"Select Accession File"_s : u"Select Phenotype File"_s, last, spreadsheetFilter());
    if (!path.isEmpty())
        openFile(path);
}

bool ColumnImportDialog::openFile(const QString &path)
{
    QStringList sheets;
    if (!attempt(this, u"File Error"_s, [&] { sheets = sheetNames(path); }))
        return false;
    appSettings().setValue(u"importFolder"_s, QFileInfo(path).absolutePath());
    m_file->setText(path);
    m_sheet->clear();
    m_sheet->addItems(sheets);
    m_sheet->setEnabled(sheets.size() > 1);
    {
        const QSignalBlocker blocker(m_headerRow);
        try {
            m_headerRow->setValue(likelyHeaderRow(path, m_sheet->currentText()));
        } catch (const Error &) {
            m_headerRow->setValue(1); // load() reports the problem
        }
    }
    return load();
}

bool ColumnImportDialog::load()
{
    m_table = {};
    m_uses.clear();
    m_newTraits.clear();
    const bool ok = !m_file->text().isEmpty() && attempt(this, u"File Error"_s, [this] {
        m_table = readTable(m_file->text(), m_sheet->currentText(), m_headerRow->value());
    });
    suggestUses();
    showColumns();
    return ok;
}

bool ColumnImportDialog::check(bool always)
{
    return checkImport(this, QFileInfo(m_file->text()).fileName(), always, [this] { return m_db.checkPhenotypes(table(), newTraits()); }, [this] {
        const QHash<QString, QString> before = m_uses;
        Table table;
        if (!attempt(this, u"File Error"_s, [&] { table = readTable(m_file->text(), m_sheet->currentText(), m_headerRow->value()); }))
            return false;
        m_table = table;
        m_uses.clear();
        m_newTraits.clearProposals();
        suggestUses();
        for (const QString &column : std::as_const(m_table.columns)) {
            if (!before.contains(column))
                continue;
            if (before[column] == useNew)
                m_newTraits.propose(column, isText(column));
            m_uses.insert(column, before[column]);
        }
        showColumns();
        return m_buttons->button(QDialogButtonBox::Ok)->isEnabled();
    });
}

// From the choices made last time, or else from the column names.
void ColumnImportDialog::suggestUses()
{
    const QJsonObject remembered = m_kind == Kept ? QJsonObject() : savedChoices(choicesGroup(m_kind));
    const ImportTemplate guess = suggestTemplate(m_table.columns, m_traits, m_fields);
    QSet<QString> taken;
    const auto assign = [&](const QString &column, const QString &use) {
        if (m_kind == Kept && use.startsWith(traitPrefix) && isText(column))
            return; // texts that stayed when the numbers became trait values
        if (use.startsWith(fieldPrefix) || use.startsWith(traitPrefix)) {
            if (taken.contains(use))
                return;
            taken.insert(use);
        }
        m_uses.insert(column, use);
    };
    const auto exists = [&](const QString &use) {
        if (use.startsWith(traitPrefix))
            return std::any_of(m_traits.cbegin(), m_traits.cend(),
                               [&](const Trait &t) { return traitPrefix + t.code == use; });
        return use == useKeep || use == useIgnore
            || std::any_of(m_fields.cbegin(), m_fields.cend(),
                           [&](const ImportField &f) { return fieldPrefix + f.key == use; });
    };
    for (const QString &column : std::as_const(m_table.columns)) {
        if (const QString use = remembered[column].toString(); exists(use))
            assign(column, use);
    }
    for (const ImportField &field : std::as_const(m_fields)) {
        const QString column = guess.columns.value(field.key);
        if (!column.isEmpty() && !m_uses.contains(column))
            assign(column, fieldPrefix + field.key);
    }
    for (const QString &column : std::as_const(m_table.columns)) {
        if (m_uses.contains(column))
            continue;
        if (const QString code = guess.others.value(column); !code.isEmpty())
            assign(column, traitPrefix + code);
        if (m_uses.contains(column))
            continue;
        const TraitColumn read = readTraitColumn(column);
        if (m_kind == Accessions || read.ontologyId.isEmpty()) {
            m_uses.insert(column, m_kind == Phenotypes ? useIgnore : useKeep);
        } else if (!read.series.isEmpty()) {
            m_uses.insert(column, useKeep); // there can be hundreds, which would fill all lists of traits
        } else if (m_kind == Kept && isText(column)) {
            m_uses.insert(column, useKeep);
        } else {
            m_newTraits.propose(column, isText(column));
            m_uses.insert(column, useNew);
        }
    }
}

bool ColumnImportDialog::isText(const QString &column) const
{
    if (m_kind == Kept) { // a few texts among numbers can stay with the plots
        const Database::KeptColumn kept = m_kept.value(column);
        return kept.numbers * 2 < kept.values;
    }
    return mostlyText(m_table, column);
}

void ColumnImportDialog::showColumns()
{
    m_everyDay->setVisible(m_everyDay->isChecked() || columnLines(m_table.columns, true).size() < m_table.columns.size());
    const QList<ColumnLine> lines = columnLines(m_table.columns, !m_everyDay->isChecked());
    m_columns->setRowCount(0);
    m_columns->setRowCount(int(lines.size()));
    for (int line = 0; line < m_columns->rowCount(); ++line) {
        const QStringList &columns = lines[line].columns;
        const qsizetype first = m_table.columns.indexOf(columns[0]);
        QString example;
        for (qsizetype r = 0; r < m_table.rows.size() && example.isEmpty(); ++r)
            example = cellText(m_table.rows[r][first]);
        auto *name = new QTableWidgetItem(lines[line].label);
        name->setToolTip(columns.size() == 1 ? columns[0] : columns[0] + u"\n...\n"_s + columns.last());
        m_columns->setItem(line, 0, name);
        m_columns->setItem(line, 1, new QTableWidgetItem(example.isEmpty() ? u"(no values)"_s : example));
        auto *use = new QComboBox;
        use->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        fillUses(use, columns);
        connect(use, &QComboBox::activated, this, [this, use, columns] { chooseUse(use, columns); });
        m_columns->setCellWidget(line, 2, use);
    }
    updateStatus();
}

void ColumnImportDialog::fillUses(QComboBox *combo, const QStringList &columns)
{
    combo->clear();
    if (m_kind != Kept)
        combo->addItem(u"Leave out"_s, useIgnore);
    combo->addItem(m_kind == Kept         ? u"Leave as it is (not a trait)"_s
                   : m_kind == Accessions ? u"Keep as extra information"_s : u"Keep with the plots (not a trait)"_s, useKeep);
    combo->insertSeparator(combo->count());
    const QString &column = columns[0];
    if (columns.size() > 1) {
        const auto kindOf = [this](const QString &c) {
            const QString use = m_uses.value(c);
            return use.startsWith(traitPrefix) ? useNew : use;
        };
        combo->addItem(u"A trait for each of the %1 columns"_s.arg(columns.size()), useNew);
        const bool same = std::all_of(columns.cbegin(), columns.cend(), [&](const QString &c) { return kindOf(c) == kindOf(column); });
        if (!same)
            combo->addItem(u"Different uses, see each line"_s, useMixed);
        combo->setCurrentIndex(combo->findData(same ? kindOf(column) : useMixed));
        return;
    }
    for (const ImportField &field : std::as_const(m_fields))
        combo->addItem(field.label, fieldPrefix + field.key);
    if (m_kind != Accessions) {
        if (!m_fields.isEmpty())
            combo->insertSeparator(combo->count());
        if (m_newTraits.contains(column)) {
            combo->addItem(m_newTraits.title(column), useNew);
            combo->addItem(u"Change the new trait..."_s, askNew);
        } else {
            combo->addItem(u"New trait..."_s, askNew);
        }
        combo->insertSeparator(combo->count());
        for (const Trait &t : std::as_const(m_traits))
            combo->addItem(traitTitle(t.name, t.unit, t.code), traitPrefix + t.code);
    }
    combo->setCurrentIndex(std::max(0, combo->findData(m_uses.value(column))));
}

void ColumnImportDialog::makeTraits(const QStringList &columns)
{
    QSet<QString> taken; // by the other columns
    for (auto it = m_uses.cbegin(); it != m_uses.cend(); ++it) {
        if (!columns.contains(it.key()))
            taken << it.value();
    }
    for (const QString &column : columns) {
        const QString code = matchingTrait(column, m_traits);
        if (!code.isEmpty() && !taken.contains(traitPrefix + code)) {
            taken << traitPrefix + code;
            m_uses.insert(column, traitPrefix + code);
        } else {
            m_newTraits.propose(column, isText(column));
            m_uses.insert(column, useNew);
        }
    }
}

void ColumnImportDialog::chooseUse(QComboBox *combo, const QStringList &columns)
{
    const QString use = combo->currentData().toString();
    if (use == useMixed)
        return;
    if (columns.size() > 1 && use == useNew)
        makeTraits(columns);
    else if (use != askNew) {
        for (const QString &column : columns)
            m_uses.insert(column, use);
    } else if (m_newTraits.edit(columns[0], isText(columns[0]), this))
        m_uses.insert(columns[0], useNew);
    if (use == askNew || columns.size() > 1)
        fillUses(combo, columns);
    updateStatus();
}

QList<QVariantMap> ColumnImportDialog::newTraits() const
{
    QStringList columns;
    for (const QString &column : m_table.columns) {
        if (m_uses.value(column) == useNew)
            columns << column;
    }
    return m_newTraits.of(columns);
}

QHash<QString, QString> ColumnImportDialog::traitCodes() const
{
    QHash<QString, QString> codes;
    for (const QString &column : m_table.columns) {
        const QString use = m_uses.value(column);
        if (use == useNew)
            codes.insert(column, m_newTraits.code(column));
        else if (use.startsWith(traitPrefix))
            codes.insert(column, use.mid(traitPrefix.size()));
    }
    return codes;
}

Table ColumnImportDialog::table() const
{
    ImportTemplate t;
    t.others = traitCodes();
    for (const QString &column : m_table.columns) {
        const QString use = m_uses.value(column);
        if (use.startsWith(fieldPrefix))
            t.columns.insert(use.mid(fieldPrefix.size()), column);
        else if (!t.others.contains(column))
            t.others.insert(column, use == useKeep ? ImportTemplate::Keep : ImportTemplate::Ignore);
    }
    return applyTemplate(m_table, t, m_fields);
}

void ColumnImportDialog::updateStatus()
{
    QString problem, summary, mainColumn;
    QHash<QString, QString> columnOf;
    int traitColumns = 0, kept = 0;
    for (const QString &column : std::as_const(m_table.columns)) {
        const QString use = m_uses.value(column);
        traitColumns += use == useNew || use.startsWith(traitPrefix);
        kept += use == useKeep;
        if (!m_mainField.isEmpty() && use == fieldPrefix + m_mainField)
            mainColumn = column;
        if (use == useNew || use == useKeep || use == useIgnore)
            continue;
        if (columnOf.contains(use) && problem.isEmpty())
            problem = u"\"%1\" and \"%2\" have the same use. Change one of them."_s.arg(columnOf[use], column);
        columnOf.insert(use, column);
    }
    if (m_table.columns.isEmpty())
        problem = m_kind == Kept ? u"No extra columns are kept with the plots of this database."_s : u"Choose a file to begin."_s;
    else if (m_kind == Kept && problem.isEmpty() && traitColumns == 0)
        problem = u"Choose a trait for at least one column."_s;
    else if (m_kind == Kept && problem.isEmpty())
        summary = u"%1 columns become traits. %2 stay as they are."_s.arg(traitColumns).arg(kept);
    else if (problem.isEmpty() && m_kind != Kept && mainColumn.isEmpty())
        problem = m_kind == Accessions ? u"Choose which column holds the accession names."_s
                                       : u"Choose which column holds the plot names."_s;
    else if (problem.isEmpty() && m_table.rows.isEmpty())
        problem = u"This file has column names but no rows."_s;
    else if (problem.isEmpty() && m_kind == Phenotypes && traitColumns + kept == 0)
        problem = u"Choose a trait for at least one column."_s;

    if (problem.isEmpty() && m_kind == Accessions) {
        try {
            const auto result = m_db.compareAccessions(table());
            summary = u"%1 accessions: %2 new, %3 already in the database."_s
                          .arg(m_table.rows.size()).arg(result.added).arg(result.existing);
        } catch (const Error &e) {
            problem = e.message();
        }
    } else if (problem.isEmpty() && m_kind == Phenotypes) {
        QSet<QString> trials;
        QStringList unknown;
        qsizetype found = 0;
        for (qsizetype r = 0; r < m_table.rows.size(); ++r) {
            const QString plot = cellText(m_table.at(r, mainColumn)).trimmed();
            if (const auto it = m_places.constFind(plot); it != m_places.cend()) {
                trials << it->trial;
                ++found;
            } else {
                unknown << plot;
            }
        }
        if (found == 0) {
            problem = u"None of the plot names (such as %1) is in the database. Import or create the trial first."_s
                          .arg(unknown.value(0));
        } else {
            summary = u"%1 plots found in %2 trial(s), %3 trait column(s)."_s.arg(found).arg(trials.size()).arg(traitColumns);
            if (kept > 0)
                summary += u" %1 columns are kept with the plots, but maps, charts and analyses cannot use them."_s.arg(kept);
            if (!unknown.isEmpty())
                summary += u" %1 rows will be skipped, because their plots are not in the database (such as %2)."_s
                               .arg(unknown.size()).arg(unknown[0]);
        }
    }
    m_status->setTextFormat(Qt::PlainText);
    m_status->setText(problem.isEmpty() ? summary : problem);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
    m_check->setEnabled(problem.isEmpty());
}

void ColumnImportDialog::rememberUses()
{
    QJsonObject remembered = savedChoices(choicesGroup(m_kind));
    for (const QString &column : std::as_const(m_table.columns)) {
        const QString use = m_uses.value(column);
        remembered.insert(column, use == useNew ? traitPrefix + m_newTraits.code(column) : use);
    }
    saveChoices(choicesGroup(m_kind), remembered);
}

void ColumnImportDialog::accept()
{
    if (m_kind == Phenotypes && !check(false))
        return;
    if (!(m_kind == Accessions ? importAccessions() : m_kind == Phenotypes ? importPhenotypes() : importKept()))
        return;
    if (m_kind != Kept)
        rememberUses();
    QDialog::accept();
}

bool ColumnImportDialog::importAccessions()
{
    const QString source = QFileInfo(m_file->text()).fileName();
    Database::AccessionResult before;
    if (!attempt(this, u"Import Error"_s, [&] { before = m_db.compareAccessions(table()); }))
        return false;
    bool overwrite = false;
    if (before.existing > 0) {
        QMessageBox box(QMessageBox::Question, u"Accessions Already in the Database"_s,
                        u"%1 of the %2 accessions are already in the database. How should their information be combined?"_s
                            .arg(before.existing).arg(before.existing + before.added),
                        QMessageBox::Cancel, this);
        const qsizetype count = before.differences.size();
        box.setInformativeText(
            u"Merge: fill in blank fields and add new synonyms. Values already in the database stay.\n\n"
            u"Overwrite: values in the file also replace different values in the database. "
            u"Blank cells in the file change nothing.\n\n"_s
            + (count == 0 ? u"No values differ now, so both give the same result."_s
                          : u"Values that differ: %1 (see Show Details)."_s.arg(count)));
        if (count > 0) {
            QStringList shown = before.differences.first(std::min<qsizetype>(count, 1000));
            shown.prepend(u"In the database → in the file"_s);
            if (count > 1000)
                shown << u"... and %1 more"_s.arg(count - 1000);
            box.setDetailedText(shown.join(u'\n'));
        }
        QPushButton *merge = box.addButton(u"Merge"_s, QMessageBox::AcceptRole);
        QPushButton *replace = box.addButton(u"Overwrite"_s, QMessageBox::AcceptRole);
        box.setDefaultButton(merge);
        box.exec();
        if (box.clickedButton() != merge && box.clickedButton() != replace)
            return false;
        overwrite = box.clickedButton() == replace;
    }
    Database::AccessionResult result;
    QStringList warnings;
    if (!attempt(this, u"Import Error"_s, [&] { result = m_db.importAccessions(table(), source, overwrite, &warnings); }))
        return false;
    showResult(this, u"Import Complete"_s,
               u"Added %1 new lines and updated %2 existing ones. %3 needed no change."_s
                   .arg(result.added).arg(result.updated).arg(result.existing - result.updated), warnings);
    return true;
}

bool ColumnImportDialog::importPhenotypes()
{
    Database::PhenotypeResult result;
    QStringList warnings;
    if (!attempt(this, u"Import Error"_s, [&] {
            result = m_db.importPhenotypes(table(), QFileInfo(m_file->text()).fileName(), newTraits(), &warnings);
        }))
        return false;
    QString text = u"Imported %1 trait values for %2 plots in %3 trial(s)."_s
                       .arg(result.values).arg(result.plots).arg(result.trials.size());
    if (result.skipped > 0)
        text += u" Skipped %1 rows whose plots are not in the database."_s.arg(result.skipped);
    attempt(this, u"Data Checks"_s, [&] { text += m_db.issueHint(result.trials); });
    showResult(this, u"Import Complete"_s, text, warnings);
    return true;
}

bool ColumnImportDialog::importKept()
{
    Database::KeptResult result;
    QString copy;
    QStringList warnings;
    if (!attempt(this, u"Make Traits"_s, [&] {
            copy = m_db.backup();
            result = m_db.keptToTraits(traitCodes(), newTraits(), &warnings);
        }))
        return false;
    QString text = u"%1 values of %2 plots are now trait values."_s.arg(result.values).arg(result.plots);
    if (result.stayed > 0)
        text += result.stayed == 1 ? u" One value stays with its plot as it was (see the list)."_s
                                   : u" %1 values stay with the plots as they were (see the list)."_s.arg(result.stayed);
    showResult(this, u"Traits Made"_s, text + u"\n\nThe database as it was before: "_s + QFileInfo(copy).fileName() + u" in the folder Backups"_s, warnings);
    return true;
}
