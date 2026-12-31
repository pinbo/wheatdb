#include "tablesearchpage.h"

#include "conditionlist.h"
#include "labeldialog.h"
#include "settings.h"
#include "tabledialogs.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;

static const QString savedGroup = u"tableSearches"_s;

TableSearchPage::TableSearchPage(Database &db) : Page(db)
{
    m_from = new QComboBox;
    m_from->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_from->setMinimumContentsLength(16);
    connect(m_from, &QComboBox::activated, this, [this] {
        m_saved->setCurrentIndex(0);
        m_deleteSaved->setEnabled(false);
        forgetResult();
        showTable();
        m_conditions->setConditions({}); // other tables have other columns
    });
    m_any = new QComboBox;
    m_any->addItem(u"all"_s, false);
    m_any->addItem(u"any"_s, true);
    m_saved = new QComboBox;
    m_saved->setMinimumContentsLength(18);
    m_deleteSaved = new QPushButton(u"Delete"_s);
    connect(m_saved, &QComboBox::activated, this, &TableSearchPage::openSaved);
    connect(m_deleteSaved, &QPushButton::clicked, this, &TableSearchPage::deleteSearch);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(u"Find rows of"_s));
    top->addWidget(m_from);
    top->addWidget(new QLabel(u"that meet"_s));
    top->addWidget(m_any);
    top->addWidget(new QLabel(u"of these conditions:"_s));
    top->addStretch();
    top->addWidget(new QLabel(u"Saved searches:"_s));
    top->addWidget(m_saved);
    addButton(top, u"Save..."_s, [this] { saveSearch(); });
    top->addWidget(m_deleteSaved);

    m_conditions = new ConditionList([this](const SearchField &field) {
        QStringList values;
        attempt(this, u"Database Error"_s, [&] { values = m_db.tableSuggestions(m_from->currentText(), field); });
        return values;
    });
    connect(m_conditions, &ConditionList::searchRequested, this, [this] { find(); });

    auto *buttons = new QHBoxLayout;
    addButton(buttons, u"Add Condition"_s, [this] { m_conditions->add(); });
    addButton(buttons, u"Clear"_s, [this] { m_conditions->setConditions({}); });
    addButton(buttons, u"Search"_s, [this] { find(); })->setDefault(true);
    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    buttons->addWidget(m_summary, 1);

    m_table = new DataTable(u"table_search"_s);
    m_table->setToolTip(u"Double-click a row to edit it"_s);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, &TableSearchPage::editRow);
    auto *results = new QHBoxLayout;
    results->addWidget(countLabel(m_table));
    results->addStretch();
    m_selectedOnly = new QCheckBox(u"Use only the selected rows"_s);
    m_selectedOnly->setToolTip(u"Otherwise the buttons use all found rows that match the column filters."_s);
    results->addWidget(m_selectedOnly);

    auto *actions = new QHBoxLayout;
    actions->addWidget(new QLabel(u"Use the result:"_s));
    for (const QString &tab : {u"Charts"_s, u"Analysis"_s, u"R"_s, u"Assistant"_s}) {
        addButton(actions, tab, [this, tab] {
            const QList<qint64> ids = chosenRows();
            if (!ids.isEmpty() && attempt(this, u"Search Error"_s, [&] { m_db.chooseRows(m_found.table.name, ids); }))
                emit workRequested(tab);
        });
    }
    addButton(actions, u"Labels..."_s, [this] {
        if (const QList<qint64> ids = chosenRows(); !ids.isEmpty())
            LabelDialog(rowLabels(m_db, m_found.table, ids), this).exec();
    });
    actions->addStretch();
    addButton(actions, u"Export CSV..."_s, [this] {
        if (!chosenRows().isEmpty())
            m_table->exportCsv(m_found.table.name + u".csv"_s, {}, m_selectedOnly->isChecked());
    });

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_conditions);
    layout->addLayout(buttons);
    layout->addWidget(m_table, 1);
    layout->addLayout(results);
    layout->addLayout(actions);
    forgetResult();
}

void TableSearchPage::forgetResult()
{
    m_searched = false;
    m_found = {};
    m_selectedOnly->setChecked(false);
    m_table->clearFilters();
    m_table->setRows({}, {});
    m_summary->setText(u"Without a condition, all rows are found."_s);
    m_summary->setToolTip({});
}

void TableSearchPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        const QString before = m_from->currentText();
        const QStringList tables = m_db.userTables();
        m_from->clear();
        m_from->addItems(tables);
        const qsizetype old = tables.indexOf(before, 0, Qt::CaseInsensitive);
        m_from->setCurrentIndex(tables.isEmpty() ? -1 : int(std::max<qsizetype>(0, old)));
        if (old < 0) { // deleted or renamed
            forgetResult();
            m_conditions->setConditions({});
        }
        listSaved(m_saved->currentText());
    });
    showTable();
    if (m_searched)
        find(true);
}

