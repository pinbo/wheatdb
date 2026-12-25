#include "pages.h"

#include "columnimport.h"
#include "dialogs.h"
#include "widgets.h"

#include <QTimer>
#include <QSplitter>
#include <QLocale>
#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

QStringList stageNames()
{
    return {u"Parent"_s, u"F1"_s, u"Segregating"_s, u"Head row"_s, u"Observation nursery"_s,
            u"Preliminary yield trial"_s, u"Advanced yield trial"_s, u"Elite yield trial"_s, u"Variety"_s};
}

QStringList statusNames()
{
    return {u"Active"_s, u"Discarded"_s, u"Released"_s, u"Archived"_s};
}

// ---- Page ----

Page::Page(Database &db) : m_db(db) {}

QPushButton *Page::addButton(QHBoxLayout *row, const QString &text, const std::function<void()> &action)
{
    auto *button = new QPushButton(text);
    connect(button, &QPushButton::clicked, this, [action] { action(); });
    row->addWidget(button);
    return button;
}

bool Page::confirm(const QString &title, const QString &question)
{
    return QMessageBox::question(this, title, question, QMessageBox::Yes | QMessageBox::Cancel,
                                 QMessageBox::Cancel) == QMessageBox::Yes;
}

qint64 Page::oneSelected(const DataTable *table)
{
    const qint64 id = table->selectedId();
    if (id == 0)
        QMessageBox::information(this, window()->windowTitle(), u"Select one row first."_s);
    return id;
}

QLabel *Page::countLabel(const DataTable *table)
{
    auto *label = new QLabel;
    connect(table, &DataTable::filtered, label, [table, label] { label->setText(table->countText()); });
    return label;
}

// ---- Germplasm ----

GermplasmPage::GermplasmPage(Database &db) : Page(db)
{
    auto *filters = new QHBoxLayout;
    m_search = searchBox(u"Designation, synonym, pedigree, generation or accession..."_s);
    m_stage = new QComboBox;
    m_stage->addItem(u"All stages"_s, QString());
    for (const QString &stage : stageNames())
        m_stage->addItem(stage, stage);
    m_status = new QComboBox;
    m_status->addItem(u"All statuses"_s, QString());
    for (const QString &status : statusNames())
        m_status->addItem(status, status);
    m_status->setCurrentIndex(1);
    m_table = new DataTable(u"germplasm"_s);
    filters->addWidget(m_search, 1);
    filters->addWidget(m_stage);
    filters->addWidget(m_status);
    filters->addWidget(countLabel(m_table));
    connect(m_search, &QLineEdit::textChanged, this, &GermplasmPage::listLines);
    connect(m_stage, &QComboBox::currentIndexChanged, this, &GermplasmPage::listLines);
    connect(m_status, &QComboBox::currentIndexChanged, this, &GermplasmPage::listLines);

    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row) { showDetails(m_table->rowId(row)); });

    auto *actions = new QHBoxLayout;
    addButton(actions, u"Add Line..."_s, [this] { edit(0); });
    addButton(actions, u"Import Accessions..."_s, [this] { importAccessions(); })
        ->setToolTip(u"Read details of many lines from a spreadsheet, such as a T3 accession file."_s);
    addButton(actions, u"Edit..."_s, [this] {
        if (const qint64 id = oneSelected(m_table))
            edit(id);
    });
    addButton(actions, u"Details..."_s, [this] {
        if (const qint64 id = oneSelected(m_table))
            showDetails(id);
    });
    addButton(actions, u"Set Stage / Status..."_s, [this] { setStage(); });
    addButton(actions, u"Derive Lines..."_s, [this] { derive(); });
    addButton(actions, u"Pedigree Tree"_s, [this] {
        if (m_table->selectedIds().isEmpty())
            QMessageBox::information(this, u"Pedigree Tree"_s, u"Select one or more lines first."_s);
        else
            emit pedigreeRequested(m_table->selectedIds());
    });
    addButton(actions, u"New Trial from Selected..."_s, [this] {
        if (m_table->selectedIds().isEmpty())
            QMessageBox::information(this, u"New Trial"_s, u"Select the lines to test first."_s);
        else
            emit newTrialRequested(m_table->selectedIds());
    });
    actions->addStretch();
    addButton(actions, u"Delete..."_s, [this] {
        const qint64 id = oneSelected(m_table);
        if (id && confirm(u"Delete Line"_s, u"Delete this line? To keep its history, set its status to Discarded instead."_s)
            && attempt(this, u"Delete Error"_s, [&] { m_db.remove(u"germplasm"_s, id); }))
            emit changed();
    });
    addButton(actions, u"Export CSV..."_s, [this] { m_table->exportCsv(u"germplasm.csv"_s); });

    m_trialsLabel = new QLabel;
    m_trials = new DataTable(u"line_trials"_s);
    auto *below = new QWidget;
    auto *belowLayout = new QVBoxLayout(below);
    belowLayout->setContentsMargins(0, 0, 0, 0);
    auto *belowTop = new QHBoxLayout;
    belowTop->addWidget(m_trialsLabel, 1);
    addButton(belowTop, u"Export Trial Data..."_s, [this] { m_trials->exportCsv(u"line_trials.csv"_s); });
    belowLayout->addLayout(belowTop);
    belowLayout->addWidget(m_trials);
    auto *delay = new QTimer(this); // reads once while rows are being selected
    delay->setSingleShot(true);
    delay->setInterval(100);
    connect(delay, &QTimer::timeout, this, &GermplasmPage::showTrials);
    connect(m_table, &QTableWidget::itemSelectionChanged, delay, qOverload<>(&QTimer::start));
    connect(m_table, &DataTable::filtered, delay, qOverload<>(&QTimer::start));

    auto *splitter = new QSplitter(Qt::Vertical);
    splitter->addWidget(m_table);
    splitter->addWidget(below);
    splitter->setStretchFactor(0, 1);
    splitter->setSizes({430, 220});
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(filters);
    layout->addWidget(splitter, 1);
    layout->addLayout(actions);
}

void GermplasmPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] { m_use = m_db.lineUse(); });
    listLines();
}

void GermplasmPage::showTrials()
{
    const QList<qint64> ids = m_table->selectedIds();
    attempt(this, u"Database Error"_s, [&] {
        const Database::LineTrials found = m_db.lineTrials(ids);
        QStringList headers{u"Designation"_s, u"Year"_s, u"Trial"_s, u"Location"_s, u"Plots"_s};
        for (const Trait &t : found.traits)
            headers << (t.unit.isEmpty() ? t.code : u"%1 (%2)"_s.arg(t.code, t.unit));
        m_trials->setSource(headers, [rows = found.rows](const RowSink &sink) {
            for (const QVariantList &row : rows)
                sink(row);
        });
        const auto amount = [](qint64 n, const QString &what) {
            return QLocale(QLocale::English).toString(n) + u' ' + what + (n == 1 ? QString() : u"s"_s);
        };
        if (ids.isEmpty())
            m_trialsLabel->setText(u"Select one or more lines to see their trials and trait data here."_s);
        else if (found.rows.isEmpty())
            m_trialsLabel->setText(ids.size() == 1 ? u"This line has not been in a trial."_s
                                                   : u"These lines have not been in a trial."_s);
        else
            m_trialsLabel->setText(u"%1 in %2, %3%4. Trait values are means without outliers."_s
                                       .arg(amount(found.lines, u"line"_s), amount(found.trials, u"trial"_s),
                                            amount(found.plots, u"plot"_s),
                                            found.lines == ids.size() ? QString() : u"; %1 not in any trial"_s
                                                .arg(amount(ids.size() - found.lines, u"line"_s))));
    });
}

void GermplasmPage::listLines()
{
    attempt(this, u"Database Error"_s, [this] {
        QStringList headers{u"Designation"_s, u"Type"_s, u"Gen"_s, u"Stage"_s, u"Status"_s, u"Trials"_s, u"Traits"_s,
                            u"Female Parent"_s,
                            u"Male Parent"_s, u"Pedigree"_s, u"Market Class"_s, u"Accession/PI"_s, u"Notes"_s};
        const qsizetype own = 6, always = headers.size() - 1; // with the id, before and after trials and traits
        const QStringList optional{u"Species"_s, u"Synonyms"_s, u"Population"_s, u"Organization"_s,
                                   u"Variety"_s, u"Country"_s};
        const auto lines = [this, search = m_search->text(), stage = m_stage->currentData().toString(),
                            status = m_status->currentData().toString()](const RowSink &sink) {
            m_db.germplasm(sink, search, stage, status);
        };
        const auto extras = [](const QVariantList &line) {
            const QByteArray json = line.last().toString().toUtf8();
            return json.isEmpty() ? QVariantMap() : QJsonDocument::fromJson(json).object().toVariantMap();
        };
        // The rest is shown when there is something in it, in any line.
        QList<bool> used(optional.size(), false);
        QStringList extraNames;
        lines([&](const QVariantList &line) {
            for (qsizetype i = 0; i < optional.size(); ++i) {
                if (!used[i]) {
                    const QString value = line[always + i].toString();
                    used[i] = !value.isEmpty() && (i > 0 || value != "Triticum aestivum"_L1);
                }
            }
            for (const QString &name : extras(line).keys()) {
                if (!extraNames.contains(name))
                    extraNames << name;
            }
        });
        QList<qsizetype> filled;
        for (qsizetype i = 0; i < optional.size(); ++i) {
            if (used[i]) {
                filled << always + i;
                headers << optional[i];
            }
        }
        m_table->setSource(headers + extraNames, [=, this](const RowSink &sink) {
            lines([&](const QVariantList &line) {
                const Database::LineUse use = m_use.value(line[0].toLongLong());
                QVariantList row = line.first(own);
                row << use.trials << use.traits << line.sliced(own, always - own);
                for (qsizetype column : filled)
                    row << line[column];
                if (!extraNames.isEmpty()) {
                    const QVariantMap values = extras(line);
                    for (const QString &name : extraNames)
                        row << values.value(name);
                }
                sink(row);
            });
        });
    });
}

void GermplasmPage::importAccessions()
{
    if (ColumnImportDialog(m_db, ColumnImportDialog::Accessions, this).exec() == QDialog::Accepted)
        emit changed();
}

