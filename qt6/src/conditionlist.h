#pragma once

#include "search.h"

#include <QWidget>

#include <functional>

class QComboBox;
class QLineEdit;
class QVBoxLayout;

// Conditions of a search, one below the other: a field, a test and a value.
class ConditionList : public QWidget {
    Q_OBJECT
public:
    using Suggestions = std::function<QStringList(const SearchField &)>; // values in use, for typing

    explicit ConditionList(const Suggestions &suggestions, QWidget *parent = nullptr);
    // Keeps the conditions. Headings are the names of the levels; without them the fields are one list.
    void setFields(const QList<SearchField> &fields, const QStringList &headings = {});
    void setConditions(const QList<SearchCondition> &conditions); // at least one line is shown
    void add(const SearchCondition &condition = {});
    QList<SearchCondition> conditions() const;       // all lines
    QList<SearchCondition> filledConditions() const; // without lines that need a value and have none

signals:
    void searchRequested(); // Return was pressed

private:
    struct Row {
        QWidget *widget;
        QComboBox *field, *test;
        QLineEdit *value;
    };
    void remove(QWidget *widget);
    void fieldChanged(const Row &row);
    void testChanged(const Row &row);
    void fillFields(QComboBox *box);
    SearchField fieldOf(const Row &row) const;

    Suggestions m_suggestions;
    QList<SearchField> m_fields;
    QStringList m_headings;
    QList<Row> m_rows;
    QVBoxLayout *m_layout;
};
