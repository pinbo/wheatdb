#include "trialchooser.h"

#include "widgets.h"

#include <QCheckBox>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

TrialChooser::TrialChooser(Database &db, const QString &hint) : m_db(db)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *label = new QLabel(hint);
    label->setWordWrap(true);
    layout->addWidget(label);
    m_subset = new QCheckBox;
    m_subset->hide();
    layout->addWidget(m_subset);
    m_list = new QListWidget;
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(m_list, 1);
    auto *all = new QPushButton(u"Select All"_s);
    layout->addWidget(all, 0, Qt::AlignLeft);
    connect(m_list, &QListWidget::itemSelectionChanged, this, &TrialChooser::changed);
    connect(all, &QPushButton::clicked, m_list, &QListWidget::selectAll);
    connect(m_subset, &QCheckBox::toggled, this, [this](bool on) {
        if (on) {
            useSubset();
        } else {
            refresh();
            emit changed();
        }
    });
}

void TrialChooser::refresh()
{
    const QList<qint64> selected = trials();
    const qint64 plots = m_db.subset().plots;
    const QSignalBlocker blocker(m_list), subsetBlocker(m_subset);
    if (plots == 0)
        m_subset->setChecked(false);
    m_subset->setVisible(plots > 0);
    m_subset->setText(u"Only the %1 plots from Search"_s.arg(QLocale(QLocale::English).toString(plots)));
    m_subset->setToolTip(m_db.subset().description);
    attempt(this, u"Database Error"_s, [&] {
        const QSet<qint64> found = subsetOnly() ? m_db.subsetTrials() : QSet<qint64>();
        m_list->clear();
        for (const QVariantList &t : m_db.trials()) {
            if (subsetOnly() && !found.contains(t[0].toLongLong()))
                continue;
            auto *item = new QListWidgetItem(t[1].toString(), m_list);
            item->setData(Qt::UserRole, t[0]);
            item->setToolTip(u"%1, %2"_s.arg(t[3].toString(), t[2].toString()));
            item->setSelected(selected.contains(t[0].toLongLong()));
        }
        if (m_list->selectedItems().isEmpty() && m_list->count() > 0)
            m_list->item(0)->setSelected(true);
    });
}

void TrialChooser::useSubset()
{
    {
        const QSignalBlocker blocker(m_subset), listBlocker(m_list);
        m_subset->setChecked(true);
        refresh();
        m_list->selectAll();
    }
    m_list->viewport()->update();
    emit changed();
}

void TrialChooser::selectAll(int most)
{
    {
        const QSignalBlocker blocker(m_list);
        for (int i = 0; i < m_list->count(); ++i)
            m_list->item(i)->setSelected(i < most);
    }
    m_list->viewport()->update();
    emit changed();
}

QList<qint64> TrialChooser::trials() const
{
    QList<qint64> ids;
    for (const QListWidgetItem *item : m_list->selectedItems())
        ids << item->data(Qt::UserRole).toLongLong();
    return ids;
}

QString TrialChooser::firstName() const
{
    const QList<QListWidgetItem *> selected = m_list->selectedItems();
    return selected.isEmpty() ? QString() : selected[0]->text();
}

bool TrialChooser::isEmpty() const
{
    return m_list->count() == 0;
}

bool TrialChooser::subsetOnly() const
{
    return m_subset->isChecked();
}

QStringList TrialChooser::subsetNotes() const
{
    if (!subsetOnly())
        return {};
    const Database::Subset &subset = m_db.subset();
    QStringList notes{u"Only plots found in Search: %1."_s.arg(subset.description.isEmpty() ? u"all plots"_s
                          : subset.description.size() > 200 ? subset.description.left(200) + u"…"_s : subset.description)};
    if (subset.byValue) {
        notes << u"These plots were chosen by their own trait values, so means are too high or too low, and LSD and P are not "
                  "valid. To compare lines, search for lines instead of plots."_s;
    }
    return notes;
}