void GermplasmPage::edit(qint64 id)
{
    QVariantMap old;
    QStringList names{QString()};
    QString female, male;
    if (!attempt(this, u"Database Error"_s, [&] {
            names += m_db.designations();
            if (id == 0)
                return;
            old = m_db.record(u"germplasm"_s, id);
            const auto nameOf = [&](const QString &column) {
                const qint64 parent = old.value(column).toLongLong();
                return parent ? m_db.record(u"germplasm"_s, parent).value(u"designation"_s).toString() : QString();
            };
            female = nameOf(u"female_parent_id"_s);
            male = nameOf(u"male_parent_id"_s);
        }))
        return;

    const QStringList stages = QStringList{QString()} + stageNames();
    FormDialog dialog(id ? u"Edit Line"_s : u"Add Line"_s, {
        {u"designation"_s, u"Designation"_s, Field::Text, old.value(u"designation"_s), {}, true},
        {u"germplasm_type"_s, u"Type"_s, Field::EditableChoice, old.value(u"germplasm_type"_s, u"Breeding Line"_s),
         {u"Breeding Line"_s, u"Cultivar"_s, u"DH Line"_s, u"F1"_s, u"Landrace"_s, u"Genetic Stock"_s,
          u"Wild Relative"_s}, true},
        {u"filial_generation"_s, u"Generation"_s, Field::Text, old.value(u"filial_generation"_s)},
        {u"stage"_s, u"Stage"_s, Field::Choice, old.value(u"stage"_s), stages},
        {u"status"_s, u"Status"_s, Field::Choice, old.value(u"status"_s, u"Active"_s), statusNames()},
        {u"female"_s, u"Female parent"_s, Field::EditableChoice, female, names},
        {u"male"_s, u"Male parent"_s, Field::EditableChoice, male, names},
        {u"pedigree_string"_s, u"Pedigree"_s, Field::Text, old.value(u"pedigree_string"_s)},
        {u"market_class"_s, u"Market class"_s, Field::EditableChoice, old.value(u"market_class"_s),
         {QString(), u"Hard Red Winter"_s, u"Hard White"_s, u"Soft Red Winter"_s, u"Soft White"_s,
          u"Hard Red Spring"_s, u"Durum"_s}},
        {u"accession_number"_s, u"Accession / PI"_s, Field::Text, old.value(u"accession_number"_s)},
        {u"species"_s, u"Species"_s, Field::EditableChoice, old.value(u"species"_s, u"Triticum aestivum"_s),
         {QString(), u"Triticum aestivum"_s, u"Triticum durum"_s, u"Triticum sp."_s}},
        {u"synonyms"_s, u"Synonyms (comma between)"_s, Field::Text, old.value(u"synonyms"_s)},
        {u"population"_s, u"Population"_s, Field::Text, old.value(u"population"_s)},
        {u"organization"_s, u"Organization"_s, Field::Text, old.value(u"organization"_s)},
        {u"variety_name"_s, u"Variety name"_s, Field::Text, old.value(u"variety_name"_s)},
        {u"country_of_origin"_s, u"Country of origin"_s, Field::Text, old.value(u"country_of_origin"_s)},
        {u"notes"_s, u"Notes"_s, Field::Text, old.value(u"notes"_s)},
    }, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (attempt(this, u"Save Error"_s, [&] {
            QVariantMap values = dialog.values();
            for (const auto &[key, column] : {std::pair{u"female"_s, u"female_parent_id"_s},
                                              std::pair{u"male"_s, u"male_parent_id"_s}}) {
                const QString name = values.take(key).toString();
                if (name.isEmpty()) {
                    values.insert(column, QVariant());
                    continue;
                }
                const qint64 parent = m_db.germplasmId(name);
                if (parent == 0)
                    throw Error(u"Parent \"%1\" is not in the database. Add it first."_s.arg(name));
                if (parent == id)
                    throw Error(u"A line cannot be its own parent."_s);
                values.insert(column, parent);
            }
            m_db.save(u"germplasm"_s, id, values);
        }))
        emit changed();
}

void GermplasmPage::showDetails(qint64 id)
{
    QDialog dialog(this);
    dialog.resize(820, 520);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel;
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(summary);
    auto *tabs = new QTabWidget;
    layout->addWidget(tabs);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (!attempt(this, u"Database Error"_s, [&] {
            const QVariantMap line = m_db.record(u"germplasm"_s, id);
            dialog.setWindowTitle(line.value(u"designation"_s).toString());
            QStringList parts;
            for (const auto &[label, key] : {std::pair{u"Pedigree"_s, u"pedigree_string"_s},
                                             std::pair{u"Type"_s, u"germplasm_type"_s},
                                             std::pair{u"Generation"_s, u"filial_generation"_s},
                                             std::pair{u"Stage"_s, u"stage"_s},
                                             std::pair{u"Status"_s, u"status"_s},
                                             std::pair{u"Market class"_s, u"market_class"_s},
                                             std::pair{u"Accession/PI"_s, u"accession_number"_s},
                                             std::pair{u"Species"_s, u"species"_s},
                                             std::pair{u"Synonyms"_s, u"synonyms"_s},
                                             std::pair{u"Population"_s, u"population"_s},
                                             std::pair{u"Organization"_s, u"organization"_s},
                                             std::pair{u"Variety"_s, u"variety_name"_s},
                                             std::pair{u"Country"_s, u"country_of_origin"_s},
                                             std::pair{u"Notes"_s, u"notes"_s}}) {
                const QString value = line.value(key).toString();
                if (!value.isEmpty())
                    parts << label + u": "_s + value;
            }
            summary->setText(parts.join(u"   |   "_s));

            auto *tree = new QTreeWidget;
            tree->setHeaderLabels({u"Ancestor"_s, u"Generation"_s, u"Pedigree"_s});
            const std::function<void(QTreeWidgetItem *, qint64, const QString &, int)> addAncestors =
                [&](QTreeWidgetItem *above, qint64 lineId, const QString &role, int depth) {
                    const QVariantMap r = m_db.record(u"germplasm"_s, lineId);
                    const QStringList texts{role + r.value(u"designation"_s).toString(),
                                            r.value(u"filial_generation"_s).toString(),
                                            r.value(u"pedigree_string"_s).toString()};
                    auto *item = above ? new QTreeWidgetItem(above, texts) : new QTreeWidgetItem(tree, texts);
                    if (depth >= 8) // also ends a circular pedigree
                        return;
                    const qint64 female = r.value(u"female_parent_id"_s).toLongLong();
                    const qint64 male = r.value(u"male_parent_id"_s).toLongLong();
                    if (female)
                        addAncestors(item, female, male ? u"♀ "_s : u"from "_s, depth + 1);
                    if (male)
                        addAncestors(item, male, u"♂ "_s, depth + 1);
                };
            addAncestors(nullptr, id, {}, 0);
            tree->expandAll();
            tree->resizeColumnToContents(0);
            tabs->addTab(tree, u"Pedigree"_s);

            const auto addTable = [&](const QString &title, const QStringList &headers, const Rows &rows) {
                auto *table = new DataTable;
                table->setRows(headers, rows);
                tabs->addTab(table, u"%1 (%2)"_s.arg(title).arg(rows.size()));
            };
            addTable(u"Trial Results"_s, {u"Year"_s, u"Trial"_s, u"Location"_s, u"Trait"_s, u"Unit"_s, u"Line Mean"_s,
                                          u"Plots"_s, u"Trial Mean"_s}, m_db.performance(id));
            addTable(u"Progeny"_s, {u"Designation"_s, u"Type"_s, u"Gen"_s, u"Stage"_s, u"Status"_s, u"Pedigree"_s},
                     m_db.progeny(id));
            addTable(u"Markers"_s, {u"Gene / QTL"_s, u"Marker"_s, u"Chr"_s, u"Allele Call"_s, u"Favorable"_s, u"Date"_s},
                     m_db.genotypes(id));
            addTable(u"Seed"_s, {u"Lot"_s, u"Year"_s, u"Storage"_s, u"Weight (g)"_s, u"Germ (%)"_s}, m_db.seedOf(id));
        }))
        return;
    dialog.exec();
}

void GermplasmPage::setStage()
{
    const QList<qint64> ids = m_table->selectedIds();
    if (ids.isEmpty()) {
        QMessageBox::information(this, u"Set Stage"_s, u"Select one or more lines first."_s);
        return;
    }
    FormDialog dialog(u"Set Stage / Status"_s, {
        {u"stage"_s, u"New stage"_s, Field::Choice, {}, QStringList{QString()} + stageNames()},
        {u"status"_s, u"New status"_s, Field::Choice, {}, QStringList{QString()} + statusNames()},
    }, this, u"Applies to %1 selected line(s). Blank fields stay as they are."_s.arg(ids.size()));
    if (dialog.exec() == QDialog::Accepted && attempt(this, u"Save Error"_s, [&] {
            m_db.setStage(ids, dialog.values()[u"stage"_s].toString(), dialog.values()[u"status"_s].toString());
        }))
        emit changed();
}

void GermplasmPage::derive()
{
    const QList<qint64> ids = m_table->selectedIds();
    if (ids.isEmpty()) {
        QMessageBox::information(this, u"Derive Lines"_s, u"Select one or more parent lines first."_s);
        return;
    }
    FormDialog dialog(u"Derive Lines"_s, {
        {u"count"_s, u"New lines from each"_s, Field::Integer, 1, {}, true},
        {u"generation"_s, u"Generation"_s},
        {u"stage"_s, u"Stage"_s, Field::Choice, u"Segregating"_s, QStringList{QString()} + stageNames()},
    }, this, u"Creates selections named PARENT-1, PARENT-2, ... from %1 selected line(s). "
             "Leave Generation blank to move one generation on (F4 becomes F5)."_s.arg(ids.size()));
    if (dialog.exec() != QDialog::Accepted)
        return;
    int created = 0;
    if (attempt(this, u"Derive Error"_s, [&] {
            const qint64 count = dialog.values()[u"count"_s].toLongLong();
            if (count < 1 || count * ids.size() > 20000)
                throw Error(u"Enter a number that creates between 1 and 20000 lines."_s);
            created = m_db.deriveLines(ids, int(count), dialog.values()[u"generation"_s].toString(),
                                       dialog.values()[u"stage"_s].toString());
        })) {
        emit changed();
        showResult(this, u"Lines Created"_s, u"Created %1 new lines."_s.arg(created));
    }
}

// ---- Crosses ----

CrossesPage::CrossesPage(Database &db) : Page(db)
{
    m_search = searchBox(u"Cross code, parent or resulting line..."_s);
    connect(m_search, &QLineEdit::textChanged, this, &CrossesPage::refresh);
    m_table = new DataTable(u"crosses"_s);
    auto *filters = new QHBoxLayout;
    filters->addWidget(m_search);
    filters->addWidget(countLabel(m_table));
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this] { edit(); });
    auto *actions = new QHBoxLayout;
    addButton(actions, u"Record Cross..."_s, [this] { record(); });
    addButton(actions, u"Edit..."_s, [this] { edit(); });
    actions->addStretch();
    addButton(actions, u"Delete..."_s, [this] {
        const qint64 id = oneSelected(m_table);
        if (id && confirm(u"Delete Cross"_s, u"Delete this cross record? The resulting line stays in Germplasm."_s)
            && attempt(this, u"Delete Error"_s, [&] { m_db.remove(u"crosses"_s, id); }))
            emit changed();
    });
    addButton(actions, u"Export CSV..."_s, [this] { m_table->exportCsv(u"crosses.csv"_s); });
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(filters);
    layout->addWidget(m_table);
    layout->addLayout(actions);
}

void CrossesPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        m_table->setSource({u"Cross"_s, u"Female"_s, u"Male"_s, u"Type"_s, u"Pollinated"_s, u"Seeds"_s,
                            u"Resulting Line"_s, u"Pedigree"_s, u"Notes"_s},
                           [this, search = m_search->text()](const RowSink &sink) { m_db.crosses(sink, search); });
    });
}

void CrossesPage::record()
{
    QStringList names;
    QString code;
    if (!attempt(this, u"Database Error"_s, [&] {
            names = m_db.designations();
            code = m_db.nextCrossCode();
        }))
        return;
    NewCrossDialog dialog(names, code, this);
    while (dialog.exec() == QDialog::Accepted) {
        const CrossRecord cross = dialog.record();
        QStringList unknown;
        for (const QString &parent : {cross.female, cross.male}) {
            if (!parent.isEmpty() && !names.contains(parent) && !unknown.contains(parent))
                unknown << parent;
        }
        if (!unknown.isEmpty()
            && !confirm(u"New Parent"_s, u"Not in the database yet: %1\n\nAdd as a new line?"_s.arg(unknown.join(u", "_s))))
            continue;
        QString pedigree;
        if (!attempt(this, u"Cross Error"_s, [&] { pedigree = m_db.recordCross(cross); }))
            continue; // the entered values are kept
        emit changed();
        showResult(this, u"Cross Recorded"_s,
                   u"Created %1\nPedigree: %2"_s.arg(cross.resultingDesignation, pedigree));
        return;
    }
}

