#include "tabledialogs.h"

#include "problemsdialog.h"
#include "settings.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

// A check box in the middle of a cell.
QCheckBox *addCheckBox(QTableWidget *table, int row, int column, bool checked)
{
    auto *box = new QCheckBox;
    box->setChecked(checked);
    auto *cell = new QWidget;
    auto *layout = new QHBoxLayout(cell);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(box, 0, Qt::AlignCenter);
    table->setCellWidget(row, column, cell);
    return box;
}

QCheckBox *checkBox(const QTableWidget *table, int row, int column)
{
    return table->cellWidget(row, column)->findChild<QCheckBox *>();
}

QComboBox *typeBox(UserColumn::Type type)
{
    auto *box = new QComboBox;
    box->addItems(UserColumn::typeNames());
    box->setCurrentIndex(type);
    return box;
}

QTableWidget *columnGrid(const QStringList &headers, const QList<int> &widths)
{
    auto *grid = new QTableWidget(0, int(headers.size()));
    grid->setHorizontalHeaderLabels(headers);
    grid->verticalHeader()->setDefaultSectionSize(30);
    for (int i = 0; i < widths.size(); ++i)
        grid->setColumnWidth(i, widths[i]);
    grid->horizontalHeader()->setStretchLastSection(true);
    return grid;
}

const QString keyHint = u"Together, these columns are different in every row, such as a sample number. "
                        u"Importing a file updates the rows that are known by them."_s;

} // namespace

// ---- New database ----

NewDatabaseDialog::NewDatabaseDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(u"New Database"_s);
    setMinimumWidth(520);
    const auto hint = [](const QString &text) {
        auto *label = new QLabel(text);
        label->setWordWrap(true);
        label->setContentsMargins(24, 0, 0, 8);
        return label;
    };
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(u"What will the database be used for?"_s));
    m_breeding = new QRadioButton(u"Breeding program"_s);
    m_generic = new QRadioButton(u"Generic: my own tables"_s);
    m_breeding->setChecked(true);
    layout->addWidget(m_breeding);
    layout->addWidget(hint(u"Germplasm, crosses, trials, traits, markers and seed, with analyses and charts. It starts with the standard "
                           u"traits and markers."_s));
    layout->addWidget(m_generic);
    layout->addWidget(hint(u"For any other lists. You decide which tables and columns there are, and can add more at any time."_s));

    auto *box = new QWidget;
    auto *start = new QVBoxLayout(box);
    start->setContentsMargins(24, 0, 0, 0);
    m_import = new QRadioButton(u"Make the first table from an Excel or CSV file"_s);
    m_define = new QRadioButton(u"Define the columns of the first table myself"_s);
    m_import->setChecked(true);
    start->addWidget(m_import);
    start->addWidget(m_define);
    box->setEnabled(false);
    connect(m_generic, &QRadioButton::toggled, box, &QWidget::setEnabled);
    layout->addWidget(box);
    layout->addWidget(hint(u"The type cannot be changed later."_s));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(u"Choose File Name..."_s);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

Database::Kind NewDatabaseDialog::kind() const
{
    return m_generic->isChecked() ? Database::Kind::Generic : Database::Kind::Breeding;
}

NewDatabaseDialog::Start NewDatabaseDialog::start() const
{
    return !m_generic->isChecked() ? Empty : m_import->isChecked() ? ImportFile : DefineTable;
}

// ---- Columns of a table ----

namespace {
enum DefinedColumn { NameColumn, TypeColumn, RequiredColumn, KeyColumn };
}

