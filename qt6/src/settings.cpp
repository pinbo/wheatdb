#include "settings.h"

#include <QDir>
#include <QJsonDocument>

using namespace Qt::StringLiterals;

QSettings appSettings()
{
    return QSettings(QDir::homePath() + u"/BreedingDB/wheatdb.ini"_s, QSettings::IniFormat);
}

QStringList recentDatabases()
{
    // Versions before 0.3 only know the second list. It has no generic databases, because they would add their own
    // tables to the one that was opened last.
    QStringList recent = appSettings().value(u"recentFiles"_s).toStringList();
    for (const QString &path : appSettings().value(u"recentDatabases"_s).toStringList()) {
        if (!recent.contains(path))
            recent << path;
    }
    return recent;
}

void rememberDatabase(const QString &path, bool generic)
{
    const auto store = [&path](const QString &key, QStringList recent) {
        recent.removeAll(path);
        recent.prepend(path);
        appSettings().setValue(key, recent.first(std::min<qsizetype>(8, recent.size())));
    };
    store(u"recentFiles"_s, recentDatabases());
    if (!generic)
        store(u"recentDatabases"_s, appSettings().value(u"recentDatabases"_s).toStringList());
}

QStringList inSavedOrder(const QStringList &standard, const QStringList &saved)
{
    QStringList order;
    for (const QString &item : saved) {
        if (standard.contains(item) && !order.contains(item))
            order << item;
    }
    for (qsizetype i = 0; i < standard.size(); ++i) {
        if (!order.contains(standard[i]))
            order.insert(i == 0 ? 0 : order.indexOf(standard[i - 1]) + 1, standard[i]);
    }
    return order;
}

QJsonObject savedChoices(const QString &group)
{
    return QJsonDocument::fromJson(appSettings().value(u"choices/"_s + group).toString().toUtf8()).object();
}

void saveChoices(const QString &group, const QJsonObject &choices)
{
    appSettings().setValue(u"choices/"_s + group,
                           QString::fromUtf8(QJsonDocument(choices).toJson(QJsonDocument::Compact)));
}
