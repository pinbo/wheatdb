#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

// Something that lines and plots can be searched by.
struct SearchField {
    enum Level { Line, Trial, Plot, Trait, Marker };
    QString key; // such as trial.harvest_year or trait.GY_BUAC, also in saved searches
    QString name;
    Level level = Line;
    bool number = false;
    qint64 id = 0; // of the trait or marker
    QString sql;   // the value, where g, t, l and p are the line, trial, location and plot
    bool date = false;
};

struct SearchCondition {
    enum Test {
        Contains, NotContains, Is, IsNot, OneOf, NotOneOf, AtLeast, AtMost, MoreThan, LessThan, Between, Blank, NotBlank
    };
    QString field;
    Test test = Contains;
    QString value;
};

QString testName(SearchCondition::Test test, bool date = false);
QList<SearchCondition::Test> testsFor(const SearchField &field);
bool needsValue(SearchCondition::Test test);

// The entries of a list, typed with commas or semicolons or pasted from a spreadsheet.
QStringList listItems(const QString &text);

// All conditions must be met. Lines are found by the mean of their plots for a trait, and by the plots that meet
// the conditions on trials and plots.
struct Search {
    bool lines = false; // instead of plots
    QList<SearchCondition> conditions;
    // In a generic database: rows of this table that meet all or any of the conditions.
    QString table = {};
    bool any = false;
};

QJsonObject toJson(const Search &search);
Search searchFromJson(const QJsonObject &json);
