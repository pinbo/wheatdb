#include "askpanel.h"

#include "aichooser.h"
#include "lineprofile.h"
#include "widgets.h"

#include <QDate>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTextBrowser>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

static void setMarkdown(QTextBrowser *view, const QString &text)
{
    // Without HTML, so that nothing in the data can become a part of the page.
    view->document()->setMarkdown(text, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownNoHTML) | QTextDocument::MarkdownDialectGitHub);
    styleTables(view->document());
}

static QString plainInMarkdown(QString text)
{
    static const QRegularExpression special(u"([\\\\`*_{}\\[\\]<>#|~])"_s);
    text.replace(special, u"\\\\1"_s);
    return text.simplified();
}

static const QString examples = uR"(
Ask about your lines and trials, for example:

- Is there a line named something like UC1110, and what is its pedigree?
- Summarize how UC1110 did over all years and locations, compared with the checks.
- Which 10 lines had the best yield in 2023, and what are their weaknesses?
- Get all plots at Davis since 2021 with yield, height and heading date.
- Which lines have the favorable allele of Lr34 and enough seed for a trial?

The assistant looks things up in the database and shows on the right what it found. It cannot change anything.
)"_s;

static const QString tableExamples = uR"(
Ask about your tables, for example:

- What is in this database?
- Which varieties had the highest yield in 2023, and are the differences significant?
- Does the treatment matter, and does it depend on the site?
- Get all rows from Davis with a height above 90.
- Which measurements go together with protein?

The assistant looks things up in the database and shows on the right what it found. It cannot change anything.
)"_s;

