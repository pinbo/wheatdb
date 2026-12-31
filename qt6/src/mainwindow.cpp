#include "mainwindow.h"

#include "assistantpage.h"
#include "chartspage.h"
#include "dataanalysis.h"
#include "datacharts.h"
#include "comparepage.h"
#include "datacheckpage.h"
#include "lineprofile.h"
#include "pedigreepage.h"
#include "picturedialogs.h"
#include "rpage.h"
#include "searchpage.h"
#include "settings.h"
#include "sqlpage.h"
#include "tabledialogs.h"
#include "tablesearchpage.h"
#include "tablespage.h"
#include "trialpages.h"
#include "widgets.h"

#include <QMessageBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

const QString fileFilter = u"WheatDB Database (*.sqlite *.db);;All Files (*)"_s;

QString withSuffix(const QString &path)
{
    return QFileInfo(path).suffix().isEmpty() ? path + u".sqlite"_s : path;
}

} // namespace

MainWindow::MainWindow(Database &db, QWidget *parent) : QMainWindow(parent), m_db(db)
{
    resize(1320, 820);
    auto *central = new QWidget;
    setCentralWidget(central);
    auto *layout = new QVBoxLayout(central);
    auto *top = new QHBoxLayout;
    m_path = new QLabel;
    m_path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *databaseButton = new QPushButton(u"Database"_s);
    top->addWidget(databaseButton);
    top->addWidget(m_path, 1);
    layout->addLayout(top);
    m_tabs = new QTabWidget;
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setMovable(true);
    connect(m_tabs->tabBar(), &QTabBar::tabMoved, this, &MainWindow::saveTabOrder);
    m_tabs->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tabs->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint &position) {
        QMenu menu;
        menu.addAction(u"Arrange Tabs..."_s, this, &MainWindow::arrangeTabs);
        menu.exec(m_tabs->tabBar()->mapToGlobal(position));
    });
    layout->addWidget(m_tabs);
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::refreshCurrent);

    createMenus();
    databaseButton->setMenu(menuBar()->actions().constFirst()->menu());
    buildPages();
    acceptFiles(this, u"Drop a WheatDB database here to open it"_s, {{u"sqlite"_s, u"db"_s}}, [this](const QStringList &files) {
        if (QFileInfo(files.constFirst()) != QFileInfo(m_db.path()))
            switchDatabase([&] { m_db.openExisting(files.constFirst()); });
    });
}

