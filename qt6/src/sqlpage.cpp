#include "sqlpage.h"

#include "settings.h"
#include "widgets.h"

#include <QElapsedTimer>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QTabWidget>
#include <QTextDocumentFragment>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace Qt::StringLiterals;

namespace {

// Shows a Stop button when a command takes longer than a second.
Database::KeepGoing stoppable(QWidget *parent)
{
    struct State {
        QElapsedTimer total, last;
        std::unique_ptr<QProgressDialog> dialog;
    };
    auto state = std::make_shared<State>();
    state->total.start();
    state->last.start();
    return [state, parent] {
        if (state->total.elapsed() < 1000 || state->last.elapsed() < 100)
            return true;
        if (!state->dialog) {
            state->dialog = std::make_unique<QProgressDialog>(u"Running the SQL command..."_s, u"Stop"_s, 0, 0, parent);
            state->dialog->setWindowTitle(u"SQL"_s);
            state->dialog->setWindowModality(Qt::ApplicationModal);
            state->dialog->setMinimumDuration(0);
            state->dialog->show();
        }
        QCoreApplication::processEvents();
        state->last.restart();
        return !state->dialog->wasCanceled();
    };
}

QString count(qint64 n, const QString &what)
{
    return QLocale(QLocale::English).toString(n) + u' ' + what + (n == 1 ? QString() : u"s"_s);
}

QString duration(double ms)
{
    return ms < 1000 ? QString::number(ms, 'f', ms < 10 ? 1 : 0) + u" ms"_s : QString::number(ms / 1000, 'f', 1) + u" s"_s;
}

} // namespace

SqlPage::SqlPage(Database &db) : Page(db)
{
    m_editor = new QPlainTextEdit;
    m_editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_editor->setPlaceholderText(u"Type SQL here, for example:\n\n"_s
        + (db.kind() == Database::Kind::Generic ? u"SELECT * FROM \"My table\" WHERE \"My column\" > 10;"_s
                                                : u"SELECT designation, stage FROM germplasm WHERE stage = 'Variety';"_s) + u"\n\n"
                                 u"Separate several commands with semicolons. Select a part to run only that."_s);
    m_editor->setPlainText(appSettings().value(u"sql/editor"_s).toString());
    m_tables = new QTreeWidget;
    m_tables->setHeaderHidden(true);
    m_tables->setToolTip(u"Double-click a name to insert it"_s);
    connect(m_tables, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
        m_editor->insertPlainText(item->data(0, Qt::UserRole).toString());
        m_editor->setFocus();
    });
    m_tables->setExpandsOnDoubleClick(false);
    auto *above = new QSplitter;
    above->addWidget(m_tables);
    above->addWidget(m_editor);
    above->setStretchFactor(1, 1);
    above->setSizes({260, 1000});

    auto *actions = new QHBoxLayout;
    QPushButton *run = addButton(actions, u"Run"_s, [this] { runCommands(); });
    const QKeySequence keys(Qt::CTRL | Qt::Key_Return);
    run->setToolTip(u"Runs all commands, or only the selected text (%1)"_s.arg(keys.toString(QKeySequence::NativeText)));
    connect(new QShortcut(keys, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated, this,
            &SqlPage::runCommands);
    m_message = new QLabel(u"Reading is always safe. Before changes are saved, you can check and undo them."_s);
    m_message->setWordWrap(true);
    m_message->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_message->setTextFormat(Qt::PlainText);
    actions->addWidget(m_message, 1);

    m_result = new DataTable;
    auto *result = new QWidget;
    auto *resultLayout = new QVBoxLayout(result);
    resultLayout->addWidget(m_result);
    auto *resultActions = new QHBoxLayout;
    resultActions->addWidget(countLabel(m_result));
    resultActions->addStretch();
    addButton(resultActions, u"Export CSV..."_s, [this] { m_result->exportCsv(u"query.csv"_s); });
    resultLayout->addLayout(resultActions);

    m_log = new DataTable(u"sql_log"_s);
    connect(m_log, &QTableWidget::cellDoubleClicked, this, &SqlPage::copyToEditor);
    auto *log = new QWidget;
    auto *logLayout = new QVBoxLayout(log);
    logLayout->addWidget(m_log);
    auto *logActions = new QHBoxLayout;
    addButton(logActions, u"Copy to Editor"_s, [this] { copyToEditor(); });
    addButton(logActions, u"Clear"_s, [this] {
        m_db.sqlLog().clear();
        showLog();
    });
    logActions->addWidget(countLabel(m_log));
    logActions->addWidget(new QLabel(u"Newest first, since the app was started (the last %1)."_s.arg(SqlLog::limit)));
    logActions->addStretch();
    addButton(logActions, u"Export CSV..."_s, [this] { m_log->exportCsv(u"sql_commands.csv"_s); });
    logLayout->addLayout(logActions);

    m_below = new QTabWidget;
    m_below->addTab(log, u"Commands Run"_s);
    m_below->addTab(result, u"Result"_s);

    auto *top = new QWidget;
    auto *topLayout = new QVBoxLayout(top);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->addWidget(above, 1);
    topLayout->addLayout(actions);
    auto *splitter = new QSplitter(Qt::Vertical);
    splitter->addWidget(top);
    splitter->addWidget(m_below);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({260, 480});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);
}

void SqlPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        QSet<QString> open;
        for (int i = 0; i < m_tables->topLevelItemCount(); ++i) {
            if (m_tables->topLevelItem(i)->isExpanded())
                open << m_tables->topLevelItem(i)->text(0);
        }
        m_tables->clear();
        QTreeWidgetItem *table = nullptr;
        for (const QVariantList &row : m_db.tableColumns()) {
            const QString name = row[0].toString();
            if (!table || table->text(0) != name) {
                table = new QTreeWidgetItem(m_tables, {name});
                table->setData(0, Qt::UserRole, name);
                table->setExpanded(open.contains(name));
            }
            auto *column = new QTreeWidgetItem(table, {u"%1  %2"_s.arg(row[1].toString(), row[2].toString().toLower())});
            column->setData(0, Qt::UserRole, row[1]);
        }
    });
}

void SqlPage::showEvent(QShowEvent *event)
{
    Page::showEvent(event);
    showLog(); // it grows with everything done in the other tabs
}

void SqlPage::showLog()
{
    Rows rows;
    const std::deque<SqlRecord> &records = m_db.sqlLog().records();
    for (size_t i = records.size(); i-- > 0;) {
        const SqlRecord &r = records[i];
        rows << QVariantList{qint64(i + 1), r.when.toString(u"yyyy-MM-dd HH:mm:ss"_s), r.byUser ? u"You"_s : u"Program"_s,
                             isReadingSql(r.sql) ? u"Read"_s : u"Change"_s, r.times,
                             r.rows < 0 ? QVariant() : QVariant(r.rows), std::round(r.ms * 100) / 100, r.error,
                             sqlWithValues(r.sql, r.values).simplified()};
    }
    m_log->setRows({u"When"_s, u"By"_s, u"Kind"_s, u"Times"_s, u"Rows"_s, u"Time (ms)"_s, u"Error"_s, u"Command"_s}, rows);
}

void SqlPage::copyToEditor()
{
    const std::deque<SqlRecord> &records = m_db.sqlLog().records();
    QString text;
    QList<qint64> ids = m_log->selectedIds();
    std::sort(ids.begin(), ids.end()); // in the order they were run
    for (qint64 id : std::as_const(ids)) {
        if (id >= 1 && size_t(id) <= records.size())
            text += sqlWithValues(tidySql(records[size_t(id - 1)].sql), records[size_t(id - 1)].values) + u";\n"_s;
    }
    if (text.isEmpty()) {
        QMessageBox::information(this, u"Copy to Editor"_s, u"Select one or more commands first."_s);
        return;
    }
    // Added at the end and selected, so that Run takes just these.
    QTextCursor cursor(m_editor->document());
    cursor.movePosition(QTextCursor::End);
    if (!m_editor->toPlainText().trimmed().isEmpty())
        cursor.insertText(u"\n\n"_s);
    const int start = cursor.position();
    cursor.insertText(text);
    cursor.setPosition(start, QTextCursor::KeepAnchor);
    m_editor->setTextCursor(cursor);
    m_editor->setFocus();
}