AskPanel::AskPanel(Database &db, AiChooser *chooser) : Page(db), m_chooser(chooser), m_assistant(new Assistant(db.path(), this, db.kind()))
{
    m_conversation = new QTextBrowser;
    m_conversation->setOpenLinks(false); // of web pages the model may have made up
    m_question = new QPlainTextEdit;
    m_question->setPlaceholderText(u"Your question (Return sends it, Shift-Return starts a new line)"_s);
    m_question->setTabChangesFocus(true);
    m_question->setMinimumHeight(54);
    m_question->installEventFilter(this);

    auto *actions = new QHBoxLayout;
    m_ask = addButton(actions, u"Ask"_s, [this] { ask(); });
    m_stop = addButton(actions, u"Stop"_s, [this] { m_assistant->stop(); });
    m_stop->setEnabled(false);
    m_message = new QLabel;
    m_message->setWordWrap(true);
    m_message->setTextFormat(Qt::PlainText);
    actions->addWidget(m_message, 1);
    m_new = addButton(actions, u"New Conversation"_s, [this] { startAgain(); });
    m_new->setToolTip(u"Starts without the earlier questions, which is faster and cheaper"_s);
    m_save = addButton(actions, u"Save..."_s, [this] { save(); });
    m_new->setEnabled(false);
    m_save->setEnabled(false);

    auto *below = new QWidget;
    auto *belowLayout = new QVBoxLayout(below);
    belowLayout->setContentsMargins(0, 0, 0, 0);
    belowLayout->addWidget(m_question, 1);
    belowLayout->addLayout(actions);
    auto *left = new QSplitter(Qt::Vertical);
    left->addWidget(m_conversation);
    left->addWidget(below);
    left->setStretchFactor(0, 1);
    left->setSizes({600, 100});

    m_list = new QListWidget;
    connect(m_list, &QListWidget::currentRowChanged, this, &AskPanel::showStep);
    m_table = new DataTable;
    const bool generic = db.kind() == Database::Kind::Generic;
    if (!generic)
        m_table->setToolTip(u"Double-click a row to see the profile of its line"_s);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this, generic](int row) {
        if (generic)
            return;
        const int column = lineColumn(m_table->property("columns").toStringList());
        const QTableWidgetItem *item = column < 0 ? nullptr : m_table->item(row, column);
        qint64 id = 0;
        if (item && attempt(this, u"Database Error"_s, [&] { id = m_db.germplasmId(item->text()); }))
            showLineProfile(m_db, id, this);
    });
    m_text = new QTextBrowser;
    m_text->setOpenLinks(false);
    auto *table = new QWidget;
    auto *tableLayout = new QVBoxLayout(table);
    tableLayout->addWidget(m_table, 1);
    auto *tableActions = new QHBoxLayout;
    tableActions->addWidget(countLabel(m_table));
    tableActions->addStretch();
    m_toSearch = addButton(tableActions, u"Open in Search"_s, [this] { openInSearch(); });
    m_toSearch->setToolTip(u"Finds the same in the Search tab, to analyze it, make charts and labels or start a trial"_s);
    m_toSearch->setVisible(!generic);
    m_export = addButton(tableActions, u"Export CSV..."_s, [this] { exportTable(); });
    tableLayout->addLayout(tableActions);
    m_views = new QTabWidget;
    m_views->addTab(table, u"Table"_s);
    m_views->addTab(m_text, u"What the AI Got"_s);
    auto *lookups = new QWidget;
    auto *lookupsLayout = new QVBoxLayout(lookups);
    lookupsLayout->setContentsMargins(0, 0, 0, 0);
    lookupsLayout->addWidget(new QLabel(u"Looked up in the database:"_s));
    lookupsLayout->addWidget(m_list);
    auto *right = new QSplitter(Qt::Vertical);
    right->addWidget(lookups);
    right->addWidget(m_views);
    right->setStretchFactor(1, 1);
    right->setSizes({170, 530});
    auto *splitter = new QSplitter;
    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setSizes({640, 600});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);

    connect(m_chooser, &AiChooser::changed, this, &AskPanel::showHint);
    connect(m_assistant, &Assistant::status, this, [this](const QString &text) { m_message->setText(text); });
    connect(m_assistant, &Assistant::stepDone, this, &AskPanel::addSteps);
    connect(m_assistant, &Assistant::finished, this, &AskPanel::finished);
    connect(m_assistant, &Assistant::received, this, [this] {
        if (m_drawn.elapsed() < 200) // many small parts arrive
            return;
        m_drawn.start();
        if (const QString text = m_assistant->text(); !text.isEmpty())
            showConversation(text);
    });
    connect(m_assistant, &Assistant::saved, this, [this](const QString &path, qint64 rows, const QString &error) {
        if (error.isEmpty())
            showResult(this, u"Export Complete"_s, u"Saved %1 rows to:\n%2"_s.arg(QLocale(QLocale::English).toString(rows), path));
        else
            QMessageBox::warning(this, u"Export Error"_s, error);
        m_export->setEnabled(true);
    });
    showHint();
    showStep(-1);
    showConversation();
    m_conversation->moveCursor(QTextCursor::Start);
}

void AskPanel::showHint()
{
    if (!m_assistant->isRunning())
        m_message->setText(m_chooser->isEmpty() ? u"Choose an AI service or a local program with AI Settings first."_s
                                                : u"The model must support tools (function calling)."_s);
}

bool AskPanel::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_question && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && !(key->modifiers() & Qt::ShiftModifier)) {
            ask();
            return true;
        }
    }
    return Page::eventFilter(object, event);
}

void AskPanel::ask()
{
    const QString question = m_question->toPlainText().trimmed();
    if (m_assistant->isRunning() || question.isEmpty())
        return;
    const AiService service = m_chooser->service(AiChooser::Questions, u"Let the AI at %1 look things up in this database?"_s,
        (m_db.kind() == Database::Kind::Generic ? u"To answer questions, it gets the names of tables and columns, and whatever rows and results it looks up"_s
                                                : u"To answer questions, it gets whatever it looks up: names, pedigrees, trial results, markers, notes and other records"_s)
            + u". It cannot change anything, and does not get the file. Everything it got is listed beside the answers."_s);
    if (service.model.isEmpty())
        return;
    m_asked = question;
    m_model = service.model;
    m_ask->setEnabled(false);
    m_stop->setEnabled(true);
    m_new->setEnabled(false);
    m_save->setEnabled(false);
    m_time.start();
    m_drawn.start();
    showConversation();
    if (!attempt(this, u"Assistant"_s, [&] { m_assistant->ask(service, question); })) {
        finished(u"Not sent."_s);
        return;
    }
    m_question->clear();
}

