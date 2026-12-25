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
    return appSettings().value(u"recentDatabases"_s).toStringList();
}

void rememberDatabase(const QString &path)
{
    QStringList recent = recentDatabases();
    recent.removeAll(path);
    recent.prepend(path);
    appSettings().setValue(u"recentDatabases"_s, recent.first(std::min<qsizetype>(8, recent.size())));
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
