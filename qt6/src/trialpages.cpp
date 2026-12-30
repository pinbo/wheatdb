#include "trialpages.h"

#include "columnimport.h"
#include "dialogs.h"
#include "importdialog.h"
#include "fieldbookdialog.h"
#include "fieldmap.h"
#include "labeldialog.h"
#include "lineprofile.h"
#include "picturedialogs.h"
#include "pictures.h"
#include "settings.h"
#include "trialchooser.h"
#include "widgets.h"

#include <QCursor>
#include <QFileInfo>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QProgressDialog>
#include <QRandomGenerator>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <cmath>
#include <memory>
#include <numeric>

using namespace Qt::StringLiterals;

namespace {

constexpr int plotColumns = 10;
constexpr int TraitRole = Qt::UserRole + 1;

QVariant rounded(double value, int decimals = 2)
{
    if (std::isnan(value))
        return {};
    return QString::number(value, 'f', decimals);
}

QString columnTitle(const Trait &t)
{
    return t.unit.isEmpty() ? t.code : u"%1 (%2)"_s.arg(t.code, t.unit);
}

QSpinBox *spinBox(int min, int max, int value)
{
    auto *box = new QSpinBox;
    box->setRange(min, max);
    box->setValue(value);
    return box;
}

void styleCell(QTableWidgetItem *item, const Trait &trait, const ObservedValue &v)
{
    QFont font = item->font();
    font.setStrikeOut(v.outlier);
    item->setFont(font);
    const bool wrong = !trait.isText && v.value.isValid() && trait.outOfRange(v.value.toDouble());
    item->setBackground(wrong ? QBrush(QColor(210, 70, 60, 110)) : QBrush());
    item->setData(DataTable::NoScaleRole, v.outlier || wrong);
    item->setToolTip(v.outlier ? u"Outlier: not used in the analysis"_s
                     : wrong   ? u"Outside the valid range %1 to %2"_s.arg(cellText(trait.min), cellText(trait.max))
                               : QString());
}

} // namespace

// ---- TrialDesignDialog ----

TrialDesignDialog::TrialDesignDialog(Database &db, const QList<qint64> &selected, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(u"New Trial"_s);
    resize(980, 620);
    const int year = QDate::currentDate().year();
    m_code = new QLineEdit;
    m_code->setPlaceholderText(u"e.g., %1_PYT_BUSHLAND"_s.arg(year));
    m_name = new QLineEdit;
    m_year = spinBox(1900, 2200, year);
    m_season = new QLineEdit(u"Winter %1-%2"_s.arg(year - 1).arg(year));
    m_type = new QComboBox;
    m_type->addItems(trialTypes());
    m_location = new QComboBox;
    m_location->setEditable(true);
    for (const QVariantList &location : db.locations())
        m_location->addItem(location[1].toString());
    m_design = new QComboBox;
    m_design->addItems(DesignSpec::typeNames());
    m_reps = spinBox(2, 20, 3);
    m_blocks = spinBox(2, 200, 4);
    m_blockSize = spinBox(2, 100, 5);
    m_plotsPerRange = spinBox(1, 500, 10);
    m_serpentine = new QCheckBox(u"Serpentine (even ranges run backwards)"_s);
    m_serpentine->setChecked(true);
    m_seed = spinBox(1, 999999, QRandomGenerator::global()->bounded(1, 1000000));
    m_seed->setToolTip(u"The same seed gives the same randomization."_s);

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(u"Trial code *:"_s, m_code);
    form->addRow(u"Name:"_s, m_name);
    form->addRow(u"Harvest year:"_s, m_year);
    form->addRow(u"Season:"_s, m_season);
    form->addRow(u"Trial type:"_s, m_type);
    form->addRow(u"Location code *:"_s, m_location);
    form->addRow(u"Design:"_s, m_design);
    form->addRow(u"Reps:"_s, m_reps);
    form->addRow(u"Blocks:"_s, m_blocks);
    form->addRow(u"Plots per block:"_s, m_blockSize);
    form->addRow(u"Plots per range:"_s, m_plotsPerRange);
    form->addRow(QString(), m_serpentine);
    form->addRow(u"Random seed:"_s, m_seed);
    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    m_summary->setMinimumHeight(60);
    form->addRow(m_summary);

    const Rows lines = db.germplasm(QString(), {}, u"Active"_s);
    m_lines = new QTableWidget(int(lines.size()), 5);
    m_lines->setHorizontalHeaderLabels({u"Entry"_s, u"Check"_s, u"Designation"_s, u"Stage"_s, u"Pedigree"_s});
    m_lines->verticalHeader()->hide();
    m_lines->verticalHeader()->setDefaultSectionSize(24);
    m_lines->horizontalHeader()->setStretchLastSection(true);
    m_lines->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_lines->setSelectionBehavior(QAbstractItemView::SelectRows);
    QSignalBlocker fillBlocker(m_lines->model()); // see DataTable::fill
    for (int r = 0; r < lines.size(); ++r) {
        for (int c = 0; c < 2; ++c) {
            auto *box = new QTableWidgetItem;
            box->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
            box->setCheckState(c == 0 && selected.contains(lines[r][0].toLongLong()) ? Qt::Checked : Qt::Unchecked);
            box->setData(Qt::UserRole, lines[r][0]);
            m_lines->setItem(r, c, box);
        }
        m_lines->setItem(r, 2, new ValueItem(lines[r][1]));
        m_lines->setItem(r, 3, new ValueItem(lines[r][4]));
        m_lines->setItem(r, 4, new ValueItem(lines[r][8]));
    }
    fillBlocker.unblock();
    m_lines->resizeColumnsToContents();
    auto *search = searchBox(u"Find a line..."_s);
    auto *checkShown = new QPushButton(u"Tick All Shown"_s);
    auto *right = new QVBoxLayout;
    auto *searchRow = new QHBoxLayout;
    searchRow->addWidget(search);
    searchRow->addWidget(checkShown);
    right->addWidget(new QLabel(u"Tick the entries, and the checks among them (active lines are listed):"_s));
    right->addLayout(searchRow);
    right->addWidget(m_lines);

    auto *columns = new QHBoxLayout;
    columns->addLayout(form, 2);
    columns->addLayout(right, 3);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(u"Create Trial"_s);
    connect(buttons, &QDialogButtonBox::accepted, this, &TrialDesignDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(columns);
    layout->addWidget(buttons);

    connect(search, &QLineEdit::textChanged, this, &TrialDesignDialog::filter);
    connect(checkShown, &QPushButton::clicked, this, [this] {
        const QSignalBlocker blocker(m_lines), modelBlocker(m_lines->model());
        for (int r = 0; r < m_lines->rowCount(); ++r) {
            if (!m_lines->isRowHidden(r))
                m_lines->item(r, 0)->setCheckState(Qt::Checked);
        }
        m_lines->viewport()->update();
        m_lines->viewport()->update();
        updateSummary();
    });
    connect(m_lines, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        // A check is always an entry.
        const QSignalBlocker blocker(m_lines);
        if (item->column() == 1 && item->checkState() == Qt::Checked)
            m_lines->item(item->row(), 0)->setCheckState(Qt::Checked);
        if (item->column() == 0 && item->checkState() == Qt::Unchecked)
            m_lines->item(item->row(), 1)->setCheckState(Qt::Unchecked);
        m_lines->viewport()->update();
        updateSummary();
    });
    connect(m_design, &QComboBox::currentIndexChanged, this, &TrialDesignDialog::updateSummary);
    for (QSpinBox *box : {m_reps, m_blocks, m_blockSize, m_plotsPerRange})
        connect(box, &QSpinBox::valueChanged, this, &TrialDesignDialog::updateSummary);
    updateSummary();
}

