#include "problemsdialog.h"

#include "widgets.h"

#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

bool mustFix(const ImportProblem &p)
{
    return p.mustFix;
}

} // namespace

ProblemsDialog::ProblemsDialog(const QList<ImportProblem> &problems, const QString &fileName, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(u"Check of "_s + fileName);
    resize(980, 560);
    const qsizetype errors = std::count_if(problems.cbegin(), problems.cend(), mustFix), notes = problems.size() - errors;
    QStringList text;
    if (errors > 0)
        text << (errors == 1 ? u"<b>1 mistake must be fixed</b> before this file can be imported."_s
                             : u"<b>%1 mistakes must be fixed</b> before this file can be imported."_s.arg(errors));
    else
        text << u"<b>This file can be imported.</b>"_s;
    if (notes > 0)
        text << (notes == 1 ? u"1 more entry is worth a look, but does not stop the import."_s
                            : u"%1 more entries are worth a look, but do not stop the import."_s.arg(notes));
    text << u"Fix them in the file, save it, and click Read File Again. Nothing has been imported."_s;
    auto *intro = new QLabel(text.join(u' '));
    intro->setWordWrap(true);

    const bool plots = std::any_of(problems.cbegin(), problems.cend(), [](const ImportProblem &p) { return !p.plot.isEmpty(); });
    QStringList headers{u"Kind"_s, u"Row"_s, u"Plot"_s, u"Column"_s, u"Problem"_s};
    QList<int> widths{80, 65, 210, 230};
    if (!plots) {
        headers.removeAt(2);
        widths.removeAt(2);
    }
    QList<QVariantList> rows;
    for (const bool first : {true, false}) {
        for (const ImportProblem &p : problems) {
            if (p.mustFix != first)
                continue;
            rows << QVariantList{rows.size() + 1, first ? u"Must fix"_s : u"Look at"_s, p.row > 0 ? QVariant(p.row) : QVariant(), p.plot, p.column, p.problem};
            if (!plots)
                rows.last().removeAt(3); // after the number of the line
        }
    }
    auto *table = new DataTable;
    table->setRows(headers, rows);
    for (int c = 0; c < widths.size(); ++c)
        table->setColumnWidth(c, widths[c]);
    table->horizontalHeader()->setStretchLastSection(true);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto *save = buttons->addButton(u"Save List..."_s, QDialogButtonBox::ActionRole);
    auto *again = buttons->addButton(u"Read File Again"_s, QDialogButtonBox::AcceptRole);
    connect(save, &QPushButton::clicked, this, [table, fileName] {
        table->exportCsv(QFileInfo(fileName).completeBaseName() + u"_to_fix.csv"_s);
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    again->setDefault(true);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(table, 1);
    layout->addWidget(buttons);
}

bool checkImport(QWidget *parent, const QString &fileName, bool always, const std::function<QList<ImportProblem>()> &check,
                 const std::function<bool()> &readAgain)
{
    bool again = false;
    while (true) {
        QList<ImportProblem> problems;
        if (!attempt(parent, u"Check File"_s, [&] { problems = check(); }))
            return false;
        const bool usable = std::none_of(problems.cbegin(), problems.cend(), mustFix);
        if (usable && !always && !again)
            return true;
        if (problems.isEmpty()) {
            showResult(parent, u"Check File"_s, again ? u"No mistakes are left. Click Import to import the file."_s
                                                     : u"No mistakes were found. Click Import to import the file."_s);
            return false;
        }
        if (ProblemsDialog(problems, fileName, parent).exec() != QDialog::Accepted || !readAgain())
            return false;
        again = true;
    }
}
