#include "tablespage.h"

#include "labeldialog.h"
#include "picturedialogs.h"
#include "tabledialogs.h"
#include "widgets.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

TablesPage::TablesPage(Database &db) : Page(db)
{
    m_list = new QListWidget;
    connect(m_list, &QListWidget::currentRowChanged, this, &TablesPage::showTable);
    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addWidget(m_list, 1);
    auto *first = new QHBoxLayout, *second = new QHBoxLayout;
    addButton(first, u"New Table..."_s, [this] { newTable(); });
    addButton(first, u"Import File..."_s, [this] { importFile(); });
    m_edit = addButton(second, u"Edit Table..."_s, [this] { editTable(); });
    m_edit->setToolTip(u"Its name and columns"_s);
    m_delete = addButton(second, u"Delete Table..."_s, [this] { deleteTable(); });
    leftLayout->addLayout(first);
    leftLayout->addLayout(second);

    m_rows = new DataTable(u"user_tables"_s);
    connect(m_rows, &QTableWidget::cellDoubleClicked, this, [this](int row) { editRow(m_rows->rowId(row)); });
    auto *actions = new QHBoxLayout;
    addButton(actions, u"Add Row..."_s, [this] { editRow(0); });
    addButton(actions, u"Edit Row..."_s, [this] {
        if (const qint64 id = oneSelected(m_rows))
            editRow(id);
    });
    addButton(actions, u"Delete Rows..."_s, [this] { deleteRows(); });
    actions->addWidget(countLabel(m_rows));
    actions->addStretch();
    const auto menuButton = [&](const QString &text, const QString &tip) {
        auto *button = new QPushButton(text);
        button->setToolTip(tip);
        auto *menu = new QMenu(button);
        button->setMenu(menu);
        actions->addWidget(button);
        return std::pair(button, menu);
    };
    const auto [use, useMenu] = menuButton(u"Use These Rows"_s, u"Opens another tab with the selected or filtered rows. Charts, analyses, R and reports use them "
                                                                u"until you choose others."_s);
    connect(useMenu, &QMenu::aboutToShow, this, [this, menu = useMenu] {
        menu->clear();
        qDeleteAll(menu->findChildren<QMenu *>());
        for (const QString &tab : {u"Charts"_s, u"Analysis"_s, u"R"_s, u"Assistant"_s})
            offerRows(menu->addMenu(tab), [this, tab](const QList<qint64> &ids, bool all) { work(tab, ids, all); });
    });
    const auto [labels, labelMenu] = menuButton(u"Labels"_s, u"Labels with text, QR codes and barcodes from any columns"_s);
    connect(labelMenu, &QMenu::aboutToShow, this, [this, menu = labelMenu] {
        menu->clear();
        offerRows(menu, [this](const QList<qint64> &ids, bool) { LabelDialog(rowLabels(m_db, m_current, ids), this).exec(); });
    });
    const auto [pictures, pictureMenu] = menuButton(u"Pictures"_s, u"Pictures of rows. The number is for the selected row."_s);
    m_pictures = pictures;
    pictureMenu->addAction(u"Of the Selected Row..."_s, this, [this] { showRowPictures(); });
    pictureMenu->addAction(u"Import a Folder, Matched by Name..."_s, this, [this] {
        if (!m_db.canHavePictures(m_current.name)) {
            showRowPictures(); // tells why
            return;
        }
        if (importPlotPictures(m_db, {}, this, m_current.name))
            emit changed();
    });
    connect(m_rows, &QTableWidget::itemSelectionChanged, this, [this] {
        const int count = m_pictureCounts.value(m_rows->selectedId());
        m_pictures->setText(count ? u"Pictures (%1)"_s.arg(count) : u"Pictures"_s);
    });
    addButton(actions, u"Export CSV..."_s, [this] { m_rows->exportCsv(m_current.name + u".csv"_s); });
    auto *rows = new QWidget;
    auto *rowsLayout = new QVBoxLayout(rows);
    rowsLayout->setContentsMargins(0, 0, 0, 0);
    rowsLayout->addWidget(m_rows, 1);
    rowsLayout->addLayout(actions);

    auto *start = new QLabel(u"This database has no tables yet.\n\nClick Import File, or drop an Excel or CSV file here, to make a table from it.\n"
                             u"Click New Table to define the columns yourself."_s);
    start->setAlignment(Qt::AlignCenter);
    m_stack = new QStackedWidget;
    m_stack->addWidget(rows);
    m_stack->addWidget(start);

    auto *splitter = new QSplitter;
    splitter->addWidget(left);
    splitter->addWidget(m_stack);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({280, 1000});
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter);
    acceptFiles(this, u"Drop a file here to import it into a table"_s, oneSpreadsheet(),
                [this](const QStringList &files) { importFile(files.constFirst()); });
}

