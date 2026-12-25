#include "comparepage.h"

#include "lineprofile.h"
#include "settings.h"
#include "trialchooser.h"
#include "widgets.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

#include <cmath>

using namespace Qt::StringLiterals;

namespace {

const QString checksKey = u"comparison/checks"_s;
constexpr int AllPercent = -1, AllDifference = -2; // instead of a trait

QVariant rounded(double value, int decimals = 2)
{
    return std::isnan(value) ? QVariant() : QVariant(QString::number(value, 'f', decimals));
}

} // namespace

ComparePage::ComparePage(Database &db) : Page(db)
{
    m_chosen = appSettings().value(checksKey).toStringList();
    m_trials = new TrialChooser(db, u"Trials to compare over (Cmd/Ctrl-click for several):"_s);
    connect(m_trials, &TrialChooser::changed, this, &ComparePage::analyse);

    m_what = new QComboBox;
    m_what->setMinimumWidth(220);
    connect(m_what, &QComboBox::currentIndexChanged, this, &ComparePage::compare);
    m_checks = new QLabel;
    m_checks->setTextFormat(Qt::PlainText);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(u"Show:"_s));
    top->addWidget(m_what);
    top->addSpacing(16);
    top->addWidget(m_checks, 1);
    addButton(top, u"Choose Checks..."_s, [this] { chooseChecks(); });

    m_table = new DataTable(u"comparison"_s);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &ComparePage::showTrials);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row) { showLineProfile(m_db, m_table->rowId(row), this); });
    m_details = new DataTable(u"comparison_trials"_s);
    auto *below = new QWidget;
    auto *belowLayout = new QVBoxLayout(below);
    belowLayout->setContentsMargins(0, 0, 0, 0);
    belowLayout->addWidget(new QLabel(u"Trials of the selected lines:"_s));
    belowLayout->addWidget(m_details);
    auto *tables = new QSplitter(Qt::Vertical);
    tables->addWidget(m_table);
    tables->addWidget(below);
    tables->setSizes({430, 200});

    m_notes = new QLabel;
    m_notes->setWordWrap(true);
    m_notes->setTextFormat(Qt::PlainText);
    auto *actions = new QHBoxLayout;
    actions->addWidget(countLabel(m_table));
    addButton(actions, u"Line Profile..."_s, [this] {
        if (const qint64 id = oneSelected(m_table))
            showLineProfile(m_db, id, this);
    });
    actions->addStretch();
    addButton(actions, u"Export Comparison..."_s, [this] { m_table->exportCsv(u"comparison.csv"_s); });
    addButton(actions, u"Export Trials of Lines..."_s, [this] { m_details->exportCsv(u"comparison_trials.csv"_s); });

    auto *right = new QWidget;
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->addLayout(top);
    rightLayout->addWidget(tables, 1);
    rightLayout->addWidget(m_notes);
    rightLayout->addLayout(actions);
    auto *splitter = new QSplitter;
    splitter->addWidget(m_trials);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({240, 1000});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);
}

void ComparePage::refresh()
{
    m_trials->refresh();
    if (std::exchange(m_first, false))
        m_trials->selectAll(100); // comparing is about many trials; analyses at once
    else
        analyse();
}

void ComparePage::analyse()
{
    const bool done = attempt(this, u"Analysis Error"_s, [this] {
        m_trialInfo.clear();
        for (const QVariantList &t : m_db.trials())
            m_trialInfo.insert(t[0].toLongLong(), t);
        m_trialIds = m_trials->trials();
        m_analysis = m_db.analyse(m_trialIds, {}, m_trials->subsetOnly());
    });
    if (!done)
        m_analysis = {};
    {
        const QSignalBlocker blocker(m_what);
        const QVariant before = m_what->currentData();
        m_what->clear();
        for (const Trait &t : std::as_const(m_analysis.traits))
            m_what->addItem(t.name, t.id);
        if (m_what->count() > 0) {
            m_what->insertSeparator(m_what->count());
            m_what->addItem(u"All traits, % of the checks"_s, AllPercent);
            m_what->addItem(u"All traits, difference from the checks"_s, AllDifference);
        }
        // To begin with, the trait that counts most.
        int index = m_what->findData(before);
        if (!before.isValid() || index < 0) {
            double most = 0;
            index = 0;
            for (int t = 0; t < m_analysis.traits.size(); ++t) {
                if (std::abs(m_analysis.traits[t].weight) > most) {
                    most = std::abs(m_analysis.traits[t].weight);
                    index = t;
                }
            }
        }
        m_what->setCurrentIndex(index);
    }
    compare();
}

