#include "lineprofile.h"

#include "linereport.h"
#include "widgets.h"

#include <QCompleter>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPageLayout>
#include <QPdfWriter>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

LineProfile::LineProfile(Database &db, qint64 id, QWidget *parent) : QDialog(parent), m_db(db)
{
    resize(980, 720);
    m_text = new QTextBrowser;
    m_text->setOpenLinks(false);
    connect(m_text, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        if (url.scheme() == "line"_L1)
            show(url.path().toLongLong());
    });
    auto *buttons = new QHBoxLayout;
    m_back = new QPushButton(u"Back"_s);
    connect(m_back, &QPushButton::clicked, this, [this] {
        m_visited.removeLast();
        show(m_visited.takeLast());
    });
    auto *pdf = new QPushButton(u"Save as PDF..."_s);
    connect(pdf, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, u"Save Line Profile"_s, QString(m_name).replace(u'/', u'_') + u".pdf"_s,
                                                          u"PDF (*.pdf)"_s);
        if (!path.isEmpty() && attempt(this, u"Save Error"_s, [&] { savePdf(path); }))
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    });
    auto *close = new QPushButton(u"Close"_s);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    for (QPushButton *button : {m_back, pdf}) {
        button->setAutoDefault(false);
        buttons->addWidget(button);
    }
    buttons->addStretch();
    buttons->addWidget(close);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_text, 1);
    layout->addLayout(buttons);
    show(id);
}

bool LineProfile::show(qint64 id)
{
    QString report, name;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool done = attempt(this, u"Line Profile"_s, [&] {
        report = lineReport(m_db, id);
        name = m_db.record(u"germplasm"_s, id)[u"designation"_s].toString();
    });
    QGuiApplication::restoreOverrideCursor();
    if (done) {
        m_visited << id;
        m_name = name;
        m_text->setHtml(report);
        setWindowTitle(u"Line Profile: "_s + name);
    }
    m_back->setEnabled(m_visited.size() > 1);
    return done;
}

void LineProfile::savePdf(const QString &path)
{
    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QLocale().measurementSystem() == QLocale::ImperialUSSystem ? QPageSize::Letter : QPageSize::A4));
    writer.setPageOrientation(QPageLayout::Landscape); // for many traits
    writer.setPageMargins(QMarginsF(12, 12, 12, 12), QPageLayout::Millimeter);
    writer.setTitle(m_name);
    // Black on white, also when the screen is dark.
    QTextDocument document;
    document.setDefaultStyleSheet(u"body, td, th, p, h2, h3 { color: black; } a { color: #1f5fa8; text-decoration: none; }"_s);
    QFont font = m_text->font();
    font.setPointSizeF(8.5);
    document.setDefaultFont(font);
    document.setHtml(u"<body>"_s + lineReport(m_db, m_visited.constLast()) + u"</body>"_s);
    document.print(&writer);
    if (!QFileInfo(path).size())
        throw Error(u"The file could not be written:\n"_s + path);
}

void showLineProfile(Database &db, qint64 id, QWidget *parent)
{
    if (id > 0)
        LineProfile(db, id, parent).exec();
}

void askForLineProfile(Database &db, QWidget *parent)
{
    QStringList names;
    if (!attempt(parent, u"Database Error"_s, [&] { names = db.designations(); }))
        return;
    QDialog dialog(parent);
    dialog.setWindowTitle(u"Line Profile"_s);
    dialog.setMinimumWidth(380);
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(u"Name of the line:"_s));
    auto *name = new QLineEdit;
    auto *completer = new QCompleter(names, name);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    name->setCompleter(completer);
    layout->addWidget(name);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    while (dialog.exec() == QDialog::Accepted) {
        const qsizetype i = names.indexOf(name->text().trimmed(), 0, Qt::CaseInsensitive);
        if (i >= 0) {
            qint64 id = 0;
            if (attempt(parent, u"Database Error"_s, [&] { id = db.germplasmId(names[i]); }))
                showLineProfile(db, id, parent);
            return;
        }
        QMessageBox::information(parent, u"Line Profile"_s, u"There is no line named \"%1\"."_s.arg(name->text()));
    }
}
