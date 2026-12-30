#include "rpage.h"

#include "datachooser.h"
#include "rrunner.h"
#include "settings.h"
#include "trialchooser.h"
#include "widgets.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

RPage::RPage(Database &db) : Page(db)
{
    m_runner = new RRunner(this);
    const bool generic = db.kind() == Database::Kind::Generic;
    m_savedGroup = generic ? u"rTableScripts"_s : u"rScripts"_s; // they work with other data
    if (generic) {
        m_data = new DataChooser(db, DataChooser::Values | DataChooser::Groups);
        for (const auto signal : {&DataChooser::dataChanged, &DataChooser::rolesChanged}) {
            connect(m_data, signal, this, [this] {
                listTraits();
                emit dataChosen();
            });
        }
    } else {
        m_trials = new TrialChooser(db, u"Trials to send to R (Cmd/Ctrl-click for several):"_s);
        connect(m_trials, &TrialChooser::changed, this, &RPage::listTraits);
    }

    m_trait = new QComboBox;
    m_trait->setMinimumWidth(170);
    m_scripts = new QComboBox;
    m_scripts->setMaxVisibleItems(30);
    connect(m_scripts, &QComboBox::activated, this, &RPage::loadScript);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(u"Script:"_s));
    top->addWidget(m_scripts, 1);
    addButton(top, u"Save As..."_s, [this] { saveScript(); });
    m_delete = addButton(top, u"Delete"_s, [this] { deleteScript(); });
    top->addWidget(new QLabel(generic ? u"Column:"_s : u"Trait:"_s));
    top->addWidget(m_trait);

    m_editor = new QPlainTextEdit;
    m_editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    auto *actions = new QHBoxLayout;
    m_run = addButton(actions, u"Run in R"_s, [this] { run(); });
    const QKeySequence keys(Qt::CTRL | Qt::Key_Return);
    m_run->setToolTip((generic ? u"Runs the script on the chosen rows (%1)"_s : u"Runs the script on the selected trials (%1)"_s).arg(keys.toString(QKeySequence::NativeText)));
    connect(new QShortcut(keys, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated, this, &RPage::run);
    m_stop = addButton(actions, u"Stop"_s, [this] { m_runner->stop(); });
    m_stop->setEnabled(false);
    m_message = new QLabel;
    m_message->setWordWrap(true);
    actions->addWidget(m_message, 1);
    addButton(actions, u"Open in RStudio..."_s, [this] { openInRStudio(); })
        ->setToolTip(u"Saves the script and the data in a folder, to go on in RStudio"_s);
    addButton(actions, u"Find R..."_s, [this] { findR(); });

    m_output = new QPlainTextEdit;
    m_output->setReadOnly(true);
    m_output->setFont(m_editor->font());
    m_output->setLineWrapMode(QPlainTextEdit::NoWrap);

    m_picture = new QLabel;
    m_picture->setAlignment(Qt::AlignCenter);
    m_picture->setMinimumSize(100, 80);
    m_picture->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_picture->installEventFilter(this);
    m_pictureNumber = new QLabel;
    auto *pictures = new QWidget;
    auto *picturesLayout = new QVBoxLayout(pictures);
    picturesLayout->addWidget(m_picture, 1);
    auto *pictureActions = new QHBoxLayout;
    addButton(pictureActions, u"Previous"_s, [this] { showPlot(m_plot - 1); });
    addButton(pictureActions, u"Next"_s, [this] { showPlot(m_plot + 1); });
    pictureActions->addWidget(m_pictureNumber);
    pictureActions->addStretch();
    addButton(pictureActions, u"Save Picture..."_s, [this] {
        if (m_pixmap.isNull())
            return;
        const QString path = QFileDialog::getSaveFileName(this, u"Save Picture"_s, u"plot.png"_s, u"Pictures (*.png)"_s);
        if (!path.isEmpty() && !m_pixmap.save(path))
            QMessageBox::warning(this, u"Save Picture"_s, u"The picture could not be saved to:\n"_s + path);
    });
    picturesLayout->addLayout(pictureActions);

    m_result = new DataTable;
    auto *table = new QWidget;
    auto *tableLayout = new QVBoxLayout(table);
    tableLayout->addWidget(m_result, 1);
    auto *tableActions = new QHBoxLayout;
    tableActions->addWidget(countLabel(m_result));
    tableActions->addStretch();
    addButton(tableActions, u"Export CSV..."_s, [this] { m_result->exportCsv(u"r_result.csv"_s); });
    tableLayout->addLayout(tableActions);

    m_below = new QTabWidget;
    m_below->addTab(m_output, u"Output"_s);
    m_below->addTab(pictures, u"Plots"_s);
    m_below->addTab(table, u"Table"_s);

    auto *editor = new QWidget;
    auto *editorLayout = new QVBoxLayout(editor);
    editorLayout->setContentsMargins(0, 0, 0, 0);
    editorLayout->addLayout(top);
    editorLayout->addWidget(m_editor, 1);
    editorLayout->addLayout(actions);
    auto *right = new QSplitter(Qt::Vertical);
    right->addWidget(editor);
    right->addWidget(m_below);
    right->setSizes({300, 420});
    auto *splitter = new QSplitter;
    splitter->addWidget(generic ? static_cast<QWidget *>(m_data) : m_trials);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({generic ? 300 : 240, 1000});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);

    connect(m_runner, &RRunner::output, this, [this](const QString &text) {
        m_output->moveCursor(QTextCursor::End);
        m_output->insertPlainText(text);
        m_output->moveCursor(QTextCursor::End);
    });
    connect(m_runner, &RRunner::finished, this, &RPage::finished);
    listScripts({});
    loadScript();
    m_message->setText(findRscript().isEmpty() ? u"R was not found. Install it from cran.r-project.org, or use Find R."_s
                                               : u"R gets a copy of the data. A script cannot change the database."_s);
}

