#include "searchpage.h"

#include "labeldialog.h"
#include "lineprofile.h"
#include "settings.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStringListModel>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

const QString savedGroup = u"searches"_s;

QString amount(qint64 n, const QString &what)
{
    return QLocale(QLocale::English).toString(n) + u' ' + what + (n == 1 ? QString() : u"s"_s);
}

} // namespace

SearchPage::SearchPage(Database &db) : Page(db)
{
    m_kind = new QComboBox;
    m_kind->addItem(u"Plots"_s, false);
    m_kind->addItem(u"Lines"_s, true);
    m_kind->setToolTip(u"Plots: each plot must meet the conditions.\n"
                        "Lines: a condition on a trait is about the mean of the plots of the line."_s);
    m_saved = new QComboBox;
    m_saved->setMinimumContentsLength(18);
    m_deleteSaved = new QPushButton(u"Delete"_s);
    connect(m_saved, &QComboBox::activated, this, [this] {
        m_deleteSaved->setEnabled(m_saved->currentIndex() > 0);
        if (m_saved->currentIndex() > 0) {
            showSearch(searchFromJson(savedChoices(savedGroup)[m_saved->currentText()].toObject()));
            find();
        }
    });
    connect(m_deleteSaved, &QPushButton::clicked, this, &SearchPage::deleteSearch);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(u"Find"_s));
    top->addWidget(m_kind);
    top->addWidget(new QLabel(u"that meet all of these conditions:"_s));
    top->addStretch();
    top->addWidget(new QLabel(u"Saved searches:"_s));
    top->addWidget(m_saved);
    addButton(top, u"Save..."_s, [this] { saveSearch(); });
    top->addWidget(m_deleteSaved);

    auto *conditions = new QWidget;
    m_conditions = new QVBoxLayout(conditions);
    m_conditions->setContentsMargins(0, 0, 0, 0);

    auto *buttons = new QHBoxLayout;
    addButton(buttons, u"Add Condition"_s, [this] { addCondition(); });
    addButton(buttons, u"Clear"_s, [this] { showSearch({m_kind->currentData().toBool(), {}}); });
    QPushButton *search = addButton(buttons, u"Search"_s, [this] { find(); });
    search->setDefault(true);
    m_summary = new QLabel(u"Without a condition, everything is found."_s);
    m_summary->setWordWrap(true);
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    buttons->addWidget(m_summary, 1);

    m_table = new DataTable(u"search"_s);
    m_table->setToolTip(u"Double-click a row to see the profile of its line"_s);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row) {
        qint64 line = m_table->rowId(row);
        if (!m_found.lines && !attempt(this, u"Database Error"_s, [&] { line = m_db.lineOfPlot(line); }))
            return;
        showLineProfile(m_db, line, this);
    });
    auto *results = new QHBoxLayout;
    results->addWidget(countLabel(m_table));
    results->addStretch();
    m_selectedOnly = new QCheckBox(u"Use only the selected rows"_s);
    m_selectedOnly->setToolTip(u"Otherwise the buttons use all rows that match the column filters."_s);
    results->addWidget(m_selectedOnly);

    auto *actions = new QHBoxLayout;
    actions->addWidget(new QLabel(u"Use the result:"_s));
    addButton(actions, u"Analyze"_s, [this] {
        if (makeSubset())
            emit analysisRequested();
    });
    addButton(actions, u"Charts"_s, [this] {
        if (makeSubset())
            emit chartsRequested();
    });
    addButton(actions, u"Labels..."_s, [this] {
        if (makeSubset())
            LabelDialog(m_db, 0, u"search"_s, this).exec();
    });
    addButton(actions, u"New Trial..."_s, [this] {
        withLines([this](const QList<qint64> &ids) { emit newTrialRequested(ids); });
    });
    addButton(actions, u"Pedigree Tree"_s, [this] {
        withLines([this](const QList<qint64> &ids) { emit pedigreeRequested(ids); });
    });
    actions->addStretch();
    addButton(actions, u"Export CSV..."_s, [this] { exportRows(); });

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(conditions);
    layout->addLayout(buttons);
    layout->addWidget(m_table, 1);
    layout->addLayout(results);
    layout->addLayout(actions);
    listSaved({});
}