void ComparePage::compare()
{
    QSet<int> checks;
    QStringList used;
    for (int e = 0; e < m_analysis.entries.size(); ++e) {
        if (m_chosen.contains(m_analysis.entries[e].designation)) {
            checks.insert(e);
            used << m_analysis.entries[e].designation;
        }
    }
    const bool ownChecks = m_chosen.isEmpty();
    m_checks->setText(ownChecks ? u"Checks: those marked in each trial"_s
                                : u"Checks: "_s + (used.isEmpty() ? u"none of the chosen lines is in these trials"_s : used.join(u", "_s)));
    m_comparison = {};
    const QString hint = ownChecks ? u"No line is marked as a check in these trials. Use Choose Checks to name the lines to compare with, or right-click a line in Trials & Plots to mark it."_s
                                   : u"None of the chosen checks is in these trials. Use Choose Checks."_s;
    const int what = m_what->currentData().toInt();
    if (m_analysis.traits.isEmpty() || (!ownChecks && checks.isEmpty())) {
        m_table->setRows({}, {});
        m_notes->setText(m_analysis.traits.isEmpty() ? u"The selected trials have no numeric trait values."_s : hint);
        showTrials();
        return;
    }

    const auto info = [&](const CheckComparison::Row &r, int column) { // number of different years or places
        QSet<QString> values;
        for (const CheckComparison::InTrial &t : r.trials)
            values << m_trialInfo[m_trialIds[t.trial]][column].toString();
        values.remove(QString());
        return int(values.size());
    };
    const auto isCheck = [&](int entry) { return ownChecks ? m_analysis.entries[entry].check : checks.contains(entry); };
    QStringList notes;
    Rows rows;
    QStringList headers{u"Designation"_s, u"Check"_s, u"Stage"_s};
    bool same = true;
    if (what == AllPercent || what == AllDifference) {
        QMap<int, QVariantList> values; // by entry
        QHash<int, int> trials;
        for (qsizetype t = 0; t < m_analysis.traits.size(); ++t) {
            const Trait &trait = m_analysis.traits[t];
            headers << (what == AllPercent ? trait.code + u" (%)"_s : trait.unit.isEmpty() ? trait.code : u"%1 (%2)"_s.arg(trait.code, trait.unit));
            const CheckComparison c = compareWithChecks(m_analysis, t, checks);
            same = same && c.sameChecks;
            for (const CheckComparison::Row &r : c.rows) {
                values[r.entry].resize(m_analysis.traits.size());
                values[r.entry][t] = what == AllPercent ? rounded(r.percent, 1) : rounded(r.difference);
                trials[r.entry] = std::max(trials[r.entry], int(r.trials.size()));
            }
        }
        headers.insert(3, u"Trials"_s);
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            const AnalysisEntry &e = m_analysis.entries[it.key()];
            rows << QVariantList{e.germplasmId, e.designation, isCheck(it.key()) ? u"check"_s : QString(), e.stage, trials[it.key()]} + *it;
        }
        m_table->setRows(headers, rows);
    } else {
        const qsizetype t = m_what->currentIndex();
        m_comparison = compareWithChecks(m_analysis, t, checks);
        same = m_comparison.sameChecks;
        headers << QStringList{u"Trials"_s, u"Years"_s, u"Locations"_s, u"Mean"_s, u"Checks"_s, u"Difference"_s, u"% of Checks"_s,
                               u"Higher In"_s, u"P"_s};
        // The best first.
        const double sign = m_analysis.traits[t].weight < 0 ? -1 : 1;
        std::sort(m_comparison.rows.begin(), m_comparison.rows.end(), [sign](const auto &a, const auto &b) {
            return sign * a.difference > sign * b.difference;
        });
        QHash<qint64, const CheckComparison::Row *> byId;
        for (const CheckComparison::Row &r : std::as_const(m_comparison.rows)) {
            const AnalysisEntry &e = m_analysis.entries[r.entry];
            byId.insert(e.germplasmId, &r);
            rows << QVariantList{e.germplasmId, e.designation, isCheck(r.entry) ? u"check"_s : QString(), e.stage, r.trials.size(),
                                 info(r, 2), info(r, 5), rounded(r.mean), rounded(r.checks), rounded(r.difference),
                                 rounded(r.percent, 1), r.higher, r.p < 0.0001 ? QVariant(u"< 0.0001"_s) : rounded(r.p, 4)};
        }
        m_table->setRows(headers, rows);
        const QSignalBlocker blocker(m_table->model()); // see DataTable::fill
        for (int i = 0; i < m_table->rowCount() && m_analysis.traits[t].weight != 0; ++i) {
            const CheckComparison::Row &r = *byId[m_table->rowId(i)];
            if (r.p < 0.05)
                m_table->item(i, 8)->setBackground(r.difference * sign > 0 ? QColor(60, 170, 80, 90) : QColor(210, 70, 60, 80));
        }
        if (m_comparison.without > 0)
            notes << u"%1 lines are left out, because they were not in a trial with these checks."_s.arg(m_comparison.without);
    }
    if (rows.isEmpty())
        notes = QStringList{hint};
    else
        notes << u"Each line is compared with the checks in the trials they shared. P needs 3 trials or more, and tests whether the "
                  "difference is the same way in all of them. A check is compared with the other checks."_s;
    if (!same)
        notes.prepend(u"Not all trials have the same checks, so lines from different trials are not compared with the same lines. "
                       "Choose checks that are in all of these trials to avoid this."_s);
    m_notes->setText((m_trials->subsetNotes() + notes).join(u'\n'));
    showTrials();
}

