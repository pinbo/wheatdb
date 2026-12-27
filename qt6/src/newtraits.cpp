#include "newtraits.h"

#include "dialogs.h"
#include "trialimport.h"
#include "widgets.h"

#include <QMessageBox>

#include <algorithm>

using namespace Qt::StringLiterals;

QString traitTitle(const QString &name, const QString &unit, const QString &code)
{
    return unit.isEmpty() ? u"%1 (%2)"_s.arg(name, code) : u"%1, %2 (%3)"_s.arg(name, unit, code);
}

bool mostlyText(const Table &table, const QString &column)
{
    qsizetype values = 0, numbers = 0;
    for (qsizetype r = 0; r < table.rows.size(); ++r) {
        const QString text = cellText(table.at(r, column)).trimmed();
        if (isNoValue(text))
            continue;
        bool number = false;
        text.toDouble(&number);
        ++values;
        numbers += number;
    }
    return numbers * 2 < values;
}

QString NewTraits::title(const QString &column) const
{
    const QVariantMap t = m_traits.value(column);
    return u"New trait: "_s + traitTitle(t[u"trait_name"_s].toString(), t[u"unit"_s].toString(), t[u"trait_code"_s].toString())
        + (t[u"data_type"_s] == u"TEXT"_s ? u", as text"_s : QString());
}

QVariantMap NewTraits::proposal(const QString &column, bool isText) const
{
    QStringList codes;
    for (const Trait &t : m_known)
        codes << t.code;
    for (const QVariantMap &t : m_traits)
        codes << t[u"trait_code"_s].toString();
    return proposedTrait(column, isText, codes);
}

void NewTraits::propose(const QString &column, bool isText)
{
    if (!m_traits.contains(column))
        m_traits.insert(column, proposal(column, isText));
}

bool NewTraits::edit(const QString &column, bool isText, QWidget *parent)
{
    const QVariantMap before = m_traits.contains(column) ? m_traits[column] : proposal(column, isText);
    FormDialog dialog(u"New Trait"_s, traitFields(before), parent, u"The trait is added to the database when you click Import."_s);
    while (dialog.exec() == QDialog::Accepted) {
        const QString code = dialog.values()[u"trait_code"_s].toString();
        bool used = std::any_of(m_known.cbegin(), m_known.cend(), [&](const Trait &t) { return t.code == code; });
        for (auto it = m_traits.cbegin(); it != m_traits.cend(); ++it)
            used = used || (it.key() != column && it.value()[u"trait_code"_s] == code);
        if (!used) {
            m_traits.insert(column, dialog.values());
            m_edited.insert(column);
            return true;
        }
        QMessageBox::warning(parent, u"New Trait"_s, u"There is already a trait with the code %1."_s.arg(code));
    }
    return false;
}

QList<QVariantMap> NewTraits::of(const QStringList &columns) const
{
    QList<QVariantMap> traits;
    for (const QString &column : columns)
        traits << m_traits[column];
    return traits;
}
