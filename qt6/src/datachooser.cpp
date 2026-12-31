#include "datachooser.h"

#include "widgets.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QCompleter>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

static QString rowsText(qint64 n)
{
    return QLocale(QLocale::English).toString(n) + (n == 1 ? u" row"_s : u" rows"_s);
}

// ---- ColumnBox ----

ColumnBox::ColumnBox(QWidget *parent) : QComboBox(parent)
{
    setEditable(true);
    setInsertPolicy(QComboBox::NoInsert);
    setMaxVisibleItems(25);
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setMinimumContentsLength(16);
    completer()->setFilterMode(Qt::MatchContains);
    completer()->setCompletionMode(QCompleter::PopupCompletion);
    connect(lineEdit(), &QLineEdit::editingFinished, this, [this] {
        if (const int i = findText(currentText(), Qt::MatchFixedString); i >= 0)
            setCurrentIndex(i);
        setEditText(itemText(currentIndex())); // not a part of a name
        lineEdit()->setCursorPosition(0);
    });
    connect(this, &QComboBox::currentIndexChanged, this, &ColumnBox::chosen);
}

void ColumnBox::setColumns(const QStringList &names, const QString &current, const QString &none)
{
    const QSignalBlocker blocker(this);
    clear();
    if (!none.isEmpty())
        addItem(none, QString());
    for (const QString &name : names)
        addItem(name, name);
    setCurrentIndex(count() == 0 ? -1 : std::max(0, findData(current)));
    lineEdit()->setCursorPosition(0);
}

// ---- DataChooser ----

DataChooser::DataChooser(Database &db, int parts, QWidget *parent) : QWidget(parent), m_db(db), m_parts(parts)
{
    m_table = new QComboBox;
    m_rows = new QComboBox;
    for (QComboBox *box : {m_table, m_rows}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(16);
    }
    m_table->setToolTip(u"Tables, and views that you made with CREATE VIEW in the SQL tab"_s);
    m_rows->setToolTip(u"To use only some rows, find them in the Search tab, or select them in the Tables tab and click Use These Rows there"_s);
    connect(m_table, &QComboBox::activated, this, [this] {
        DataChoice &choice = m_db.dataChoice();
        choice.table = m_table->currentData().toString();
        choice.chosenRows = m_db.chosenTable() == choice.table;
        loadTable();
        emit dataChanged();
    });
    connect(m_rows, &QComboBox::activated, this, [this](int i) {
        m_db.dataChoice().chosenRows = i == 1;
        loadTable();
        emit dataChanged();
    });
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(u"Table:"_s, m_table);
    form->addRow(u"Rows:"_s, m_rows);

    m_valuePart = new QWidget;
    auto *valueLayout = new QVBoxLayout(m_valuePart);
    valueLayout->setContentsMargins(0, 0, 0, 0);
    m_valueTitle = new QLabel;
    m_search = searchBox(u"Find columns"_s);
    m_values = new QListWidget;
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
        for (int i = 0; i < m_values->count(); ++i)
            m_values->item(i)->setHidden(!m_values->item(i)->text().contains(text.trimmed(), Qt::CaseInsensitive));
    });
    connect(m_values, &QListWidget::itemChanged, this, [this] { readRoles(); });
    auto *buttons = new QHBoxLayout;
    const auto button = [&](const QString &text, Qt::CheckState state) {
        auto *b = new QPushButton(text);
        connect(b, &QPushButton::clicked, this, [this, state] {
            {
                const QSignalBlocker blocker(m_values);
                for (int i = 0; i < m_values->count(); ++i) {
                    if (state == Qt::Unchecked || !m_values->item(i)->isHidden())
                        m_values->item(i)->setCheckState(state);
                }
            }
            m_values->viewport()->update();
            readRoles();
        });
        buttons->addWidget(b);
    };
    button(u"Check Listed"_s, Qt::Checked);
    button(u"Check None"_s, Qt::Unchecked);
    valueLayout->addWidget(m_valueTitle);
    valueLayout->addWidget(m_search);
    valueLayout->addWidget(m_values, 1);
    valueLayout->addLayout(buttons);

    m_groupPart = new QWidget;
    auto *groupForm = new QFormLayout(m_groupPart);
    groupForm->setContentsMargins(0, 0, 0, 0);
    groupForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_group = new ColumnBox;
    m_second = new ColumnBox;
    m_block = new ColumnBox;
    m_group->setToolTip(u"The column whose groups are compared, such as the variety or treatment"_s);
    m_second->setToolTip(u"A second column with groups, such as the location, year or fertilizer"_s);
    m_block->setToolTip(u"Reps or blocks of an experiment, whose differences are taken out"_s);
    m_within = new QCheckBox(u"Blocks are numbered within And"_s);
    m_within->setToolTip(u"Check this if block 1 of one place or trial is not the same as block 1 of another"_s);
    for (ColumnBox *box : {m_group, m_second, m_block})
        connect(box, &ColumnBox::chosen, this, &DataChooser::readRoles);
    connect(m_within, &QCheckBox::toggled, this, &DataChooser::readRoles);
    groupForm->addRow(u"Compare:"_s, m_group);
    groupForm->addRow(u"And:"_s, m_second);
    groupForm->addRow(u"Block:"_s, m_block);
    groupForm->addRow(m_within);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(form);
    layout->addWidget(m_valuePart, 1);
    layout->addWidget(m_groupPart);
    showParts(parts);
}

