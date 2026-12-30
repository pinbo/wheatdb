#include "assistantpage.h"

#include "aichooser.h"
#include "askpanel.h"
#include "datachooser.h"
#include "trialchooser.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTextEdit>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

AssistantPage::AssistantPage(Database &db) : Page(db), m_client(new AiClient(this))
{
    const bool generic = db.kind() == Database::Kind::Generic;
    if (generic) {
        m_data = new DataChooser(db, DataChooser::Values | DataChooser::Groups);
        connect(m_data, &DataChooser::dataChanged, this, &Page::dataChosen);
        connect(m_data, &DataChooser::rolesChanged, this, &Page::dataChosen);
    } else {
        m_trials = new TrialChooser(db, u"Trials to report on (Cmd/Ctrl-click for several):"_s);
        connect(m_trials, &TrialChooser::changed, this, &AssistantPage::listTraits);
    }

    m_chooser = new AiChooser;
    m_kind = new QComboBox;
    const QList<ReportKind> kinds = reportKinds(db.kind());
    for (const ReportKind &kind : kinds)
        m_kind->addItem(kind.name);
    m_kind->addItem(u"My own request"_s);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(u"Report:"_s));
    top->addWidget(m_kind);
    top->addStretch();

    m_request = new QPlainTextEdit(kinds[0].request);
    m_request->setPlaceholderText(u"What should the report be about, and for whom?"_s);
    connect(m_kind, &QComboBox::activated, this, [this, kinds](int i) {
        m_request->setPlainText(i < kinds.size() ? kinds[i].request : QString());
        m_request->setFocus();
    });

    m_order = new QComboBox;
    m_order->setMinimumWidth(170);
    m_lines = new QSpinBox;
    m_lines->setRange(5, 200);
    m_lines->setValue(25);
    m_pedigrees = new QCheckBox(u"Include pedigrees and favorable markers"_s);
    m_tables = new QCheckBox(u"Add the result tables to the report"_s);
    m_tables->setChecked(true);
    auto *options = new QHBoxLayout;
    options->addWidget(new QLabel(generic ? u"Groups shown, at most"_s : u"Best"_s));
    options->addWidget(m_lines);
    if (generic) {
        m_lines->setToolTip(u"Those with the highest means of the first checked column, and the five lowest"_s);
        m_order->setParent(this);
        m_order->hide();
        m_pedigrees->setParent(this);
        m_pedigrees->hide();
    } else {
        options->addWidget(new QLabel(u"lines by"_s));
        options->addWidget(m_order);
        options->addSpacing(12);
        options->addWidget(m_pedigrees);
    }
    options->addSpacing(12);
    options->addWidget(m_tables);
    options->addStretch();

    auto *actions = new QHBoxLayout;
    m_write = addButton(actions, u"Write Report"_s, [this] { write(); });
    m_stop = addButton(actions, u"Stop"_s, [this] { m_client->stop(); });
    m_stop->setEnabled(false);
    addButton(actions, u"Show What Is Sent"_s, [this] {
        showResults();
        m_below->setCurrentIndex(1);
    })->setToolTip(u"Calculates the results without sending anything"_s);
    m_message = new QLabel;
    m_message->setWordWrap(true);
    m_message->setTextFormat(Qt::PlainText);
    actions->addWidget(m_message, 1);
    m_save = addButton(actions, u"Save Report..."_s, [this] { saveReport(); });
    m_save->setEnabled(false);

    m_report = new QTextEdit;
    m_report->setPlaceholderText(u"The report appears here. You can edit it before saving."_s);
    m_check = new QLabel;
    m_check->setWordWrap(true);
    m_check->setTextFormat(Qt::PlainText);
    m_check->hide();
    auto *report = new QWidget;
    auto *reportLayout = new QVBoxLayout(report);
    reportLayout->addWidget(m_check);
    reportLayout->addWidget(m_report, 1);
    m_sent = new QPlainTextEdit;
    m_sent->setReadOnly(true);
    m_below = new QTabWidget;
    m_below->addTab(report, u"Report"_s);
    m_below->addTab(m_sent, u"What Is Sent"_s);

    auto *question = new QWidget;
    auto *questionLayout = new QVBoxLayout(question);
    questionLayout->setContentsMargins(0, 0, 0, 0);
    questionLayout->addLayout(top);
    questionLayout->addWidget(m_request, 1);
    questionLayout->addLayout(options);
    questionLayout->addLayout(actions);
    auto *right = new QSplitter(Qt::Vertical);
    right->addWidget(question);
    right->addWidget(m_below);
    right->setStretchFactor(1, 1);
    right->setSizes({190, 560});
    auto *splitter = new QSplitter;
    splitter->addWidget(generic ? static_cast<QWidget *>(m_data) : m_trials);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({generic ? 300 : 240, 1000});
    auto *ask = new AskPanel(db, m_chooser);
    m_ask = ask;
    connect(ask, &AskPanel::searchRequested, this, &AssistantPage::searchRequested);
    auto *parts = new QTabWidget;
    parts->addTab(ask, u"Ask Questions"_s);
    parts->addTab(splitter, u"Write a Report"_s);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_chooser, 0, Qt::AlignRight);
    layout->addWidget(parts, 1);

    connect(m_client, &AiClient::received, this, &AssistantPage::showProgress);
    connect(m_client, &AiClient::finished, this, &AssistantPage::finished);
    connect(m_report, &QTextEdit::textChanged, this, [this] { m_unsaved = !m_report->document()->isEmpty(); });
    m_message->setText(u"WheatDB calculates the results. The AI only writes the text."_s);
}