void SearchPage::refresh()
{
    const Search current = currentSearch();
    attempt(this, u"Database Error"_s, [this] { m_fields = m_db.searchFields(true); });
    showSearch(current); // with new traits and markers
    if (m_searched)
        find(true);
}

void SearchPage::fillFields(QComboBox *box)
{
    static const QStringList groups{u"Line"_s, u"Trial"_s, u"Plot"_s, u"Trait"_s, u"Marker"_s};
    auto *model = qobject_cast<QStandardItemModel *>(box->model());
    int level = -1;
    for (const SearchField &f : std::as_const(m_fields)) {
        if (f.level != level) {
            level = f.level;
            box->addItem(groups[level].toUpper());
            model->item(box->count() - 1)->setFlags(Qt::NoItemFlags); // a heading
        }
        box->addItem(f.name, f.key);
    }
}

void SearchPage::addCondition(const SearchCondition &condition)
{
    Row row;
    row.widget = new QWidget;
    auto *layout = new QHBoxLayout(row.widget);
    layout->setContentsMargins(0, 0, 0, 0);
    row.field = new QComboBox;
    row.field->setEditable(true); // to find one of many traits and markers by typing
    row.field->setInsertPolicy(QComboBox::NoInsert);
    row.field->setMinimumContentsLength(26);
    row.field->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    row.field->setMaxVisibleItems(30);
    fillFields(row.field);
    row.field->completer()->setCompletionMode(QCompleter::PopupCompletion);
    row.field->completer()->setFilterMode(Qt::MatchContains);
    row.test = new QComboBox;
    row.test->setMinimumContentsLength(14);
    row.value = new QLineEdit;
    row.value->setMaxLength(10'000'000); // for long lists
    auto *remove = new QToolButton;
    remove->setText(u"✕"_s);
    remove->setToolTip(u"Remove this condition"_s);
    layout->addWidget(row.field);
    layout->addWidget(row.test);
    layout->addWidget(row.value, 1);
    layout->addWidget(remove);

    const int place = condition.field.isEmpty() ? 1 : row.field->findData(condition.field);
    if (place < 0) { // not in this database: kept, so that searching tells what is missing
        row.field->addItem(condition.field.section(u'.', 1), condition.field);
        row.field->setCurrentIndex(row.field->count() - 1);
    } else {
        row.field->setCurrentIndex(place);
    }
    m_conditions->addWidget(row.widget);
    m_rows << row;
    fieldChanged(row);
    if (!condition.field.isEmpty()) {
        row.test->setCurrentIndex(std::max(0, row.test->findData(int(condition.test))));
        row.value->setText(condition.value);
    }
    connect(row.field, &QComboBox::currentIndexChanged, this, [this, row] { fieldChanged(row); });
    connect(row.field->lineEdit(), &QLineEdit::editingFinished, this, [row] { // back to the name of the chosen one
        const int typed = row.field->findText(row.field->currentText(), Qt::MatchFixedString);
        if (typed >= 0 && row.field->itemData(typed).isValid())
            row.field->setCurrentIndex(typed);
        row.field->setEditText(row.field->itemText(row.field->currentIndex()));
    });
    connect(row.test, &QComboBox::currentIndexChanged, this, [row] {
        const auto test = SearchCondition::Test(row.test->currentData().toInt());
        row.value->setEnabled(needsValue(test));
        row.value->setPlaceholderText(test == SearchCondition::OneOf || test == SearchCondition::NotOneOf
                                              ? u"Paste a list, for example a column from Excel, or type names with commas"_s
                                      : test == SearchCondition::Between ? u"80..95"_s
                                      : test == SearchCondition::Contains ? u"TAM | Jagger finds either"_s : QString());
        // Suggestions replace the whole text, which would lose a list.
        if (row.value->completer())
            row.value->completer()->setCompletionMode(test == SearchCondition::OneOf || test == SearchCondition::NotOneOf
                                                          ? QCompleter::InlineCompletion : QCompleter::PopupCompletion);
    });
    emit row.test->currentIndexChanged(row.test->currentIndex());
    connect(row.value, &QLineEdit::returnPressed, this, [this] { find(); });
    connect(remove, &QToolButton::clicked, this, [this, widget = row.widget] { removeCondition(widget); });
}

