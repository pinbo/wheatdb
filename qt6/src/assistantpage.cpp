#include "assistantpage.h"

#include "aisettings.h"
#include "keystore.h"
#include "settings.h"
#include "trialchooser.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFormLayout>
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
#include <QTextDocumentWriter>
#include <QTextEdit>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

static const QString currentKey = u"ai/current"_s;

AssistantPage::AssistantPage(Database &db) : Page(db), m_client(new AiClient(this))
{
    m_trials = new TrialChooser(db, u"Trials to report on (Cmd/Ctrl-click for several):"_s);
    connect(m_trials, &TrialChooser::changed, this, &AssistantPage::listTraits);

    m_service = new QComboBox;
    m_service->setMinimumWidth(260);
    connect(m_service, &QComboBox::activated, this, [this](int i) { appSettings().setValue(currentKey, m_services[i].id); });
    m_kind = new QComboBox;
    for (const ReportKind &kind : reportKinds())
        m_kind->addItem(kind.name);
    m_kind->addItem(u"My own request"_s);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(u"Report:"_s));
    top->addWidget(m_kind);
    top->addStretch();
    top->addWidget(new QLabel(u"AI:"_s));
    top->addWidget(m_service);
    addButton(top, u"AI Settings..."_s, [this] {
        AiSettingsDialog dialog(appSettings().value(currentKey).toString(), this);
        if (dialog.exec() == QDialog::Accepted) {
            appSettings().setValue(currentKey, dialog.currentId());
            listServices();
        }
    });

    m_request = new QPlainTextEdit(reportKinds()[0].request);
    m_request->setPlaceholderText(u"What should the report be about, and for whom?"_s);
    connect(m_kind, &QComboBox::activated, this, [this](int i) {
        m_request->setPlainText(i < reportKinds().size() ? reportKinds()[i].request : QString());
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
    options->addWidget(new QLabel(u"Best"_s));
    options->addWidget(m_lines);
    options->addWidget(new QLabel(u"lines by"_s));
    options->addWidget(m_order);
    options->addSpacing(12);
    options->addWidget(m_pedigrees);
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
    splitter->addWidget(m_trials);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({240, 1000});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);

    connect(m_client, &AiClient::received, this, &AssistantPage::showProgress);
    connect(m_client, &AiClient::finished, this, &AssistantPage::finished);
    connect(m_report, &QTextEdit::textChanged, this, [this] { m_unsaved = !m_report->document()->isEmpty(); });
    listServices();
}

void AssistantPage::refresh()
{
    m_trials->refresh();
    listTraits();
}