TableDialog::TableDialog(Database &db, const QString &table, QWidget *parent) : QDialog(parent), m_db(db)
{
    setWindowTitle(table.isEmpty() ? u"New Table"_s : u"Edit Table"_s);
    resize(760, 520);
    if (!table.isEmpty())
        attempt(this, u"Database Error"_s, [&] { m_old = m_db.userTable(table); });
    m_name = new QLineEdit(table);
    m_name->setPlaceholderText(u"Such as Samples"_s);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(u"Table name:"_s, m_name);

    m_columns = columnGrid({u"Column"_s, u"Type"_s, u"Must be filled"_s, u"Identifies the row"_s}, {300, 150, 120});
    m_columns->horizontalHeaderItem(KeyColumn)->setToolTip(keyHint);
    m_columns->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_columns->setSelectionMode(QAbstractItemView::SingleSelection);
    for (const UserColumn &c : std::as_const(m_old.columns))
        addRow(c);
    for (int i = 0; i < 4 && table.isEmpty(); ++i)
        addRow({});

    auto *side = new QHBoxLayout;
    const auto button = [&](const QString &text, const std::function<void()> &action) {
        auto *b = new QPushButton(text);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, action);
        side->addWidget(b);
    };
    button(u"Add Column"_s, [this] {
        addRow({});
        m_columns->setCurrentCell(m_columns->rowCount() - 1, NameColumn);
        m_columns->editItem(m_columns->currentItem());
    });
    button(u"Remove Column"_s, [this] {
        if (m_columns->currentRow() >= 0)
            m_columns->removeRow(m_columns->currentRow());
    });
    button(u"Move Up"_s, [this] { move(-1); });
    button(u"Move Down"_s, [this] { move(1); });
    side->addStretch();

    auto *hint = new QLabel(u"Double-click a name to type. If one or more columns together are different in every row, such as a sample "
                            u"number, mark them at \"Identifies the row\". Importing a file then updates the rows it knows, instead of "
                            u"adding them again."_s);
    hint->setWordWrap(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(table.isEmpty() ? u"Create Table"_s : u"Save"_s);
    connect(buttons, &QDialogButtonBox::accepted, this, &TableDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_columns, 1);
    layout->addLayout(side);
    layout->addWidget(hint);
    layout->addWidget(buttons);
}

void TableDialog::addRow(const UserColumn &column)
{
    const int row = m_columns->rowCount();
    m_columns->insertRow(row);
    setColumn(row, column);
}

void TableDialog::setColumn(int row, const UserColumn &column)
{
    auto *name = new QTableWidgetItem(column.name);
    name->setData(Qt::UserRole, column.before);
    m_columns->setItem(row, NameColumn, name);
    m_columns->setCellWidget(row, TypeColumn, typeBox(column.type));
    addCheckBox(m_columns, row, RequiredColumn, column.required);
    addCheckBox(m_columns, row, KeyColumn, column.key);
}

UserColumn TableDialog::columnAt(int row) const
{
    UserColumn c;
    const QTableWidgetItem *name = m_columns->item(row, NameColumn);
    c.name = name->text().trimmed();
    c.before = name->data(Qt::UserRole).toString();
    c.type = UserColumn::Type(static_cast<QComboBox *>(m_columns->cellWidget(row, TypeColumn))->currentIndex());
    c.required = checkBox(m_columns, row, RequiredColumn)->isChecked();
    c.key = checkBox(m_columns, row, KeyColumn)->isChecked();
    return c;
}

void TableDialog::move(int step)
{
    const int row = m_columns->currentRow(), to = row + step;
    if (row < 0 || to < 0 || to >= m_columns->rowCount())
        return;
    const UserColumn moved = columnAt(row), other = columnAt(to);
    setColumn(to, moved);
    setColumn(row, other);
    m_columns->setCurrentCell(to, NameColumn);
}

UserTable TableDialog::table() const
{
    UserTable t;
    t.name = m_name->text().trimmed();
    for (int row = 0; row < m_columns->rowCount(); ++row) {
        const UserColumn c = columnAt(row);
        if (!c.name.isEmpty() || !c.before.isEmpty()) // lines never filled in do not count
            t.columns << c;
    }
    return t;
}

