#include "importdialog.h"

#include "dialogs.h"
#include "problemsdialog.h"
#include "settings.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

const QString templateGroup = u"importTemplates"_s;

const QString askNew = u"ask"_s;     // opens the form for a new trait
const QString useMixed = u"mixed"_s; // the days of a series have different uses

// What happens when no column is chosen.
QString withoutColumn(const QString &key)
{
    if (key == "plot_barcode"_L1)
        return u"(make from trial and plot number)"_s;
    if (key == "entry_number"_L1)
        return u"(number the lines in order)"_s;
    if (key == "rep"_L1)
        return u"(all in rep 1)"_s;
    return u"(not in the file)"_s;
}

} // namespace

ImportTrialDialog::ImportTrialDialog(Database &db, const TrialInfo *intoTrial, QWidget *parent)
    : QDialog(parent), m_db(db), m_newTrial(!intoTrial), m_intoTrial(intoTrial ? intoTrial->code : QString())
{
    setWindowTitle(intoTrial ? u"Import Data into "_s + intoTrial->code : u"Import Trial (Excel or CSV)"_s);
    resize(1180, 740);

    QStringList locations;
    attempt(this, u"Database Error"_s, [&] {
        m_traits = m_db.traits();
        m_newTraits.setKnown(m_traits);
        for (const QVariantList &l : m_db.locations())
            locations << l[1].toString();
    });

    m_file = new QLineEdit;
    m_file->setReadOnly(true);
    m_file->setPlaceholderText(u"Choose an .xlsx, .xls or .csv file, or drag it here"_s);
    auto *browse = new QPushButton(u"Browse..."_s);
    connect(browse, &QPushButton::clicked, this, &ImportTrialDialog::pickFile);
    m_sheet = new QComboBox;
    m_sheet->setMinimumWidth(120);
    connect(m_sheet, &QComboBox::activated, this, [this] {
        guessHeaderRow();
        if (load())
            chooseTemplate();
    });
    m_headerRow = new QSpinBox;
    m_headerRow->setRange(1, 1000);
    m_headerRow->setToolTip(u"Rows above this one are skipped, such as a title."_s);
    connect(m_headerRow, &QSpinBox::valueChanged, this, [this] {
        const ImportTemplate before = currentTemplate();
        if (load())
            showTemplate(before.fits(m_table.columns) ? before : suggestTemplate(m_table.columns, m_traits));
    });
    auto *fileRow = new QHBoxLayout;
    fileRow->addWidget(new QLabel(u"File:"_s));
    fileRow->addWidget(m_file, 1);
    fileRow->addWidget(browse);
    fileRow->addWidget(new QLabel(u"Sheet:"_s));
    fileRow->addWidget(m_sheet);
    fileRow->addWidget(new QLabel(u"Column names in row:"_s));
    fileRow->addWidget(m_headerRow);

    m_template = new QComboBox;
    connect(m_template, &QComboBox::activated, this, [this] {
        const QString name = m_template->currentData().toString();
        if (name.isEmpty()) {
            showTemplate(suggestTemplate(m_table.columns, m_traits));
            return;
        }
        const auto t = ImportTemplate::fromJson(savedChoices(templateGroup)[name].toObject());
        if (t.headerRow != m_headerRow->value()) {
            const QSignalBlocker blocker(m_headerRow);
            m_headerRow->setValue(t.headerRow);
            if (!load())
                return;
        }
        showTemplate(t);
    });
    m_saveTemplate = new QPushButton(u"Save as Template..."_s);
    connect(m_saveTemplate, &QPushButton::clicked, this, &ImportTrialDialog::saveTemplate);
    m_deleteTemplate = new QPushButton(u"Delete Template"_s);
    connect(m_deleteTemplate, &QPushButton::clicked, this, &ImportTrialDialog::deleteTemplate);
    auto *templateRow = new QHBoxLayout;
    templateRow->addWidget(new QLabel(u"Matches:"_s));
    templateRow->addWidget(m_template, 1);
    templateRow->addWidget(m_saveTemplate);
    templateRow->addWidget(m_deleteTemplate);

    if (m_newTrial) {
        const int year = QDate::currentDate().year();
        m_code = new QLineEdit;
        m_name = new QLineEdit;
        m_name->setPlaceholderText(u"same as the trial code"_s);
        m_year = new QSpinBox;
        m_year->setRange(1900, 2200);
        m_year->setValue(year);
        m_season = new QLineEdit(u"Winter %1-%2"_s.arg(year - 1).arg(year));
        m_type = new QComboBox;
        m_type->setEditable(true);
        m_type->addItems(trialTypes());
        m_location = new QComboBox;
        m_location->setEditable(true);
        m_location->addItems(locations);
        connect(m_code, &QLineEdit::textChanged, this, &ImportTrialDialog::updateMatches);
    }

    const auto group = [&](const QString &title, bool ofTrial) {
        auto *box = new QGroupBox(title);
        auto *grid = new QGridLayout(box);
        grid->setColumnStretch(1, 1);
        grid->setColumnStretch(2, 1);
        grid->addWidget(new QLabel(u"<b>Column in the file</b>"_s), 0, 1);
        grid->addWidget(new QLabel(ofTrial ? u"<b>Example, or value for all rows</b>"_s : u"<b>Example</b>"_s), 0, 2);
        for (const ImportField &field : importFields()) {
            if (field.ofTrial != ofTrial)
                continue;
            Row row{field, new QComboBox};
            row.column->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            row.column->setMinimumContentsLength(20);
            connect(row.column, &QComboBox::activated, this, &ImportTrialDialog::updateMatches);
            row.example = new QLabel;
            const QHash<QString, QWidget *> editors{
                {u"trial_code"_s, m_code}, {u"trial_name"_s, m_name}, {u"harvest_year"_s, m_year},
                {u"season"_s, m_season},   {u"trial_type"_s, m_type}, {u"location"_s, m_location}};
            row.value = editors.value(field.key);
            const int line = grid->rowCount();
            const bool required = field.key == "designation"_L1 || field.key == "trial_code"_L1;
            grid->addWidget(new QLabel(field.label + (required ? u" *:"_s : u":"_s)), line, 0);
            grid->addWidget(row.column, line, 1);
            grid->addWidget(row.example, line, 2);
            if (row.value)
                grid->addWidget(row.value, line, 2);
            m_rows << row;
        }
        grid->setRowStretch(grid->rowCount(), 1);
        return box;
    };
    auto *matches = new QWidget;
    auto *matchesLayout = new QVBoxLayout(matches);
    matchesLayout->setContentsMargins(0, 0, 0, 0);
    matchesLayout->addWidget(group(u"Plots"_s, false));
    if (m_newTrial)
        matchesLayout->addWidget(group(u"Trial"_s, true));
    matchesLayout->addStretch();
    auto *scroll = new QScrollArea;
    scroll->setWidget(matches);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto *otherBox = new QGroupBox(u"Other columns in the file"_s);
    m_otherTable = new QTableWidget(0, 3);
    m_otherTable->setHorizontalHeaderLabels({u"Column"_s, u"Example"_s, u"Use"_s});
    m_otherTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_otherTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_otherTable->verticalHeader()->hide();
    m_otherTable->verticalHeader()->setDefaultSectionSize(28);
    m_otherTable->setColumnWidth(0, 170);
    m_otherTable->setColumnWidth(1, 95);
    m_otherTable->horizontalHeader()->setStretchLastSection(true);
    auto *hint = new QLabel(u"Choose a trait for each column with measurements. Kept columns are shown with the plots "
                            u"and can be printed on labels, but field maps, charts and analyses only use traits."_s);
    hint->setWordWrap(true);
    auto *otherLayout = new QVBoxLayout(otherBox);
    otherLayout->addWidget(m_otherTable);
    m_everyDay = new QCheckBox(u"List each day of a series on its own line"_s);
    m_everyDay->hide();
    connect(m_everyDay, &QCheckBox::toggled, this, &ImportTrialDialog::updateMatches);
    otherLayout->addWidget(m_everyDay);
    otherLayout->addWidget(hint);

    auto *middle = new QHBoxLayout;
    middle->addWidget(scroll, 1);
    middle->addWidget(otherBox, 1);

    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_buttons->button(QDialogButtonBox::Ok)->setText(u"Import"_s);
    m_check = m_buttons->addButton(u"Check File"_s, QDialogButtonBox::ActionRole);
    m_check->setAutoDefault(false);
    m_check->setToolTip(u"Lists everything to fix or to look at, without importing"_s);
    connect(m_check, &QPushButton::clicked, this, [this] { check(true); });
    connect(m_buttons, &QDialogButtonBox::accepted, this, &ImportTrialDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(fileRow);
    layout->addLayout(templateRow);
    layout->addLayout(middle, 1);
    layout->addWidget(m_status);
    layout->addWidget(m_buttons);
    for (QPushButton *button : {browse, m_saveTemplate, m_deleteTemplate})
        button->setAutoDefault(false);
    listTemplates({});
    updateMatches();
    acceptFiles(this, u"Drop the trial file here"_s, oneSpreadsheet(), [this](const QStringList &files) { openFile(files.constFirst()); });
}

void ImportTrialDialog::pickFile()
{
    const QString last = appSettings().value(u"importFolder"_s).toString();
    const QString path = QFileDialog::getOpenFileName(this, u"Select Trial File"_s, last, spreadsheetFilter());
    if (!path.isEmpty())
        openFile(path);
}

bool ImportTrialDialog::openFile(const QString &path)
{
    QStringList sheets;
    if (!attempt(this, u"File Error"_s, [&] { sheets = sheetNames(path); }))
        return false;
    appSettings().setValue(u"importFolder"_s, QFileInfo(path).absolutePath());
    m_file->setText(path);
    m_sheet->clear();
    m_sheet->addItems(sheets);
    m_sheet->setEnabled(sheets.size() > 1);
    guessHeaderRow();
    if (m_newTrial) {
        m_code->setText(QFileInfo(path).completeBaseName());
    }
    if (!load())
        return false;
    chooseTemplate();
    return true;
}

bool ImportTrialDialog::check(bool always)
{
    return checkImport(this, source(), always, [this] {
        qint64 into = 0;
        for (const QVariantList &t : m_db.trials()) {
            if (!m_newTrial && t[1].toString() == m_intoTrial)
                into = t[0].toLongLong();
        }
        return m_db.checkPlots(table(), trial(), into, newTraits());
    }, [this] { // keeps the matches
        const ImportTemplate before = currentTemplate();
        if (!load(true))
            return false;
        showTemplate(before.fits(m_table.columns) ? before : suggestTemplate(m_table.columns, m_traits));
        return m_buttons->button(QDialogButtonBox::Ok)->isEnabled();
    });
}

void ImportTrialDialog::accept()
{
    if (check(false))
        QDialog::accept();
}

void ImportTrialDialog::guessHeaderRow()
{
    const QSignalBlocker blocker(m_headerRow);
    try {
        m_headerRow->setValue(likelyHeaderRow(m_file->text(), m_sheet->currentText()));
    } catch (const Error &) {
        m_headerRow->setValue(1); // load() reports the problem
    }
}

bool ImportTrialDialog::load(bool again)
{
    m_table = {};
    again ? m_newTraits.clearProposals() : m_newTraits.clear();
    const bool ok = !m_file->text().isEmpty() && attempt(this, u"File Error"_s, [this] {
        m_table = readTable(m_file->text(), m_sheet->currentText(), m_headerRow->value());
    });
    if (!ok)
        showTemplate({});
    return ok;
}

// Uses the saved template that matches the most columns, or a guess.
void ImportTrialDialog::chooseTemplate()
{
    const QJsonObject saved = savedChoices(templateGroup);
    QString best;
    qsizetype most = 0;
    for (const QString &name : saved.keys()) {
        const auto t = ImportTemplate::fromJson(saved[name].toObject());
        const qsizetype size = t.columns.size() + t.others.size();
        if (size <= most)
            continue;
        QStringList columns = m_table.columns;
        if (t.headerRow != m_headerRow->value()) {
            try {
                columns = readTable(m_file->text(), m_sheet->currentText(), t.headerRow).columns;
            } catch (const Error &) {
                continue; // the file is shorter than that
            }
        }
        if (t.fits(columns)) {
            best = name;
            most = size;
        }
    }
    listTemplates(best);
    if (best.isEmpty()) {
        showTemplate(suggestTemplate(m_table.columns, m_traits));
        return;
    }
    const auto t = ImportTemplate::fromJson(saved[best].toObject());
    if (t.headerRow != m_headerRow->value()) {
        const QSignalBlocker blocker(m_headerRow);
        m_headerRow->setValue(t.headerRow);
        load();
    }
    showTemplate(t);
}

void ImportTrialDialog::showTemplate(const ImportTemplate &t)
{
    for (const Row &row : std::as_const(m_rows)) {
        row.column->clear();
        row.column->addItem(row.value ? u"(same for all rows)"_s : withoutColumn(row.field.key));
        for (const QString &column : std::as_const(m_table.columns))
            row.column->addItem(column, column);
        const QString column = t.columns.value(row.field.key);
        row.column->setCurrentIndex(column.isEmpty() ? 0 : std::max(0, row.column->findData(column)));
    }
    // Columns that the template does not know, such as traits added later, are matched by name.
    const ImportTemplate guess = suggestTemplate(m_table.columns, m_traits);
    m_others.clear();
    for (const QString &column : std::as_const(m_table.columns)) {
        QString use = t.others.value(column);
        const bool known = use == ImportTemplate::Keep || use == ImportTemplate::Ignore
            || std::any_of(m_traits.cbegin(), m_traits.cend(), [&](const Trait &trait) { return trait.code == use; });
        if (!known) {
            const TraitColumn read = readTraitColumn(column);
            // A series can have hundreds of days, which would fill all lists of traits.
            const bool isTrait = use == ImportTemplate::New || (!read.ontologyId.isEmpty() && read.series.isEmpty());
            use = guess.others.value(column, isTrait ? ImportTemplate::New : ImportTemplate::Keep);
        }
        if (use == ImportTemplate::New)
            m_newTraits.propose(column, mostlyText(m_table, column));
        m_others.insert(column, use);
    }
    m_trialColumns.clear();
    for (const ImportField &field : importFields()) {
        const QString column = t.columns.value(field.key, guess.columns.value(field.key));
        if (!m_newTrial && field.ofTrial && m_table.columns.contains(column))
            m_trialColumns.insert(field.key, column);
    }
    updateMatches();
}

QString ImportTrialDialog::columnOf(const QString &key) const
{
    for (const Row &row : m_rows) {
        if (row.field.key == key)
            return row.column->currentData().toString();
    }
    return {};
}

ImportTemplate ImportTrialDialog::currentTemplate() const
{
    ImportTemplate t;
    t.headerRow = m_headerRow->value();
    t.columns = m_trialColumns;
    for (const Row &row : m_rows) {
        if (const QString column = row.column->currentData().toString(); !column.isEmpty())
            t.columns.insert(row.field.key, column);
    }
    for (const QString &column : m_table.columns)
        t.others.insert(column, m_others.value(column, ImportTemplate::Keep));
    return t;
}

QString ImportTrialDialog::example(const QString &column) const
{
    for (qsizetype r = 0; r < m_table.rows.size(); ++r) {
        if (const QString text = cellText(m_table.at(r, column)); !text.isEmpty())
            return text;
    }
    return {};
}

void ImportTrialDialog::updateMatches()
{
    for (const Row &row : std::as_const(m_rows)) {
        const QString column = row.column->currentData().toString();
        const QString text = example(column);
        row.example->setText(column.isEmpty() ? QString()
                             : text.isEmpty() ? u"<i>no values</i>"_s : text.left(40).toHtmlEscaped());
        if (row.value) {
            row.value->setVisible(column.isEmpty());
            row.example->setVisible(!column.isEmpty());
        }
    }

    const QStringList others = otherColumns();
    m_everyDay->setVisible(m_everyDay->isChecked() || columnLines(others, true).size() < others.size());
    const QList<ColumnLine> lines = columnLines(others, !m_everyDay->isChecked());
    m_otherTable->setRowCount(0);
    m_otherTable->setRowCount(int(lines.size()));
    for (int line = 0; line < m_otherTable->rowCount(); ++line) {
        const QStringList &columns = lines[line].columns;
        auto *name = new QTableWidgetItem(lines[line].label);
        name->setToolTip(columns.size() == 1 ? columns[0] : columns[0] + u"\n...\n"_s + columns.last());
        m_otherTable->setItem(line, 0, name);
        m_otherTable->setItem(line, 1, new QTableWidgetItem(example(columns[0])));
        auto *use = new QComboBox;
        fillUses(use, columns);
        connect(use, &QComboBox::activated, this, [this, use, columns] { chooseUse(use, columns); });
        m_otherTable->setCellWidget(line, 2, use);
    }

    const bool haveFile = !m_table.columns.isEmpty();
    QString problem;
    if (!haveFile)
        problem = u"Choose a file to begin."_s;
    else if (columnOf(u"plot_barcode"_s).isEmpty() && columnOf(u"plot_number"_s).isEmpty())
        problem = u"Choose the column with the plot barcode (a unique name for each plot) or the plot number."_s;
    else if (m_newTrial && columnOf(u"designation"_s).isEmpty())
        problem = u"Choose the column with the designation (the name of the line)."_s;
    else if (m_newTrial && columnOf(u"trial_code"_s).isEmpty() && m_code->text().trimmed().isEmpty())
        problem = u"Choose the column with the trial code, or type one."_s;
    else if (m_table.rows.isEmpty())
        problem = u"This file has column names but no plots yet. Match the columns and click Save as Template: "
                  u"filled-in files with these columns will then be matched automatically."_s;
    const qsizetype count = m_newTrial ? m_table.rows.size() : rowsOfTrial().size();
    if (problem.isEmpty() && count == 0)
        problem = u"This file is for several other trials. Close this window and use Import Trial."_s;
    m_status->setText(!problem.isEmpty()                 ? problem
                      : count < m_table.rows.size() ? u"%1 plots ready to import. The other %2 rows are for other trials."_s
                                                          .arg(count).arg(m_table.rows.size() - count)
                                                    : u"%1 plots ready to import."_s.arg(count));
    if (problem.isEmpty()) {
        const qsizetype created = newTraits().size();
        QString more = created ? u" %1 new traits."_s.arg(created) : QString();
        if (const int kept = keptColumns())
            more += u" %1 columns are kept with the plots, but maps, charts and analyses cannot use them."_s.arg(kept);
        m_status->setText(m_status->text() + more);
    }
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
    m_check->setEnabled(problem.isEmpty());
    m_saveTemplate->setEnabled(haveFile && others.size() < m_table.columns.size());
    m_deleteTemplate->setEnabled(!m_template->currentData().toString().isEmpty());
}

QStringList ImportTrialDialog::otherColumns() const
{
    QStringList used = m_trialColumns.values();
    for (const Row &row : m_rows)
        used << row.column->currentData().toString();
    QStringList others;
    for (const QString &column : m_table.columns) {
        if (!used.contains(column))
            others << column;
    }
    return others;
}

void ImportTrialDialog::fillUses(QComboBox *combo, const QStringList &columns)
{
    combo->clear();
    combo->addItem(u"Keep (not a trait)"_s, ImportTemplate::Keep);
    combo->addItem(u"Leave out"_s, ImportTemplate::Ignore);
    if (columns.size() > 1) {
        const auto kindOf = [this](const QString &column) {
            const QString use = m_others.value(column, ImportTemplate::Keep);
            return use == ImportTemplate::Keep || use == ImportTemplate::Ignore ? use : ImportTemplate::New;
        };
        combo->addItem(u"A trait for each of the %1 columns"_s.arg(columns.size()), ImportTemplate::New);
        const QString first = kindOf(columns[0]);
        const bool same = std::all_of(columns.cbegin(), columns.cend(), [&](const QString &c) { return kindOf(c) == first; });
        if (!same)
            combo->addItem(u"Different uses, see each line"_s, useMixed);
        combo->setCurrentIndex(combo->findData(same ? first : useMixed));
        return;
    }
    if (m_newTraits.contains(columns[0])) {
        combo->addItem(m_newTraits.title(columns[0]), ImportTemplate::New);
        combo->addItem(u"Change the new trait..."_s, askNew);
    } else {
        combo->addItem(u"New trait..."_s, askNew);
    }
    combo->insertSeparator(combo->count());
    for (const Trait &t : std::as_const(m_traits))
        combo->addItem(u"Trait: "_s + traitTitle(t.name, t.unit, t.code), t.code);
    combo->setCurrentIndex(std::max(0, combo->findData(m_others.value(columns[0], ImportTemplate::Keep))));
    combo->setToolTip(combo->currentText());
}

void ImportTrialDialog::chooseUse(QComboBox *combo, const QStringList &columns)
{
    const QString use = combo->currentData().toString();
    if (use == askNew) {
        if (m_newTraits.edit(columns[0], mostlyText(m_table, columns[0]), this))
            m_others.insert(columns[0], ImportTemplate::New);
    } else if (use != useMixed) {
        for (const QString &column : columns) {
            const QString code = use == ImportTemplate::New && columns.size() > 1 ? matchingTrait(column, m_traits) : QString();
            if (use == ImportTemplate::New && code.isEmpty())
                m_newTraits.propose(column, mostlyText(m_table, column));
            m_others.insert(column, code.isEmpty() ? use : code);
        }
    }
    // Later, because it replaces the box that calls this
    QMetaObject::invokeMethod(this, [this] {
        const int place = m_otherTable->verticalScrollBar()->value();
        updateMatches();
        m_otherTable->verticalScrollBar()->setValue(place);
    }, Qt::QueuedConnection);
}

QList<QVariantMap> ImportTrialDialog::newTraits() const
{
    QStringList columns;
    for (const QString &column : otherColumns()) {
        if (m_others.value(column) == ImportTemplate::New)
            columns << column;
    }
    return m_newTraits.of(columns);
}

int ImportTrialDialog::keptColumns() const
{
    int count = 0;
    for (const QString &column : otherColumns())
        count += m_others.value(column, ImportTemplate::Keep) == ImportTemplate::Keep;
    return count;
}

void ImportTrialDialog::listTemplates(const QString &current)
{
    m_template->clear();
    m_template->addItem(u"Suggested from the column names"_s, QString());
    for (const QString &name : savedChoices(templateGroup).keys())
        m_template->addItem(u"Template: "_s + name, name);
    m_template->setCurrentIndex(std::max(0, m_template->findData(current)));
}

void ImportTrialDialog::saveTemplate()
{
    QString name = m_template->currentData().toString();
    if (name.isEmpty())
        name = QFileInfo(m_file->text()).completeBaseName();
    bool ok = false;
    name = QInputDialog::getText(this, u"Save as Template"_s, u"Name of the template:"_s, QLineEdit::Normal, name, &ok)
               .trimmed();
    if (!ok || name.isEmpty())
        return;
    QJsonObject saved = savedChoices(templateGroup);
    if (saved.contains(name) && name != m_template->currentData().toString()
        && QMessageBox::question(this, u"Save as Template"_s, u"Replace the template \"%1\"?"_s.arg(name))
            != QMessageBox::Yes)
        return;
    saved.insert(name, currentTemplate().toJson());
    saveChoices(templateGroup, saved);
    listTemplates(name);
    updateMatches();
}

void ImportTrialDialog::deleteTemplate()
{
    const QString name = m_template->currentData().toString();
    if (name.isEmpty()
        || QMessageBox::question(this, u"Delete Template"_s, u"Delete the template \"%1\"?"_s.arg(name))
            != QMessageBox::Yes)
        return;
    QJsonObject saved = savedChoices(templateGroup);
    saved.remove(name);
    saveChoices(templateGroup, saved);
    listTemplates({});
    updateMatches();
}

Table ImportTrialDialog::table() const
{
    Table rows = m_table;
    if (const QList<qsizetype> wanted = rowsOfTrial(); !m_newTrial && wanted.size() < rows.rows.size()) {
        rows.rows.clear();
        rows.fileRows.clear();
        for (qsizetype r : wanted) {
            rows.rows << m_table.rows[r];
            rows.fileRows << m_table.fileRows[r];
        }
    }
    ImportTemplate t = currentTemplate();
    for (QString &use : t.others) {
        if (use == ImportTemplate::New)
            use = ImportTemplate::Ignore; // those of fields
    }
    for (const QString &column : otherColumns()) {
        if (m_others.value(column) == ImportTemplate::New)
            t.others.insert(column, m_newTraits.code(column));
    }
    for (const QString &column : m_trialColumns) // about the trial, which exists already
        t.others.insert(column, ImportTemplate::Ignore);
    for (const QString &key : m_trialColumns.keys())
        t.columns.remove(key);
    return applyTemplate(rows, t);
}

// When data for one trial is read from a file with several, only its own rows count.
// None if the file is for several other trials.
QList<qsizetype> ImportTrialDialog::rowsOfTrial() const
{
    QList<qsizetype> all, own;
    QSet<QString> trials;
    const QString column = m_trialColumns.value(u"trial_code"_s);
    for (qsizetype r = 0; r < m_table.rows.size(); ++r) {
        all << r;
        const QString code = column.isEmpty() ? QString() : cellText(m_table.at(r, column)).trimmed();
        trials << code;
        if (code == m_intoTrial)
            own << r;
    }
    return !own.isEmpty() ? own : trials.size() > 1 ? QList<qsizetype>() : all;
}

TrialInfo ImportTrialDialog::trial() const
{
    TrialInfo t;
    if (!m_newTrial)
        return t;
    t.code = m_code->text().trimmed();
    t.name = m_name->text().trimmed();
    t.harvestYear = m_year->value();
    t.season = m_season->text().trimmed();
    t.type = m_type->currentText().trimmed();
    t.locationCode = m_location->currentText().trimmed();
    return t;
}

QString ImportTrialDialog::source() const
{
    return QFileInfo(m_file->text()).fileName();
}