void SearchPage::removeCondition(QWidget *widget)
{
    m_rows.removeIf([widget](const Row &r) { return r.widget == widget; });
    m_conditions->removeWidget(widget);
    widget->hide();
    widget->deleteLater();
}

void SearchPage::fieldChanged(const Row &row)
{
    const QString key = row.field->currentData().toString();
    SearchField field;
    for (const SearchField &f : std::as_const(m_fields)) {
        if (f.key == key)
            field = f;
    }
    const QVariant before = row.test->currentData();
    row.test->clear();
    for (SearchCondition::Test test : testsFor(field))
        row.test->addItem(testName(test), int(test));
    row.test->setCurrentIndex(std::max(0, row.test->findData(before)));

    delete row.value->completer();
    QStringList values;
    if (!field.key.isEmpty())
        attempt(this, u"Database Error"_s, [&] { values = m_db.searchSuggestions(field); });
    if (!values.isEmpty()) {
        auto *completer = new QCompleter(values, row.value);
        completer->setCaseSensitivity(Qt::CaseInsensitive);
        completer->setFilterMode(Qt::MatchContains);
        completer->setMaxVisibleItems(12);
        row.value->setCompleter(completer);
    }
}

Search SearchPage::currentSearch() const
{
    Search search;
    search.lines = m_kind->currentData().toBool();
    for (const Row &row : m_rows) {
        search.conditions << SearchCondition{row.field->currentData().toString(),
                                             SearchCondition::Test(row.test->currentData().toInt()), row.value->text()};
    }
    return search;
}

void SearchPage::showSearch(const Search &search)
{
    while (!m_rows.isEmpty())
        removeCondition(m_rows.last().widget);
    m_kind->setCurrentIndex(search.lines ? 1 : 0);
    for (const SearchCondition &c : search.conditions)
        addCondition(c);
    if (m_rows.isEmpty())
        addCondition();
}

void SearchPage::find(bool quiet)
{
    Search search = currentSearch();
    // A line that was not filled in yet is no condition.
    search.conditions.removeIf([](const SearchCondition &c) { return needsValue(c.test) && c.value.trimmed().isEmpty(); });
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto action = [&] {
        m_found = m_db.search(search);
        m_searched = true;
        QStringList headers = m_found.lines
            ? QStringList{u"Designation"_s, u"Pedigree"_s, u"Generation"_s, u"Stage"_s, u"Status"_s, u"Plots"_s, u"Trials"_s}
            : QStringList{u"Trial"_s, u"Year"_s, u"Location"_s, u"Barcode"_s, u"Plot"_s, u"Entry"_s, u"Designation"_s,
                          u"Pedigree"_s, u"Stage"_s, u"Check"_s, u"Rep"_s, u"Block"_s, u"Range"_s, u"Pass"_s};
        for (const auto &marker : std::as_const(m_found.markers))
            headers << marker.second;
        for (const Trait &t : std::as_const(m_found.traits))
            headers << (t.unit.isEmpty() ? t.code : u"%1 (%2)"_s.arg(t.code, t.unit));
        m_table->setSource(headers, [this, found = m_found](const RowSink &sink) { m_db.foundRows(found, sink); });
        m_selectedOnly->setChecked(false);
    };
    QString error;
    try {
        action();
    } catch (const Error &e) {
        error = e.message();
    }
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) {
        m_summary->setText(error);
        if (!quiet)
            QMessageBox::warning(this, u"Search"_s, error);
        return;
    }
    QString text = m_found.lines
        ? u"%1 found, with %2 in %3."_s.arg(amount(m_found.lineCount, u"line"_s), amount(m_found.plotCount, u"plot"_s),
                                            amount(m_found.trialCount, u"trial"_s))
        : u"%1 found, of %2 in %3."_s.arg(amount(m_found.plotCount, u"plot"_s), amount(m_found.lineCount, u"line"_s),
                                          amount(m_found.trialCount, u"trial"_s));
    if (!m_found.unknown.isEmpty()) {
        text += u" Not in the database: %1%2"_s.arg(m_found.unknown.first(std::min<qsizetype>(10, m_found.unknown.size())).join(", "_L1),
                    m_found.unknown.size() > 10 ? u" and %1 more."_s.arg(m_found.unknown.size() - 10) : u"."_s);
    }
    m_summary->setText(text);
    m_summary->setToolTip(m_found.unknown.join(u'\n'));
}

