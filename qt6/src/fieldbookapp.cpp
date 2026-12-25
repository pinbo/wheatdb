#include "fieldbookapp.h"

#include "trialimport.h"

#include <QDate>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace {

QString safeName(QString name) // the app does not accept some characters
{
    static const QRegularExpression bad(u"[^\\p{L}\\p{N}_-]+"_s);
    return name.replace(bad, u"_"_s);
}

void writeNew(const QString &path, const QString &text)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(text.toUtf8()) < 0 || !file.flush())
        throw Error(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
}

} // namespace

bool isDayOfYear(const Trait &trait)
{
    return !trait.isText && (trait.unit.compare("DOY"_L1, Qt::CaseInsensitive) == 0
                             || trait.unit.compare("day of year"_L1, Qt::CaseInsensitive) == 0
                             || trait.unit.compare("julian day"_L1, Qt::CaseInsensitive) == 0);
}

FieldBookFiles writeFieldBookFiles(const TrialGrid &grid, const QString &trialCode, const QList<Trait> &traits, const QString &folder)
{
    if (traits.isEmpty())
        throw Error(u"Choose at least one trait to score."_s);
    if (grid.plots.isEmpty())
        throw Error(u"This trial has no plots."_s);
    const QString base = folder + u'/' + safeName(trialCode);
    QString suffix;
    for (int i = 2; QFileInfo::exists(base + u"_field"_s + suffix + u".csv"_s) || QFileInfo::exists(base + u"_traits"_s + suffix + u".trt"_s); ++i)
        suffix = u"_%1"_s.arg(i);
    const FieldBookFiles files{base + u"_field"_s + suffix + u".csv"_s, base + u"_traits"_s + suffix + u".trt"_s};

    QString text = csvLine({u"plot_barcode"_s, u"range"_s, u"pass"_s, u"plot_number"_s, u"entry"_s, u"designation"_s, u"pedigree"_s,
                            u"rep"_s, u"block"_s, u"check"_s, u"trial"_s});
    for (const QVariantList &p : grid.plots) {
        text += csvLine({p[1].toString(), cellText(p[8]), cellText(p[9]), cellText(p[10]), cellText(p[2]), p[3].toString(),
                         p[4].toString(), cellText(p[6]), cellText(p[7]), p[5].toBool() ? u"check"_s : QString(), trialCode});
    }
    writeNew(files.field, text);

    // The app recognizes this format by the quoted name of the first column.
    const auto line = [](const QStringList &cells) {
        QStringList quoted;
        for (QString cell : cells)
            quoted << u'"' + cell.replace(u'"', "\"\""_L1) + u'"';
        return quoted.join(u',') + u'\n';
    };
    text = line({u"trait"_s, u"format"_s, u"defaultValue"_s, u"minimum"_s, u"maximum"_s, u"details"_s, u"categories"_s,
                 u"isVisible"_s, u"realPosition"_s});
    int position = 0;
    for (const Trait &t : traits) {
        const bool date = isDayOfYear(t);
        const bool percent = t.unit == "%"_L1 && t.min.toDouble() == 0 && t.max.toDouble() == 100;
        const QString details = date || t.unit.isEmpty() ? t.name : u"%1 (%2)"_s.arg(t.name, t.unit);
        text += line({t.code, t.isText ? u"text"_s : date ? u"date"_s : percent ? u"percent"_s : u"numeric"_s, {},
                      date || t.isText ? QString() : cellText(t.min), date || t.isText ? QString() : cellText(t.max), details, {},
                      u"true"_s, QString::number(++position)});
    }
    writeNew(files.traits, text);
    return files;
}

bool isFieldBookExport(const Table &file)
{
    return file.columns.contains(u"trait"_s) && file.columns.contains(u"value"_s);
}

