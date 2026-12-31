#include "conditionlist.h"

#include <QComboBox>
#include <QCompleter>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QStandardItemModel>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;

static bool isList(SearchCondition::Test test)
{
    return test == SearchCondition::OneOf || test == SearchCondition::NotOneOf;
}

ConditionList::ConditionList(const Suggestions &suggestions, QWidget *parent) : QWidget(parent), m_suggestions(suggestions)
{
    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
}

void ConditionList::setFields(const QList<SearchField> &fields, const QStringList &headings)
{
    const QList<SearchCondition> current = conditions();
    m_fields = fields;
    m_headings = headings;
    setConditions(current);
}

void ConditionList::fillFields(QComboBox *box)
{
    auto *model = qobject_cast<QStandardItemModel *>(box->model());
    int level = -1;
    for (const SearchField &f : std::as_const(m_fields)) {
        if (!m_headings.isEmpty() && f.level != level) {
            level = f.level;
            box->addItem(m_headings[level].toUpper());
            model->item(box->count() - 1)->setFlags(Qt::NoItemFlags);
        }
        box->addItem(f.name, f.key);
    }
}

void ConditionList::add(const SearchCondition &condition)
{
    Row row;
    row.widget = new QWidget;
    auto *layout = new QHBoxLayout(row.widget);
    layout->setContentsMargins(0, 0, 0, 0);
    row.field = new QComboBox;
    row.field->setEditable(true); // to find one of many by typing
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
    auto *removeButton = new QToolButton;
    removeButton->setText(u"✕"_s);
    removeButton->setToolTip(u"Remove this condition"_s);
    layout->addWidget(row.field);
    layout->addWidget(row.test);
    layout->addWidget(row.value, 1);
    layout->addWidget(removeButton);

    const int place = condition.field.isEmpty() ? (m_headings.isEmpty() ? 0 : 1) : row.field->findData(condition.field);
    if (place < 0) { // not in this database: kept, so that searching tells what is missing
        row.field->addItem(condition.field.section(u'.', 1), condition.field);
        row.field->setCurrentIndex(row.field->count() - 1);
    } else {
        row.field->setCurrentIndex(place);
    }
    m_layout->addWidget(row.widget);
    m_rows << row;
    fieldChanged(row);
    if (!condition.field.isEmpty()) {
        row.test->setCurrentIndex(std::max(0, row.test->findData(int(condition.test))));
        row.value->setText(condition.value);
    }
    testChanged(row);
    connect(row.field, &QComboBox::currentIndexChanged, this, [this, row] { fieldChanged(row); });
    connect(row.field->lineEdit(), &QLineEdit::editingFinished, this, [row] { // back to the name of the chosen one
        const int typed = row.field->findText(row.field->currentText(), Qt::MatchFixedString);
        if (typed >= 0 && row.field->itemData(typed).isValid())
            row.field->setCurrentIndex(typed);
        row.field->setEditText(row.field->itemText(row.field->currentIndex()));
    });
    connect(row.test, &QComboBox::currentIndexChanged, this, [this, row] { testChanged(row); });
    connect(row.value, &QLineEdit::returnPressed, this, &ConditionList::searchRequested);
    connect(removeButton, &QToolButton::clicked, this, [this, widget = row.widget] { remove(widget); });
}

void ConditionList::remove(QWidget *widget)
{
    m_rows.removeIf([widget](const Row &r) { return r.widget == widget; });
    m_layout->removeWidget(widget);
    widget->hide();
    widget->deleteLater();
}

SearchField ConditionList::fieldOf(const Row &row) const
{
    const QString key = row.field->currentData().toString();
    for (const SearchField &f : m_fields) {
        if (f.key == key)
            return f;
    }
    return {};
}

void ConditionList::testChanged(const Row &row)
{
    const auto test = SearchCondition::Test(row.test->currentData().toInt());
    row.value->setEnabled(needsValue(test));
    const bool date = fieldOf(row).date;
    row.value->setPlaceholderText(isList(test)                         ? u"Paste a list, for example a column from Excel, or type names with commas"_s
                                  : test == SearchCondition::Between  ? (date ? u"2024-01-01..2024-06-30"_s : u"80..95"_s)
                                  : test == SearchCondition::Contains ? u"TAM | Jagger finds either"_s
                                  : date && needsValue(test)          ? u"2024-05-31"_s : QString());
    // Suggestions replace the whole text, which would lose a list.
    if (row.value->completer())
        row.value->completer()->setCompletionMode(isList(test) ? QCompleter::InlineCompletion : QCompleter::PopupCompletion);
}

void ConditionList::fieldChanged(const Row &row)
{
    const SearchField field = fieldOf(row);
    const QVariant before = row.test->currentData();
    row.test->clear();
    for (SearchCondition::Test test : testsFor(field))
        row.test->addItem(testName(test, field.date), int(test));
    row.test->setCurrentIndex(std::max(0, row.test->findData(before)));

    delete row.value->completer();
    const QStringList values = field.key.isEmpty() ? QStringList() : m_suggestions(field);
    if (!values.isEmpty()) {
        auto *completer = new QCompleter(values, row.value);
        completer->setCaseSensitivity(Qt::CaseInsensitive);
        completer->setFilterMode(Qt::MatchContains);
        completer->setMaxVisibleItems(12);
        row.value->setCompleter(completer);
    }
    testChanged(row);
}

QList<SearchCondition> ConditionList::conditions() const
{
    QList<SearchCondition> list;
    for (const Row &row : m_rows)
        list << SearchCondition{row.field->currentData().toString(), SearchCondition::Test(row.test->currentData().toInt()), row.value->text()};
    return list;
}

QList<SearchCondition> ConditionList::filledConditions() const
{
    QList<SearchCondition> list = conditions();
    list.removeIf([](const SearchCondition &c) { return needsValue(c.test) && c.value.trimmed().isEmpty(); });
    return list;
}

void ConditionList::setConditions(const QList<SearchCondition> &conditions)
{
    while (!m_rows.isEmpty())
        remove(m_rows.last().widget);
    for (const SearchCondition &c : conditions)
        add(c);
    if (m_rows.isEmpty())
        add();
}
