#include "linereport.h"

#include "comparison.h"

#include <QDate>
#include <QLocale>

#include <cmath>

using namespace Qt::StringLiterals;

namespace {

QString html(const QVariant &value)
{
    return cellText(value).toHtmlEscaped();
}

QString number(double x)
{
    if (std::isnan(x))
        return {};
    const double size = std::abs(x);
    return QLocale(QLocale::English).toString(x, 'f', size >= 1000 ? 0 : size >= 100 ? 1 : 2);
}

QString change(double x)
{
    return (x > 0 ? u"+"_s : QString()) + number(x);
}

QString lineLink(qint64 id, const QString &name)
{
    return u"<a href=\"line:%1\">%2</a>"_s.arg(id).arg(name.toHtmlEscaped());
}

QString row(const QStringList &cells, const QString &tag = u"td"_s)
{
    QString line = u"<tr>"_s;
    for (const QString &cell : cells)
        line += u"<%1 align=\"left\">%2</%1>"_s.arg(tag, cell);
    return line + u"</tr>"_s;
}

QString table(const QStringList &headers, const QStringList &rows)
{
    return u"<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\" style=\"border-collapse:collapse; border-style:solid; border-color:#b5b5b5; margin-bottom:14px\">"
           u"<thead>"_s + row(headers, u"th"_s) + u"</thead>"_s + rows.join(QString()) + u"</table>"_s;
}

QString title(const QString &text)
{
    return u"<h3>%1</h3>"_s.arg(text);
}

} // namespace