void AssistantPage::refresh()
{
    m_ask->refresh();
    if (m_data) {
        m_data->refresh();
        return;
    }
    m_trials->refresh();
    listTraits();
}

void AssistantPage::listTraits()
{
    attempt(this, u"Database Error"_s, [this] {
        const QVariant before = m_order->currentData();
        const QList<Trait> traits = m_db.measuredTraits(m_trials->trials(), m_trials->subsetOnly());
        m_order->clear();
        if (std::any_of(traits.cbegin(), traits.cend(), [](const Trait &t) { return t.weight != 0; }))
            m_order->addItem(u"Selection index"_s, 0);
        for (const Trait &t : traits)
            m_order->addItem(t.name, t.id);
        m_order->setCurrentIndex(before.isValid() ? std::max(0, m_order->findData(before)) : 0);
    });
}

QString AssistantPage::results()
{
    if (m_data)
        return tableReport(m_db, m_data->choice(), m_lines->value());
    return reportResults(m_db, {m_trials->trials(), m_trials->subsetOnly(), m_order->currentData().toLongLong(), m_lines->value(), m_pedigrees->isChecked()});
}

QString AssistantPage::chosenName() const
{
    if (m_data)
        return m_data->choice().table;
    const qsizetype trials = m_trials->trials().size();
    return trials == 1 ? m_trials->firstName() : u"%1 trials"_s.arg(trials);
}

void AssistantPage::showResults()
{
    m_results.clear();
    m_sent->clear();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    try {
        m_results = results();
    } catch (const Error &e) {
        error = e.message();
    }
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) {
        QMessageBox::information(this, u"Report"_s, error);
        return;
    }
    m_asked = m_request->toPlainText().trimmed();
    const QString text = reportInstructions(m_db.kind()) + u"\n\n"_s + reportRequest(m_asked, m_results);
    m_sent->setPlainText(text);
    m_size = text.size();
    m_message->setText(u"The request has about %1 tokens (word parts). Nothing has been sent."_s.arg(QLocale().toString(m_size / 3)));
}

void AssistantPage::write()
{
    if (m_client->isRunning())
        return;
    if (m_request->toPlainText().trimmed().isEmpty()) {
        QMessageBox::information(this, u"Report"_s, u"Write what the report should be about."_s);
        return;
    }
    if (m_unsaved && !confirm(u"Report"_s, u"The report is not saved. Replace it?"_s))
        return;
    showResults();
    if (m_results.isEmpty())
        return;
    m_below->setCurrentIndex(1);
    const AiService service = m_chooser->service(
        AiChooser::Reports, u"Send the results of "_s + chosenName().replace(u'%', u' ') + u" to %1?"_s,
        (m_data ? u"This includes the names of the table, columns and groups, and their means"_s : u"This includes the names and means of lines, trial names and locations"_s)
            + u", but not the database. The tab What Is Sent shows all of it."_s);
    if (service.model.isEmpty()
        || !attempt(this, u"Report"_s, [&] { m_client->chat(service, reportInstructions(m_db.kind()), reportRequest(m_asked, m_results)); })
        || !m_client->isRunning())
        return;
    m_model = service.model;
    m_addTables = m_tables->isChecked();
    m_report->clear();
    m_report->setReadOnly(true);
    m_check->hide();
    m_below->setCurrentIndex(0);
    m_write->setEnabled(false);
    m_stop->setEnabled(true);
    m_save->setEnabled(false);
    m_time.start();
    m_shown.start();
    m_message->setText(u"The model reads the results. A local model may need some minutes..."_s);
}

