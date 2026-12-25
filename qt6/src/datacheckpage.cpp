#include "datacheckpage.h"

#include "lineprofile.h"
#include "trialchooser.h"
#include "widgets.h"

#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

DataCheckPage::DataCheckPage(Database &db) : Page(db)
{
    m_trials = new TrialChooser(db, u"Trials to check (Cmd/Ctrl-click for several):"_s);
    connect(m_trials, &TrialChooser::changed, this, &DataCheckPage::find);
    m_table = new DataTable(u"data_checks"_s);
    m_notes = new QLabel;
    m_notes->setWordWrap(true);

    auto *actions = new QHBoxLayout;
    m_edit = addButton(actions, u"Correct Value..."_s, [this] { editValue(); });
    m_outlier = addButton(actions, u"Mark as Outlier"_s, [this] { markOutliers(); });
    m_outlier->setToolTip(u"Keeps the value, but leaves it out of all analyses"_s);
    m_merge = addButton(actions, u"Merge Lines..."_s, [this] { merge(); });
    m_accept = addButton(actions, u"Not a Problem"_s, [this] { accept(); });
    m_accept->setToolTip(u"Does not list these again, unless the value changes"_s);
    m_show = addButton(actions, u"Show Plot"_s, [this] {
        const QList<DataIssue> issues = selected();
        if (issues.size() == 1)
            emit plotRequested(issues[0].trialId, issues[0].plotId);
    });
    actions->addStretch();
    addButton(actions, u"Export CSV..."_s, [this] { m_table->exportCsv(u"data_checks.csv"_s); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
        const QList<DataIssue> issues = selected();
        const bool values = !issues.isEmpty()
            && std::all_of(issues.cbegin(), issues.cend(), [](const DataIssue &i) { return i.traitId && !i.value.isEmpty(); });
        const bool one = issues.size() == 1;
        m_edit->setEnabled(one && issues[0].traitId);
        m_outlier->setEnabled(values);
        m_accept->setEnabled(!issues.isEmpty());
        m_merge->setEnabled(one && issues[0].kind == DataIssue::SimilarNames);
        m_show->setEnabled(one && issues[0].trialId);
    });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this] {
        if (m_edit->isEnabled())
            editValue();
        else if (m_merge->isEnabled())
            merge();
        else if (m_show->isEnabled())
            m_show->click();
    });

    auto *right = new QWidget;
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->addWidget(m_notes);
    rightLayout->addWidget(m_table, 1);
    rightLayout->addLayout(actions);
    auto *splitter = new QSplitter;
    splitter->addWidget(m_trials);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({240, 1000});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);
}

void DataCheckPage::refresh()
{
    m_trials->refresh();
    find();
}

void DataCheckPage::find()
{
    if (!attempt(this, u"Data Checks"_s, [this] { m_issues = m_db.dataIssues(m_trials->trials()); }))
        m_issues.clear();
    Rows rows;
    QMap<int, int> counts;
    for (const DataIssue &i : std::as_const(m_issues)) {
        rows << QVariantList{rows.size() + 1, DataIssue::kindName(i.kind), i.trial, i.plot, i.line, i.trait, i.value, i.problem};
        ++counts[i.kind];
    }
    m_table->setRows({u"Check"_s, u"Trial"_s, u"Plot"_s, u"Line"_s, u"Trait"_s, u"Value"_s, u"Problem"_s}, rows);
    QStringList parts;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        parts << u"%1: %2"_s.arg(DataIssue::kindName(DataIssue::Kind(it.key()))).arg(*it);
    m_notes->setText(m_issues.isEmpty() ? u"Nothing to check in the selected trials."_s
                                        : u"%1. These may be mistakes, or right. Correct them, or choose Not a Problem."_s
                                              .arg(parts.join(u",  "_s)));
    emit m_table->itemSelectionChanged();
}

QList<DataIssue> DataCheckPage::selected() const
{
    QList<DataIssue> issues;
    for (qint64 id : m_table->selectedIds())
        issues << m_issues.value(id - 1);
    return issues;
}

void DataCheckPage::editValue()
{
    const DataIssue issue = selected().value(0);
    bool ok = false;
    const QString value = QInputDialog::getText(this, u"Correct Value"_s,
                                                u"%1 of plot %2 (%3).\n%4\n\nNew value, or nothing to delete it:"_s
                                                    .arg(issue.trait, issue.plot, issue.line, issue.problem),
                                                QLineEdit::Normal, issue.value, &ok);
    if (ok && value.trimmed() != issue.value
        && attempt(this, u"Value Not Saved"_s, [&] { m_db.setObservation(issue.plotId, issue.traitId, value); }))
        emit changed();
}

void DataCheckPage::markOutliers()
{
    if (attempt(this, u"Save Error"_s, [this] {
            for (const DataIssue &i : selected())
                m_db.setOutlier(i.plotId, i.traitId, true);
        }))
        emit changed();
}

void DataCheckPage::accept()
{
    if (attempt(this, u"Save Error"_s, [this] { m_db.acceptIssues(selected()); }))
        emit changed();
}

void DataCheckPage::merge()
{
    const DataIssue issue = selected().value(0);
    const QString other = issue.value;
    QMessageBox box(QMessageBox::Question, u"Merge Lines"_s, u"Which name is right for \"%1\" and \"%2\"?"_s.arg(issue.line, other),
                    QMessageBox::Cancel, this);
    box.setInformativeText(u"Plots, seed, crosses, progeny and marker calls of the other name move to this line, and the other name "
                            "becomes a synonym. A backup is saved first. Only do this if both are the same line."_s);
    QPushButton *first = box.addButton(issue.line, QMessageBox::AcceptRole);
    QPushButton *second = box.addButton(other, QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != first && box.clickedButton() != second)
        return;
    const bool keepFirst = box.clickedButton() == first;
    QString summary, backup;
    if (attempt(this, u"Merge Error"_s, [&] {
            backup = m_db.backup();
            summary = m_db.mergeLines(keepFirst ? issue.lineId : issue.otherLineId, keepFirst ? issue.otherLineId : issue.lineId);
        })) {
        emit changed();
        showResult(this, u"Lines Merged"_s, summary + u"\n\nThe backup from before is:\n"_s + backup);
    }
}