void SearchPage::listSaved(const QString &current)
{
    m_saved->clear();
    m_saved->addItem(QString());
    m_saved->addItems(savedChoices(savedGroup).keys());
    m_saved->setCurrentIndex(std::max(0, m_saved->findText(current)));
    m_deleteSaved->setEnabled(m_saved->currentIndex() > 0);
}

void SearchPage::saveSearch()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, u"Save Search"_s, u"Name:"_s, QLineEdit::Normal,
                                               m_saved->currentText(), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    QJsonObject saved = savedChoices(savedGroup);
    if (saved.contains(name) && !confirm(u"Save Search"_s, u"Replace the saved search \"%1\"?"_s.arg(name)))
        return;
    saved.insert(name, toJson(currentSearch()));
    saveChoices(savedGroup, saved);
    listSaved(name);
}

void SearchPage::deleteSearch()
{
    const QString name = m_saved->currentText();
    if (name.isEmpty() || !confirm(u"Delete Search"_s, u"Delete the saved search \"%1\"? No data is deleted."_s.arg(name)))
        return;
    QJsonObject saved = savedChoices(savedGroup);
    saved.remove(name);
    saveChoices(savedGroup, saved);
    listSaved({});
}

bool SearchPage::chosenRows(QList<qint64> *ids, bool *all)
{
    if (!m_searched)
        find();
    if (!m_searched)
        return false;
    *all = !m_selectedOnly->isChecked() && !m_table->isFiltered();
    if (m_selectedOnly->isChecked())
        *ids = m_table->selectedIds();
    else if (!*all)
        *ids = m_table->matchingIds();
    if (*all ? m_table->totalRows() == 0 : ids->isEmpty()) {
        QMessageBox::information(this, u"Search"_s, m_selectedOnly->isChecked() ? u"Select rows in the table first."_s
                                                                                : u"There are no rows to use."_s);
        return false;
    }
    return true;
}

bool SearchPage::makeSubset()
{
    bool done = false;
    attempt(this, u"Search Error"_s, [&] {
        QList<qint64> ids;
        bool all = true;
        if (!chosenRows(&ids, &all))
            return;
        m_db.setSubset(m_found, all ? nullptr : &ids);
        if (m_db.subset().plots == 0) {
            QMessageBox::information(this, u"Search"_s, u"These lines have no plots."_s);
            return;
        }
        done = true;
    });
    return done;
}

void SearchPage::withLines(const std::function<void(const QList<qint64> &)> &action)
{
    QList<qint64> lines;
    attempt(this, u"Search Error"_s, [&] {
        QList<qint64> ids;
        bool all = true;
        if (chosenRows(&ids, &all))
            lines = m_db.foundLines(m_found, all ? nullptr : &ids);
    });
    if (!lines.isEmpty())
        action(lines);
}

void SearchPage::exportRows()
{
    QList<qint64> ids;
    bool all = true;
    if (!attempt(this, u"Search Error"_s, [&] {
            if (!chosenRows(&ids, &all))
                all = false, ids.clear();
        }) || (!all && ids.isEmpty()))
        return;
    // With these names, a file with plots can be imported again.
    QStringList names = m_found.lines
        ? QStringList{u"designation"_s, u"pedigree"_s, u"generation"_s, u"stage"_s, u"status"_s, u"plots"_s, u"trials"_s}
        : QStringList{u"trial_code"_s, u"harvest_year"_s, u"location"_s, u"plot_barcode"_s, u"plot_number"_s, u"entry_number"_s,
                      u"designation"_s, u"pedigree"_s, u"stage"_s, u"is_check"_s, u"rep"_s, u"block"_s, u"range_row"_s, u"pass_col"_s};
    for (const auto &marker : std::as_const(m_found.markers))
        names << marker.second;
    for (const Trait &t : std::as_const(m_found.traits))
        names << t.code;
    m_table->exportCsv(m_found.lines ? u"lines.csv"_s : u"plots.csv"_s, names, m_selectedOnly->isChecked());
}