void CrossesPage::edit()
{
    const qint64 id = oneSelected(m_table);
    QVariantMap old;
    if (!id || !attempt(this, u"Database Error"_s, [&] { old = m_db.record(u"crosses"_s, id); }))
        return;
    FormDialog dialog(u"Edit Cross "_s + old[u"cross_code"_s].toString(), {
        {u"emasculation_date"_s, u"Emasculated"_s, Field::Date, old[u"emasculation_date"_s]},
        {u"pollination_date"_s, u"Pollinated"_s, Field::Date, old[u"pollination_date"_s]},
        {u"seeds_harvested"_s, u"Seeds harvested"_s, Field::Integer, old[u"seeds_harvested"_s]},
        {u"notes"_s, u"Notes"_s, Field::Text, old[u"notes"_s]},
    }, this);
    if (dialog.exec() == QDialog::Accepted
        && attempt(this, u"Save Error"_s, [&] { m_db.save(u"crosses"_s, id, dialog.values()); }))
        emit changed();
}

// ---- Seed ----

SeedPage::SeedPage(Database &db) : Page(db)
{
    auto *filters = new QHBoxLayout;
    m_search = searchBox(u"Lot barcode, designation or storage location..."_s);
    m_hideDepleted = new QCheckBox(u"Hide depleted lots"_s);
    m_hideDepleted->setChecked(true);
    filters->addWidget(m_search);
    filters->addWidget(m_hideDepleted);
    connect(m_search, &QLineEdit::textChanged, this, &SeedPage::refresh);
    connect(m_hideDepleted, &QCheckBox::toggled, this, &SeedPage::refresh);
    m_table = new DataTable(u"seed"_s);
    filters->addWidget(countLabel(m_table));
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this] { showLedger(); });
    auto *actions = new QHBoxLayout;
    addButton(actions, u"Add Seed Lot..."_s, [this] { add(); });
    addButton(actions, u"Edit..."_s, [this] { edit(); });
    addButton(actions, u"Take Out..."_s, [this] { adjust(true); });
    addButton(actions, u"Put In..."_s, [this] { adjust(false); });
    addButton(actions, u"Movements..."_s, [this] { showLedger(); });
    actions->addStretch();
    addButton(actions, u"Export CSV..."_s, [this] { m_table->exportCsv(u"seed_inventory.csv"_s); });
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(filters);
    layout->addWidget(m_table);
    layout->addLayout(actions);
}

void SeedPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        m_table->setSource({u"Lot Barcode"_s, u"Designation"_s, u"Year"_s, u"Storage Location"_s, u"Weight (g)"_s,
                            u"Initial (g)"_s, u"Kernels"_s, u"TKW (g)"_s, u"Germ (%)"_s, u"Treatment"_s, u"Notes"_s},
                           [this, search = m_search->text(), hide = m_hideDepleted->isChecked()](const RowSink &sink) {
                               m_db.inventory(sink, search, hide);
                           });
    });
}

namespace {

QList<Field> seedFields(const QVariantMap &old)
{
    return {
        {u"harvest_year"_s, u"Harvest year"_s, Field::Integer,
         old.value(u"harvest_year"_s, QDate::currentDate().year()), {}, true},
        {u"storage_location"_s, u"Storage location"_s, Field::Text, old.value(u"storage_location"_s), {}, true},
        {u"tkw_g"_s, u"TKW (g)"_s, Field::Real, old.value(u"tkw_g"_s)},
        {u"kernel_count"_s, u"Kernel count"_s, Field::Integer, old.value(u"kernel_count"_s)},
        {u"germination_pct"_s, u"Germination (%)"_s, Field::Real, old.value(u"germination_pct"_s)},
        {u"seed_treatment"_s, u"Seed treatment"_s, Field::Text, old.value(u"seed_treatment"_s)},
        {u"notes"_s, u"Notes"_s, Field::Text, old.value(u"notes"_s)},
    };
}

} // namespace

void SeedPage::add()
{
    QStringList names;
    QString barcode;
    if (!attempt(this, u"Database Error"_s, [&] {
            names = m_db.designations();
            barcode = m_db.nextLotBarcode();
        }))
        return;
    const QList<Field> first{
        {u"lot_barcode"_s, u"Lot barcode"_s, Field::Text, barcode, {}, true},
        {u"line"_s, u"Line"_s, Field::EditableChoice, {}, names, true},
        {u"weight"_s, u"Weight (g)"_s, Field::Real, {}, {}, true},
    };
    FormDialog dialog(u"Add Seed Lot"_s, first + seedFields({}), this);
    if (dialog.exec() == QDialog::Accepted && attempt(this, u"Save Error"_s, [&] {
            QVariantMap values = dialog.values();
            const QString line = values.take(u"line"_s).toString();
            const double weight = values.take(u"weight"_s).toDouble();
            const qint64 lineId = m_db.germplasmId(line);
            if (lineId == 0)
                throw Error(u"Line \"%1\" is not in the database."_s.arg(line));
            values.insert(u"germplasm_id"_s, lineId);
            m_db.addSeedLot(values, weight);
        }))
        emit changed();
}

void SeedPage::edit()
{
    const qint64 id = oneSelected(m_table);
    QVariantMap old;
    if (!id || !attempt(this, u"Database Error"_s, [&] { old = m_db.record(u"seed_lots"_s, id); }))
        return;
    FormDialog dialog(u"Edit Seed Lot "_s + old[u"lot_barcode"_s].toString(), seedFields(old), this,
                      u"To change the weight, use Take Out or Put In, so that every movement is recorded."_s);
    if (dialog.exec() == QDialog::Accepted
        && attempt(this, u"Save Error"_s, [&] { m_db.save(u"seed_lots"_s, id, dialog.values()); }))
        emit changed();
}

void SeedPage::adjust(bool withdraw)
{
    const qint64 id = oneSelected(m_table);
    if (!id)
        return;
    FormDialog dialog(withdraw ? u"Take Out Seed"_s : u"Put In Seed"_s, {
        {u"amount"_s, u"Amount (g)"_s, Field::Real, {}, {}, true},
        {u"reason"_s, u"Reason"_s, Field::EditableChoice, {},
         withdraw ? QStringList{u"Planting"_s, u"Quality test"_s, u"Germination test"_s, u"Shipment"_s, u"Discarded"_s, u"Correction"_s}
                  : QStringList{u"Harvest"_s, u"Returned"_s, u"Correction"_s}, true},
    }, this);
    if (dialog.exec() == QDialog::Accepted && attempt(this, u"Save Error"_s, [&] {
            const double amount = dialog.values()[u"amount"_s].toDouble();
            if (amount <= 0)
                throw Error(u"The amount must be more than 0."_s);
            m_db.adjustSeed(id, withdraw ? -amount : amount, dialog.values()[u"reason"_s].toString());
        }))
        emit changed();
}

void SeedPage::showLedger()
{
    const qint64 id = oneSelected(m_table);
    if (!id)
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(u"Seed Movements"_s);
    dialog.resize(560, 360);
    auto *layout = new QVBoxLayout(&dialog);
    auto *table = new DataTable;
    layout->addWidget(table);
    if (attempt(this, u"Database Error"_s, [&] {
            table->setRows({u"Date"_s, u"Change (g)"_s, u"Balance (g)"_s, u"Reason"_s}, m_db.seedTransactions(id));
        }))
        dialog.exec();
}

// ---- Markers ----