void RPage::refresh()
{
    if (m_data)
        m_data->refresh();
    else
        m_trials->refresh();
    listTraits();
}

void RPage::listTraits()
{
    attempt(this, u"Database Error"_s, [this] {
        const QVariant before = m_trait->currentData();
        m_trait->clear();
        if (m_data) {
            const QStringList checked = m_data->choice().values;
            for (const QString &name : checked.isEmpty() ? m_data->numberColumns() : checked)
                m_trait->addItem(name, name);
            m_trait->setCurrentIndex(std::max(0, m_trait->findData(before)));
            return;
        }
        for (const Trait &t : m_db.measuredTraits(m_trials->trials(), m_trials->subsetOnly()))
            m_trait->addItem(t.name, t.code);
        m_trait->setCurrentIndex(std::max(0, m_trait->findData(before)));
    });
}

void RPage::listScripts(const QString &current)
{
    m_scripts->clear();
    for (const RTemplate &t : rTemplates(m_db.kind()))
        m_scripts->addItem(t.name);
    const QStringList saved = savedChoices(m_savedGroup).keys();
    if (!saved.isEmpty()) {
        m_scripts->insertSeparator(m_scripts->count());
        for (const QString &name : saved)
            m_scripts->addItem(name, name); // with data: one of the user
    }
    m_scripts->setCurrentIndex(std::max(0, m_scripts->findData(current)));
}

void RPage::loadScript()
{
    const int index = m_scripts->currentIndex();
    if (m_scriptIndex >= 0 && m_editor->toPlainText() != m_loaded
        && !confirm(u"Open Script"_s, u"Your changes to the script are not saved. Open the other script and lose them?"_s)) {
        m_scripts->setCurrentIndex(m_scriptIndex);
        return;
    }
    attempt(this, u"Script Error"_s, [&] {
        const QString name = m_scripts->currentData().toString();
        m_editor->setPlainText(name.isEmpty() ? rTemplateText(rTemplates(m_db.kind())[index]) : savedChoices(m_savedGroup)[name].toString());
    });
    m_loaded = m_editor->toPlainText();
    m_scriptIndex = index;
    m_delete->setEnabled(m_scripts->currentData().isValid());
}

void RPage::saveScript()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, u"Save Script"_s, u"Name:"_s, QLineEdit::Normal,
                                               m_scripts->currentData().toString(), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    QJsonObject saved = savedChoices(m_savedGroup);
    if (saved.contains(name) && !confirm(u"Save Script"_s, u"Replace your script \"%1\"?"_s.arg(name)))
        return;
    saved.insert(name, m_editor->toPlainText());
    saveChoices(m_savedGroup, saved);
    m_loaded = m_editor->toPlainText();
    listScripts(name);
    m_scriptIndex = m_scripts->currentIndex();
    m_delete->setEnabled(true);
}

void RPage::deleteScript()
{
    const QString name = m_scripts->currentData().toString();
    if (name.isEmpty() || !confirm(u"Delete Script"_s, u"Delete your script \"%1\"?"_s.arg(name)))
        return;
    QJsonObject saved = savedChoices(m_savedGroup);
    saved.remove(name);
    saveChoices(m_savedGroup, saved);
    m_scriptIndex = -1;
    listScripts({});
    loadScript();
}

void RPage::run()
{
    if (m_runner->isRunning())
        return;
    m_output->clear();
    m_result->setRows({}, {});
    m_plots.clear();
    showPlot(0);
    m_time.start();
    if (!attempt(this, u"R"_s, [this] {
            m_runner->start(input(), m_editor->toPlainText());
        }))
        return;
    m_run->setEnabled(false);
    m_stop->setEnabled(true);
    m_message->setText(u"R is running..."_s);
    m_below->setCurrentIndex(0);
}