void TrialDesignDialog::filter(const QString &text)
{
    for (int r = 0; r < m_lines->rowCount(); ++r) {
        bool match = false;
        for (int c = 2; c < 5; ++c)
            match = match || m_lines->item(r, c)->text().contains(text.trimmed(), Qt::CaseInsensitive);
        m_lines->setRowHidden(r, !match);
    }
}

TrialInfo TrialDesignDialog::trial() const
{
    return {
        .code = m_code->text().trimmed(),
        .name = m_name->text().trimmed().isEmpty() ? m_code->text().trimmed() : m_name->text().trimmed(),
        .harvestYear = m_year->value(),
        .season = m_season->text().trimmed(),
        .type = m_type->currentText(),
        .locationCode = m_location->currentText().trimmed(),
        .locationName = {},
    };
}

QList<qint64> TrialDesignDialog::entries() const
{
    QList<qint64> ids;
    for (int r = 0; r < m_lines->rowCount(); ++r) {
        if (m_lines->item(r, 0)->checkState() == Qt::Checked)
            ids << m_lines->item(r, 0)->data(Qt::UserRole).toLongLong();
    }
    return ids;
}

DesignSpec TrialDesignDialog::design() const
{
    DesignSpec spec;
    spec.type = DesignSpec::Type(m_design->currentIndex());
    for (int r = 0; r < m_lines->rowCount(); ++r) {
        if (m_lines->item(r, 0)->checkState() != Qt::Checked)
            continue;
        if (m_lines->item(r, 1)->checkState() == Qt::Checked)
            spec.checks << spec.entries;
        ++spec.entries;
    }
    spec.reps = m_reps->value();
    spec.blocks = m_blocks->value();
    spec.blockSize = m_blockSize->value();
    spec.plotsPerRange = m_plotsPerRange->value();
    spec.serpentine = m_serpentine->isChecked();
    spec.seed = quint32(m_seed->value());
    return spec;
}

void TrialDesignDialog::updateSummary()
{
    const DesignSpec spec = design();
    m_reps->setEnabled(spec.type == DesignSpec::Rcbd || spec.type == DesignSpec::Alpha);
    m_blocks->setEnabled(spec.type == DesignSpec::Augmented);
    m_blockSize->setEnabled(spec.type == DesignSpec::Alpha);
    try {
        const QList<PlannedPlot> plots = makeDesign(spec);
        m_summary->setText(u"<b>%1 plots</b> in %2 ranges: %3 entries, %4 of them checks."_s
                               .arg(plots.size()).arg(plots.last().range).arg(spec.entries).arg(spec.checks.size()));
    } catch (const Error &e) {
        m_summary->setText(e.message().toHtmlEscaped());
    }
}

void TrialDesignDialog::accept()
{
    if (attempt(this, u"New Trial"_s, [this] {
            if (trial().code.isEmpty() || trial().locationCode.isEmpty())
                throw Error(u"Trial code and location are required."_s);
            makeDesign(design());
        }))
        QDialog::accept();
}

// ---- TrialsPage ----

TrialsPage::TrialsPage(Database &db) : Page(db)
{
    auto *top = new QHBoxLayout;
    m_trials = new QComboBox;
    connect(m_trials, &QComboBox::currentIndexChanged, this, &TrialsPage::loadGrid);
    top->addWidget(m_trials, 1);
    addButton(top, u"New Trial..."_s, [this] { newTrial({}); });
    addButton(top, u"Import Trial..."_s, [this] { importTrial(false); });
    addButton(top, u"Import Phenotypes..."_s, [this] { importPhenotypes(); })
        ->setToolTip(u"Read trait values for plots of any trial, matched by plot name."_s);
    auto *pictures = new QPushButton(u"Pictures"_s);
    pictures->setToolTip(u"See and add pictures of this trial and its plots"_s);
    auto *pictureMenu = new QMenu(pictures);
    pictureMenu->addAction(u"Of This Trial..."_s, this, [this] {
        if (trialId() && showPictures(m_db, PictureOf::Trial, trialId(), trialCode(), this)) {
            loadGrid();
            emit changed();
        }
    });
    pictureMenu->addAction(u"Of the Selected Plot..."_s, this, [this] {
        const int row = m_showMap->isChecked() ? -1 : m_table->currentRow();
        if (row < 0 || m_table->isRowHidden(row))
            QMessageBox::information(this, u"Pictures"_s, u"Select a plot in the table first."_s);
        else
            showPlotPictures(m_table->rowId(row));
    });
    pictureMenu->addSeparator();
    pictureMenu->addAction(u"Import Folder of Plot Pictures..."_s, this, [this] { importPictures(); });
    pictures->setMenu(pictureMenu);
    top->addWidget(pictures);
    addButton(top, u"Edit Trial..."_s, [this] { editTrial(); });
    addButton(top, u"Delete Trial..."_s, [this] { deleteTrial(); });

    auto *second = new QHBoxLayout;
    m_info = new QLabel;
    m_showMap = new QCheckBox(u"Field map of"_s);
    m_mapTrait = new QComboBox;
    m_mapTrait->setMinimumWidth(150);
    second->addWidget(m_info, 1);
    second->addWidget(m_showMap);
    second->addWidget(m_mapTrait);

    m_table = new DataTable(u"plots"_s);
    m_table->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QTableWidget::itemChanged, this, &TrialsPage::saveCell);
    connect(m_table, &QWidget::customContextMenuRequested, this, &TrialsPage::showCellMenu);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
        if (column != 2)
            return;
        qint64 line = 0;
        attempt(this, u"Database Error"_s, [&] { line = m_db.lineOfPlot(m_table->rowId(row)); });
        showLineProfile(m_db, line, this);
    });
    m_map = new FieldMap;
    m_mapTools = new QWidget;
    auto *tools = new QHBoxLayout(m_mapTools);
    tools->setContentsMargins(0, 0, 0, 0);
    m_mapScale = new QLabel;
    m_mapScale->setMinimumWidth(130); // the same for most traits, so that the buttons stay in place
    m_mapScale->setAlignment(Qt::AlignCenter);
    tools->addWidget(m_mapScale);
    QPushButton *smaller = addButton(tools, u"Zoom Out"_s, [this] { m_map->zoomBy(1 / 1.4); });
    QPushButton *larger = addButton(tools, u"Zoom In"_s, [this] { m_map->zoomBy(1.4); });
    QPushButton *whole = addButton(tools, u"Whole Field"_s, [this] { m_map->fit(); });
    larger->setToolTip(u"Or pinch, or scroll with Cmd (Ctrl on Windows). Drag to move the map."_s);
    connect(m_map, &FieldMap::zoomed, this, [=, this] {
        smaller->setEnabled(!m_map->isFit());
        whole->setEnabled(!m_map->isFit());
        larger->setEnabled(m_map->canZoomIn());
    });
    m_mapTools->hide();
    second->addWidget(m_mapTools);
    m_views = new QStackedWidget;
    m_views->addWidget(m_table);
    m_views->addWidget(m_map);
    connect(m_showMap, &QCheckBox::toggled, this, [this](bool on) {
        m_views->setCurrentIndex(on ? 1 : 0);
        m_mapTools->setVisible(on);
    });
    connect(m_mapTrait, &QComboBox::currentIndexChanged, this, &TrialsPage::drawMap);

    auto *actions = new QHBoxLayout;
    addButton(actions, u"Add Trait Column..."_s, [this] { addTraitColumn(); });
    actions->addWidget(new QLabel(u"Double-click a trait value to edit it, or a line to see its profile. Right-click to mark an outlier or a check."_s));
    actions->addStretch();
    addButton(actions, u"Labels..."_s, [this] { printLabels(); });
    addButton(actions, u"Export Field Book..."_s, [this] { exportFieldBook(); });
    auto *app = new QPushButton(u"Field Book App"_s);
    app->setToolTip(u"Score traits on an Android phone or tablet, with the app Field Book of PhenoApps"_s);
    auto *appMenu = new QMenu(app);
    appMenu->addAction(u"Export This Trial..."_s, this, &TrialsPage::exportFieldBookApp);
    appMenu->addAction(u"Import Results..."_s, this, [this] { importFieldBookApp(); });
    app->setMenu(appMenu);
    actions->addWidget(app);
    addButton(actions, u"Import Data into This Trial..."_s, [this] { importTrial(true); })
        ->setToolTip(u"Read a filled-in field book into the selected trial."_s);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addLayout(second);
    layout->addWidget(m_views);
    layout->addLayout(actions);
    acceptFiles(this, u"Drop a file here to import a trial or phenotypes"_s, oneSpreadsheet(),
                [this](const QStringList &files) { chooseImport(files.constFirst()); });
    acceptFiles(this, u"Drop pictures of plots here, or a folder with them.\nThe file names must start with the plot barcodes."_s,
                {pictureSuffixes(), true, true}, [this](const QStringList &paths) { importPictures(paths); });
}