void TablesPage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        const QStringList tables = m_db.userTables();
        {
            const QSignalBlocker blocker(m_list);
            m_list->clear();
            for (const QString &name : tables) {
                auto *item = new QListWidgetItem(name + u"  (%L1)"_s.arg(m_db.userRowCount(name)), m_list);
                item->setData(Qt::UserRole, name);
            }
            const qsizetype old = tables.indexOf(m_current.name, 0, Qt::CaseInsensitive);
            m_list->setCurrentRow(tables.isEmpty() ? -1 : int(std::max<qsizetype>(0, old)));
        }
        showTable();
    });
}

void TablesPage::showTable()
{
    attempt(this, u"Database Error"_s, [this] {
        const QListWidgetItem *item = m_list->currentItem();
        m_stack->setCurrentIndex(item ? 0 : 1);
        m_edit->setEnabled(item);
        m_delete->setEnabled(item);
        if (!item) {
            m_current = {};
            return;
        }
        const QString name = item->data(Qt::UserRole).toString();
        if (name != m_current.name)
            m_rows->clearFilters();
        m_current = m_db.userTable(name);
        m_pictureCounts = m_db.rowPictures(name);
        m_pictures->setText(u"Pictures"_s);
        QStringList headers;
        for (const UserColumn &c : std::as_const(m_current.columns))
            headers << c.name;
        m_rows->setSource(headers, [this, table = m_current](const RowSink &sink) { m_db.userRows(table, sink); });
    });
}