MarkersPage::MarkersPage(Database &db) : Page(db)
{
    auto *filters = new QHBoxLayout;
    m_search = searchBox(u"Designation, gene/QTL (e.g., Fhb7, Wsm2, Rht) or marker..."_s);
    m_matrix = new QCheckBox(u"Lines × markers"_s);
    m_matrix->setChecked(true);
    filters->addWidget(m_search);
    filters->addWidget(m_matrix);
    connect(m_search, &QLineEdit::textChanged, this, &MarkersPage::refresh);
    connect(m_matrix, &QCheckBox::toggled, this, &MarkersPage::refresh);
    m_table = new DataTable(u"marker_calls"_s);
    connect(m_table, &DataTable::filled, this, &MarkersPage::paintCalls);
    filters->addWidget(countLabel(m_table));
    auto *actions = new QHBoxLayout;
    addButton(actions, u"Import KASP Plate..."_s, [this] { importPlate(); });
    actions->addWidget(new QLabel(u"Green: favorable allele. Yellow: mixed. Red: unfavorable."_s));
    actions->addStretch();
    addButton(actions, u"Export CSV..."_s, [this] { m_table->exportCsv(u"marker_calls.csv"_s); });
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(filters);
    layout->addWidget(m_table);
    layout->addLayout(actions);
}

void MarkersPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        const auto calls = [this, search = m_search->text()](const RowSink &sink) { m_db.markerCalls(sink, search); };
        m_favorable.clear();
        if (!m_matrix->isChecked()) {
            m_table->setSource({u"Designation"_s, u"Gene / QTL"_s, u"Marker"_s, u"Chr"_s, u"Allele Call"_s,
                                u"Favorable"_s, u"Date"_s, u"Source"_s}, calls);
            return;
        }
        QStringList headers{u"Designation"_s, u"Favorable"_s};
        QHash<QString, int> column; // in the row, which starts with an id
        for (const QVariantList &marker : m_db.markersCalled(m_search->text())) {
            headers << marker[1].toString();
            column.insert(marker[1].toString(), int(headers.size()));
            m_favorable << marker[2].toString();
        }
        const auto lines = [calls, column, width = headers.size() + 1](const RowSink &sink) {
            QVariantList line; // the calls of one line follow each other
            qint64 number = 0;
            int favorable = 0;
            const auto finish = [&] {
                if (line.isEmpty())
                    return;
                line[2] = favorable;
                sink(line);
            };
            calls([&](const QVariantList &c) {
                if (line.isEmpty() || line[1] != c[1]) {
                    finish();
                    line = QVariantList(width);
                    line[0] = ++number;
                    line[1] = c[1];
                    favorable = 0;
                }
                line[column[c[3].toString()]] = c[5];
                favorable += matchAllele(c[5].toString(), c[6].toString()) == MarkerMatch::Favorable;
            });
            finish();
        };
        // With very many markers, fewer lines are put on the screen.
        m_table->setSource(headers, lines, std::clamp<qsizetype>(200000 / headers.size(), 100, 5000));
    });
}

void MarkersPage::paintCalls()
{
    const QSignalBlocker blocker(m_table), modelBlocker(m_table->model()); // see DataTable::fill
    const auto paint = [](QTableWidgetItem *item, const QString &favorable) {
        switch (matchAllele(item->text(), favorable)) {
        case MarkerMatch::Favorable: item->setBackground(QColor(60, 170, 80, 90)); break;
        case MarkerMatch::Mixed: item->setBackground(QColor(230, 190, 40, 90)); break;
        case MarkerMatch::Unfavorable: item->setBackground(QColor(210, 70, 60, 80)); break;
        case MarkerMatch::Unknown: break;
        }
    };
    for (int r = 0; r < m_table->rowCount(); ++r) {
        if (!m_matrix->isChecked())
            paint(m_table->item(r, 4), m_table->item(r, 5)->text());
        for (int c = 0; c < m_favorable.size(); ++c)
            paint(m_table->item(r, c + 2), m_favorable[c]);
    }
}

void MarkersPage::importPlate()
{
    const QString file = QFileDialog::getOpenFileName(this, u"Select KASP Plate CSV/Excel"_s, {},
                                                      spreadsheetFilter());
    if (file.isEmpty())
        return;
    int count = 0;
    QStringList warnings;
    if (attempt(this, u"KASP Import Error"_s, [&] { count = m_db.importKasp(file, &warnings); })) {
        emit changed();
        showResult(this, u"KASP Import Complete"_s, u"Imported %1 marker calls."_s.arg(count), warnings);
    }
}

// ---- Traits, locations, marker list ----

ListPage::ListPage(Database &db, Kind kind) : Page(db), m_kind(kind)
{
    m_tableName = kind == Traits ? u"traits"_s : kind == Locations ? u"locations"_s : u"markers"_s;
    m_table = new DataTable(m_tableName);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row) { edit(m_table->rowId(row)); });
    auto *actions = new QHBoxLayout;
    addButton(actions, u"Add..."_s, [this] { edit(0); });
    addButton(actions, u"Edit..."_s, [this] {
        if (const qint64 id = oneSelected(m_table))
            edit(id);
    });
    if (kind == Locations)
        addButton(actions, u"Import Locations..."_s, [this] { importLocations(); });
    actions->addStretch();
    addButton(actions, u"Delete..."_s, [this] {
        const qint64 id = oneSelected(m_table);
        if (id && confirm(u"Delete"_s, u"Delete the selected entry?"_s)
            && attempt(this, u"Delete Error"_s, [&] { m_db.remove(m_tableName, id); }))
            emit changed();
    });
    addButton(actions, u"Export CSV..."_s, [this] { m_table->exportCsv(m_tableName + u".csv"_s); });
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_table);
    layout->addLayout(actions);
}

void ListPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        if (m_kind == Traits) {
            m_table->setRows({u"Name"_s, u"Code"_s, u"Description"_s, u"Category"_s, u"Unit"_s, u"Data Type"_s,
                              u"Min"_s, u"Max"_s, u"Index Weight"_s, u"Ontology ID"_s}, m_db.traitList());
        } else if (m_kind == Locations) {
            m_table->setRows({u"Name"_s, u"Abbreviation"_s, u"Country Code"_s, u"Country Name"_s, u"Program"_s,
                              u"Type"_s, u"Latitude"_s, u"Longitude"_s, u"Altitude"_s, u"NOAA Station ID"_s},
                             m_db.locationList());
        } else {
            m_table->setRows({u"Marker"_s, u"Gene / QTL"_s, u"Chr"_s, u"Position (bp)"_s, u"Favorable Allele"_s,
                              u"Assay"_s}, m_db.markerList());
        }
    });
}

void ListPage::edit(qint64 id)
{
    QVariantMap old;
    if (id && !attempt(this, u"Database Error"_s, [&] { old = m_db.record(m_tableName, id); }))
        return;
    QList<Field> fields;
    if (m_kind == Traits) {
        fields = traitFields(old);
    } else if (m_kind == Locations) {
        fields = {
            {u"location_name"_s, u"Name"_s, Field::Text, old[u"location_name"_s], {}, true},
            {u"location_code"_s, u"Abbreviation"_s, Field::Text, old[u"location_code"_s], {}, true},
            {u"country_code"_s, u"Country code (e.g., USA)"_s, Field::Text, old[u"country_code"_s]},
            {u"country_name"_s, u"Country name"_s, Field::Text, old[u"country_name"_s]},
            {u"program"_s, u"Program"_s, Field::Text, old[u"program"_s]},
            {u"location_type"_s, u"Type"_s, Field::EditableChoice, old.value(u"location_type"_s, u"Field"_s),
             {u"Farm"_s, u"Field"_s, u"Greenhouse"_s, u"Screenhouse"_s, u"Growth Chamber"_s, u"Lab"_s,
              u"Storage"_s, u"Other"_s}, true},
            {u"latitude"_s, u"Latitude (decimal degrees)"_s, Field::Real, old[u"latitude"_s]},
            {u"longitude"_s, u"Longitude (west is negative)"_s, Field::Real, old[u"longitude"_s]},
            {u"altitude"_s, u"Altitude (m)"_s, Field::Real, old[u"altitude"_s]},
            {u"noaa_station_id"_s, u"NOAA station ID"_s, Field::Text, old[u"noaa_station_id"_s]},
            {u"notes"_s, u"Notes"_s, Field::Text, old[u"notes"_s]},
        };
    } else {
        fields = {
            {u"marker_name"_s, u"Marker"_s, Field::Text, old[u"marker_name"_s], {}, true},
            {u"gene_or_qtl"_s, u"Gene / QTL"_s, Field::Text, old[u"gene_or_qtl"_s]},
            {u"chromosome"_s, u"Chromosome"_s, Field::Text, old[u"chromosome"_s]},
            {u"position_bp"_s, u"Position (bp)"_s, Field::Integer, old[u"position_bp"_s]},
            {u"favorable_allele"_s, u"Favorable allele"_s, Field::Text, old[u"favorable_allele"_s]},
            {u"assay_type"_s, u"Assay"_s, Field::Text, old.value(u"assay_type"_s, u"KASP"_s)},
        };
    }
    FormDialog dialog(id ? u"Edit"_s : u"Add"_s, fields, this);
    if (dialog.exec() == QDialog::Accepted && attempt(this, u"Save Error"_s, [&] {
            if (m_kind == Locations)
                m_db.saveLocation(id, dialog.values());
            else
                m_db.save(m_tableName, id, dialog.values());
        }))
        emit changed();
}

void ListPage::importLocations()
{
    const QString file = QFileDialog::getOpenFileName(this, u"Import Locations"_s, {},
                                                      spreadsheetFilter());
    if (file.isEmpty())
        return;
    int count = 0;
    if (attempt(this, u"Import Error"_s, [&] { count = m_db.importLocations(file); })) {
        emit changed();
        showResult(this, u"Import Complete"_s, u"Added or updated %1 locations."_s.arg(count));
    }
}

// ---- History ----

HistoryPage::HistoryPage(Database &db) : Page(db)
{
    m_search = searchBox(u"Line, plot, trait, trial or action..."_s);
    connect(m_search, &QLineEdit::textChanged, this, &HistoryPage::refresh);
    m_table = new DataTable(u"history"_s);
    auto *filters = new QHBoxLayout;
    filters->addWidget(m_search);
    filters->addWidget(countLabel(m_table));
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(filters);
    layout->addWidget(m_table);
}

void HistoryPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        m_table->setSource({u"When"_s, u"Action"_s, u"Item"_s, u"Details"_s},
                           [this, search = m_search->text()](const RowSink &sink) { m_db.history(sink, search); });
    });
}