qint64 TrialsPage::trialId() const
{
    return m_trials->currentData().toLongLong();
}

QString TrialsPage::trialCode() const
{
    return m_trials->currentData(Qt::UserRole + 1).toString();
}

void TrialsPage::refresh()
{
    const qint64 current = trialId();
    attempt(this, u"Database Error"_s, [&] {
        const QSignalBlocker blocker(m_trials);
        m_trials->clear();
        for (const QVariantList &t : m_db.trials()) {
            m_trials->addItem(u"[%1] %2 — %3"_s.arg(t[2].toString(), t[1].toString(), t[3].toString()), t[0]);
            const int row = m_trials->count() - 1;
            m_trials->setItemData(row, t[1], Qt::UserRole + 1);
            QStringList info{u"%1 plots"_s.arg(t[10].toInt())};
            for (int i : {4, 5, 7}) {
                if (!t[i].toString().isEmpty())
                    info << t[i].toString();
            }
            m_trials->setItemData(row, info.join(u"  |  "_s), Qt::UserRole + 2);
        }
        m_trials->setCurrentIndex(std::max(0, m_trials->findData(current)));
        if (m_trials->count() == 0)
            m_trials->setCurrentIndex(-1);
    });
    loadGrid();
}

void TrialsPage::loadGrid()
{
    attempt(this, u"Database Error"_s, [this] {
        m_grid = {};
        m_pictures.clear();
        m_columns.clear();
        m_info->setText(m_trials->count() ? m_trials->currentData(Qt::UserRole + 2).toString()
                                          : u"No trials yet. Create one or import a file."_s);
        if (trialId()) {
            m_grid = m_db.trialGrid(trialId());
            m_pictures = m_db.plotPictures(trialId());
            m_columns = m_grid.traits;
            const QList<qint64> extra = m_extraTraits.value(trialId());
            for (const Trait &t : m_db.traits()) {
                const bool shown = std::any_of(m_columns.cbegin(), m_columns.cend(),
                                               [&](const Trait &c) { return c.id == t.id; });
                if (extra.contains(t.id) && !shown)
                    m_columns << t;
            }
        }
        QStringList headers{u"Barcode"_s, u"Entry"_s, u"Designation"_s, u"Pedigree"_s, u"Check"_s, u"Rep"_s,
                            u"Block"_s, u"Range"_s, u"Pass"_s, u"Plot"_s};
        for (const Trait &t : std::as_const(m_columns))
            headers << columnTitle(t);
        headers << m_grid.extraColumns;
        Rows rows = m_grid.plots;
        for (QVariantList &row : rows) {
            for (const Trait &t : std::as_const(m_columns))
                row << m_grid.values.value({row[0].toLongLong(), t.id}).value;
            const QVariantMap extra = m_grid.extras.value(row[0].toLongLong());
            for (const QString &name : std::as_const(m_grid.extraColumns))
                row << extra.value(name);
        }
        m_table->setRows(headers, rows);
        const QSignalBlocker blocker(m_table), modelBlocker(m_table->model()); // see DataTable::fill
        for (int r = 0; r < m_table->rowCount(); ++r) {
            for (int c = 0; c < m_columns.size(); ++c) {
                QTableWidgetItem *item = m_table->item(r, plotColumns + c);
                item->setFlags(item->flags() | Qt::ItemIsEditable);
                item->setData(TraitRole, m_columns[c].id);
                styleCell(item, m_columns[c], m_grid.values.value({m_table->rowId(r), m_columns[c].id}));
            }
        }

        const QSignalBlocker mapBlocker(m_mapTrait);
        const QVariant mapTrait = m_mapTrait->currentData();
        m_mapTrait->clear();
        m_mapTrait->addItem(u"Layout only"_s, 0);
        for (const Trait &t : std::as_const(m_columns)) {
            if (!t.isText)
                m_mapTrait->addItem(t.name, t.id);
        }
        const int index = m_mapTrait->findData(mapTrait);
        m_mapTrait->setCurrentIndex(mapTrait.toLongLong() && index >= 0 ? index : std::min(1, m_mapTrait->count() - 1));
    });
    drawMap();
}

void TrialsPage::drawMap()
{
    const qint64 traitId = m_mapTrait->currentData().toLongLong();
    double low = INFINITY, high = -INFINITY;
    int minRange = INT_MAX, maxRange = 0, minPass = INT_MAX, maxPass = 0;
    const auto hasPlace = [](const QVariantList &p) { return p[8].toInt() > 0 && p[9].toInt() > 0; };
    for (const QVariantList &p : std::as_const(m_grid.plots)) {
        const ObservedValue v = m_grid.values.value({p[0].toLongLong(), traitId});
        if (v.value.isValid() && !v.outlier) {
            low = std::min(low, v.value.toDouble());
            high = std::max(high, v.value.toDouble());
        }
        if (hasPlace(p)) {
            minRange = std::min(minRange, p[8].toInt());
            maxRange = std::max(maxRange, p[8].toInt());
            minPass = std::min(minPass, p[9].toInt());
            maxPass = std::max(maxPass, p[9].toInt());
        }
    }
    const auto scaleColor = [](double x) { // yellow to green
        return QColor(int(251 - 121 * x), int(234 - 36 * x), int(158 - 13 * x));
    };
    const auto shortText = [](const QVariant &value) { // the tooltip has all digits
        bool number = false;
        const double x = value.toDouble(&number);
        if (!number || !value.isValid())
            return cellText(value);
        const int decimals = std::abs(x) >= 1000 ? 0 : std::abs(x) >= 100 ? 1 : 2;
        const double unit = std::pow(10, decimals);
        return QString::number(std::round(x * unit) / unit, 'f', QLocale::FloatingPointShortest);
    };
    QList<FieldMap::Plot> plots;
    // Numbers that are far apart are not real field positions.
    const bool real = maxRange - minRange <= 5000 && maxPass - minPass <= 5000;
    for (const QVariantList &p : std::as_const(m_grid.plots)) {
        if (!real || !hasPlace(p))
            continue;
        const ObservedValue v = m_grid.values.value({p[0].toLongLong(), traitId});
        const bool check = p[5].toBool();
        FieldMap::Plot plot{p[8].toInt(), p[9].toInt(), p[3].toString(),
                            traitId ? shortText(v.value) : u"Rep %1"_s.arg(p[6].toString()), {}, {}, {}, check, v.outlier};
        plot.brief = traitId ? plot.value : plot.name;
        plot.tip = p[3].toString() + (check ? u" (check)"_s : QString()) + u'\n' + p[1].toString();
        if (traitId && v.value.isValid())
            plot.tip += u"\n%1: %2%3"_s.arg(m_mapTrait->currentText(), cellText(v.value), v.outlier ? u" (outlier)"_s : QString());
        plot.tip += u"\nRange %1, pass %2\nRep %3"_s.arg(p[8].toString(), p[9].toString(), p[6].toString());
        if (p[7].isValid())
            plot.tip += u", block %1"_s.arg(p[7].toString());
        if (const int count = m_pictures.value(p[0].toLongLong()))
            plot.tip += count == 1 ? u"\n1 picture"_s : u"\n%1 pictures"_s.arg(count);
        if (v.value.isValid() && !v.outlier && high > low)
            plot.color = scaleColor((v.value.toDouble() - low) / (high - low));
        else if (!traitId && check)
            plot.color = QColor(190, 215, 245);
        plots << plot;
    }
    m_map->setPlots(plots);

    // Colors must be explained when the plots are too small for text.
    m_mapScale->setVisible(high > low || !traitId);
    m_mapScale->setText(traitId ? u" %1 to %2 "_s.arg(shortText(low), shortText(high)) : u" Check "_s);
    m_mapScale->setStyleSheet(traitId
        ? u"color: black; padding: 2px; background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %1, stop:1 %2)"_s
              .arg(scaleColor(0).name(), scaleColor(1).name())
        : u"color: black; padding: 2px; background: #bed7f5"_s);
}