void MainWindow::createMenus()
{
    QMenu *file = menuBar()->addMenu(u"File"_s);
    file->addAction(u"New Database..."_s, QKeySequence::New, this, &MainWindow::newDatabase);
    file->addAction(u"Open Database..."_s, QKeySequence::Open, this, &MainWindow::openDatabase);
    m_recent = file->addMenu(u"Open Recent"_s);
    connect(m_recent, &QMenu::aboutToShow, this, [this] {
        m_recent->clear();
        for (const QString &path : recentDatabases()) {
            QAction *action = m_recent->addAction(path, this, [this, path] {
                switchDatabase([&] { m_db.openExisting(path); });
            });
            action->setEnabled(path != m_db.path() && QFileInfo::exists(path));
        }
    });
    file->addSeparator();
    QMenu *import = file->addMenu(u"Import"_s);
    import->addAction(u"1. Trials..."_s, this, [this] {
        m_tabs->setCurrentWidget(m_trials);
        m_trials->importTrial(false);
    });
    import->addAction(u"2. Accessions..."_s, this, [this] {
        m_tabs->setCurrentWidget(m_germplasm);
        m_germplasm->importAccessions();
    });
    import->addAction(u"3. Phenotypes..."_s, this, [this] {
        m_tabs->setCurrentWidget(m_trials);
        m_trials->importPhenotypes();
    });
    import->addSeparator();
    import->addAction(u"Results of the Field Book App..."_s, this, [this] {
        m_tabs->setCurrentWidget(m_trials);
        m_trials->importFieldBookApp();
    });
    import->addAction(u"Traits from Kept Columns..."_s, this, [this] {
        m_tabs->setCurrentWidget(m_trials);
        m_trials->makeKeptTraits();
    });
    import->addAction(u"Pictures of Plots..."_s, this, [this] {
        m_tabs->setCurrentWidget(m_trials);
        m_trials->importPictures();
    });
    m_breedingActions = import->actions();
    m_importFile = import->addAction(u"File into a Table..."_s, this, [this] {
        m_tabs->setCurrentWidget(m_tables);
        m_tables->importFile();
    });
    file->addAction(u"Undo Last Import..."_s, this, &MainWindow::undoImport);
    file->addSeparator();
    file->addAction(u"Save As..."_s, QKeySequence::SaveAs, this, &MainWindow::saveAs);
    file->addAction(u"Back Up Now"_s, this, &MainWindow::backup);

    QMenu *view = menuBar()->addMenu(u"View"_s);
    m_breedingActions << view->addAction(u"Line Profile..."_s, QKeySequence(Qt::CTRL | Qt::Key_L), this,
                                         [this] { askForLineProfile(m_db, this); });
    view->addSeparator();
    view->addAction(u"Color All Number Columns"_s, this, [this] {
        for (DataTable *table : currentTables())
            table->colorAllNumbers(true);
    });
    view->addAction(u"Remove Color Scales"_s, this, [this] {
        for (DataTable *table : currentTables())
            table->colorAllNumbers(false);
    });
    view->addAction(u"Clear Column Filters"_s, this, [this] {
        for (DataTable *table : currentTables())
            table->clearFilters();
    });
    view->addSeparator();
    view->addAction(u"Arrange Tabs..."_s, this, &MainWindow::arrangeTabs);
}

QList<DataTable *> MainWindow::currentTables() const
{
    return m_tabs->currentWidget()->findChildren<DataTable *>();
}

QStringList MainWindow::tabNames() const
{
    QStringList names;
    for (int i = 0; i < m_tabs->count(); ++i)
        names << m_tabs->tabText(i).replace("&&"_L1, "&"_L1);
    return names;
}

void MainWindow::orderTabs(const QStringList &names)
{
    for (int i = 0; i < names.size(); ++i) {
        if (const int from = int(tabNames().indexOf(names[i])); from >= 0 && from != i)
            m_tabs->tabBar()->moveTab(from, i);
    }
}

QString MainWindow::tabOrderKey() const
{
    return m_db.kind() == Database::Kind::Generic ? u"tabOrderGeneric"_s : u"tabOrder"_s;
}

void MainWindow::saveTabOrder()
{
    if (tabNames() == m_standardOrder)
        appSettings().remove(tabOrderKey());
    else
        appSettings().setValue(tabOrderKey(), tabNames());
}

void MainWindow::arrangeTabs()
{
    QDialog dialog(this);
    dialog.setWindowTitle(u"Arrange Tabs"_s);
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(u"Drag the names, or use the buttons:"_s));
    auto *list = new QListWidget;
    list->addItems(tabNames());
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setCurrentRow(m_tabs->currentIndex());
    list->setMinimumSize(300, list->sizeHintForRow(0) * (list->count() + 1));
    const auto move = [list](int step) {
        const int row = list->currentRow(), to = row + step;
        if (row < 0 || to < 0 || to >= list->count())
            return;
        list->insertItem(to, list->takeItem(row));
        list->setCurrentRow(to);
    };
    auto *middle = new QHBoxLayout;
    middle->addWidget(list, 1);
    auto *side = new QVBoxLayout;
    const auto button = [&](const QString &text, const std::function<void()> &action) {
        auto *b = new QPushButton(text);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, &dialog, action);
        side->addWidget(b);
    };
    button(u"Move Up"_s, [&] { move(-1); });
    button(u"Move Down"_s, [&] { move(1); });
    button(u"Standard Order"_s, [&] {
        list->clear();
        list->addItems(m_standardOrder);
    });
    side->addStretch();
    middle->addLayout(side);
    layout->addLayout(middle);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QStringList names;
    for (int i = 0; i < list->count(); ++i)
        names << list->item(i)->text();
    orderTabs(names);
}