void TableSearchPage::showTable()
{
    QList<SearchField> fields;
    if (m_from->currentIndex() >= 0)
        attempt(this, u"Database Error"_s, [&] { fields = m_db.tableSearchFields(m_db.userTable(m_from->currentText())); });
    m_conditions->setFields(fields);
}

Search TableSearchPage::currentSearch() const
{
    Search search;
    search.table = m_from->currentText();
    search.any = m_any->currentData().toBool();
    search.conditions = m_conditions->conditions();
    return search;
}

void TableSearchPage::find(bool quiet)
{
    if (m_from->currentIndex() < 0) {
        m_summary->setText(u"Make or import a table in the Tables tab first."_s);
        return;
    }
    Search search = currentSearch();
    search.conditions = m_conditions->filledConditions();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    try {
        m_found = m_db.searchTable(search);
        QStringList headers;
        for (const UserColumn &c : std::as_const(m_found.table.columns))
            headers << c.name;
        m_table->setSource(headers, [this, found = m_found](const RowSink &sink) { m_db.foundTableRows(found, sink); });
        m_searched = true;
        if (!quiet)
            m_selectedOnly->setChecked(false);
    } catch (const Error &e) {
        error = e.message();
    }
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) {
        forgetResult(); // rows of an earlier search would look like the answer
        m_summary->setText(error);
        if (!quiet)
            QMessageBox::warning(this, u"Search"_s, error);
        return;
    }
    const auto number = [](qint64 n) { return QLocale(QLocale::English).toString(n); };
    QString text = u"%1 of %2 rows found."_s.arg(number(m_found.count), number(m_found.all));
    const QStringList &unknown = m_found.unknown;
    if (!unknown.isEmpty()) {
        text += u" Not in the table: "_s + unknown.first(std::min<qsizetype>(10, unknown.size())).join(u", "_s)
            + (unknown.size() > 10 ? u" and %1 more."_s.arg(unknown.size() - 10) : u"."_s);
    }
    m_summary->setText(text);
    m_summary->setToolTip(unknown.join(u'\n'));
}

// Those of tables that are in this database
void TableSearchPage::listSaved(const QString &current)
{
    m_saved->clear();
    m_saved->addItem(QString());
    const QJsonObject saved = savedChoices(savedGroup);
    for (const QString &name : saved.keys()) {
        if (m_from->findText(searchFromJson(saved[name].toObject()).table, Qt::MatchFixedString) >= 0)
            m_saved->addItem(name);
    }
    m_saved->setCurrentIndex(std::max(0, m_saved->findText(current)));
    m_deleteSaved->setEnabled(m_saved->currentIndex() > 0);
}

void TableSearchPage::openSaved()
{
    m_deleteSaved->setEnabled(m_saved->currentIndex() > 0);
    if (m_saved->currentIndex() <= 0)
        return;
    const Search search = searchFromJson(savedChoices(savedGroup)[m_saved->currentText()].toObject());
    m_from->setCurrentIndex(m_from->findText(search.table, Qt::MatchFixedString));
    m_any->setCurrentIndex(search.any ? 1 : 0);
    forgetResult();
    showTable();
    m_conditions->setConditions(search.conditions);
    find();
}

void TableSearchPage::saveSearch()
{
    if (m_from->currentIndex() < 0)
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, u"Save Search"_s, u"Name:"_s, QLineEdit::Normal, m_saved->currentText(), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    QJsonObject saved = savedChoices(savedGroup);
    if (saved.contains(name)
        && !confirm(u"Save Search"_s, u"Replace the saved search \""_s + name + u"\" of the table "_s + searchFromJson(saved[name].toObject()).table + u'?'))
        return;
    saved.insert(name, toJson(currentSearch()));
    saveChoices(savedGroup, saved);
    listSaved(name);
}

void TableSearchPage::deleteSearch()
{
    const QString name = m_saved->currentText();
    if (name.isEmpty() || !confirm(u"Delete Search"_s, u"Delete the saved search \""_s + name + u"\"? No data is deleted."_s))
        return;
    QJsonObject saved = savedChoices(savedGroup);
    saved.remove(name);
    saveChoices(savedGroup, saved);
    listSaved({});
}

QList<qint64> TableSearchPage::chosenRows()
{
    if (!m_searched)
        find();
    if (!m_searched)
        return {};
    QList<qint64> ids;
    if (!attempt(this, u"Search Error"_s, [&] { ids = m_selectedOnly->isChecked() ? m_table->selectedIds() : m_table->matchingIds(); }))
        return {};
    if (ids.isEmpty())
        QMessageBox::information(this, u"Search"_s, m_selectedOnly->isChecked() ? u"Select rows in the table first."_s : u"There are no rows to use."_s);
    return ids;
}

void TableSearchPage::editRow(int row)
{
    if (editUserRow(m_db, m_found.table, m_table->rowId(row), this))
        emit changed();
}