void RPage::finished(bool ok, bool stopped)
{
    m_run->setEnabled(true);
    m_stop->setEnabled(false);
    m_plots = m_runner->plots();
    QStringList parts;
    attempt(this, u"R Result"_s, [&] {
        if (const QString file = m_runner->resultFile(); !file.isEmpty()) {
            const Table table = readTable(file);
            Rows rows;
            for (const QList<QVariant> &cells : table.rows) {
                QVariantList row{rows.size() + 1};
                for (const QVariant &cell : cells) { // numbers as numbers, for sorting and colors
                    bool number = false;
                    const double x = cell.toString().toDouble(&number);
                    row << (number ? QVariant(x) : cell);
                }
                rows << row;
            }
            m_result->setSource(table.columns, [rows](const RowSink &sink) {
                for (const QVariantList &row : rows)
                    sink(row);
            });
            parts << u"a table with %1 rows"_s.arg(rows.size());
        }
    });
    if (!m_plots.isEmpty())
        parts.prepend(m_plots.size() == 1 ? u"1 plot"_s : u"%1 plots"_s.arg(m_plots.size()));
    showPlot(0);
    m_below->setTabText(1, m_plots.isEmpty() ? u"Plots"_s : u"Plots (%1)"_s.arg(m_plots.size()));
    const QString time = QString::number(double(m_time.elapsed()) / 1000, 'f', 1);
    if (stopped)
        m_message->setText(u"Stopped."_s);
    else if (!ok)
        m_message->setText(u"R stopped with an error. See the end of the output."_s);
    else
        m_message->setText(u"Done in %1 s%2."_s.arg(time, parts.isEmpty() ? QString() : u", with "_s + parts.join(u" and "_s)));
}

void RPage::showPlot(int index)
{
    m_plot = std::clamp(index, 0, std::max(0, int(m_plots.size()) - 1));
    m_pixmap = m_plots.isEmpty() ? QPixmap() : QPixmap(m_plots[m_plot]);
    m_pictureNumber->setText(m_plots.isEmpty() ? QString() : u"%1 of %2"_s.arg(m_plot + 1).arg(m_plots.size()));
    scalePlot();
}

void RPage::scalePlot()
{
    if (m_pixmap.isNull()) {
        m_picture->setText(u"Plots of the script are shown here."_s);
        return;
    }
    const double ratio = m_picture->devicePixelRatioF();
    QPixmap scaled = m_pixmap.scaled(m_picture->size() * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(ratio);
    m_picture->setPixmap(scaled);
}

bool RPage::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_picture && event->type() == QEvent::Resize)
        scalePlot();
    return Page::eventFilter(object, event);
}

RInput RPage::input() const
{
    const QString chosen = m_trait->currentData().toString();
    return m_data ? tableInput(m_db, m_data->choice(), chosen) : plotInput(m_db, m_trials->trials(), m_trials->subsetOnly(), chosen);
}

void RPage::openInRStudio()
{
    if (!attempt(this, u"Open in RStudio"_s, [this] { input(); }))
        return;
    const QString parent = QFileDialog::getExistingDirectory(this, u"Folder for the R Project"_s, QDir::homePath());
    if (parent.isEmpty())
        return;
    QString folder;
    if (!attempt(this, u"R Project"_s, [&] {
            QString name = m_data ? m_data->choice().table : m_trials->trials().size() == 1 ? m_trials->firstName() : u"trials"_s;
            for (QChar &c : name) {
                if (!c.isLetterOrNumber() && c != u'-' && c != u'_')
                    c = u'_';
            }
            name += u"_R"_s;
            // Always a new folder, so that nothing is overwritten.
            QDir dir(parent);
            QString free = name;
            for (int i = 2; dir.exists(free); ++i)
                free = u"%1_%2"_s.arg(name).arg(i);
            if (!dir.mkdir(free))
                throw Error(u"Cannot make a folder in:\n"_s + parent);
            folder = dir.filePath(free);
            RRunner::write(folder, input(), m_editor->toPlainText());
            QFile project(folder + u'/' + free + u".Rproj"_s);
            if (!project.open(QIODevice::WriteOnly) || project.write("Version: 1.0\n\nEncoding: UTF-8\n") < 0)
                throw Error(project.errorString());
            project.close();
            QDesktopServices::openUrl(QUrl::fromLocalFile(project.fileName()));
        }))
        return;
    m_message->setText(u"Saved in %1. Open analysis.R there to go on."_s.arg(folder));
}

void RPage::findR()
{
    const QString old = findRscript();
    const QString path = QFileDialog::getOpenFileName(this, u"Choose the program Rscript"_s,
                                                      old.isEmpty() ? u"/usr/local/bin"_s : QFileInfo(old).absolutePath());
    if (path.isEmpty())
        return;
    if (!QFileInfo(path).fileName().startsWith("Rscript"_L1, Qt::CaseInsensitive)) {
        QMessageBox::information(this, u"Find R"_s, u"Choose the program named Rscript. It comes with R."_s);
        return;
    }
    setRscript(path);
    m_message->setText(u"Using "_s + path);
}