void MainWindow::addPages(const QList<std::pair<Page *, QString>> &pages, Page *updatesItself)
{
    for (const auto &[page, title] : pages) {
        m_tabs->addTab(page, title);
        m_stale.insert(page);
        connect(page, &Page::changed, this, [this, page, updatesItself] {
            for (int i = 0; i < m_tabs->count(); ++i)
                m_stale.insert(static_cast<Page *>(m_tabs->widget(i)));
            // The trials page updates itself, so that a cell being edited is not replaced.
            if (page == updatesItself)
                m_stale.remove(page);
            refreshCurrent();
        });
    }
    m_standardOrder = tabNames();
    orderTabs(inSavedOrder(m_standardOrder, appSettings().value(tabOrderKey()).toStringList()));
    m_tabs->setCurrentIndex(0);
}

void MainWindow::buildPages()
{
    {
        const QSignalBlocker blocker(m_tabs);
        m_stale.clear();
        while (m_tabs->count() > 0) {
            QWidget *page = m_tabs->widget(0);
            m_tabs->removeTab(0);
            page->deleteLater();
        }
        const bool generic = m_db.kind() == Database::Kind::Generic;
        for (QAction *action : std::as_const(m_breedingActions))
            action->setVisible(!generic);
        m_importFile->setVisible(generic);
        m_germplasm = nullptr;
        m_trials = nullptr;
        m_tables = nullptr;
        if (generic) {
            m_tables = new TablesPage(m_db);
            auto *search = new TableSearchPage(m_db);
            auto *charts = new DataChartsPage(m_db);
            auto *analysis = new DataAnalysisPage(m_db);
            auto *r = new RPage(m_db);
            auto *assistant = new AssistantPage(m_db);
            addPages({{m_tables, u"Tables"_s}, {search, u"Search"_s}, {charts, u"Charts"_s}, {analysis, u"Analysis"_s}, {r, u"R"_s}, {assistant, u"Assistant"_s},
                      {new HistoryPage(m_db), u"History"_s}, {new SqlPage(m_db), u"SQL"_s}});
            const QList<std::pair<QString, Page *>> work{{u"Charts"_s, charts}, {u"Analysis"_s, analysis}, {u"R"_s, r}, {u"Assistant"_s, assistant}};
            for (const auto &[name, page] : work) {
                connect(page, &Page::dataChosen, this, [this, work, page = page] {
                    for (const auto &[other, stale] : work) {
                        if (stale != page)
                            m_stale.insert(stale);
                    }
                });
            }
            const auto open = [this, work](const QString &tab) {
                for (const auto &[name, page] : work)
                    m_stale.insert(page);
                for (const auto &[name, page] : work) {
                    if (name == tab)
                        m_tabs->setCurrentWidget(page);
                }
            };
            connect(m_tables, &TablesPage::workRequested, this, open);
            connect(search, &TableSearchPage::workRequested, this, open);
        } else {
            auto *germplasm = new GermplasmPage(m_db);
            auto *pedigree = new PedigreePage(m_db);
            auto *trials = new TrialsPage(m_db);
            auto *analysis = new AnalysisPage(m_db);
            auto *search = new SearchPage(m_db);
            auto *charts = new ChartsPage(m_db);
            auto *r = new RPage(m_db);
            auto *compare = new ComparePage(m_db);
            auto *assistant = new AssistantPage(m_db);
            auto *checks = new DataCheckPage(m_db);
            m_germplasm = germplasm;
            m_trials = trials;
            addPages({
                {search, u"Search"_s}, {trials, u"Trials && Plots"_s}, {checks, u"Data Checks"_s},
                {analysis, u"Analysis && Selection"_s}, {compare, u"Compare Lines"_s},
                {charts, u"Charts"_s}, {r, u"R"_s}, {assistant, u"Assistant"_s}, {germplasm, u"Germplasm"_s}, {pedigree, u"Pedigree"_s},
                {new CrossesPage(m_db), u"Crosses"_s}, {new ListPage(m_db, ListPage::Traits), u"Traits"_s},
                {new ListPage(m_db, ListPage::Locations), u"Locations"_s}, {new SeedPage(m_db), u"Seed Inventory"_s},
                {new MarkersPage(m_db), u"Marker Data"_s}, {new ListPage(m_db, ListPage::Markers), u"Marker List"_s},
                {new HistoryPage(m_db), u"History"_s}, {new SqlPage(m_db), u"SQL"_s}}, trials);
            const auto newTrial = [this, trials](const QList<qint64> &ids) {
                m_tabs->setCurrentWidget(trials);
                trials->newTrial(ids);
            };
            connect(checks, &DataCheckPage::plotRequested, this, [this, trials](qint64 trial, qint64 plot) {
                m_tabs->setCurrentWidget(trials);
                trials->showPlot(trial, plot);
            });
            connect(germplasm, &GermplasmPage::newTrialRequested, this, newTrial);
            connect(analysis, &AnalysisPage::newTrialRequested, this, newTrial);
            const auto showPedigrees = [this, pedigree](const QList<qint64> &ids) {
                m_tabs->setCurrentWidget(pedigree);
                pedigree->showLines(ids);
            };
            connect(germplasm, &GermplasmPage::pedigreeRequested, this, showPedigrees);
            connect(search, &SearchPage::newTrialRequested, this, newTrial);
            connect(search, &SearchPage::pedigreeRequested, this, showPedigrees);
            connect(search, &SearchPage::analysisRequested, this, [this, analysis] {
                m_tabs->setCurrentWidget(analysis);
                analysis->useSubset();
            });
            connect(search, &SearchPage::chartsRequested, this, [this, charts] {
                m_tabs->setCurrentWidget(charts);
                charts->useSubset();
            });
            connect(assistant, &AssistantPage::searchRequested, this, [this, search](const Search &conditions) {
                m_tabs->setCurrentWidget(search);
                search->open(conditions);
            });
            // The other tab with a list of trials shows the new subset, too.
            connect(search, &SearchPage::analysisRequested, this, [=, this] { m_stale += {charts, r, assistant, compare, checks}; });
            connect(search, &SearchPage::chartsRequested, this, [=, this] { m_stale += {analysis, r, assistant, compare, checks}; });
        }
    }
    const QString path = m_db.path();
    m_path->setText(path.toHtmlEscaped());
    setWindowTitle(u"%1 — WheatDB"_s.arg(QFileInfo(path).completeBaseName()));
    rememberDatabase(path, m_db.kind() == Database::Kind::Generic);
    refreshCurrent();
}