void TrialsPage::saveCell(QTableWidgetItem *item)
{
    const qint64 traitId = item->data(TraitRole).toLongLong();
    if (traitId == 0)
        return;
    const qint64 plotId = item->data(Qt::UserRole).toLongLong();
    const bool saved = attempt(this, u"Value Not Saved"_s,
                               [&] { m_db.setObservation(plotId, traitId, item->text()); });
    // Update this cell only, so that typing down a column is not interrupted.
    attempt(this, u"Database Error"_s, [&] {
        m_grid = m_db.trialGrid(trialId());
        const ObservedValue v = m_grid.values.value({plotId, traitId});
        const QSignalBlocker blocker(m_table);
        item->setText(cellText(v.value));
        for (const Trait &t : std::as_const(m_columns)) {
            if (t.id == traitId)
                styleCell(item, t, v);
        }
    });
    drawMap();
    if (saved)
        emit changed();
}

void TrialsPage::showCellMenu(const QPoint &position)
{
    const QTableWidgetItem *item = m_table->itemAt(position);
    const qint64 traitId = item ? item->data(TraitRole).toLongLong() : 0;
    const auto addPictures = [&](QMenu &menu) {
        const int count = m_pictures.value(m_table->rowId(item->row()));
        return menu.addAction(count ? u"Pictures of This Plot (%1)..."_s.arg(count) : u"Pictures of This Plot..."_s);
    };
    if (item && item->column() == 2) {
        const qint64 plot = m_table->rowId(item->row());
        const bool check = std::any_of(m_grid.plots.cbegin(), m_grid.plots.cend(),
                                       [&](const QVariantList &p) { return p[0].toLongLong() == plot && p[5].toBool(); });
        QMenu menu;
        const QAction *profile = menu.addAction(u"Line Profile..."_s);
        const QAction *mark = menu.addAction(check ? u"Not a check in this trial"_s : u"Mark as a check in this trial"_s);
        const QAction *pictures = addPictures(menu);
        const QAction *chosen = menu.exec(m_table->viewport()->mapToGlobal(position));
        if (chosen == pictures && chosen) {
            showPlotPictures(plot);
            return;
        }
        qint64 line = 0;
        if (!chosen || !attempt(this, u"Database Error"_s, [&] { line = m_db.lineOfPlot(plot); }))
            return;
        if (chosen == profile) {
            showLineProfile(m_db, line, this);
        } else if (chosen == mark && attempt(this, u"Save Error"_s, [&] { m_db.setCheck(trialId(), line, !check); })) {
            loadGrid();
            emit changed();
        }
        return;
    }
    if (!item)
        return;
    const qint64 plotId = m_table->rowId(item->row());
    const bool outlier = m_grid.values.value({plotId, traitId}).outlier;
    QMenu menu;
    const QAction *mark = traitId == 0 || item->text().isEmpty() ? nullptr : menu.addAction(outlier ? u"Use this value again"_s : u"Mark as outlier (leave out of analysis)"_s);
    addPictures(menu);
    const QAction *chosen = menu.exec(m_table->viewport()->mapToGlobal(position));
    if (chosen && chosen != mark)
        showPlotPictures(plotId);
    else if (chosen
        && attempt(this, u"Save Error"_s, [&] { m_db.setOutlier(plotId, traitId, !outlier); })) {
        loadGrid();
        emit changed();
    }
}

void TrialsPage::showPlotPictures(qint64 plotId)
{
    QString barcode;
    for (const QVariantList &p : std::as_const(m_grid.plots)) {
        if (p[0].toLongLong() == plotId)
            barcode = p[1].toString();
    }
    if (showPictures(m_db, PictureOf::Plot, plotId, barcode, this)) {
        attempt(this, u"Database Error"_s, [this] { m_pictures = m_db.plotPictures(trialId()); });
        drawMap();
        emit changed();
    }
}

void TrialsPage::chooseImport(const QString &file)
{
    QMenu menu;
    menu.addSection(QFileInfo(file).fileName());
    const QAction *trial = menu.addAction(u"Import as New Trials..."_s);
    const QAction *data = trialId() ? menu.addAction(u"Import Data into %1..."_s.arg(trialCode())) : nullptr;
    const QAction *phenotypes = menu.addAction(u"Import Phenotypes..."_s);
    const QAction *app = menu.addAction(u"Import Results of the Field Book App..."_s);
    menu.addSeparator();
    menu.addAction(u"Cancel"_s);
    const QAction *chosen = menu.exec(QCursor::pos());
    if (!chosen)
        return;
    if (chosen == trial)
        importTrial(false, file);
    else if (chosen == data)
        importTrial(true, file);
    else if (chosen == phenotypes)
        importPhenotypes(file);
    else if (chosen == app)
        importFieldBookApp(file);
}

void TrialsPage::importPictures(const QStringList &paths)
{
    if (!importPlotPictures(m_db, paths, this))
        return;
    loadGrid();
    emit changed();
}