FieldBookResults readFieldBookResults(const Table &file, const QList<Trait> &traits, const QSet<QString> &barcodes,
                                      RepeatedValues repeated)
{
    FieldBookResults result;
    // The column with the plots can have any name.
    QString plotColumn;
    qsizetype best = 0;
    for (const QString &column : file.columns) {
        qsizetype found = 0;
        for (qsizetype r = 0; r < file.rows.size(); ++r)
            found += barcodes.contains(cellText(file.at(r, column)).trimmed());
        if (found > best) {
            best = found;
            plotColumn = column;
        }
    }
    if (plotColumn.isEmpty())
        throw Error(u"None of the plots in this file is in the database. The app must use plot_barcode as the unique identifier."_s);

    struct Value {
        QString time;
        QString text;
        int row;
    };
    QStringList plots; // in the order of the file
    QHash<QString, QHash<QString, QList<Value>>> values; // plot -> trait code
    QHash<QString, int> rowOf;
    QHash<QString, const Trait *> byName;
    const auto traitOf = [&](const QString &name) {
        if (const auto it = byName.constFind(name); it != byName.cend())
            return *it;
        QString code = matchingTrait(name, traits);
        const Trait *found = nullptr;
        for (const Trait &t : traits) {
            if (t.code == name || (!found && t.code == code))
                found = &t;
        }
        byName.insert(name, found);
        return found;
    };
    const auto add = [&](qsizetype r, const Trait &trait, const QString &text, const QString &time) {
        const QString plot = cellText(file.at(r, plotColumn)).trimmed();
        if (plot.isEmpty() || text.isEmpty() || text == "NA"_L1)
            return;
        QString value = text;
        if (isDayOfYear(trait)) {
            if (const QDate date = QDate::fromString(text.left(10), Qt::ISODate); date.isValid())
                value = QString::number(date.dayOfYear());
        }
        bool number = false;
        value.toDouble(&number);
        if (!trait.isText && !number) {
            result.problems << u"Row %1: %2 of %3 is not a number: \"%4\""_s.arg(file.fileRows[r]).arg(trait.code, plot, text);
            return;
        }
        if (!rowOf.contains(plot)) {
            rowOf.insert(plot, file.fileRows[r]);
            plots << plot;
        }
        values[plot][trait.code] << Value{time, value, file.fileRows[r]};
        if (!result.traits.contains(trait.code))
            result.traits << trait.code;
    };

    if (isFieldBookExport(file)) {
        for (qsizetype r = 0; r < file.rows.size(); ++r) {
            const QString name = cellText(file.at(r, u"trait"_s)).trimmed();
            const QString value = cellText(file.at(r, u"value"_s)).trimmed();
            if (name.isEmpty() || value.isEmpty())
                continue;
            if (const Trait *trait = traitOf(name))
                add(r, *trait, value, cellText(file.at(r, u"timestamp"_s)));
            else if (!result.unknownTraits.contains(name))
                result.unknownTraits << name;
        }
    } else {
        static const QStringList ownColumns{u"range"_s, u"pass"_s, u"plot_number"_s, u"entry"_s, u"designation"_s, u"pedigree"_s,
                                             u"rep"_s, u"block"_s, u"check"_s, u"trial"_s};
        for (const QString &column : file.columns) {
            if (column == plotColumn || ownColumns.contains(column))
                continue;
            const Trait *trait = traitOf(column);
            if (!trait) {
                result.unknownTraits << column;
                continue;
            }
            for (qsizetype r = 0; r < file.rows.size(); ++r)
                add(r, *trait, cellText(file.at(r, column)).trimmed(), {});
        }
    }

    result.table.columns = QStringList{u"plot_barcode"_s} + result.traits;
    for (const QString &plot : std::as_const(plots)) {
        QVariantList row{plot};
        for (const QString &code : std::as_const(result.traits)) {
            const QList<Value> all = values[plot].value(code);
            if (all.isEmpty()) {
                row << QVariant();
                continue;
            }
            result.repeated += all.size() > 1;
            const Trait &trait = *traitOf(code);
            if (all.size() > 1 && repeated == RepeatedValues::Mean && !trait.isText) {
                double sum = 0;
                for (const Value &v : all)
                    sum += v.text.toDouble();
                row << QString::number(sum / double(all.size()), 'g', 10).toDouble();
                continue;
            }
            const Value &latest = *std::max_element(all.cbegin(), all.cend(), [](const Value &a, const Value &b) {
                return a.time != b.time ? a.time < b.time : a.row < b.row;
            });
            row << (trait.isText ? QVariant(latest.text) : QVariant(latest.text.toDouble()));
        }
        result.table.rows << row;
        result.table.fileRows << rowOf[plot];
    }
    return result;
}
