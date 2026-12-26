#include "columnimport.h"

#include "dialogs.h"
#include "settings.h"
#include "widgets.h"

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
const QString fieldPrefix = u"field:"_s;
const QString traitPrefix = u"trait:"_s;

QString choicesGroup(ColumnImportDialog::Kind kind)
{
    return kind == ColumnImportDialog::Accessions ? u"accessionColumns"_s : u"phenotypeColumns"_s;
}

QString traitTitle(const QString &name, const QString &unit, const QString &code)
{
    return unit.isEmpty() ? u"%1 (%2)"_s.arg(name, code) : u"%1, %2 (%3)"_s.arg(name, unit, code);
}

} // namespace

ColumnImportDialog::ColumnImportDialog(Database &db, Kind kind, QWidget *parent)
    : QDialog(parent), m_db(db), m_kind(kind)
{
    setWindowTitle(kind == Accessions ? u"Import Accession Information"_s : u"Import Phenotypes"_s);
    resize(900, 620);
    if (kind == Accessions) {
        m_fields = accessionFields();
    } else {
        for (const ImportField &field : importFields()) {
            if (field.key == "plot_barcode"_L1)
                m_fields << field;
        }
        m_fields[0].label = u"Plot name (barcode)"_s;
    }
    m_mainField = m_fields[0].key;
    attempt(this, u"Database Error"_s, [this] {
        if (m_kind == Phenotypes) {
            m_traits = m_db.traits();
            m_places = m_db.plotPlaces();
        }
    });

    auto *intro = new QLabel(kind == Accessions
        ? u"Reads details of lines, such as a T3 accession file. If lines are already in the database, "
          u"you are asked whether to merge or overwrite."_s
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
    auto *fileRow = new QHBoxLayout;
    fileRow->addWidget(new QLabel(u"File:"_s));
    fileRow->addWidget(m_file, 1);
    fileRow->addWidget(browse);
    fileRow->addWidget(new QLabel(u"Sheet:"_s));
    fileRow->addWidget(m_sheet);
    fileRow->addWidget(new QLabel(u"Column names in row:"_s));
    fileRow->addWidget(m_headerRow);

    m_columns = new QTableWidget(0, 3);
    m_columns->setHorizontalHeaderLabels({u"Column in the file"_s, u"Example"_s, u"Use as"_s});
    m_columns->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_columns->setSelectionMode(QAbstractItemView::NoSelection);
    m_columns->verticalHeader()->hide();
    m_columns->verticalHeader()->setDefaultSectionSize(30);
    m_columns->setColumnWidth(0, 330);
    m_columns->setColumnWidth(1, 150);
    m_columns->horizontalHeader()->setStretchLastSection(true);

    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_buttons->button(QDialogButtonBox::Ok)->setText(u"Import"_s);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &ColumnImportDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addLayout(fileRow);
    layout->addWidget(m_columns, 1);
    layout->addWidget(m_status);
    layout->addWidget(m_buttons);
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

// From the choices made last time, or else from the column names.
void ColumnImportDialog::suggestUses()
{
    const QJsonObject remembered = savedChoices(choicesGroup(m_kind));
    const ImportTemplate guess = suggestTemplate(m_table.columns, m_traits, m_fields);
    QSet<QString> taken;
    const auto assign = [&](const QString &column, const QString &use) {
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
        if (m_kind == Phenotypes && !readTraitColumn(column).ontologyId.isEmpty()) {
            m_newTraits.insert(column, proposal(column));
            m_uses.insert(column, useNew);
        } else {
            m_uses.insert(column, m_kind == Accessions ? useKeep : useIgnore);
        }
    }
}

QVariantMap ColumnImportDialog::proposal(const QString &column) const
{
    bool isText = false, any = false;
    for (qsizetype r = 0; r < m_table.rows.size() && !isText; ++r) {
        const QString text = cellText(m_table.at(r, column)).trimmed();
        if (text.isEmpty() || text == "."_L1 || text == "-"_L1)
            continue;
        any = true;
        bool number = false;
        text.toDouble(&number);
        isText = !number;
    }
    QStringList codes;
    for (const Trait &t : m_traits)
        codes << t.code;
    for (const QVariantMap &t : m_newTraits)
        codes << t[u"trait_code"_s].toString();
    return proposedTrait(column, any && isText, codes);
}

void ColumnImportDialog::showColumns()
{
    m_columns->setRowCount(int(m_table.columns.size()));
    for (int line = 0; line < m_columns->rowCount(); ++line) {
        const QString column = m_table.columns[line];
        QString example;
        for (qsizetype r = 0; r < m_table.rows.size() && example.isEmpty(); ++r)
            example = cellText(m_table.rows[r][line]);
        auto *name = new QTableWidgetItem(column);
        name->setToolTip(column);
        m_columns->setItem(line, 0, name);
        m_columns->setItem(line, 1, new QTableWidgetItem(example.isEmpty() ? u"(no values)"_s : example));
        auto *use = new QComboBox;
        use->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        fillUses(use, column);
        connect(use, &QComboBox::activated, this, [this, use, column] { chooseUse(use, column); });
        m_columns->setCellWidget(line, 2, use);
    }
    updateStatus();
}

void ColumnImportDialog::fillUses(QComboBox *combo, const QString &column)
{
    combo->clear();
    combo->addItem(u"Leave out"_s, useIgnore);
    combo->addItem(m_kind == Accessions ? u"Keep as extra information"_s : u"Keep with the plots (not a trait)"_s, useKeep);
    combo->insertSeparator(combo->count());
    for (const ImportField &field : std::as_const(m_fields))
        combo->addItem(field.label, fieldPrefix + field.key);
    if (m_kind == Phenotypes) {
        combo->insertSeparator(combo->count());
        const auto created = m_newTraits.constFind(column);
        if (created != m_newTraits.cend()) {
            combo->addItem(u"New trait: "_s + traitTitle((*created)[u"trait_name"_s].toString(), (*created)[u"unit"_s].toString(),
                                                         (*created)[u"trait_code"_s].toString()), useNew);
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

void ColumnImportDialog::chooseUse(QComboBox *combo, const QString &column)
{
    const QString use = combo->currentData().toString();
    if (use != askNew)
        m_uses.insert(column, use);
    else if (editNewTrait(column))
        m_uses.insert(column, useNew);
    if (use == askNew)
        fillUses(combo, column);
    updateStatus();
}

bool ColumnImportDialog::editNewTrait(const QString &column)
{
    FormDialog dialog(u"New Trait"_s, traitFields(m_newTraits.value(column, proposal(column))), this,
                      u"The trait is added to the database when you click Import."_s);
    while (dialog.exec() == QDialog::Accepted) {
        const QString code = dialog.values()[u"trait_code"_s].toString();
        bool used = std::any_of(m_traits.cbegin(), m_traits.cend(), [&](const Trait &t) { return t.code == code; });
        for (auto it = m_newTraits.cbegin(); it != m_newTraits.cend(); ++it)
            used = used || (it.key() != column && it.value()[u"trait_code"_s] == code);
        if (!used) {
            m_newTraits.insert(column, dialog.values());
            return true;
        }
        QMessageBox::warning(this, u"New Trait"_s, u"There is already a trait with the code %1."_s.arg(code));
    }
    return false;
}

QList<QVariantMap> ColumnImportDialog::newTraits() const
{
    QList<QVariantMap> traits;
    for (const QString &column : m_table.columns) {
        if (m_uses.value(column) == useNew)
            traits << m_newTraits[column];
    }
    return traits;
}

Table ColumnImportDialog::table() const
{
    ImportTemplate t;
    for (const QString &column : m_table.columns) {
        const QString use = m_uses.value(column);
        if (use.startsWith(fieldPrefix))
            t.columns.insert(use.mid(fieldPrefix.size()), column);
        else if (use.startsWith(traitPrefix))
            t.others.insert(column, use.mid(traitPrefix.size()));
        else if (use == useNew)
            t.others.insert(column, m_newTraits[column][u"trait_code"_s].toString());
        else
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
        if (use == fieldPrefix + m_mainField)
            mainColumn = column;
        if (use == useNew || use == useKeep || use == useIgnore)
            continue;
        if (columnOf.contains(use) && problem.isEmpty())
            problem = u"\"%1\" and \"%2\" have the same use. Change one of them."_s.arg(columnOf[use], column);
        columnOf.insert(use, column);
    }
    if (m_table.columns.isEmpty())
        problem = u"Choose a file to begin."_s;
    else if (problem.isEmpty() && mainColumn.isEmpty())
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
    } else if (problem.isEmpty()) {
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
            if (!unknown.isEmpty())
                summary += u" %1 rows will be skipped, because their plots are not in the database (such as %2)."_s
                               .arg(unknown.size()).arg(unknown[0]);
        }
    }
    m_status->setTextFormat(Qt::PlainText);
    m_status->setText(problem.isEmpty() ? summary : problem);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
}

void ColumnImportDialog::rememberUses()
{
    QJsonObject remembered = savedChoices(choicesGroup(m_kind));
    for (const QString &column : std::as_const(m_table.columns)) {
        const QString use = m_uses.value(column);
        remembered.insert(column, use == useNew ? traitPrefix + m_newTraits[column][u"trait_code"_s].toString() : use);
    }
    saveChoices(choicesGroup(m_kind), remembered);
}

void ColumnImportDialog::accept()
{
    if (!(m_kind == Accessions ? importAccessions() : importPhenotypes()))
        return;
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