void DataChooser::showParts(int parts)
{
    m_parts = parts;
    m_valuePart->setVisible(parts & Values);
    m_groupPart->setVisible(parts & Groups);
}

QStringList DataChooser::numberColumns() const
{
    QStringList names;
    for (const DataColumn &c : m_columns) {
        if (c.isNumber())
            names << c.name;
    }
    return names;
}

QStringList DataChooser::columnNames() const
{
    QStringList names;
    for (const DataColumn &c : m_columns)
        names << c.name;
    return names;
}

QString DataChooser::description() const
{
    return choice().table + (choice().chosenRows ? u", the chosen "_s : u", all "_s) + rowsText(m_rowCount);
}

void DataChooser::refresh()
{
    DataChoice &choice = m_db.dataChoice();
    m_table->clear();
    attempt(this, u"Database Error"_s, [&] {
        const QStringList sources = m_db.dataSources();
        for (const QString &name : sources)
            m_table->addItem(name, name);
        int index = m_table->findData(choice.table);
        if (index < 0 && !sources.isEmpty()) {
            index = 0;
            choice.table = sources[0];
            choice.chosenRows = m_db.chosenTable() == choice.table;
        }
        m_table->setCurrentIndex(index);
    });
    loadTable();
}

void DataChooser::loadTable()
{
    DataChoice &choice = m_db.dataChoice();
    m_columns.clear();
    m_rows->clear();
    m_rowCount = 0;
    if (!isEmpty()) {
        attempt(this, u"Database Error"_s, [&] {
            const bool some = m_db.chosenTable() == choice.table;
            choice.chosenRows = choice.chosenRows && some;
            m_rows->addItem(u"All "_s + rowsText(m_db.dataRowCount(choice.table, false)));
            if (some)
                m_rows->addItem(u"The chosen "_s + rowsText(m_db.dataRowCount(choice.table, true)));
            m_rows->setCurrentIndex(choice.chosenRows ? 1 : 0);
            m_rowCount = m_db.dataRowCount(choice.table, choice.chosenRows);
            m_columns = m_db.dataColumns(choice.table, choice.chosenRows);
            m_columns.removeIf([](const DataColumn &c) { return c.values == 0; });
        });
    }
    m_loading = true;
    const QStringList names = columnNames(), numbers = numberColumns();
    choice.values.removeIf([&](const QString &name) { return !numbers.contains(name); });
    m_group->setColumns(names, choice.group, u"(choose a column)"_s);
    m_second->setColumns(names, choice.second, u"(nothing)"_s);
    m_block->setColumns(names, choice.block, u"(no blocks)"_s);
    m_within->setChecked(choice.blockWithin);
    choice.group = m_group->column();
    choice.second = m_second->column();
    choice.block = m_block->column();
    m_within->setEnabled(!choice.second.isEmpty() && !choice.block.isEmpty());
    listValues();
    m_loading = false;
}

void DataChooser::listValues()
{
    const QStringList &chosen = choice().values;
    m_values->clear();
    for (const DataColumn &c : std::as_const(m_columns)) {
        if (!c.isNumber())
            continue;
        auto *item = new QListWidgetItem(c.name, m_values);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(chosen.contains(c.name) ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(u"%L1 values"_s.arg(c.values));
        item->setHidden(!c.name.contains(m_search->text().trimmed(), Qt::CaseInsensitive));
    }
    countValues();
}

void DataChooser::countValues()
{
    m_valueTitle->setText(m_values->count() == 0 ? u"No columns with numbers"_s
                                                 : u"Columns with numbers (%1 of %2 checked):"_s.arg(choice().values.size()).arg(m_values->count()));
}

void DataChooser::readRoles()
{
    if (m_loading)
        return;
    DataChoice &choice = m_db.dataChoice();
    choice.values.clear();
    for (int i = 0; i < m_values->count(); ++i) {
        if (m_values->item(i)->checkState() == Qt::Checked)
            choice.values << m_values->item(i)->text();
    }
    choice.group = m_group->column();
    choice.second = m_second->column();
    choice.block = m_block->column();
    choice.blockWithin = m_within->isChecked();
    m_within->setEnabled(!choice.second.isEmpty() && !choice.block.isEmpty());
    countValues();
    emit rolesChanged();
}
