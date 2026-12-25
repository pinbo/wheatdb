#include "fieldbookdialog.h"

#include "widgets.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

FieldBookExportDialog::FieldBookExportDialog(const QList<Trait> &all, const QList<Trait> &chosen, QWidget *parent)
    : QDialog(parent), m_all(all)
{
    setWindowTitle(u"Export for the Field Book App"_s);
    resize(440, 540);
    auto *layout = new QVBoxLayout(this);
    auto *hint = new QLabel(u"Tick the traits to score. Two files are saved: copy the _field.csv file to the folder field_import and the "
                             "_traits.trt file to the folder trait on the phone or tablet, and choose plot_barcode as the unique identifier."_s);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *search = searchBox(u"Find a trait..."_s);
    layout->addWidget(search);
    m_list = new QListWidget;
    layout->addWidget(m_list, 1);
    QSet<qint64> ticked;
    for (const Trait &t : chosen)
        ticked << t.id;
    std::stable_sort(m_all.begin(), m_all.end(), [&](const Trait &a, const Trait &b) { return ticked.contains(a.id) > ticked.contains(b.id); });
    for (const Trait &t : std::as_const(m_all)) {
        auto *item = new QListWidgetItem(u"%1 (%2)%3"_s.arg(t.name, t.code, isDayOfYear(t) ? u", scored as a date"_s : QString()), m_list);
        item->setCheckState(ticked.contains(t.id) ? Qt::Checked : Qt::Unchecked);
    }
    connect(search, &QLineEdit::textChanged, this, [this](const QString &text) {
        for (int i = 0; i < m_list->count(); ++i)
            m_list->item(i)->setHidden(!m_list->item(i)->text().contains(text.trimmed(), Qt::CaseInsensitive));
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->addButton(u"Choose Folder..."_s, QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QList<Trait> FieldBookExportDialog::traits() const
{
    QList<Trait> chosen;
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->checkState() == Qt::Checked)
            chosen << m_all[i];
    }
    return chosen;
}

FieldBookImportDialog::FieldBookImportDialog(Database &db, const QString &path, QWidget *parent)
    : QDialog(parent), m_db(db), m_source(QFileInfo(path).fileName())
{
    setWindowTitle(u"Import from the Field Book App"_s);
    setMinimumWidth(520);
    m_file = readTable(path);
    m_traits = db.traits();
    m_places = db.plotPlaces();
    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    m_summary->setTextFormat(Qt::PlainText);
    m_mean = new QCheckBox(u"Average repeated measurements of a plot (otherwise the latest is used)"_s);
    m_mean->setChecked(true);
    connect(m_mean, &QCheckBox::toggled, this, [this] { attempt(this, u"Import Error"_s, [this] { read(); }); });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->addButton(u"Import"_s, QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_summary);
    layout->addWidget(m_mean);
    layout->addWidget(buttons);
    read();
    if (m_read.traits.isEmpty())
        throw Error(m_read.unknownTraits.isEmpty() ? u"This file has no trait values."_s
                        : u"None of the traits in this file is in the database: %1. Add them in the Traits tab with the same code, or use "
                           "Import Phenotypes."_s.arg(m_read.unknownTraits.join(u", "_s)));
    m_mean->setVisible(m_read.repeated > 0);
}

void FieldBookImportDialog::read()
{
    QSet<QString> barcodes;
    for (auto it = m_places.cbegin(); it != m_places.cend(); ++it)
        barcodes << it.key();
    m_read = readFieldBookResults(m_file, m_traits, barcodes, m_mean->isChecked() ? RepeatedValues::Mean : RepeatedValues::Latest);
    QSet<QString> trials;
    int unknown = 0;
    for (qsizetype r = 0; r < m_read.table.rows.size(); ++r) {
        const auto it = m_places.constFind(m_read.table.rows[r][0].toString());
        if (it == m_places.cend())
            ++unknown;
        else
            trials << it->trial;
    }
    QStringList names(trials.cbegin(), trials.cend());
    names.sort();
    QStringList text{u"%1: %2 plots with values, in %3."_s.arg(m_source).arg(m_read.table.rows.size() - unknown).arg(names.join(u", "_s)),
                     u"Traits: "_s + m_read.traits.join(u", "_s)};
    if (!m_read.unknownTraits.isEmpty())
        text << u"Not imported, as there is no such trait: %1. To import them, add them in the Traits tab with the same code first."_s
                    .arg(m_read.unknownTraits.join(u", "_s));
    if (unknown > 0)
        text << u"%1 plots are not in the database and will be skipped."_s.arg(unknown);
    if (!m_read.problems.isEmpty())
        text << u"%1 values cannot be read, such as: %2"_s.arg(m_read.problems.size()).arg(m_read.problems[0]);
    if (m_read.repeated > 0)
        text << u"%1 times, a plot has several values of a trait."_s.arg(m_read.repeated);
    text << u"Values imported earlier for the same plots and traits are replaced."_s;
    m_summary->setText(text.join(u"\n\n"_s));
}

void FieldBookImportDialog::accept()
{
    m_warnings = m_read.problems;
    if (attempt(this, u"Import Error"_s, [this] { m_result = m_db.importPhenotypes(m_read.table, m_source, {}, &m_warnings); }))
        QDialog::accept();
}