void AssistantPage::listServices()
{
    m_services = aiProfiles();
    m_service->clear();
    const QString current = appSettings().value(currentKey).toString();
    for (const AiProfile &p : std::as_const(m_services)) {
        const QUrl url(p.service.url);
        m_service->addItem(u"%1 (%2)"_s.arg(p.service.name, isThisComputer(url) ? u"on this computer"_s : url.host()), p.id);
    }
    m_service->setCurrentIndex(m_services.isEmpty() ? -1 : std::max(0, m_service->findData(current)));
    m_service->setPlaceholderText(u"Not set up"_s);
    m_message->setText(m_services.isEmpty() ? u"Choose an AI service or a local program with AI Settings first."_s
                                            : u"WheatDB calculates the results. The AI only writes the text."_s);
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

ReportScope AssistantPage::scope() const
{
    return {m_trials->trials(), m_trials->subsetOnly(), m_order->currentData().toLongLong(), m_lines->value(), m_pedigrees->isChecked()};
}

void AssistantPage::showResults()
{
    m_results.clear();
    m_sent->clear();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    try {
        m_results = reportResults(m_db, scope());
    } catch (const Error &e) {
        error = e.message();
    }
    QGuiApplication::restoreOverrideCursor();
    if (!error.isEmpty()) {
        QMessageBox::information(this, u"Report"_s, error);
        return;
    }
    m_asked = m_request->toPlainText().trimmed();
    const QString text = reportInstructions() + u"\n\n"_s + reportRequest(m_asked, m_results);
    m_sent->setPlainText(text);
    m_size = text.size();
    m_message->setText(u"The request has about %1 tokens (word parts). Nothing has been sent."_s.arg(QLocale().toString(m_size / 3)));
}

bool AssistantPage::agreed(AiProfile &profile, const QUrl &address)
{
    if (isThisComputer(address) || profile.agreed == address.host())
        return true;
    QMessageBox box(QMessageBox::Question, u"Send Results"_s,
                    u"Send the results of %1 to %2?"_s.arg(m_trials->trials().size() == 1 ? m_trials->firstName()
                                                               : u"%1 trials"_s.arg(m_trials->trials().size()), address.host()),
                    QMessageBox::Cancel, this);
    box.setInformativeText(u"This includes the names and means of lines, trial names and locations, but not the database. The provider's terms "
                            "tell what happens to the data. The tab What Is Sent shows all of it."_s);
    QPushButton *send = box.addButton(u"Send"_s, QMessageBox::AcceptRole);
    auto *always = new QCheckBox(u"Do not ask again for %1"_s.arg(address.host()));
    box.setCheckBox(always);
    box.exec();
    if (box.clickedButton() != send)
        return false;
    if (always->isChecked()) {
        profile.agreed = address.host();
        saveAiProfiles(m_services);
    }
    return true;
}

void AssistantPage::write()
{
    if (m_client->isRunning())
        return;
    if (m_service->currentIndex() < 0) {
        QMessageBox::information(this, u"Report"_s, u"Set up an AI service or a local program with AI Settings first."_s);
        return;
    }
    if (m_request->toPlainText().trimmed().isEmpty()) {
        QMessageBox::information(this, u"Report"_s, u"Write what the report should be about."_s);
        return;
    }
    if (m_unsaved && !confirm(u"Report"_s, u"The report is not saved. Replace it?"_s))
        return;
    showResults();
    if (m_results.isEmpty())
        return;
    AiProfile &profile = m_services[m_service->currentIndex()];
    if (!attempt(this, u"Report"_s, [&] {
            m_below->setCurrentIndex(1);
            if (!agreed(profile, aiAddress(profile.service.url, {})))
                return;
            AiService service = profile.service;
            service.key = storedKey(profile.id);
            m_client->chat(service, reportInstructions(), reportRequest(m_asked, m_results));
        }) || !m_client->isRunning())
        return;
    m_model = profile.service.model;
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
                     "send fewer lines."_s.arg(m_client->tokensRead());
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
    const QString pdf = u"PDF (*.pdf)"_s, word = u"Document for Word or LibreOffice (*.odt)"_s, markdown = u"Markdown (*.md)"_s;
    QString name = m_trials->trials().size() == 1 ? m_trials->firstName() + u" report"_s : u"Report"_s;
    QString chosen = pdf;
    QString path = QFileDialog::getSaveFileName(this, u"Save Report"_s, name.replace(u'/', u'_') + u".pdf"_s,
                                                QStringList{pdf, word, markdown}.join(u";;"_s), &chosen);
    if (path.isEmpty())
        return;
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (!attempt(this, u"Save Error"_s, [&] {
            if (suffix == "pdf"_L1) {
                const std::unique_ptr<QTextDocument> copy(m_report->document()->clone());
                QFont font = copy->defaultFont();
                font.setPointSizeF(8); // the tables are wide
                copy->setDefaultFont(font);
                writePdf(*copy, path, name);
                return;
            }
            if (suffix != "odt"_L1 && suffix != "md"_L1)
                throw Error(u"Use a name that ends with .pdf, .odt or .md."_s);
            QTextDocumentWriter writer(path, suffix == "odt"_L1 ? "ODF" : "markdown");
            if (!writer.write(m_report->document()))
                throw Error(u"The file could not be written:\n"_s + path);
        }))
        return;
    m_unsaved = false;
    m_message->setText(u"Saved in "_s + path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}