bool SqlPage::keepChanges(const Database::ManualRun &run)
{
    QMessageBox box(QMessageBox::Question, u"Keep the Changes?"_s, {}, QMessageBox::NoButton, this);
    box.setText(u"%1 changed. Keep the changes?"_s.arg(count(run.changedRows, u"row"_s)));
    QString info;
    if (!run.structure.isEmpty()) {
        box.setIcon(QMessageBox::Warning);
        info = u"These parts of the database were removed or changed. WheatDB may no longer work with this file:\n%1\n\n"_s
                   .arg(run.structure.join(u'\n'));
    }
    info += u"The number includes rows changed through links between tables. Values are not checked as they are in the "
            u"other tabs."_s;
    if (!run.backup.isEmpty())
        info += u"\n\nA backup from before was saved to:\n"_s + run.backup;
    box.setInformativeText(info);
    QPushButton *keep = box.addButton(u"Keep Changes"_s, QMessageBox::AcceptRole);
    QPushButton *undo = box.addButton(u"Undo"_s, QMessageBox::RejectRole);
    box.setDefaultButton(undo);
    box.setEscapeButton(undo);
    box.exec();
    return box.clickedButton() == keep;
}

void SqlPage::runCommands()
{
    const QTextCursor cursor = m_editor->textCursor();
    const QString script = cursor.hasSelection() ? cursor.selection().toPlainText() : m_editor->toPlainText();
    appSettings().setValue(u"sql/editor"_s, m_editor->toPlainText());
    m_message->setText(u"Running..."_s);
    Database::ManualRun run;
    try {
        run = m_db.runManually(script, stoppable(this), [this](const Database::ManualRun &r) { return keepChanges(r); });
    } catch (const Error &e) {
        m_message->setText(e.message() == "Stopped."_L1 ? u"Stopped. Nothing was changed."_s
                                                         : u"Error: %1. Nothing was changed."_s.arg(e.message()));
        showLog();
        return;
    }
    showResult(run);
    showLog();
    if (run.kept)
        emit changed();
}

void SqlPage::showResult(const Database::ManualRun &run)
{
    QStringList parts{count(run.commands, u"command"_s) + u" run in "_s + duration(run.ms)};
    if (run.changes)
        parts << count(run.changedRows, u"row"_s) + (run.kept ? u" changed and kept"_s : u" changed, and undone"_s);

    if (!run.columns.isEmpty()) {
        QStringList headers; // filters and color scales need different names
        for (const QString &column : run.columns) {
            QString name = column;
            for (int i = 2; headers.contains(name); ++i)
                name = u"%1 (%2)"_s.arg(column).arg(i);
            headers << name;
        }
        const auto numbered = [](const RowSink &sink) {
            return [sink, n = qint64(0)](const QVariantList &row) mutable { sink(QVariantList{++n} + row); };
        };
        Rows rows;
        const auto add = numbered([&rows](const QVariantList &row) { rows << row; });
        std::for_each(run.rows.cbegin(), run.rows.cend(), add);
        m_result->clearFilters();
        if (run.moreRows && run.canReadAgain) {
            try {
                m_result->setSource(headers, [this, sql = run.lastQuery, numbered](const RowSink &sink) {
                    m_db.readManually(sql, stoppable(this), numbered(sink));
                }, Database::rowLimit);
            } catch (const Error &) { // stopped while counting the rows
                m_result->setRows(headers, rows);
                parts << u"stopped, so only the first %1 rows are shown and exported"_s.arg(rows.size());
            }
        } else {
            m_result->setRows(headers, rows);
            if (run.moreRows)
                parts << u"only the first %1 rows are shown and exported"_s.arg(rows.size());
        }
        if (run.commands > 1)
            parts << u"showing the last result"_s;
        m_below->setCurrentIndex(1);
    }
    m_message->setText(parts.join(u"; "_s) + u'.');
}