void AskPanel::showConversation(const QString &answer)
{
    QScrollBar *bar = m_conversation->verticalScrollBar();
    const bool atEnd = answer.isEmpty() || bar->value() >= bar->maximum() - 4;
    const int position = bar->value();
    QString text = m_markdown;
    if (!m_asked.isEmpty())
        text += u"### "_s + plainInMarkdown(m_asked) + u"\n\n"_s + answer;
    setMarkdown(m_conversation, !text.isEmpty() ? text : m_db.kind() == Database::Kind::Generic ? tableExamples : examples);
    bar->setValue(atEnd ? bar->maximum() : position);
}

void AskPanel::addSteps()
{
    const QList<Assistant::Step> &steps = m_assistant->steps();
    const qsizetype first = m_shown.size();
    for (; m_listed < steps.size(); ++m_listed) {
        const Assistant::Step &s = steps[m_listed];
        const int number = int(m_listed);
        if (!s.error.isEmpty() || s.result.tables.isEmpty()) {
            m_shown << Shown{number, -1};
            m_list->addItem(u"%1. %2"_s.arg(number + 1).arg(s.error.isEmpty() ? s.result.title : u"Did not work: "_s + s.error.section(u'\n', 0, 0).left(120)));
            if (!s.error.isEmpty())
                m_list->item(m_list->count() - 1)->setForeground(palette().placeholderText());
            continue;
        }
        for (int t = 0; t < s.result.tables.size(); ++t) {
            const LookupTable &table = s.result.tables[t];
            m_shown << Shown{number, t};
            const QString rows = u"%1 %2"_s.arg(QLocale(QLocale::English).toString(table.total), table.total == 1 ? u"row"_s : u"rows"_s);
            m_list->addItem(t == 0 ? u"%1. %2 – %3 (%4)"_s.arg(number + 1).arg(s.result.title, table.title, rows) : u"      %1 (%2)"_s.arg(table.title, rows));
        }
    }
    if (m_shown.size() > first) {
        m_list->setCurrentRow(int(first));
        m_views->setCurrentIndex(m_shown[first].table < 0 ? 1 : 0);
        m_list->scrollToItem(m_list->item(m_list->count() - 1));
        m_list->scrollToItem(m_list->item(int(first)));
    }
}

void AskPanel::showStep(int row)
{
    m_table->clearFilters();
    if (row < 0 || row >= m_shown.size()) {
        m_table->setRows({}, {});
        m_text->clear();
        m_export->setEnabled(false);
        m_toSearch->setEnabled(false);
        return;
    }
    const Assistant::Step &step = m_assistant->steps()[m_shown[row].step];
    setMarkdown(m_text, u"**Asked for:** %1\n\n"_s.arg(plainInMarkdown(step.tool + u' ' + QString::fromUtf8(QJsonDocument(step.arguments).toJson(QJsonDocument::Compact))))
                            + (step.error.isEmpty() ? step.result.text : plainInMarkdown(step.error)));
    const int t = m_shown[row].table;
    const LookupTable table = t < 0 ? LookupTable() : step.result.tables[t];
    QStringList headers; // filters need different names
    for (const QString &column : table.columns) {
        QString name = column;
        for (int i = 2; headers.contains(name); ++i)
            name = u"%1 (%2)"_s.arg(column).arg(i);
        headers << name;
    }
    Rows rows;
    rows.reserve(table.rows.size());
    for (const QVariantList &r : table.rows)
        rows << QVariantList{rows.size() + 1} + r;
    m_table->setRows(headers, rows);
    m_table->setProperty("columns", table.columns);
    m_export->setEnabled(t >= 0);
    m_export->setText(table.total > table.rows.size() ? u"Export All %1 Rows..."_s.arg(QLocale(QLocale::English).toString(table.total)) : u"Export CSV..."_s);
    m_toSearch->setEnabled((t == 0 && step.result.hasSearch) || (!table.rows.isEmpty() && lineColumn(table.columns) >= 0));
    m_views->setTabEnabled(0, t >= 0);
    m_views->setCurrentIndex(t < 0 ? 1 : m_views->currentIndex());
}