QString lineReport(Database &db, qint64 id)
{
    const QVariantMap line = db.record(u"germplasm"_s, id);
    QString page = u"<h2>%1</h2>"_s.arg(html(line[u"designation"_s]));

    QStringList facts;
    const auto fact = [&](const QString &label, const QString &value) {
        if (!value.isEmpty())
            facts << u"<b>%1:</b> %2"_s.arg(label, value);
    };
    for (const auto &[label, key] : {std::pair{u"Stage"_s, u"stage"_s}, std::pair{u"Status"_s, u"status"_s},
                                     std::pair{u"Generation"_s, u"filial_generation"_s}, std::pair{u"Type"_s, u"germplasm_type"_s},
                                     std::pair{u"Market class"_s, u"market_class"_s}, std::pair{u"Variety"_s, u"variety_name"_s},
                                     std::pair{u"Accession/PI"_s, u"accession_number"_s}, std::pair{u"Synonyms"_s, u"synonyms"_s},
                                     std::pair{u"Species"_s, u"species"_s}, std::pair{u"Population"_s, u"population"_s},
                                     std::pair{u"Organization"_s, u"organization"_s}, std::pair{u"Country"_s, u"country_of_origin"_s}})
        fact(label, html(line[key]));
    page += u"<p>%1</p>"_s.arg(facts.join(u" &nbsp; "_s));
    facts.clear();
    fact(u"Pedigree"_s, html(line[u"pedigree_string"_s]));
    fact(u"Notes"_s, html(line[u"notes"_s]));
    if (!facts.isEmpty())
        page += u"<p>%1</p>"_s.arg(facts.join(u"<br>"_s));

    // Ancestors, each generation further in
    QStringList ancestors;
    const std::function<void(const QVariantMap &, int)> addParents = [&](const QVariantMap &child, int depth) {
        if (depth > 5 || ancestors.size() > 60) // also ends a circular pedigree
            return;
        const qint64 female = child[u"female_parent_id"_s].toLongLong(), male = child[u"male_parent_id"_s].toLongLong();
        for (const auto &[parent, sign] : {std::pair(female, male ? u"♀ "_s : u"from "_s), std::pair(male, u"♂ "_s)}) {
            if (!parent)
                continue;
            const QVariantMap r = db.record(u"germplasm"_s, parent);
            ancestors << QString(u"&nbsp;"_s).repeated(5 * depth) + sign + lineLink(parent, r[u"designation"_s].toString())
                    + (r[u"filial_generation"_s].toString().isEmpty() ? QString() : u" ("_s + html(r[u"filial_generation"_s]) + u')');
            addParents(r, depth + 1);
        }
    };
    addParents(line, 0);
    if (!ancestors.isEmpty())
        page += title(u"Parents"_s) + u"<p>%1</p>"_s.arg(ancestors.join(u"<br>"_s));

    // Trials, newest first
    const Database::LineTrials all = db.lineTrials({id});
    QList<qint64> trialIds;
    for (const QVariantList &r : all.rows)
        trialIds << r[0].toLongLong();
    page += title(u"Trials"_s);
    if (trialIds.isEmpty()) {
        page += u"<p>Not in any trial.</p>"_s;
    } else {
        const Analysis a = db.analyse(trialIds);
        int entry = 0;
        while (a.entries[entry].germplasmId != id)
            ++entry;
        QStringList summary;
        QList<CheckComparison::Row> rows(a.traits.size());
        QList<QHash<int, std::pair<double, QString>>> results(a.traits.size()); // trial -> mean and rank
        bool anyChecks = false, sameChecks = true;
        for (qsizetype t = 0; t < a.traits.size(); ++t) {
            const bool low = a.traits[t].weight < 0;
            for (const PlotValue &own : a.trialMeans[t]) {
                if (own.entry != entry)
                    continue;
                int better = 0, count = 0;
                for (const PlotValue &v : a.trialMeans[t]) {
                    if (v.block == own.block) {
                        ++count;
                        better += low ? v.value < own.value : v.value > own.value;
                    }
                }
                results[t].insert(own.block, {own.value, u"%1 of %2"_s.arg(better + 1).arg(count)});
            }
            const CheckComparison c = compareWithChecks(a, t);
            sameChecks = sameChecks && c.sameChecks;
            for (const CheckComparison::Row &r : c.rows) {
                if (r.entry != entry)
                    continue;
                rows[t] = r;
                anyChecks = true;
                summary << row({html(a.traits[t].name) + (a.traits[t].unit.isEmpty() ? QString() : u" (%1)"_s.arg(html(a.traits[t].unit))),
                                QString::number(r.trials.size()), number(r.mean), number(r.checks), change(r.difference),
                                std::isnan(r.percent) ? QString() : number(r.percent), u"%1 of %2"_s.arg(r.higher).arg(r.trials.size()),
                                std::isnan(r.p) ? QString() : r.p < 0.0001 ? u"&lt; 0.0001"_s : QString::number(r.p, 'f', 4)});
            }
        }
        if (anyChecks) {
            page += u"<p>Compared with the checks of the same trials:</p>"_s
                + table({u"Trait"_s, u"Trials"_s, u"Line"_s, u"Checks"_s, u"Difference"_s, u"% of checks"_s, u"Higher in"_s, u"P"_s}, summary);
            if (!sameChecks)
                page += u"<p><i>The checks are not the same lines in all trials.</i></p>"_s;
        }
        QStringList headers{u"Year"_s, u"Trial"_s, u"Location"_s, u"Plots"_s}, lines;
        QList<qsizetype> shown;
        for (qsizetype t = 0; t < a.traits.size(); ++t) {
            if (results[t].isEmpty())
                continue;
            shown << t;
            headers << html(a.traits[t].code) + (a.traits[t].unit.isEmpty() ? QString() : u"<br>(%1)"_s.arg(html(a.traits[t].unit)));
        }
        for (int i = 0; i < all.rows.size(); ++i) {
            const QVariantList &r = all.rows[i];
            QStringList cells{html(r[2]), html(r[3]), html(r[4]), html(r[5])};
            for (qsizetype t : std::as_const(shown)) {
                const auto it = results[t].constFind(i);
                if (it == results[t].cend()) {
                    cells << QString();
                    continue;
                }
                QString cell = number(it->first);
                QString small;
                for (const CheckComparison::InTrial &x : std::as_const(rows[t].trials)) {
                    if (x.trial == i)
                        small = change(x.mean - x.checks) + u", "_s;
                }
                cells << cell + u"<br><small>%1%2</small>"_s.arg(small, it->second);
            }
            lines << row(cells);
        }
        page += u"<p>Mean in each trial, %1and rank (1 is the highest, or the lowest for traits with a negative index weight):</p>"_s
                    .arg(anyChecks ? u"difference from its checks "_s : QString()) + table(headers, lines);
    }

    if (const Rows calls = db.genotypes(id); !calls.isEmpty()) {
        QStringList lines;
        int favorable = 0;
        for (const QVariantList &c : calls) {
            const MarkerMatch match = matchAllele(c[4].toString(), c[5].toString());
            favorable += match == MarkerMatch::Favorable;
            lines << row({html(c[1]), html(c[2]), html(c[3]), html(c[4]),
                          match == MarkerMatch::Favorable ? u"favorable"_s : match == MarkerMatch::Mixed ? u"mixed"_s
                          : match == MarkerMatch::Unfavorable ? u"not favorable"_s : QString()});
        }
        page += title(u"Markers: %1 of %2 favorable"_s.arg(favorable).arg(calls.size()))
            + table({u"Gene / QTL"_s, u"Marker"_s, u"Chr"_s, u"Call"_s, QString()}, lines);
    }

    if (const Rows seed = db.seedOf(id); !seed.isEmpty()) {
        QStringList lines;
        double grams = 0;
        for (const QVariantList &s : seed) {
            grams += s[4].toDouble();
            lines << row({html(s[1]), html(s[2]), html(s[3]), html(s[4]), html(s[5])});
        }
        page += title(u"Seed: %1 g in %2 %3"_s.arg(number(grams)).arg(seed.size()).arg(seed.size() == 1 ? u"lot"_s : u"lots"_s))
            + table({u"Lot"_s, u"Year"_s, u"Storage"_s, u"Weight (g)"_s, u"Germination (%)"_s}, lines);
    }

    if (const Rows crosses = db.lineCrosses(id); !crosses.isEmpty()) {
        QStringList lines;
        for (const QVariantList &c : crosses)
            lines << row({html(c[1]), html(c[2]), html(c[3]), html(c[4]), html(c[5]), html(c[6])});
        page += title(u"Crosses"_s) + table({u"Code"_s, u"Female"_s, u"Male"_s, u"Type"_s, u"Date"_s, u"Result"_s}, lines);
    }

    if (const Rows progeny = db.progeny(id); !progeny.isEmpty()) {
        QStringList names;
        for (const QVariantList &p : progeny.first(std::min<qsizetype>(200, progeny.size())))
            names << lineLink(p[0].toLongLong(), p[1].toString()) + (p[4].toString().isEmpty() ? QString() : u" (%1)"_s.arg(html(p[4])));
        if (progeny.size() > names.size())
            names << u"and %1 more"_s.arg(progeny.size() - names.size());
        page += title(u"Progeny: %1"_s.arg(progeny.size())) + u"<p>%1</p>"_s.arg(names.join(u", "_s));
    }

    if (const Rows history = db.lineHistory(id); !history.isEmpty()) {
        QStringList lines;
        for (const QVariantList &h : history.first(std::min<qsizetype>(50, history.size())))
            lines << row({html(h[1]), html(h[2]), html(h[3])});
        page += title(u"Decisions and changes"_s) + table({u"Date"_s, u"Action"_s, u"Details"_s}, lines);
    }
    return page + u"<p><small>WheatDB, %1</small></p>"_s.arg(QDate::currentDate().toString(Qt::ISODate));
}