void ComparePage::showTrials()
{
    const QList<qint64> ids = m_table->selectedIds();
    const QSet<qint64> selected(ids.cbegin(), ids.cend());
    Rows rows;
    for (const CheckComparison::Row &r : std::as_const(m_comparison.rows)) {
        const AnalysisEntry &e = m_analysis.entries[r.entry];
        if (!selected.contains(e.germplasmId))
            continue;
        for (const CheckComparison::InTrial &t : r.trials) {
            const QVariantList trial = m_trialInfo[m_trialIds[t.trial]];
            QStringList names;
            for (int c : t.checkEntries)
                names << m_analysis.entries[c].designation;
            rows << QVariantList{rows.size() + 1, e.designation, trial[2], trial[1], trial[5], rounded(t.mean), rounded(t.checks),
                                 rounded(t.mean - t.checks), rounded(t.checks > 0 ? 100 * t.mean / t.checks : NAN, 1),
                                 u"%1 of %2"_s.arg(t.rank).arg(t.ranked), names.join(u", "_s)};
        }
    }
    m_details->setRows({u"Designation"_s, u"Year"_s, u"Trial"_s, u"Location"_s, u"Mean"_s, u"Checks"_s, u"Difference"_s,
                        u"% of Checks"_s, u"Rank"_s, u"Compared With"_s}, rows);
}

void ComparePage::chooseChecks()
{
    QDialog dialog(this);
    dialog.setWindowTitle(u"Choose Checks"_s);
    dialog.resize(420, 520);
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(u"Tick the lines to compare with. They are listed by the number of selected trials they are in. "
                             "Without a tick, the lines marked as checks in each trial are used."_s);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *search = searchBox(u"Find a line..."_s);
    layout->addWidget(search);
    auto *list = new QListWidget;
    layout->addWidget(list, 1);
    QHash<int, QSet<int>> trials;
    for (const QList<PlotValue> &means : std::as_const(m_analysis.trialMeans)) {
        for (const PlotValue &v : means)
            trials[v.entry].insert(v.block);
    }
    QList<int> entries = trials.keys();
    const auto rank = [&](int e) {
        const AnalysisEntry &entry = m_analysis.entries[e];
        return std::tuple(!m_chosen.contains(entry.designation), -trials[e].size(), !entry.check, entry.designation);
    };
    std::sort(entries.begin(), entries.end(), [&](int a, int b) { return rank(a) < rank(b); });
    for (int e : std::as_const(entries)) {
        const AnalysisEntry &entry = m_analysis.entries[e];
        auto *item = new QListWidgetItem(u"%1  (%2 of %3 trials%4)"_s.arg(entry.designation).arg(trials[e].size()).arg(m_trialIds.size())
                                             .arg(entry.check ? u", marked as check"_s : QString()), list);
        item->setData(Qt::UserRole, entry.designation);
        item->setCheckState(m_chosen.contains(entry.designation) ? Qt::Checked : Qt::Unchecked);
    }
    connect(search, &QLineEdit::textChanged, list, [list](const QString &text) {
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setHidden(!list->item(i)->text().contains(text.trimmed(), Qt::CaseInsensitive));
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *none = buttons->addButton(u"Use Marked Checks"_s, QDialogButtonBox::ResetRole);
    connect(none, &QPushButton::clicked, list, [list] {
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setCheckState(Qt::Unchecked);
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_chosen.clear();
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked)
            m_chosen << list->item(i)->data(Qt::UserRole).toString();
    }
    appSettings().setValue(checksKey, m_chosen);
    compare();
}