void AskPanel::exportTable()
{
    const Shown shown = m_shown.value(m_list->currentRow(), {-1, -1});
    if (shown.table < 0)
        return;
    const Assistant::Step &step = m_assistant->steps()[shown.step];
    const LookupTable &table = step.result.tables[shown.table];
    if (table.total <= table.rows.size()) {
        m_table->exportCsv(u"assistant.csv"_s);
        return;
    }
    // Only the start is on the screen, so everything is read again.
    const QString path = QFileDialog::getSaveFileName(this, u"Export CSV"_s, u"assistant.csv"_s, u"CSV (*.csv)"_s);
    if (path.isEmpty())
        return;
    m_export->setEnabled(false);
    m_assistant->saveRows(step, path);
}

void AskPanel::openInSearch()
{
    const Shown shown = m_shown.value(m_list->currentRow(), {-1, -1});
    if (shown.table < 0)
        return;
    const LookupResult &result = m_assistant->steps()[shown.step].result;
    if (result.hasSearch && shown.table == 0) {
        emit searchRequested(result.search);
        return;
    }
    const LookupTable &table = result.tables[shown.table];
    QStringList names;
    QSet<QString> known;
    for (const QVariantList &r : table.rows) {
        const QString name = cellText(r.value(lineColumn(table.columns)));
        if (!name.isEmpty() && !known.contains(name)) {
            known << name;
            names << name;
        }
    }
    emit searchRequested({true, {{u"line.designation"_s, SearchCondition::OneOf, names.join(u"; "_s)}}});
}

void AskPanel::finished(const QString &error)
{
    m_ask->setEnabled(true);
    m_stop->setEnabled(false);
    const QString seconds = u"%1 s"_s.arg(m_time.elapsed() / 1000);
    if (error.isEmpty()) {
        QString text = u"### "_s + plainInMarkdown(m_asked) + u"\n\n"_s + m_assistant->text() + u"\n\n"_s;
        for (const QString &warning : m_assistant->warnings())
            text += u"**⚠ %1**\n\n"_s.arg(plainInMarkdown(warning));
        text += u"*%1, %2*\n\n---\n\n"_s.arg(plainInMarkdown(m_model), seconds);
        m_markdown += text;
        m_message->setText(u"Answered in %1. Check important points in the tables."_s.arg(seconds));
    } else {
        m_message->setText(error.section(u'\n', 0, 0));
        if (m_question->toPlainText().isEmpty()) // to try again
            m_question->setPlainText(m_asked);
        if (error != "Stopped."_L1 && error != "Not sent."_L1)
            QMessageBox::warning(this, u"Assistant"_s, (QStringList{error} + m_assistant->warnings()).join(u"\n\n"_s));
    }
    m_asked.clear();
    showConversation();
    m_new->setEnabled(!m_markdown.isEmpty() || !m_shown.isEmpty());
    m_save->setEnabled(!m_markdown.isEmpty());
    m_question->setFocus();
}

void AskPanel::startAgain()
{
    if (!m_markdown.isEmpty() && !confirm(u"New Conversation"_s, u"Remove these questions and answers from the window?"_s))
        return;
    m_shown.clear();
    m_listed = 0;
    m_list->clear();
    m_assistant->clear();
    showStep(-1);
    m_markdown.clear();
    showConversation();
    m_new->setEnabled(false);
    m_save->setEnabled(false);
    showHint();
}

void AskPanel::save()
{
    if (const QString path = saveDocument(this, *m_conversation->document(), u"Questions and answers "_s + QDate::currentDate().toString(Qt::ISODate)); !path.isEmpty())
        m_message->setText(u"Saved in "_s + path);
}
