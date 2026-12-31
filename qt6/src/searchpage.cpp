#include "searchpage.h"

#include "conditionlist.h"
#include "labeldialog.h"
#include "lineprofile.h"
#include "settings.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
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
                       u"Lines: a condition on a trait is about the mean of the plots of the line."_s);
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

    m_conditions = new ConditionList([this](const SearchField &field) {
        QStringList values;
        attempt(this, u"Database Error"_s, [&] { values = m_db.searchSuggestions(field); });
        return values;
    });
    connect(m_conditions, &ConditionList::searchRequested, this, [this] { find(); });

    auto *buttons = new QHBoxLayout;
    addButton(buttons, u"Add Condition"_s, [this] { m_conditions->add(); });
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
            LabelDialog(plotLabels(m_db, 0, u"search"_s), this).exec();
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
    layout->addWidget(m_conditions);
    layout->addLayout(buttons);
    layout->addWidget(m_table, 1);
    layout->addLayout(results);
    layout->addLayout(actions);
    listSaved({});
}

void SearchPage::refresh()
{
    QList<SearchField> fields;
    if (attempt(this, u"Database Error"_s, [&] { fields = m_db.searchFields(true); })) // with new traits and markers
        m_conditions->setFields(fields, {u"Line"_s, u"Trial"_s, u"Plot"_s, u"Trait"_s, u"Marker"_s});
    if (m_searched)
        find(true);
}

Search SearchPage::currentSearch() const
{
    Search search;
    search.lines = m_kind->currentData().toBool();
    search.conditions = m_conditions->conditions();
    return search;
}

void SearchPage::showSearch(const Search &search)
{
    m_kind->setCurrentIndex(search.lines ? 1 : 0);
    m_conditions->setConditions(search.conditions);
}

void SearchPage::find(bool quiet)
{
    Search search = currentSearch();
    search.conditions = m_conditions->filledConditions();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto action = [&] {
        m_found = m_db.search(search);
        m_searched = true;
        m_table->setSource(foundColumns(m_found), [this, found = m_found](const RowSink &sink) { m_db.foundRows(found, sink); });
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

void SearchPage::open(const Search &search)
{
    m_saved->setCurrentIndex(0);
    m_deleteSaved->setEnabled(false);
    m_table->clearFilters();
    showSearch(search);
    find();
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
