#pragma once

#include "database.h"
#include "tablereader.h"

#include <QHash>
#include <QSet>
#include <QVariantMap>

class QWidget;

QString traitTitle(const QString &name, const QString &unit, const QString &code);
// Whether most values of a column are not numbers. A few texts among numbers are rather mistakes.
bool mostlyText(const Table &table, const QString &column);

// New traits for the columns of a file, before they are in the database.
class NewTraits {
public:
    void setKnown(const QList<Trait> &traits) { m_known = traits; }
    void clear() { m_traits.clear(); }
    void clearProposals() { m_traits.removeIf([this](const auto &t) { return !m_edited.contains(t.key()); }); }
    bool contains(const QString &column) const { return m_traits.contains(column); }
    QString code(const QString &column) const { return m_traits.value(column)[QStringLiteral("trait_code")].toString(); }
    QString title(const QString &column) const;
    void propose(const QString &column, bool isText); // changes nothing if there is one already
    bool edit(const QString &column, bool isText, QWidget *parent); // false if canceled
    QList<QVariantMap> of(const QStringList &columns) const;

private:
    QVariantMap proposal(const QString &column, bool isText) const;

    QList<Trait> m_known;
    QHash<QString, QVariantMap> m_traits; // by column
    QSet<QString> m_edited;               // columns whose trait the user has changed
};