void MainWindow::refreshCurrent()
{
    auto *page = static_cast<Page *>(m_tabs->currentWidget());
    if (m_stale.remove(page))
        page->refresh();
}

bool MainWindow::switchDatabase(const std::function<void()> &action)
{
    if (!attempt(this, u"Database Error"_s, action))
        return false;
    buildPages();
    return true;
}

void MainWindow::newDatabase()
{
    NewDatabaseDialog type(this);
    if (type.exec() != QDialog::Accepted)
        return;
    const bool generic = type.kind() == Database::Kind::Generic;
    const QString path = QFileDialog::getSaveFileName(
        this, u"New Database"_s,
        QFileInfo(m_db.path()).absolutePath() + (generic ? u"/new_database.sqlite"_s : u"/new_program.sqlite"_s), fileFilter,
        nullptr, QFileDialog::DontConfirmOverwrite); // existing files are always refused
    if (path.isEmpty() || !switchDatabase([&] { m_db.createNew(withSuffix(path), type.kind()); }))
        return;
    if (type.start() == NewDatabaseDialog::ImportFile)
        m_tables->importFile({}, true);
    else if (type.start() == NewDatabaseDialog::DefineTable)
        m_tables->newTable();
    else
        showResult(this, u"New Database"_s, u"Created with the standard traits and markers:\n"_s + m_db.path());
}

