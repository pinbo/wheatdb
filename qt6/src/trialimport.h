#pragma once

#include "tablereader.h"

#include <QHash>
#include <QJsonObject>

struct Trait;

// Something WheatDB can store from a trial file.
struct ImportField {
    QString key; // the column name in WheatDB's own field books
    QString label;
    bool ofTrial;
    QStringList names; // other usual column names, best first
};
const QList<ImportField> &importFields();
// What an accession file can hold. The keys are columns of the germplasm table.
const QList<ImportField> &accessionFields();

// Says what the columns of a trial file mean.
struct ImportTemplate {
    static inline const QString Keep = QStringLiteral("keep");
    static inline const QString Ignore = QStringLiteral("ignore");

    int headerRow = 1;
    QHash<QString, QString> columns; // field key -> column in the file
    QHash<QString, QString> others;  // any other column -> Keep, Ignore or a trait code

    bool fits(const QStringList &fileColumns) const; // all matched columns are in the file
    QJsonObject toJson() const;
    static ImportTemplate fromJson(const QJsonObject &json);
};

// A first guess from the column names.
ImportTemplate suggestTemplate(const QStringList &fileColumns, const QList<Trait> &traits,
                               const QList<ImportField> &fields = importFields());

// A T3/BreedBase column such as "Grain yield - kg/ha|CO_321:0001218". Other names have no unit or ID.
struct TraitColumn {
    QString name;
    QString unit;
    QString ontologyId;
};
TraitColumn readTraitColumn(const QString &column);

// The code of the trait a column holds, by ID or by name. Empty if there is none, or if the unit differs.
QString matchingTrait(const QString &column, const QList<Trait> &traits);
// A record for a new trait, with a code that is not in use.
QVariantMap proposedTrait(const QString &column, bool isText, const QStringList &usedCodes);

// Columns kept as extra information get this prefix.
inline const QString extraPrefix = QStringLiteral("extra:");

// The same data with WheatDB's column names. Matched columns without any value are left out.
Table applyTemplate(const Table &table, const ImportTemplate &t, const QList<ImportField> &fields = importFields());