void TablesPage::newTable()
{
    TableDialog dialog(m_db, {}, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_current.name = dialog.tableName();
    emit changed();
}

void TablesPage::importFile(const QString &file, bool intoNew)
{
    TableImportDialog dialog(m_db, intoNew ? QString() : m_current.name, this);
    if (!file.isEmpty() && !dialog.openFile(file))
        return;
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_current.name = dialog.tableName();
    emit changed();
}

void TablesPage::editTable()
{
    if (!m_current.changeable) {
        QMessageBox::information(this, u"Edit Table"_s,
                                 u"This table was made, or is used, by your own SQL commands. Change its columns in the SQL tab. "
                                 u"Its rows can be edited here."_s);
        return;
    }
    TableDialog dialog(m_db, m_current.name, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_current.name = dialog.tableName();
    emit changed();
}

void TablesPage::deleteTable()
{
    if (!confirm(u"Delete Table"_s, u"Delete the table "_s + m_current.name + u" with its %1 rows? A backup is made first."_s.arg(m_rows->totalRows())))
        return;
    if (attempt(this, u"Delete Error"_s, [this] {
            m_db.backup();
            m_db.deleteUserTable(m_current.name);
        }))
        emit changed();
}

void TablesPage::editRow(qint64 id)
{
    QVariantList old(m_current.columns.size());
    if (id && !attempt(this, u"Database Error"_s, [&] { old = m_db.userRow(m_current, id); }))
        return;
    QList<Field> fields;
    for (int i = 0; i < m_current.columns.size(); ++i) {
        const UserColumn &c = m_current.columns[i];
        const Field::Kind kind = c.type == UserColumn::Number ? Field::Real
            : c.type == UserColumn::Whole                      ? Field::Integer
            : c.type == UserColumn::Date                       ? Field::Date
                                                               : Field::Text;
        fields << Field{QString::number(i), c.name, kind, old[i], {}, c.required || c.key};
    }
    // The window stays open with what was typed if it cannot be saved.
    while (true) {
        FormDialog dialog(id ? u"Edit Row"_s : u"Add Row"_s, fields, this);
        if (dialog.exec() != QDialog::Accepted)
            return;
        QVariantList values;
        for (Field &field : fields) {
            field.value = dialog.values().value(field.key);
            values << field.value;
        }
        if (attempt(this, u"Save Error"_s, [&] { m_db.saveUserRow(m_current, id, values); }))
            break;
    }
    emit changed();
}

void TablesPage::deleteRows()
{
    const QList<qint64> ids = m_rows->selectedIds();
    if (ids.isEmpty()) {
        QMessageBox::information(this, u"Delete Rows"_s, u"Select one or more rows first."_s);
        return;
    }
    if (confirm(u"Delete Rows"_s, ids.size() == 1 ? u"Delete the selected row?"_s : u"Delete the %1 selected rows?"_s.arg(ids.size()))
        && attempt(this, u"Delete Error"_s, [&] { m_db.deleteUserRows(m_current, ids); }))
        emit changed();
}

void TablesPage::offerRows(QMenu *menu, const std::function<void(const QList<qint64> &, bool)> &action)
{
    const auto number = [](qsizetype n) { return QLocale(QLocale::English).toString(n); };
    if (const QList<qint64> ids = m_rows->selectedIds(); !ids.isEmpty())
        menu->addAction(u"Selected Rows (%1)"_s.arg(number(ids.size())), this, [action, ids] { action(ids, false); });
    if (m_rows->isFiltered() && m_rows->matchingRows() > 0)
        menu->addAction(u"Rows That Match the Filters (%1)"_s.arg(number(m_rows->matchingRows())), this,
                        [this, action] { action(m_rows->matchingIds(), false); });
    QAction *all = menu->addAction(u"All Rows (%1)"_s.arg(number(m_rows->totalRows())), this, [this, action] {
        QList<qint64> ids;
        if (attempt(this, u"Database Error"_s, [&] { m_db.userRows(m_current, [&ids](const QVariantList &row) { ids << row[0].toLongLong(); }); }))
            action(ids, true);
    });
    all->setEnabled(m_rows->totalRows() > 0);
}

void TablesPage::work(const QString &tab, const QList<qint64> &ids, bool all)
{
    if (!attempt(this, u"Database Error"_s, [&] {
            if (!all) {
                m_db.chooseRows(m_current.name, ids);
                return;
            }
            m_db.dataChoice().table = m_current.name; // earlier chosen rows can still be used
            m_db.dataChoice().chosenRows = false;
        }))
        return;
    emit workRequested(tab);
}

void TablesPage::showRowPictures()
{
    if (!m_db.canHavePictures(m_current.name)) {
        QMessageBox::information(this, u"Pictures"_s, u"Rows of this table cannot have pictures, because it was made with an SQL command and has "
                                                      u"no INTEGER PRIMARY KEY that numbers its rows."_s);
        return;
    }
    const qint64 id = oneSelected(m_rows);
    if (!id)
        return;
    QString name;
    if (!attempt(this, u"Database Error"_s, [&] {
            const QVariantList row = m_db.userRow(m_current, id);
            QStringList parts;
            for (int i = 0; i < m_current.columns.size(); ++i) {
                if (m_current.columns[i].key)
                    parts << cellText(row[i]);
            }
            for (int i = 0; i < row.size() && parts.isEmpty(); ++i) {
                if (row[i].isValid())
                    parts << cellText(row[i]).left(60);
            }
            name = parts.join(u", "_s);
        }))
        return;
    if (showPictures(m_db, PictureOf::Row, id, name, this, m_current.name))
        emit changed();
}