void AssistantPage::showProgress()
{
    if (m_shown.elapsed() < 150) // many small parts arrive
        return;
    m_shown.start();
    const QString text = m_client->text();
    m_message->setText(text.isEmpty() ? u"The model is thinking (%1 s)..."_s.arg(m_time.elapsed() / 1000)
                                      : u"Writing (%1 s)..."_s.arg(m_time.elapsed() / 1000));
    if (text.isEmpty())
        return;
    QScrollBar *bar = m_report->verticalScrollBar();
    const bool atEnd = bar->value() >= bar->maximum() - 4;
    const int position = bar->value();
    m_report->setPlainText(text);
    bar->setValue(atEnd ? bar->maximum() : position);
}

void AssistantPage::finished(const QString &error)
{
    m_write->setEnabled(true);
    m_stop->setEnabled(false);
    m_report->setReadOnly(false);
    const QString text = m_client->text();
    m_message->setText(error.isEmpty() ? u"Written in %1 s. Read it critically, and correct it here."_s.arg(m_time.elapsed() / 1000) : error.section(u'\n', 0, 0));
    if (text.isEmpty()) {
        m_report->clear();
        QMessageBox::warning(this, u"Report"_s, error);
        return;
    }
    QStringList warnings;
    if (!error.isEmpty() || m_client->cutOff())
        warnings << u"The text is not complete%1."_s.arg(m_client->cutOff() ? u", because the model reached its limit"_s : QString());
    // Some local programs drop the start of a long request without telling.
    if (m_client->tokensRead() > 0 && m_client->tokensRead() < m_size / 7)
        warnings << u"The model seems to have read only a part of the results (%1 tokens). Set a larger context length in the AI program, or "
                    u"send fewer lines."_s.arg(m_client->tokensRead());
    const QStringList unknown = unknownNumbers(text, m_results, m_asked);
    if (!unknown.isEmpty())
        warnings << u"Check these numbers, which are not in the results: %1."_s
                        .arg(unknown.first(std::min<qsizetype>(20, unknown.size())).join(u",  "_s));
    m_check->setText(warnings.join(u'\n'));
    m_check->setVisible(!warnings.isEmpty());
    showReport(text);
    m_save->setEnabled(true);
}

void AssistantPage::showReport(const QString &markdown)
{
    QString text = markdown;
    // Some models put everything in a code block.
    static const QRegularExpression fence(u"^```(?:markdown|md)?\\s*\\n(.*)\\n```$"_s, QRegularExpression::DotMatchesEverythingOption);
    if (const auto match = fence.match(text); match.hasMatch())
        text = match.captured(1);
    text += u"\n\n*Text written by the AI model %1 on %2, from results calculated by WheatDB.*\n"_s
                .arg(m_model, QDate::currentDate().toString(Qt::ISODate));
    if (m_addTables)
        text += u"\n## Results calculated by WheatDB\n\n"_s + m_results;
    m_report->document()->setMarkdown(text, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownNoHTML) | QTextDocument::MarkdownDialectGitHub);
    styleTables(m_report->document());
    m_report->moveCursor(QTextCursor::Start);
}

void AssistantPage::saveReport()
{
    const QString path = saveDocument(this, *m_report->document(), m_data || m_trials->trials().size() == 1 ? chosenName().replace(u'/', u'_') + u" report"_s : u"Report"_s);
    if (path.isEmpty())
        return;
    m_unsaved = false;
    m_message->setText(u"Saved in "_s + path);
}