void MainWindow::openDatabase()
{
    const QString path = QFileDialog::getOpenFileName(this, u"Open Database"_s,
                                                      QFileInfo(m_db.path()).absolutePath(), fileFilter);
    if (!path.isEmpty())
        switchDatabase([&] { m_db.openExisting(path); });
}

void MainWindow::saveAs()
{
    const QFileInfo current(m_db.path());
    const QString old = m_db.path();
    const QString path = QFileDialog::getSaveFileName(
        this, u"Save Database As"_s, current.absolutePath() + u'/' + current.completeBaseName() + u"_copy.sqlite"_s,
        fileFilter, nullptr, QFileDialog::DontConfirmOverwrite);
    int missing = 0;
    if (!path.isEmpty() && switchDatabase([&] {
            withProgress(this, u"Copying pictures..."_s, [&](const Database::Progress &progress) {
                missing = m_db.saveAs(withSuffix(path), progress);
            });
        })) {
        showResult(this, u"Database Saved"_s,
                   u"You are now working in:\n%1\n\nThe earlier file stays as it was:\n%2"_s.arg(m_db.path(), old)
                       + (missing ? u"\n\n%1 pictures could not be copied, because their files are missing."_s.arg(missing) : QString()));
    }
}

void MainWindow::undoImport()
{
    Database::LastImport last;
    if (!attempt(this, u"Undo Last Import"_s, [&] { last = m_db.lastImport(); }))
        return;
    if (last.what.isEmpty()) {
        QString text = u"There is no import to undo. Only the last import can be undone, and only if it was made with version 0.2.2 or later."_s;
        if (m_db.kind() == Database::Kind::Generic)
            text += u" It cannot be undone any more after its table was edited or deleted."_s;
        showResult(this, u"Undo Last Import"_s, text);
        return;
    }
    QMessageBox box(QMessageBox::Question, u"Undo Last Import"_s,
                    u"Undo this import?\n\n%1\n%2"_s.arg(last.when, last.what), QMessageBox::Cancel, this);
    QString text = u"Everything it added is removed, and values it replaced come back. A backup is made first."_s;
    if (!last.later.isEmpty()) {
        text += u"\n\nThe database was changed %1 times after this import (see Show Details). These changes stay, except where they "
                u"concern values that the import added or replaced."_s.arg(last.later.size());
        box.setDetailedText(last.later.join(u'\n'));
    }
    box.setInformativeText(text);
    QPushButton *undo = box.addButton(u"Undo Import"_s, QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != undo)
        return;
    QString copy;
    if (!attempt(this, u"Undo Last Import"_s, [&] {
            copy = m_db.backup();
            m_db.undoLastImport();
        }))
        return;
    for (int i = 0; i < m_tabs->count(); ++i)
        m_stale.insert(static_cast<Page *>(m_tabs->widget(i)));
    refreshCurrent();
    showResult(this, u"Import Undone"_s, u"The database is as it was before the import.%1\n\nThe backup with the import is %2 in the folder Backups."_s
                                             .arg(last.later.isEmpty() ? QString() : u" Later changes were kept."_s, QFileInfo(copy).fileName()));
}

void MainWindow::backup()
{
    QString file;
    if (attempt(this, u"Backup Error"_s, [&] { file = m_db.backup(); }))
        showResult(this, u"Backup Saved"_s, u"Backup saved to:\n"_s + file);
}