void TableDialog::accept()
{
    m_columns->setCurrentCell(-1, -1); // ends typing
    const UserTable wanted = table();
    if (m_old.name.isEmpty()) {
        if (!attempt(this, windowTitle(), [&] { m_db.createUserTable(wanted); }))
            return;
    } else {
        QStringList removed;
        for (const UserColumn &c : std::as_const(m_old.columns)) {
            if (std::none_of(wanted.columns.cbegin(), wanted.columns.cend(), [&](const UserColumn &w) { return w.before == c.name; }))
                removed << c.name;
        }
        if (!removed.isEmpty()
            && QMessageBox::question(this, windowTitle(),
                                     u"Remove these columns with all their values? A backup is made first.\n\n"_s + removed.join(u'\n'),
                                     QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return;
        if (!attempt(this, windowTitle(), [&] {
                wanted.check();
                if (!removed.isEmpty())
                    m_db.backup();
                m_db.changeUserTable(m_old.name, wanted);
            }))
            return;
    }
    m_result = wanted.name;
    QDialog::accept();
}

// ---- Import ----

namespace {
enum FileColumn { InFile, Examples, Into, NewName, NewType, IsKey };
}

TableImportDialog::TableImportDialog(Database &db, const QString &table, QWidget *parent) : QDialog(parent), m_db(db)
{
    setWindowTitle(u"Import a File"_s);
    resize(1080, 680);
    m_file = new QLineEdit;
    m_file->setReadOnly(true);
    m_file->setPlaceholderText(u"Choose an .xlsx, .xls or .csv file, or drag it here"_s);
    auto *browse = new QPushButton(u"Browse..."_s);
    browse->setAutoDefault(false);
    connect(browse, &QPushButton::clicked, this, &TableImportDialog::pickFile);
    m_sheet = new QComboBox;
    m_sheet->setMinimumWidth(120);
    connect(m_sheet, &QComboBox::activated, this, [this] { load(); });
    m_headerRow = new QSpinBox;
    m_headerRow->setRange(1, 1000);
    m_headerRow->setToolTip(u"Rows above this one are skipped, such as a title."_s);
    connect(m_headerRow, &QSpinBox::valueChanged, this, [this] { load(); });
    auto *fileRow = new QHBoxLayout;
    fileRow->addWidget(new QLabel(u"File:"_s));
    fileRow->addWidget(m_file, 1);
    fileRow->addWidget(browse);
    fileRow->addWidget(new QLabel(u"Sheet:"_s));
    fileRow->addWidget(m_sheet);
    fileRow->addWidget(new QLabel(u"Column names in row:"_s));
    fileRow->addWidget(m_headerRow);

    m_into = new QComboBox;
    m_into->setMinimumWidth(240);
    m_into->addItem(u"A new table"_s, QString());
    attempt(this, u"Database Error"_s, [&] {
        for (const QString &name : m_db.userTables())
            m_into->addItem(name, name);
    });
    m_into->setCurrentIndex(std::max(0, m_into->findData(table)));
    connect(m_into, &QComboBox::activated, this, [this] {
        chooseTarget();
        suggestUses();
        showColumns();
    });
    m_nameLabel = new QLabel(u"Name of the table:"_s);
    m_name = new QLineEdit;
    connect(m_name, &QLineEdit::textChanged, this, &TableImportDialog::updateStatus);
    auto *targetRow = new QHBoxLayout;
    targetRow->addWidget(new QLabel(u"Import into:"_s));
    targetRow->addWidget(m_into);
    targetRow->addWidget(m_nameLabel);
    targetRow->addWidget(m_name, 1);
    targetRow->addStretch();

    m_columns = columnGrid({u"Column in the file"_s, u"Examples"_s, u"Import as"_s, u"Name of the column"_s, u"Type"_s, u"Identifies the row"_s},
                           {220, 200, 170, 200, 130});
    m_columns->horizontalHeaderItem(IsKey)->setToolTip(keyHint);
    m_columns->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_columns->setSelectionMode(QAbstractItemView::NoSelection);
    m_columns->verticalHeader()->hide();

    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_buttons->button(QDialogButtonBox::Ok)->setText(u"Import"_s);
    m_check = m_buttons->addButton(u"Check File"_s, QDialogButtonBox::ActionRole);
    m_check->setAutoDefault(false);
    m_check->setToolTip(u"Lists everything to fix, without importing"_s);
    connect(m_check, &QPushButton::clicked, this, [this] { check(true); });
    connect(m_buttons, &QDialogButtonBox::accepted, this, &TableImportDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(fileRow);
    layout->addLayout(targetRow);
    layout->addWidget(m_columns, 1);
    layout->addWidget(m_status);
    layout->addWidget(m_buttons);
    chooseTarget();
    updateStatus();
    acceptFiles(this, u"Drop the file here"_s, oneSpreadsheet(), [this](const QStringList &files) { openFile(files.constFirst()); });
}

void TableImportDialog::pickFile()
{
    const QString path = QFileDialog::getOpenFileName(this, u"Select File"_s, appSettings().value(u"importFolder"_s).toString(),
                                                      spreadsheetFilter());
    if (!path.isEmpty())
        openFile(path);
}

bool TableImportDialog::openFile(const QString &path)
{
    QStringList sheets;
    if (!attempt(this, u"File Error"_s, [&] { sheets = sheetNames(path); }))
        return false;
    appSettings().setValue(u"importFolder"_s, QFileInfo(path).absolutePath());
    m_file->setText(path);
    m_sheet->clear();
    m_sheet->addItems(sheets);
    m_sheet->setEnabled(sheets.size() > 1);
    {
        const QSignalBlocker blocker(m_headerRow);
        try {
            m_headerRow->setValue(likelyHeaderRow(path, m_sheet->currentText()));
        } catch (const Error &) {
            m_headerRow->setValue(1); // load() reports the problem
        }
    }
    return load();
}

bool TableImportDialog::load(bool again)
{
    const Table before = m_table;
    const QList<Use> uses = m_uses;
    m_table = {};
    m_uses.clear();
    const bool ok = !m_file->text().isEmpty() && attempt(this, u"File Error"_s, [this] {
        m_table = readTable(m_file->text(), m_sheet->currentText(), m_headerRow->value());
    });
    suggestUses();
    if (again) {
        for (int i = 0; i < m_table.columns.size(); ++i) {
            if (const qsizetype old = before.columns.indexOf(m_table.columns[i]); old >= 0)
                m_uses[i] = uses[old];
        }
    } else if (ok && m_name->text().isEmpty()) {
        const QString sheet = m_sheet->count() > 1 ? m_sheet->currentText() : QString();
        m_name->setText(sheet.isEmpty() ? QFileInfo(m_file->text()).completeBaseName() : sheet);
    }
    showColumns();
    return ok;
}

void TableImportDialog::chooseTarget()
{
    m_target = {};
    if (const QString name = m_into->currentData().toString(); !name.isEmpty())
        attempt(this, u"Database Error"_s, [&] { m_target = m_db.userTable(name); });
    m_nameLabel->setVisible(isNewTable());
    m_name->setVisible(isNewTable());
}

void TableImportDialog::suggestUses()
{
    m_uses.clear();
    QStringList taken;
    for (const UserColumn &c : std::as_const(m_target.columns))
        taken << c.name;
    QSet<int> matched;
    for (int i = 0; i < m_table.columns.size(); ++i) {
        Use use;
        if (const int into = m_target.column(m_table.columns[i].simplified()); into >= 0 && !matched.contains(into)) {
            use.into = into;
            matched.insert(into);
        }
        use.name = freeColumnName(m_table.columns[i], taken);
        if (use.into == NewColumn)
            taken << use.name;
        use.type = likelyType(m_table, i);
        m_uses << use;
    }
}

void TableImportDialog::showColumns()
{
    m_columns->setRowCount(0);
    m_columns->setRowCount(int(m_table.columns.size()));
    m_columns->setColumnHidden(IsKey, !isNewTable());
    // One list for all lines, because there can be hundreds of columns.
    auto *choices = new QStandardItemModel(m_columns);
    if (auto *old = m_columns->findChild<QStandardItemModel *>(u"choices"_s))
        old->deleteLater();
    choices->setObjectName(u"choices"_s);
    const auto choice = [&](const QString &text, int into) {
        auto *item = new QStandardItem(text);
        item->setData(into, Qt::UserRole);
        choices->appendRow(item);
    };
    choice(isNewTable() ? u"A column"_s : u"A new column"_s, NewColumn);
    choice(u"Leave out"_s, LeaveOut);
    for (int i = 0; i < m_target.columns.size(); ++i)
        choice(m_target.columns[i].name, i);

    for (int row = 0; row < m_columns->rowCount(); ++row) {
        m_columns->setItem(row, InFile, new QTableWidgetItem(m_table.columns[row]));
        m_columns->item(row, InFile)->setToolTip(m_table.columns[row]);
        QStringList examples;
        for (qsizetype r = 0; r < m_table.rows.size() && examples.size() < 3; ++r) {
            if (const QString text = cellText(m_table.rows[r][row]).left(60); !text.isEmpty() && !examples.contains(text))
                examples << text;
        }
        m_columns->setItem(row, Examples, new QTableWidgetItem(examples.isEmpty() ? u"(no values)"_s : examples.join(u", "_s)));

        auto *into = new QComboBox;
        into->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        into->setModel(choices);
        into->setCurrentIndex(into->findData(m_uses[row].into));
        connect(into, &QComboBox::activated, this, [this, into, row] {
            m_uses[row].into = into->currentData().toInt();
            showUse(row);
            updateStatus();
        });
        m_columns->setCellWidget(row, Into, into);
        auto *name = new QLineEdit;
        connect(name, &QLineEdit::textEdited, this, [this, row](const QString &text) {
            m_uses[row].name = text.trimmed();
            updateStatus();
        });
        m_columns->setCellWidget(row, NewName, name);
        auto *type = typeBox(m_uses[row].type);
        connect(type, &QComboBox::activated, this, [this, type, row] {
            m_uses[row].type = UserColumn::Type(type->currentIndex());
            updateStatus();
        });
        m_columns->setCellWidget(row, NewType, type);
        connect(addCheckBox(m_columns, row, IsKey, m_uses[row].key), &QCheckBox::toggled, this, [this, row](bool on) {
            m_uses[row].key = on;
            updateStatus();
        });
        showUse(row);
    }
    updateStatus();
}

// Name and type can only be chosen for a new column.
void TableImportDialog::showUse(int row)
{
    const Use &use = m_uses[row];
    auto *name = static_cast<QLineEdit *>(m_columns->cellWidget(row, NewName));
    auto *type = static_cast<QComboBox *>(m_columns->cellWidget(row, NewType));
    name->setText(use.into >= 0 ? m_target.columns[use.into].name : use.into == NewColumn ? use.name : QString());
    name->setCursorPosition(0); // shows the start of a long name
    type->setCurrentIndex(use.into >= 0 ? m_target.columns[use.into].type : use.type);
    name->setEnabled(use.into == NewColumn);
    type->setEnabled(use.into == NewColumn);
    checkBox(m_columns, row, IsKey)->setEnabled(use.into == NewColumn);
}

UserTable TableImportDialog::table() const
{
    UserTable t = m_target;
    if (isNewTable())
        t.name = m_name->text().trimmed();
    for (const Use &use : m_uses) {
        if (use.into == NewColumn)
            t.columns << UserColumn{use.name, use.type, false, isNewTable() && use.key};
    }
    return t;
}

Table TableImportDialog::renamed() const
{
    Table file;
    QList<int> used;
    for (int i = 0; i < m_uses.size(); ++i) {
        const Use &use = m_uses[i];
        if (use.into == LeaveOut)
            continue;
        const QString name = use.into >= 0 ? m_target.columns[use.into].name : use.name;
        file.columns << name;
        file.fileNames.insert(name, m_table.columns[i]);
        used << i;
    }
    for (const QList<QVariant> &row : m_table.rows) {
        QList<QVariant> cells;
        cells.reserve(used.size());
        for (const int i : std::as_const(used))
            cells << row[i];
        file.rows << cells;
    }
    file.fileRows = m_table.fileRows;
    return file;
}

void TableImportDialog::updateStatus()
{
    QString problem, text;
    if (m_table.columns.isEmpty()) {
        problem = u"Choose a file first."_s;
    } else if (m_table.rows.isEmpty()) {
        problem = u"The file has no rows below the column names."_s;
    } else {
        const UserTable t = table();
        int used = 0, added = 0;
        QSet<int> into;
        for (const Use &use : std::as_const(m_uses)) {
            used += use.into != LeaveOut;
            added += use.into == NewColumn;
            if (use.into >= 0 && into.contains(use.into) && problem.isEmpty())
                problem = u"Two columns of the file are imported as "_s + m_target.columns[use.into].name + u'.';
            into.insert(use.into);
        }
        if (used == 0)
            problem = u"All columns are left out."_s;
        try {
            t.check();
        } catch (const Error &e) {
            if (problem.isEmpty())
                problem = e.message();
        }
        if (problem.isEmpty() && isNewTable() && m_into->findText(t.name, Qt::MatchFixedString) > 0)
            problem = u"There is already a table with this name. Choose it at \"Import into\", or change the name."_s;
        text = u"%1 rows and %2 columns."_s.arg(m_table.rows.size()).arg(used);
        if (!isNewTable() && added > 0)
            text += added == 1 ? u" 1 new column is added to the table."_s : u" %1 new columns are added to the table."_s.arg(added);
        if (const QStringList keys = t.keyColumns(); !keys.isEmpty())
            text += u" Rows are recognized by "_s + keys.join(u" and "_s)
                + (isNewTable() ? u", so that a later import can update them."_s
                                : u": known ones are updated, others are added. Blank cells change nothing."_s);
        else
            text += isNewTable() ? u" No column identifies the rows, so later imports only add rows."_s
                                 : u" No column identifies the rows of this table, so all rows are added, also if they are there already."_s;
    }
    m_status->setText(problem.isEmpty() ? text : problem);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
    m_check->setEnabled(problem.isEmpty());
}

bool TableImportDialog::check(bool always)
{
    return checkImport(this, QFileInfo(m_file->text()).fileName(), always, [this] { return m_db.checkUserRows(renamed(), table()); },
                       [this] { return load(true) && m_buttons->button(QDialogButtonBox::Ok)->isEnabled(); });
}

void TableImportDialog::accept()
{
    if (!check(false))
        return;
    const UserTable wanted = table();
    Database::UserImportResult result;
    if (!attempt(this, u"Import Error"_s, [&] {
            result = m_db.importUserRows(renamed(), wanted, QFileInfo(m_file->text()).fileName());
        }))
        return;
    m_result = wanted.name;
    QDialog::accept();
    QStringList text{u"%1 rows were added to "_s.arg(result.added) + wanted.name + u'.'};
    if (result.updated + result.unchanged > 0)
        text << u"%1 known rows were updated, and %2 had no changes."_s.arg(result.updated).arg(result.unchanged);
    text << u"\nFile > Undo Last Import takes this back."_s;
    showResult(parentWidget(), u"Import Complete"_s, text.join(u'\n'));
}

bool editUserRow(Database &db, const UserTable &table, qint64 id, QWidget *parent)
{
    QVariantList old(table.columns.size());
    if (id && !attempt(parent, u"Database Error"_s, [&] { old = db.userRow(table, id); }))
        return false;
    QList<Field> fields;
    for (int i = 0; i < table.columns.size(); ++i) {
        const UserColumn &c = table.columns[i];
        const Field::Kind kind = c.type == UserColumn::Number ? Field::Real
            : c.type == UserColumn::Whole                      ? Field::Integer
            : c.type == UserColumn::Date                       ? Field::Date
                                                               : Field::Text;
        fields << Field{QString::number(i), c.name, kind, old[i], {}, c.required || c.key};
    }
    // The window stays open with what was typed if it cannot be saved.
    while (true) {
        FormDialog dialog(id ? u"Edit Row"_s : u"Add Row"_s, fields, parent);
        if (dialog.exec() != QDialog::Accepted)
            return false;
        QVariantList values;
        for (Field &field : fields) {
            field.value = dialog.values().value(field.key);
            values << field.value;
        }
        if (attempt(parent, u"Save Error"_s, [&] { db.saveUserRow(table, id, values); }))
            break;
    }
    return true;
}