void TrialsPage::addTraitColumn()
{
    if (!trialId())
        return;
    QStringList names;
    QList<Trait> choices;
    if (!attempt(this, u"Database Error"_s, [&] {
            for (const Trait &t : m_db.traits()) {
                if (std::none_of(m_columns.cbegin(), m_columns.cend(), [&](const Trait &c) { return c.id == t.id; })) {
                    choices << t;
                    names << u"%1 (%2)"_s.arg(t.name, t.code);
                }
            }
        }))
        return;
    if (names.isEmpty()) {
        showResult(this, u"Add Trait Column"_s, u"All traits are shown. New traits can be added in the Traits tab."_s);
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getItem(this, u"Add Trait Column"_s, u"Trait to record:"_s, names, 0, false, &ok);
    if (!ok)
        return;
    m_extraTraits[trialId()] << choices[names.indexOf(name)].id;
    loadGrid();
}

void TrialsPage::newTrial(const QList<qint64> &germplasmIds)
{
    attempt(this, u"Database Error"_s, [this] { m_db.locations(); });
    TrialDesignDialog dialog(m_db, germplasmIds, this);
    while (dialog.exec() == QDialog::Accepted) {
        qint64 id = 0;
        if (!attempt(this, u"New Trial"_s,
                     [&] { id = m_db.createTrial(dialog.trial(), dialog.design(), dialog.entries()); }))
            continue; // the entered values are kept
        refresh();
        m_trials->setCurrentIndex(m_trials->findData(id));
        emit changed();
        return;
    }
}

void TrialsPage::importTrial(bool intoSelected, const QString &file)
{
    TrialInfo selected;
    if (intoSelected
        && (!trialId() || !attempt(this, u"Database Error"_s, [&] { selected = m_db.trialInfo(trialId()); })))
        return;
    ImportTrialDialog dialog(m_db, intoSelected ? &selected : nullptr, this);
    if (!file.isEmpty() && !dialog.openFile(file))
        return;
    while (dialog.exec() == QDialog::Accepted) {
        Database::ImportResult result;
        QStringList warnings;
        if (!attempt(this, u"Import Error"_s, [&] {
                result = m_db.importPlots(dialog.table(), dialog.source(), dialog.trial(),
                                          intoSelected ? trialId() : 0, &warnings, dialog.newTraits());
            }))
            continue; // the matches are kept
        refresh();
        const int row = m_trials->findData(result.trials.value(0), Qt::UserRole + 1);
        if (row >= 0)
            m_trials->setCurrentIndex(row);
        emit changed();
        showResult(this, u"Import Complete"_s, u"Imported %1 plots into %2."_s
                       .arg(result.plots).arg(result.trials.size() > 5 ? u"%1 trials"_s.arg(result.trials.size())
                                                                       : result.trials.join(u", "_s))
                       + (dialog.keptColumns() ? u" %1 columns are kept with the plots. To use them in maps, charts and analyses, choose "
                                                 u"File > Import > Traits from Kept Columns."_s.arg(dialog.keptColumns()) : QString())
                       + m_db.issueHint(result.trials), warnings);
        return;
    }
}

void TrialsPage::makeKeptTraits()
{
    if (ColumnImportDialog(m_db, ColumnImportDialog::Kept, this).exec() != QDialog::Accepted)
        return;
    refresh();
    emit changed();
}

void TrialsPage::importPhenotypes(const QString &file)
{
    ColumnImportDialog dialog(m_db, ColumnImportDialog::Phenotypes, this);
    if (!file.isEmpty() && !dialog.openFile(file))
        return;
    if (dialog.exec() != QDialog::Accepted)
        return;
    refresh();
    emit changed();
}

void TrialsPage::importFieldBookApp(QString path)
{
    if (path.isEmpty())
        path = QFileDialog::getOpenFileName(this, u"Import from the Field Book App"_s, {}, spreadsheetFilter());
    if (path.isEmpty())
        return;
    attempt(this, u"Import Error"_s, [&] {
        FieldBookImportDialog dialog(m_db, path, this);
        if (dialog.exec() != QDialog::Accepted)
            return;
        const Database::PhenotypeResult &result = dialog.result();
        refresh();
        if (const int row = m_trials->findData(result.trials.value(0), Qt::UserRole + 1); row >= 0)
            m_trials->setCurrentIndex(row);
        emit changed();
        showResult(this, u"Import Complete"_s, u"Imported %1 values for %2 plots in %3."_s
                       .arg(result.values).arg(result.plots).arg(result.trials.join(u", "_s)) + m_db.issueHint(result.trials), dialog.warnings());
    });
}

void TrialsPage::exportFieldBookApp()
{
    if (!trialId())
        return;
    QList<Trait> all;
    if (!attempt(this, u"Database Error"_s, [&] { all = m_db.traits(); }))
        return;
    FieldBookExportDialog dialog(all, m_columns, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString folder = QFileDialog::getExistingDirectory(this, u"Folder for the Field Book Files"_s);
    if (folder.isEmpty())
        return;
    attempt(this, u"Export Error"_s, [&] {
        const FieldBookFiles files = writeFieldBookFiles(m_grid, trialCode(), dialog.traits(), folder);
        showResult(this, u"Files Saved"_s,
                   u"%1\n%2\n\n1. Copy the first file to the folder field_import, and the second one to the folder trait, on the phone or "
                   u"tablet.\n2. In Field Book, import the field with plot_barcode as the unique identifier, and then the traits.\n"
                   u"3. Scan plot labels or go from plot to plot, and score.\n4. Export in the app, copy the file back, and use Field Book App > "
                   u"Import Results here."_s.arg(files.field, files.traits));
    });
}

void TrialsPage::showPlot(qint64 trial, qint64 plot)
{
    const int row = m_trials->findData(trial);
    if (row < 0)
        return;
    m_trials->setCurrentIndex(row);
    m_showMap->setChecked(false);
    m_table->clearFilters();
    for (int r = 0; r < m_table->rowCount(); ++r) {
        if (m_table->rowId(r) == plot) {
            m_table->setCurrentCell(r, 0);
            m_table->scrollToItem(m_table->item(r, 0), QAbstractItemView::PositionAtCenter);
        }
    }
}

void TrialsPage::editTrial()
{
    if (!trialId())
        return;
    QVariantMap old;
    QStringList codes;
    QHash<QString, qint64> locationIds;
    QString location;
    if (!attempt(this, u"Database Error"_s, [&] {
            old = m_db.record(u"trials"_s, trialId());
            for (const QVariantList &l : m_db.locations()) {
                codes << l[1].toString();
                locationIds.insert(l[1].toString(), l[0].toLongLong());
                if (l[0] == old[u"location_id"_s])
                    location = l[1].toString();
            }
        }))
        return;
    FormDialog dialog(u"Edit Trial "_s + trialCode(), {
        {u"trial_name"_s, u"Name"_s, Field::Text, old[u"trial_name"_s], {}, true},
        {u"harvest_year"_s, u"Harvest year"_s, Field::Integer, old[u"harvest_year"_s], {}, true},
        {u"season"_s, u"Season"_s, Field::Text, old[u"season"_s], {}, true},
        {u"trial_type"_s, u"Trial type"_s, Field::EditableChoice, old[u"trial_type"_s], trialTypes(), true},
        {u"location"_s, u"Location"_s, Field::Choice, location, codes},
        {u"planting_date"_s, u"Planted"_s, Field::Date, old[u"planting_date"_s]},
        {u"harvest_date"_s, u"Harvested"_s, Field::Date, old[u"harvest_date"_s]},
        {u"notes"_s, u"Notes"_s, Field::Text, old[u"notes"_s]},
    }, this);
    if (dialog.exec() == QDialog::Accepted && attempt(this, u"Save Error"_s, [&] {
            QVariantMap values = dialog.values();
            const QString code = values.take(u"location"_s).toString();
            if (locationIds.contains(code))
                values.insert(u"location_id"_s, locationIds[code]);
            m_db.save(u"trials"_s, trialId(), values);
        })) {
        refresh();
        emit changed();
    }
}

void TrialsPage::deleteTrial()
{
    if (!trialId()
        || !confirm(u"Delete Trial"_s, u"Delete %1 with its %2 plots, data and pictures?\n\nA backup is saved first."_s
                                           .arg(trialCode()).arg(m_grid.plots.size())))
        return;
    QString file;
    if (attempt(this, u"Delete Error"_s, [&] {
            file = m_db.backup();
            m_db.remove(u"trials"_s, trialId());
        })) {
        refresh();
        emit changed();
        showResult(this, u"Trial Deleted"_s, u"The backup from before the deletion is:\n"_s + file);
    }
}

void TrialsPage::printLabels()
{
    if (trialId())
        LabelDialog(plotLabels(m_db, trialId(), trialCode()), this).exec();
}

void TrialsPage::exportFieldBook()
{
    if (!trialId())
        return;
    // These names let the file be filled in and imported again.
    QStringList names{u"plot_barcode"_s, u"entry_number"_s, u"designation"_s, u"pedigree"_s, u"is_check"_s, u"rep"_s,
                      u"block"_s, u"range_row"_s, u"pass_col"_s, u"plot_number"_s};
    for (const Trait &t : std::as_const(m_columns))
        names << t.code;
    names << m_grid.extraColumns;
    m_table->exportCsv(trialCode() + u"_fieldbook.csv"_s, names);
}

// ---- AnalysisPage ----

AnalysisPage::AnalysisPage(Database &db) : Page(db)
{
    m_trials = new TrialChooser(db, u"Select one trial, or several (Cmd/Ctrl-click) to combine them:"_s);
    connect(m_trials, &TrialChooser::changed, this, &AnalysisPage::analyse);

    // Choices are remembered, as a program mostly analyses its trials in one way.
    m_terms = new QComboBox;
    m_terms->addItem(u"From the trial design"_s, AnalysisModel::FromDesign);
    m_terms->addItem(u"Lines only (CRD)"_s, AnalysisModel::LinesOnly);
    m_terms->addItem(u"Lines and reps (RCBD)"_s, AnalysisModel::Reps);
    m_terms->addItem(u"Lines, reps and blocks"_s, AnalysisModel::RepsAndBlocks);
    m_correction = new QComboBox;
    m_correction->addItem(u"None"_s, int(FieldCorrection::None));
    m_correction->addItem(u"Ranges and passes"_s, int(FieldCorrection::RangePass));
    m_correction->addItem(u"Ranges, passes and trend"_s, int(FieldCorrection::Trend));
    m_correction->setToolTip(u"Corrects each plot for its place in the field, on top of reps and blocks.\n"
                             u"The trend is a smooth surface, for example for soil or water."_s);
    for (const auto &[box, key] : {std::pair(m_terms, u"analysis/model"_s), std::pair(m_correction, u"analysis/correction"_s)}) {
        box->setCurrentIndex(std::max(0, box->findData(appSettings().value(key, 0).toInt())));
        connect(box, &QComboBox::currentIndexChanged, this, [this, box, key] {
            appSettings().setValue(key, box->currentData().toInt());
            analyse();
        });
    }

    m_entries = new DataTable(u"line_means"_s);
    m_entries->setToolTip(u"Double-click a line to see its profile"_s);
    connect(m_entries, &QTableWidget::cellDoubleClicked, this, [this](int row) { showLineProfile(m_db, m_entries->rowId(row), this); });
    m_traits = new DataTable(u"trait_statistics"_s);
    connect(m_traits, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        const qint64 id = item->data(TraitRole).toLongLong();
        if (id == 0)
            return;
        attempt(this, u"Weight Not Saved"_s, [&] {
            bool ok = false;
            const double weight = item->text().trimmed().toDouble(&ok);
            if (!ok || !std::isfinite(weight))
                throw Error(u"The weight must be a number."_s);
            m_db.save(u"traits"_s, id, {{u"index_weight"_s, weight}});
        });
        // Rebuilding the table now would delete the cell that is still being edited.
        QMetaObject::invokeMethod(this, [this] {
            analyse();
            emit changed();
        }, Qt::QueuedConnection);
    });
    auto *right = new QSplitter(Qt::Vertical);
    auto *upper = new QWidget;
    auto *upperLayout = new QVBoxLayout(upper);
    upperLayout->setContentsMargins(0, 0, 0, 0);
    auto *options = new QHBoxLayout;
    m_heading = new QLabel(u"<b>Line means</b>"_s);
    options->addWidget(m_heading);
    options->addStretch();
    options->addWidget(new QLabel(u"Model:"_s));
    options->addWidget(m_terms);
    options->addWidget(new QLabel(u"Field correction:"_s));
    options->addWidget(m_correction);
    m_percent = new QCheckBox(u"As % of the check mean"_s);
    connect(m_percent, &QCheckBox::toggled, this, &AnalysisPage::analyse);
    options->addWidget(m_percent);
    upperLayout->addLayout(options);
    upperLayout->addWidget(m_entries);
    auto *lower = new QWidget;
    auto *lowerLayout = new QVBoxLayout(lower);
    lowerLayout->addWidget(new QLabel(u"Double-click an index weight to change it; use a "
                                      u"negative weight where low is good (disease, height)."_s));
    lowerLayout->addWidget(m_traits);

    // One trait: analysis of variance, and the field
    m_trait = new QComboBox;
    m_trait->setMinimumWidth(180);
    connect(m_trait, &QComboBox::currentIndexChanged, this, &AnalysisPage::showTrait);
    m_anova = new DataTable(u"anova"_s);
    m_field = new DataTable(u"field_model"_s);
    m_traitNotes = new QLabel;
    m_traitNotes->setWordWrap(true);
    m_traitNotes->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *anova = new QWidget;
    auto *anovaLayout = new QVBoxLayout(anova);
    auto *tables = new QSplitter;
    tables->addWidget(m_anova);
    tables->addWidget(m_field);
    tables->setSizes({450, 600});
    anovaLayout->addWidget(tables, 1);
    auto *anovaBottom = new QHBoxLayout;
    anovaBottom->addWidget(m_traitNotes, 1);
    addButton(anovaBottom, u"Export ANOVA..."_s, [this] { m_anova->exportCsv(u"anova.csv"_s); });
    anovaLayout->addLayout(anovaBottom);

    m_fieldMap = new FieldMap;
    m_mapOf = new QComboBox;
    m_mapOf->addItems({u"Residuals (left over)"_s, u"Field effects (removed)"_s, u"Observed values"_s});
    connect(m_mapOf, &QComboBox::currentIndexChanged, this, &AnalysisPage::drawField);
    m_mapScale = new QLabel;
    m_mapScale->setMinimumWidth(160);
    m_mapScale->setAlignment(Qt::AlignCenter);
    auto *field = new QWidget;
    auto *fieldLayout = new QVBoxLayout(field);
    auto *fieldTop = new QHBoxLayout;
    fieldTop->addWidget(new QLabel(u"Show:"_s));
    fieldTop->addWidget(m_mapOf);
    fieldTop->addWidget(m_mapScale);
    fieldTop->addStretch();
    addButton(fieldTop, u"Zoom Out"_s, [this] { m_fieldMap->zoomBy(1 / 1.4); });
    addButton(fieldTop, u"Zoom In"_s, [this] { m_fieldMap->zoomBy(1.4); });
    addButton(fieldTop, u"Whole Field"_s, [this] { m_fieldMap->fit(); });
    fieldLayout->addLayout(fieldTop);
    fieldLayout->addWidget(m_fieldMap, 1);

    m_below = new QTabWidget;
    m_below->addTab(lower, u"Trait Statistics"_s);
    m_below->addTab(anova, u"ANOVA"_s);
    m_below->addTab(field, u"Field Map"_s);
    auto *corner = new QWidget;
    auto *cornerLayout = new QHBoxLayout(corner);
    cornerLayout->setContentsMargins(0, 0, 0, 2);
    cornerLayout->addWidget(new QLabel(u"Trait:"_s));
    cornerLayout->addWidget(m_trait);
    corner->hide();
    m_below->setCornerWidget(corner);
    connect(m_below, &QTabWidget::currentChanged, this, [this, corner](int tab) {
        corner->setVisible(tab > 0);
        showTrait();
    });
    right->addWidget(upper);
    right->addWidget(m_below);
    right->setStretchFactor(0, 1);
    right->setStretchFactor(1, 1);
    right->setSizes({380, 330});
    auto *splitter = new QSplitter;
    splitter->addWidget(m_trials);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({240, 900});

    m_notes = new QLabel;
    m_notes->setWordWrap(true);
    auto *actions = new QHBoxLayout;
    addButton(actions, u"Advance or Discard Selected..."_s, [this] { advance(); });
    addButton(actions, u"New Trial from Selected..."_s, [this] {
        if (m_entries->selectedIds().isEmpty())
            QMessageBox::information(this, u"New Trial"_s, u"Select lines in the upper table first."_s);
        else
            emit newTrialRequested(m_entries->selectedIds());
    });
    actions->addStretch();
    addButton(actions, u"Export Means..."_s, [this] { m_entries->exportCsv(u"line_means.csv"_s); });
    addButton(actions, u"Export Statistics..."_s, [this] { m_traits->exportCsv(u"trait_statistics.csv"_s); });
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(m_notes);
    layout->addLayout(actions);
}

void AnalysisPage::refresh()
{
    m_trials->refresh();
    analyse();
}

void AnalysisPage::useSubset()
{
    m_trials->useSubset();
}

AnalysisModel AnalysisPage::model()
{
    AnalysisModel model;
    model.terms = AnalysisModel::Terms(m_terms->currentData().toInt());
    model.correction = FieldCorrection(m_correction->currentData().toInt());
    // A field model takes a moment for every trial and trait.
    struct State {
        QElapsedTimer time;
        std::unique_ptr<QProgressDialog> dialog;
    };
    auto state = std::make_shared<State>();
    state->time.start();
    model.progress = [state, this](int done, int total) {
        if (state->time.elapsed() < 1000)
            return true;
        if (!state->dialog) {
            state->dialog = std::make_unique<QProgressDialog>(u"Correcting for the field..."_s, u"Stop"_s, 0, total, this);
            state->dialog->setWindowTitle(u"Analysis"_s);
            state->dialog->setWindowModality(Qt::ApplicationModal);
            state->dialog->setMinimumDuration(0);
            state->dialog->setAutoClose(false);
            state->dialog->show();
        }
        state->dialog->setValue(done);
        QCoreApplication::processEvents();
        return !state->dialog->wasCanceled();
    };
    return model;
}

void AnalysisPage::showTrait()
{
    if (m_below->currentIndex() == 0)
        return; // made when it is looked at
    m_traitAnalysis = {};
    const qint64 trait = m_trait->currentData().toLongLong();
    if (trait)
        attempt(this, u"Analysis Error"_s, [&] {
            m_traitAnalysis = m_db.analyseTrait(m_trials->trials(), trait, m_trials->subsetOnly(), model());
        });
    const TraitAnalysis &a = m_traitAnalysis;
    const auto probability = [](double p) {
        return std::isnan(p) ? QVariant() : p < 0.0001 ? QVariant(u"< 0.0001"_s) : rounded(p, 4);
    };
    const auto stars = [](double p) {
        return p < 0.001 ? u"***"_s : p < 0.01 ? u"**"_s : p < 0.05 ? u"*"_s : std::isnan(p) ? QString() : u"ns"_s;
    };
    const auto number = [](double x) { // sums of squares can be very large or small
        return std::isnan(x) ? QVariant() : x < 1e-9 ? QVariant(u"0"_s) : QVariant(QString::number(x, 'f', std::abs(x) >= 1000 ? 0 : std::abs(x) >= 1 ? 2 : 4));
    };
    Rows rows;
    for (const TraitAnalysis::Row &r : a.anova) {
        rows << QVariantList{rows.size() + 1, r.source, int(r.df), number(r.ss), number(r.ms), rounded(r.f), probability(r.p), stars(r.p)};
    }
    m_anova->setRows({u"Source"_s, u"df"_s, u"Sum of Squares"_s, u"Mean Square"_s, u"F"_s, u"P"_s, u"Signif."_s}, rows);

    rows.clear();
    if (a.field.fitted) {
        rows << QVariantList{1, u"Line (tested)"_s, QVariant(), int(a.field.lineDf), rounded(a.field.f), probability(a.field.p)};
        for (const VarianceComponent &c : a.field.components)
            rows << QVariantList{rows.size() + 1, c.source, number(c.variance), rounded(c.effectiveDf, 1), QVariant(), QVariant()};
    }
    m_field->setRows({u"With Field Correction"_s, u"Variance"_s, u"df (effective)"_s, u"F"_s, u"P"_s}, rows);
    m_field->setVisible(a.field.fitted);

    QStringList notes;
    if (a.field.fitted) {
        const double efficiency = std::pow(a.lsd / a.correctedLsd, 2);
        notes << u"Field correction changes the LSD from %1 to %2, %3."_s
                     .arg(rounded(a.lsd).toString(), rounded(a.correctedLsd).toString(),
                          efficiency < 1.05 ? u"so it hardly helps here"_s
                                            : u"as good as %1 times the reps"_s.arg(QString::number(efficiency, 'f', 1)));
    }
    QStringList far;
    for (const TraitAnalysis::Plot &p : a.plots) {
        if (std::abs(p.standardized) > 3.5)
            far << u"%1 (%2, %3)"_s.arg(p.barcode, p.designation, cellText(p.value));
    }
    if (!far.isEmpty()) {
        notes << u"Check these plots, which are far from what the model expects: %1%2."_s
                     .arg(far.first(std::min<qsizetype>(5, far.size())).join(u", "_s),
                          far.size() > 5 ? u" and %1 more"_s.arg(far.size() - 5) : QString());
    }
    m_traitNotes->setText((notes + a.notes).join(u'\n'));
    drawField();
}

void AnalysisPage::drawField()
{
    const int what = m_mapOf->currentIndex(); // residuals, field effects, values
    const auto valueOf = [what](const TraitAnalysis::Plot &p) { return what == 0 ? p.residual : what == 1 ? p.fieldEffect : p.value; };
    double low = INFINITY, high = -INFINITY;
    for (const TraitAnalysis::Plot &p : std::as_const(m_traitAnalysis.plots)) {
        low = std::min(low, valueOf(p));
        high = std::max(high, valueOf(p));
    }
    if (what < 2) { // around zero
        high = std::max(std::abs(low), std::abs(high));
        low = -high;
    }
    const auto color = [what](double x) { // 0 to 1
        if (what == 2)
            return QColor(int(251 - 121 * x), int(234 - 36 * x), int(158 - 13 * x)); // as in Trials & Plots
        const double strength = std::abs(2 * x - 1);
        return x < 0.5 ? QColor(int(245 - 11 * strength), int(245 - 105 * strength), int(243 - 133 * strength))  // orange: low
                       : QColor(int(245 - 130 * strength), int(245 - 70 * strength), int(243 - 7 * strength)); // blue: high
    };
    const auto text = [](double x) { return QString::number(x, 'f', std::abs(x) >= 1000 ? 0 : std::abs(x) >= 100 ? 1 : 2); };
    QList<FieldMap::Plot> plots;
    int lowRange = INT_MAX, highRange = 0, lowPass = INT_MAX, highPass = 0;
    for (const TraitAnalysis::Plot &p : std::as_const(m_traitAnalysis.plots)) {
        if (p.range < 1 || p.pass < 1)
            continue;
        lowRange = std::min(lowRange, p.range);
        highRange = std::max(highRange, p.range);
        lowPass = std::min(lowPass, p.pass);
        highPass = std::max(highPass, p.pass);
        const QString value = text(valueOf(p));
        FieldMap::Plot plot{p.range, p.pass, p.designation, value, value, {}, {}, std::abs(p.standardized) > 3.5, false};
        plot.tip = u"%1%2\n%3\nObserved: %4\nField effect: %5\nResidual: %6 (%7 SD)\nRange %8, pass %9"_s
                       .arg(p.designation, p.check ? u" (check)"_s : QString(), p.barcode, cellText(p.value), text(p.fieldEffect),
                            text(p.residual), QString::number(p.standardized, 'f', 1), QString::number(p.range), QString::number(p.pass));
        if (high > low)
            plot.color = color((valueOf(p) - low) / (high - low));
        plots << plot;
    }
    if (highRange - lowRange > 5000 || highPass - lowPass > 5000) // not real positions
        plots.clear();
    m_fieldMap->setPlots(plots);
    m_fieldMap->setEmptyText(m_trials->trials().size() > 1 ? u"Select one trial to see its field."_s
                                                           : u"There are no plots with values, ranges and passes to show."_s);
    m_mapScale->setVisible(high > low && !plots.isEmpty());
    m_mapScale->setText(u" %1 to %2 "_s.arg(text(low), text(high)));
    m_mapScale->setStyleSheet(u"color: black; padding: 2px; background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %1, "
                              u"stop:0.5 %2, stop:1 %3)"_s.arg(color(0).name(), color(0.5).name(), color(1).name()));
}

void AnalysisPage::analyse()
{
    const QList<qint64> ids = m_trials->trials();
    const bool done = attempt(this, u"Analysis Error"_s, [&] {
        const Analysis a = m_db.analyse(ids, {}, m_trials->subsetOnly(), model());
        const bool corrected = std::any_of(a.efficiency.cbegin(), a.efficiency.cend(), [](double e) { return !std::isnan(e); });
        static const QStringList adjusted{u"adjusted as the trial design asks"_s, u"not adjusted for reps or blocks"_s,
                                          u"adjusted for reps"_s, u"adjusted for reps and blocks"_s};
        m_heading->setText(u"<b>Line means</b>, %1%2"_s.arg(adjusted[m_terms->currentData().toInt()],
                                                          corrected ? u" and for the field"_s : QString()));
        {
            const QSignalBlocker blocker(m_trait);
            const QVariant before = m_trait->currentData();
            m_trait->clear();
            for (const Trait &t : a.traits)
                m_trait->addItem(t.name, t.id);
            m_trait->setCurrentIndex(std::max(0, m_trait->findData(before)));
        }
        const QList<double> index = selectionIndex(a);
        QList<int> order(a.entries.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](int x, int y) { // missing values last
            return std::isnan(index[y]) ? !std::isnan(index[x]) : index[x] > index[y];
        });

        QList<double> checkMeans;
        for (qsizetype t = 0; t < a.traits.size(); ++t) {
            double sum = 0, n = 0;
            for (const AnalysisEntry &e : a.entries) {
                if (e.check && !std::isnan(e.means[t])) {
                    sum += e.means[t];
                    ++n;
                }
            }
            checkMeans << (n ? sum / n : NAN);
        }

        QStringList headers{u"Rank"_s, u"Designation"_s, u"Check"_s, u"Stage"_s, u"Plots"_s, u"Index"_s};
        for (const Trait &t : a.traits)
            headers << (m_percent->isChecked() ? t.code + u" (% of check)"_s : columnTitle(t));
        Rows rows;
        int rank = 0;
        for (int i : std::as_const(order)) {
            const AnalysisEntry &e = a.entries[i];
            QVariantList row{e.germplasmId, std::isnan(index[i]) ? QVariant() : QVariant(++rank), e.designation,
                             e.check ? u"check"_s : QString(), e.stage, e.plots, rounded(index[i])};
            for (qsizetype t = 0; t < a.traits.size(); ++t)
                row << rounded(m_percent->isChecked() ? 100 * e.means[t] / checkMeans[t] : e.means[t], 1);
            rows << row;
        }
        m_entries->setRows(headers, rows);
        QHash<qint64, const AnalysisEntry *> byId;
        for (const AnalysisEntry &e : a.entries)
            byId.insert(e.germplasmId, &e);
        const QSignalBlocker entriesBlocker(m_entries->model()); // see DataTable::fill
        for (int r = 0; r < m_entries->rowCount(); ++r) {
            const AnalysisEntry &e = *byId[m_entries->rowId(r)];
            for (qsizetype t = 0; t < a.traits.size(); ++t) {
                const double difference = (e.means[t] - checkMeans[t]) * (a.traits[t].weight < 0 ? -1 : 1);
                if (e.check || a.traits[t].weight == 0 || !(std::abs(difference) > a.fits[t].lsd))
                    continue;
                m_entries->item(r, 6 + int(t))->setBackground(difference > 0 ? QColor(60, 170, 80, 90)
                                                                            : QColor(210, 70, 60, 80));
            }
        }

        rows.clear();
        for (qsizetype t = 0; t < a.traits.size(); ++t) {
            const Fit &f = a.fits[t];
            rows << QVariantList{a.traits[t].id, columnTitle(a.traits[t]), a.traits[t].weight, f.count,
                                 rounded(f.mean), rounded(f.min), rounded(f.max), rounded(f.cv, 1), rounded(f.lsd),
                                 rounded(f.heritability), f.p < 0.0001 ? QVariant(u"< 0.0001"_s) : rounded(f.p, 4), f.errorDf > 0 ? QVariant(f.errorDf) : QVariant()};
            if (corrected)
                rows.last() << rounded(a.efficiency[t], 0);
        }
        QStringList statistics{u"Trait"_s, u"Index Weight"_s, ids.size() > 1 ? u"Trial Means"_s : u"Plots"_s, u"Mean"_s,
                           u"Min"_s, u"Max"_s, u"CV (%)"_s, u"LSD 0.05"_s, u"Heritability"_s, u"P (lines)"_s,
                           u"Error df"_s};
        if (corrected)
            statistics << u"Efficiency (%)"_s;
        m_traits->setRows(statistics, rows);
        const QSignalBlocker blocker(m_traits);
        for (int r = 0; r < m_traits->rowCount(); ++r) {
            QTableWidgetItem *item = m_traits->item(r, 1);
            item->setFlags(item->flags() | Qt::ItemIsEditable);
            item->setData(TraitRole, m_traits->rowId(r));
        }

        QStringList notes = m_trials->subsetNotes() + a.notes.first(std::min<qsizetype>(6, a.notes.size()));
        if (a.notes.size() > 6)
            notes << u"... and %1 more notes like these."_s.arg(a.notes.size() - 6);
        if (corrected)
            notes << u"Efficiency: how much the field correction is worth. 150% is as good as 1.5 times the reps; below 100% it does not help."_s;
        if (std::any_of(a.fits.cbegin(), a.fits.cend(), [](const Fit &f) { return f.connected && f.errorDf < 6; }))
            notes << u"Fewer than 6 error degrees of freedom: treat CV, LSD, heritability and P as rough guides only."_s;
        if (!a.entries.isEmpty() && std::none_of(a.entries.cbegin(), a.entries.cend(), [](const auto &e) { return e.check; }))
            notes << u"No checks in this selection, so lines cannot be compared with a check."_s;
        else if (!a.traits.isEmpty())
            notes << u"Green or red: better or worse than the check mean by more than the LSD, for traits with an index weight."_s;
        m_notes->setText(notes.join(u'\n'));
    });
    if (!done) { // results of other trials or another model would mislead
        const QSignalBlocker blocker(m_trait);
        m_trait->clear();
        m_entries->setRows({}, {});
        m_traits->setRows({}, {});
        m_notes->setText(u"There are no results. Select the trials again, or choose another field correction."_s);
    }
    showTrait();
}

void AnalysisPage::advance()
{
    const QList<qint64> ids = m_entries->selectedIds();
    if (ids.isEmpty()) {
        QMessageBox::information(this, u"Advance Lines"_s, u"Select lines in the upper table first."_s);
        return;
    }
    FormDialog dialog(u"Advance or Discard"_s, {
        {u"stage"_s, u"New stage"_s, Field::Choice, {}, QStringList{QString()} + stageNames()},
        {u"status"_s, u"New status"_s, Field::Choice, {}, QStringList{QString()} + statusNames()},
    }, this, u"Applies to %1 selected line(s). Blank fields stay as they are."_s.arg(ids.size()));
    if (dialog.exec() == QDialog::Accepted && attempt(this, u"Save Error"_s, [&] {
            m_db.setStage(ids, dialog.values()[u"stage"_s].toString(), dialog.values()[u"status"_s].toString());
        })) {
        analyse();
        emit changed();
    }
}
