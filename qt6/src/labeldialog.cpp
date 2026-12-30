#include "labeldialog.h"

#include "settings.h"
#include "widgets.h"

#include <QCheckBox>
#include <QCollator>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

const QString designGroup = u"labelDesigns"_s;
const QString lastGroup = u"lastLabelDesign"_s;
const QString lastTableGroup = u"lastTableLabelDesigns"_s;

const QStringList &placeNames()
{
    static const QStringList names{u"Top left"_s, u"Top center"_s, u"Top right"_s, u"Middle left"_s, u"Center"_s,
                                   u"Middle right"_s, u"Bottom left"_s, u"Bottom center"_s, u"Bottom right"_s};
    return names;
}

} // namespace

LabelSource plotLabels(Database &db, qint64 trialId, const QString &trialCode)
{
    LabelSource source;
    source.title = trialId ? u"Labels for "_s + trialCode : u"Labels for %1 Plots from Search"_s.arg(db.subset().plots);
    source.name = trialCode;
    source.orders = {u"Range, then pass"_s, u"Plot number"_s, u"Entry, then rep"_s};
    source.load = [&db, trialId](int order) { return db.labelData(trialId, Database::PlotOrder(order)); };
    return source;
}

LabelSource rowLabels(Database &db, const UserTable &table, const QList<qint64> &ids)
{
    LabelSource source;
    source.title = (ids.size() == 1 ? u"Label for 1 Row of "_s : u"Labels for %1 Rows of "_s.arg(ids.size())) + table.name;
    source.name = table.name;
    static const QRegularExpression forbidden(u"[\\\\/:*?\"<>|]"_s);
    source.name.replace(forbidden, u"_"_s);
    source.table = table.name;
    source.orders = {u"As in the table"_s};
    QStringList names;
    QList<int> shown; // the key columns, then the first others
    for (const UserColumn &c : table.columns) {
        names << c.name;
        source.orders << u"By "_s + c.name;
        if (c.key)
            shown << int(names.size()) - 1;
    }
    for (int i = 0; i < names.size() && shown.size() < 4; ++i) {
        if (!shown.contains(i))
            shown << i;
    }
    source.standard.lines.clear();
    for (qsizetype i = 0; i < std::min<qsizetype>(4, shown.size()); ++i) {
        const QString field = u'{' + names[shown[i]] + u'}';
        source.standard.lines << (i == 0 ? LabelLine{field, 11, true} : LabelLine{names[shown[i]] + u": "_s + field, 8});
    }
    source.standard.codeField = shown.isEmpty() ? QString() : names[shown[0]];
    source.load = [&db, table, names, ids](int order) {
        QHash<qint64, QVariantList> rows;
        const QSet<qint64> wanted(ids.cbegin(), ids.cend());
        db.userRows(table, [&](const QVariantList &row) {
            if (wanted.contains(row[0].toLongLong()))
                rows.insert(row[0].toLongLong(), row.sliced(1));
        });
        Table data;
        data.columns = names;
        for (const qint64 id : ids) {
            if (rows.contains(id))
                data.rows << rows[id];
        }
        if (order > 0) {
            QCollator collator{QLocale(QLocale::English)}; // 2 before 10
            collator.setNumericMode(true);
            collator.setCaseSensitivity(Qt::CaseInsensitive);
            std::stable_sort(data.rows.begin(), data.rows.end(), [&, c = order - 1](const QVariantList &a, const QVariantList &b) {
                const bool numbers = a[c].typeId() != QMetaType::QString && b[c].typeId() != QMetaType::QString && a[c].isValid() && b[c].isValid();
                return numbers ? a[c].toDouble() < b[c].toDouble() : collator.compare(cellText(a[c]), cellText(b[c])) < 0;
            });
        }
        return data;
    };
    return source;
}

LabelDialog::LabelDialog(const LabelSource &source, QWidget *parent) : QDialog(parent), m_source(source)
{
    setWindowTitle(m_source.title);
    resize(1120, 760);

    m_delay = new QTimer(this);
    m_delay->setSingleShot(true);
    m_delay->setInterval(350);
    connect(m_delay, &QTimer::timeout, this, &LabelDialog::updatePreview);
    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_process, &QProcess::finished, this, &LabelDialog::showPreview);

    const auto length = [this](double maximum = 2000) {
        auto *box = new QDoubleSpinBox;
        box->setRange(0, maximum);
        box->setKeyboardTracking(false);
        connect(box, &QDoubleSpinBox::valueChanged, this, &LabelDialog::changed);
        return box;
    };
    const auto count = [this](int low, int high) {
        auto *box = new QSpinBox;
        box->setRange(low, high);
        box->setKeyboardTracking(false);
        connect(box, &QSpinBox::valueChanged, this, &LabelDialog::changed);
        return box;
    };
    const auto pair = [](QWidget *a, const QString &between, QWidget *b) {
        auto *row = new QHBoxLayout;
        row->addWidget(a, 1);
        row->addWidget(new QLabel(between));
        row->addWidget(b, 1);
        return row;
    };

    // Saved designs
    m_design = new QComboBox;
    connect(m_design, &QComboBox::activated, this, [this] {
        const QString name = m_design->currentData().toString();
        showDesign(name.isEmpty() ? m_source.standard
                                  : LabelDesign::fromJson(savedChoices(designGroup)[name].toObject()));
    });
    auto *saveDesignButton = new QPushButton(u"Save Design..."_s);
    connect(saveDesignButton, &QPushButton::clicked, this, &LabelDialog::saveDesign);
    m_deleteDesign = new QPushButton(u"Delete"_s);
    connect(m_deleteDesign, &QPushButton::clicked, this, &LabelDialog::deleteDesign);
    auto *designRow = new QHBoxLayout;
    designRow->addWidget(new QLabel(u"Design:"_s));
    designRow->addWidget(m_design, 1);
    designRow->addWidget(saveDesignButton);
    designRow->addWidget(m_deleteDesign);

    // Size
    m_size = new QComboBox;
    for (const LabelDesign &d : labelSizes())
        m_size->addItem(d.sizeName);
    m_size->addItem(u"Custom size"_s);
    connect(m_size, &QComboBox::activated, this, [this](int index) {
        if (index >= labelSizes().size()) {
            m_sizeName.clear();
            return;
        }
        // The content stays; codes are made to fit.
        LabelDesign d = design();
        LabelDesign chosen = labelSizes()[index];
        d.setMetric(chosen.metric);
        chosen.lines = d.lines;
        chosen.textAuto = d.textAuto;
        chosen.textPlace = d.textPlace;
        chosen.textWidth = d.textWidth;
        chosen.insetTop = d.insetTop;
        chosen.insetBottom = d.insetBottom;
        chosen.insetLeft = d.insetLeft;
        chosen.insetRight = d.insetRight;
        chosen.outline = d.outline;
        chosen.qr = d.qr;
        chosen.bars = d.bars;
        chosen.codeField = d.codeField;
        chosen.barHeight = std::min(d.barHeight, chosen.height * 0.35);
        chosen.barWidth = d.barWidth > chosen.innerWidth() ? 0 : d.barWidth;
        chosen.qrSize = std::max(0.0, std::min((chosen.innerHeight() - (chosen.bars ? chosen.barHeight : 0)) * 0.75,
                                               chosen.innerWidth() * 0.4));
        chosen.qrPlace = d.qrPlace;
        chosen.barPlace = d.barPlace;
        try {
            chosen.check();
        } catch (const Error &) { // moved too far for this size
            for (LabelPlace *place : {&chosen.qrPlace, &chosen.barPlace, &chosen.textPlace})
                place->moveRight = place->moveDown = 0;
        }
        showDesign(chosen);
    });
    m_unit = new QComboBox;
    m_unit->addItems({u"inches"_s, u"mm"_s});
    connect(m_unit, &QComboBox::activated, this, [this](int index) {
        LabelDesign d = design();
        d.metric = index == 0; // the numbers are still in the other unit
        d.setMetric(index == 1);
        showDesign(d);
    });
    m_medium = new QComboBox;
    m_medium->addItems({u"Sheet with several labels"_s, u"Roll, one label at a time"_s});
    connect(m_medium, &QComboBox::activated, this, &LabelDialog::changed);
    m_width = length();
    m_height = length();
    m_insetTop = length();
    m_insetBottom = length();
    m_insetLeft = length();
    m_insetRight = length();
    m_pageWidth = length();
    m_pageHeight = length();
    m_marginTop = length();
    m_marginLeft = length();
    m_gapX = length();
    m_gapY = length();
    m_columns = count(1, 100);
    m_rows = count(1, 200);

    auto *sizeBox = new QGroupBox(u"Size"_s);
    auto *sizeForm = new QFormLayout;
    sizeForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    sizeForm->addRow(u"Labels:"_s, m_size);
    sizeForm->addRow(u"Width × height:"_s, pair(m_width, u"×"_s, m_height));
    sizeForm->addRow(u"Unit:"_s, m_unit);
    sizeForm->addRow(u"Label margin top, bottom:"_s, pair(m_insetTop, u","_s, m_insetBottom));
    sizeForm->addRow(u"Label margin left, right:"_s, pair(m_insetLeft, u","_s, m_insetRight));
    for (QWidget *box : {m_insetTop, m_insetBottom, m_insetLeft, m_insetRight})
        box->setToolTip(u"Blank space between this edge of each label and its text and codes."_s);
    sizeForm->addRow(u"Printed on:"_s, m_medium);
    m_sheetOptions = new QWidget;
    auto *sheetForm = new QFormLayout(m_sheetOptions);
    sheetForm->setContentsMargins(0, 0, 0, 0);
    sheetForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    sheetForm->addRow(u"Page width × height:"_s, pair(m_pageWidth, u"×"_s, m_pageHeight));
    sheetForm->addRow(u"Labels across × down:"_s, pair(m_columns, u"×"_s, m_rows));
    sheetForm->addRow(u"Page margin top, left:"_s, pair(m_marginTop, u","_s, m_marginLeft));
    sheetForm->addRow(u"Gap across, down:"_s, pair(m_gapX, u","_s, m_gapY));
    auto *sizeLayout = new QVBoxLayout(sizeBox);
    sizeLayout->addLayout(sizeForm);
    sizeLayout->addWidget(m_sheetOptions);

    // Text
    auto *textBox = new QGroupBox(u"Text on the label"_s);
    m_lines = new QTableWidget(0, 4);
    m_lines->setHorizontalHeaderLabels({u"Line (names in braces are filled in)"_s, u"Points"_s, u"Bold"_s, u"Align"_s});
    m_lines->verticalHeader()->hide();
    m_lines->verticalHeader()->setDefaultSectionSize(28);
    m_lines->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_lines->setColumnWidth(1, 70);
    m_lines->setColumnWidth(2, 45);
    m_lines->setColumnWidth(3, 85);
    m_lines->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_lines->setSelectionMode(QAbstractItemView::SingleSelection);
    m_lines->setMinimumHeight(180);
    connect(m_lines, &QTableWidget::itemChanged, this, &LabelDialog::changed);
    auto *lineButtons = new QHBoxLayout;
    auto *fieldButton = new QPushButton(u"Insert Field"_s);
    auto *fieldMenu = new QMenu(fieldButton);
    connect(fieldMenu, &QMenu::aboutToShow, this, [this, fieldMenu] {
        fieldMenu->clear();
        for (qsizetype c = 0; c < m_data.columns.size(); ++c) {
            const QString name = m_data.columns[c];
            const QString value = m_data.rows.isEmpty() ? QString() : cellText(m_data.rows[0][c]).left(30);
            fieldMenu->addAction(value.isEmpty() ? name : u"%1   (%2)"_s.arg(name, value), this,
                                 [this, name] { insertField(name); });
        }
    });
    fieldButton->setMenu(fieldMenu);
    lineButtons->addWidget(fieldButton);
    const auto lineButton = [&](const QString &text, auto action) {
        auto *button = new QPushButton(text);
        connect(button, &QPushButton::clicked, this, action);
        lineButtons->addWidget(button);
    };
    lineButton(u"Add Line"_s, [this] {
        addLine({u""_s, 8});
        m_lines->selectRow(m_lines->rowCount() - 1);
        changed();
    });
    lineButton(u"Remove"_s, [this] {
        if (m_lines->currentRow() >= 0)
            m_lines->removeRow(m_lines->currentRow());
        changed();
    });
    lineButton(u"Up"_s, [this] { moveLine(-1); });
    lineButton(u"Down"_s, [this] { moveLine(1); });
    auto *textLayout = new QVBoxLayout(textBox);
    textLayout->addWidget(m_lines);
    textLayout->addLayout(lineButtons);
    m_textPlace = new QComboBox;
    m_textPlace->addItem(u"Automatic (largest free space)"_s);
    m_textPlace->addItems(placeNames());
    m_textPlace->setToolTip(u"The text stays between the margins and does not cover the codes."_s);
    connect(m_textPlace, &QComboBox::activated, this, &LabelDialog::changed);
    m_textRight = length();
    m_textDown = length();
    for (QDoubleSpinBox *box : {m_textRight, m_textDown}) {
        box->setMinimum(-2000);
        box->setToolTip(u"Moves the text from the chosen position. Negative numbers move it left or up."_s);
    }
    m_textWidth = length();
    m_textWidth->setSpecialValueText(u"Automatic"_s); // shown for 0
    m_textWidth->setToolTip(u"Longer lines are made smaller to fit. Left, center and right lines are lined up in this width."_s);
    auto *textForm = new QFormLayout;
    textForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    textForm->addRow(u"Text position:"_s, m_textPlace);
    textForm->addRow(u"Move text right, down:"_s, pair(m_textRight, u","_s, m_textDown));
    textForm->addRow(u"Text width:"_s, m_textWidth);
    textLayout->addLayout(textForm);

    // Codes
    auto *codeBox = new QGroupBox(u"Barcode"_s);
    m_qr = new QCheckBox(u"QR code, size:"_s);
    m_bars = new QCheckBox(u"Code 128 bars, height:"_s);
    m_outline = new QCheckBox(u"Print an outline around each label"_s);
    for (QCheckBox *box : {m_qr, m_bars, m_outline})
        connect(box, &QCheckBox::toggled, this, &LabelDialog::changed);
    m_qrSize = length();
    m_barHeight = length();
    m_barWidth = length();
    m_barWidth->setSpecialValueText(u"Full width"_s); // shown for 0
    m_barWidth->setToolTip(u"Width of the whole barcode. 0 uses all the space between the margins."_s);
    m_qrPlace = new QComboBox;
    m_barPlace = new QComboBox;
    for (QComboBox *box : {m_qrPlace, m_barPlace}) {
        box->addItems(placeNames());
        connect(box, &QComboBox::activated, this, &LabelDialog::changed);
    }
    m_qrRight = length();
    m_qrDown = length();
    m_barRight = length();
    m_barDown = length();
    for (QDoubleSpinBox *box : {m_qrRight, m_qrDown, m_barRight, m_barDown}) {
        box->setMinimum(-2000);
        box->setToolTip(u"Moves the code from the chosen position. Negative numbers move it left or up."_s);
    }
    m_codeField = new QComboBox;
    connect(m_codeField, &QComboBox::activated, this, &LabelDialog::changed);
    auto *codeForm = new QFormLayout(codeBox);
    codeForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    codeForm->addRow(u"Contains:"_s, m_codeField);
    codeForm->addRow(m_qr, m_qrSize);
    codeForm->addRow(u"QR code position:"_s, m_qrPlace);
    codeForm->addRow(u"Move QR code right, down:"_s, pair(m_qrRight, u","_s, m_qrDown));
    codeForm->addRow(m_bars, m_barHeight);
    codeForm->addRow(u"Code 128 width:"_s, m_barWidth);
    codeForm->addRow(u"Code 128 position:"_s, m_barPlace);
    codeForm->addRow(u"Move Code 128 right, down:"_s, pair(m_barRight, u","_s, m_barDown));
    codeForm->addRow(m_outline);

    // Printing
    auto *printBox = new QGroupBox(u"Printing"_s);
    m_order = new QComboBox;
    m_order->addItems(m_source.orders);
    m_order->setMaxVisibleItems(25);
    m_order->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    connect(m_order, &QComboBox::activated, this, [this] {
        loadData();
        changed();
    });
    m_copies = count(1, 100);
    m_skip = count(0, 10000);
    m_skip->setToolTip(u"For a sheet that was partly used before."_s);
    auto *printForm = new QFormLayout(printBox);
    printForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    printForm->addRow(u"Order:"_s, m_order);
    printForm->addRow(u"Copies of each label:"_s, m_copies);
    printForm->addRow(u"Positions to skip on the first sheet:"_s, m_skip);

    auto *options = new QWidget;
    auto *optionsLayout = new QVBoxLayout(options);
    optionsLayout->setContentsMargins(0, 0, 6, 0);
    for (QWidget *box : {sizeBox, textBox, codeBox, printBox})
        optionsLayout->addWidget(box);
    optionsLayout->addStretch();
    auto *scroll = new QScrollArea;
    scroll->setWidget(options);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    // Preview
    m_previewKind = new QComboBox;
    m_previewKind->addItems({u"One label"_s, u"First page"_s});
    connect(m_previewKind, &QComboBox::activated, this, &LabelDialog::changed);
    m_preview = new QLabel;
    m_preview->setAlignment(Qt::AlignCenter);
    m_previewArea = new QScrollArea;
    m_previewArea->setWidget(m_preview);
    m_previewArea->setWidgetResizable(true);
    m_previewArea->setStyleSheet(u"QScrollArea, QScrollArea > QWidget > QWidget { background: #9a9a9a; }"_s);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    auto *previewTop = new QHBoxLayout;
    previewTop->addWidget(new QLabel(u"Preview:"_s));
    previewTop->addWidget(m_previewKind);
    previewTop->addStretch();
    auto *previewLayout = new QVBoxLayout;
    previewLayout->addLayout(previewTop);
    previewLayout->addWidget(m_previewArea, 1);
    previewLayout->addWidget(m_status);

    auto *middle = new QHBoxLayout;
    middle->addWidget(scroll, 1);
    middle->addLayout(previewLayout, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    m_create = buttons->addButton(u"Create Labels..."_s, QDialogButtonBox::ActionRole);
    connect(m_create, &QPushButton::clicked, this, &LabelDialog::createLabels);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(designRow);
    layout->addLayout(middle, 1);
    layout->addWidget(buttons);

    for (QPushButton *button : findChildren<QPushButton *>())
        button->setAutoDefault(false); // Enter in a number field should only accept the number

    loadData();
    const QJsonObject last = m_source.table.isEmpty() ? savedChoices(lastGroup) : savedChoices(lastTableGroup)[m_source.table].toObject();
    listDesigns(last[u"name"_s].toString());
    showDesign(last.contains(u"design"_s) ? LabelDesign::fromJson(last[u"design"_s].toObject())
                                          : m_source.standard);
}

void LabelDialog::loadData()
{
    m_data = {};
    attempt(this, u"Label Error"_s, [this] {
        m_data = m_source.load(m_order->currentIndex());
    });
}

void LabelDialog::showDesign(const LabelDesign &d)
{
    m_loading = true;
    m_sizeName = d.sizeName;
    m_unit->setCurrentIndex(d.metric ? 1 : 0);
    const std::pair<QDoubleSpinBox *, double> lengths[]{
        {m_width, d.width}, {m_height, d.height}, {m_pageWidth, d.pageWidth}, {m_pageHeight, d.pageHeight},
        {m_marginTop, d.marginTop}, {m_marginLeft, d.marginLeft}, {m_gapX, d.gapX}, {m_gapY, d.gapY},
        {m_insetTop, d.insetTop}, {m_insetBottom, d.insetBottom}, {m_insetLeft, d.insetLeft},
        {m_insetRight, d.insetRight}, {m_qrSize, d.qrSize}, {m_barHeight, d.barHeight}, {m_barWidth, d.barWidth},
        {m_qrRight, d.qrPlace.moveRight}, {m_qrDown, d.qrPlace.moveDown}, {m_barRight, d.barPlace.moveRight},
        {m_barDown, d.barPlace.moveDown}, {m_textRight, d.textPlace.moveRight}, {m_textDown, d.textPlace.moveDown},
        {m_textWidth, d.textWidth}};
    for (const auto &[box, value] : lengths) {
        box->setDecimals(d.metric ? 2 : 4);
        box->setSingleStep(d.metric ? 1 : 0.05);
        box->setValue(value);
    }
    m_medium->setCurrentIndex(d.sheet ? 0 : 1);
    m_columns->setValue(d.columns);
    m_rows->setValue(d.rows);
    m_lines->setRowCount(0);
    for (const LabelLine &line : d.lines)
        addLine(line);
    m_qr->setChecked(d.qr);
    m_bars->setChecked(d.bars);
    m_qrPlace->setCurrentIndex(d.qrPlace.down * 3 + d.qrPlace.across);
    m_barPlace->setCurrentIndex(d.barPlace.down * 3 + d.barPlace.across);
    m_textPlace->setCurrentIndex(d.textAuto ? 0 : 1 + d.textPlace.down * 3 + d.textPlace.across);
    m_outline->setChecked(d.outline);
    m_codeField->clear();
    m_codeField->addItems(m_data.columns);
    m_codeField->setCurrentIndex(std::max(0, m_codeField->findText(d.codeField)));
    m_loading = false;
    changed();
}

LabelDesign LabelDialog::design() const
{
    LabelDesign d;
    d.sizeName = m_sizeName;
    d.metric = m_unit->currentIndex() == 1;
    d.width = m_width->value();
    d.height = m_height->value();
    d.sheet = m_medium->currentIndex() == 0;
    d.pageWidth = m_pageWidth->value();
    d.pageHeight = m_pageHeight->value();
    d.marginTop = m_marginTop->value();
    d.marginLeft = m_marginLeft->value();
    d.gapX = m_gapX->value();
    d.gapY = m_gapY->value();
    d.columns = m_columns->value();
    d.rows = m_rows->value();
    d.insetTop = m_insetTop->value();
    d.insetBottom = m_insetBottom->value();
    d.insetLeft = m_insetLeft->value();
    d.insetRight = m_insetRight->value();
    d.outline = m_outline->isChecked();
    d.qr = m_qr->isChecked();
    d.qrSize = m_qrSize->value();
    d.bars = m_bars->isChecked();
    d.barHeight = m_barHeight->value();
    d.barWidth = m_barWidth->value();
    d.qrPlace = {m_qrPlace->currentIndex() % 3, m_qrPlace->currentIndex() / 3, m_qrRight->value(), m_qrDown->value()};
    d.barPlace = {m_barPlace->currentIndex() % 3, m_barPlace->currentIndex() / 3, m_barRight->value(),
                  m_barDown->value()};
    d.textAuto = m_textPlace->currentIndex() <= 0;
    const int textPlace = std::max(0, m_textPlace->currentIndex() - 1);
    d.textPlace = {textPlace % 3, textPlace / 3, m_textRight->value(), m_textDown->value()};
    d.textWidth = m_textWidth->value();
    d.codeField = m_codeField->currentText();
    for (int r = 0; r < m_lines->rowCount(); ++r) {
        d.lines << LabelLine{m_lines->item(r, 0)->text(),
                             static_cast<QDoubleSpinBox *>(m_lines->cellWidget(r, 1))->value(),
                             m_lines->item(r, 2)->checkState() == Qt::Checked,
                             static_cast<QComboBox *>(m_lines->cellWidget(r, 3))->currentData().toString()};
    }
    return d;
}

void LabelDialog::addLine(const LabelLine &line)
{
    const QSignalBlocker blocker(m_lines);
    const int row = m_lines->rowCount();
    m_lines->insertRow(row);
    auto *text = new QTableWidgetItem(line.text);
    text->setToolTip(u"For example: Entry {entry_number} | Rep {rep}\n"
                     u"Parts separated by \" | \" are left out when their fields are blank."_s);
    m_lines->setItem(row, 0, text);
    auto *size = new QDoubleSpinBox;
    size->setRange(3, 200);
    size->setDecimals(1);
    size->setValue(line.size);
    connect(size, &QDoubleSpinBox::valueChanged, this, &LabelDialog::changed);
    m_lines->setCellWidget(row, 1, size);
    auto *bold = new QTableWidgetItem;
    bold->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    bold->setCheckState(line.bold ? Qt::Checked : Qt::Unchecked);
    m_lines->setItem(row, 2, bold);
    auto *align = new QComboBox;
    align->addItem(u"Left"_s, u"left"_s);
    align->addItem(u"Center"_s, u"center"_s);
    align->addItem(u"Right"_s, u"right"_s);
    align->setCurrentIndex(std::max(0, align->findData(line.align)));
    connect(align, &QComboBox::activated, this, &LabelDialog::changed);
    m_lines->setCellWidget(row, 3, align);
}

void LabelDialog::moveLine(int step)
{
    const int row = m_lines->currentRow();
    LabelDesign d = design();
    if (row < 0 || row + step < 0 || row + step >= d.lines.size())
        return;
    d.lines.move(row, row + step);
    showDesign(d);
    m_lines->selectRow(row + step);
}

void LabelDialog::insertField(const QString &field)
{
    int row = m_lines->currentRow();
    if (row < 0) {
        addLine({});
        row = m_lines->rowCount() - 1;
        m_lines->selectRow(row);
    }
    QTableWidgetItem *item = m_lines->item(row, 0);
    const QString text = item->text();
    item->setText(text + (text.isEmpty() || text.endsWith(u' ') ? u""_s : u" "_s) + u'{' + field + u'}');
    changed();
}

void LabelDialog::changed()
{
    if (m_loading)
        return;
    // A size that was changed by hand is no longer the named one.
    LabelDesign now = design();
    int index = -1;
    for (int i = 0; i < labelSizes().size(); ++i) {
        const LabelDesign &s = labelSizes()[i];
        const auto same = [](double a, double b) { return std::abs(a - b) < 0.0002; };
        if (s.sizeName == now.sizeName && s.metric == now.metric && s.sheet == now.sheet && same(s.width, now.width)
            && same(s.height, now.height)
            && (!s.sheet || (same(s.pageWidth, now.pageWidth) && same(s.pageHeight, now.pageHeight)
                             && same(s.marginTop, now.marginTop) && same(s.marginLeft, now.marginLeft)
                             && same(s.gapX, now.gapX) && same(s.gapY, now.gapY) && s.columns == now.columns
                             && s.rows == now.rows)))
            index = i;
    }
    m_size->setCurrentIndex(index >= 0 ? index : m_size->count() - 1);
    m_sheetOptions->setEnabled(now.sheet);
    m_skip->setEnabled(now.sheet);
    m_previewKind->setEnabled(now.sheet);
    m_textRight->setEnabled(!now.textAuto);
    m_textDown->setEnabled(!now.textAuto);
    for (QWidget *box : std::initializer_list<QWidget *>{m_qrSize, m_qrPlace, m_qrRight, m_qrDown})
        box->setEnabled(now.qr);
    for (QWidget *box : std::initializer_list<QWidget *>{m_barHeight, m_barWidth, m_barPlace, m_barRight, m_barDown})
        box->setEnabled(now.bars);
    m_deleteDesign->setEnabled(!m_design->currentData().toString().isEmpty());

    QString problem;
    try {
        now.check();
    } catch (const Error &e) {
        problem = e.message();
    }
    m_create->setEnabled(problem.isEmpty() && !m_data.rows.isEmpty());
    if (!problem.isEmpty()) {
        m_delay->stop();
        m_preview->clear();
        m_status->setText(u"<b>%1</b>"_s.arg(problem.toHtmlEscaped()));
        return;
    }
    const int skip = now.sheet ? m_skip->value() : 0;
    const qsizetype labels = m_data.rows.size() * m_copies->value();
    const qsizetype pages = (labels + skip + now.perPage() - 1) / now.perPage();
    QString status = now.sheet ? u"Labels: %1, pages: %2."_s.arg(labels).arg(pages) : u"Labels: %1."_s.arg(labels);
    if (const QStringList unknown = unknownFields(now, m_data.columns); !unknown.isEmpty())
        status += u" <b>Not known, so left blank: %1.</b>"_s.arg(unknown.join(u", "_s).toHtmlEscaped());
    if (!now.lines.isEmpty() && now.layout().text.height() * (now.metric ? 1 : 25.4) < 2)
        status += u" <b>The codes leave no room for the text.</b>"_s;
    if (const qsizetype column = m_data.columns.indexOf(now.codeField); now.bars && column >= 0) {
        double thinnest = 1;
        for (const QList<QVariant> &row : std::as_const(m_data.rows)) {
            if (const QString code = cellText(row[column]); !code.isEmpty())
                thinnest = std::min(thinnest, thinnestBar(now, code));
        }
        if (thinnest < 0.19) // 7.5 mil, the usual limit of ordinary scanners
            status += u" <b>The thinnest Code 128 bars are about %1 mm; many scanners need 0.19 mm. "
                      u"A wider barcode or shorter text is safer.</b>"_s.arg(thinnest, 0, 'f', 2);
    }
    m_status->setText(status);
    m_delay->start();
}

void LabelDialog::updatePreview()
{
    if (m_process->state() != QProcess::NotRunning) {
        m_previewAgain = true;
        return;
    }
    if (m_data.rows.isEmpty())
        return;
    LabelDesign d = design();
    Table data = m_data;
    int skip = m_skip->value(), copies = m_copies->value();
    if (!d.sheet || m_previewKind->currentIndex() == 0) {
        d.sheet = false;
        skip = 0;
        copies = 1;
    }
    data.rows = data.rows.first(std::min<qsizetype>(data.rows.size(), d.perPage()));
    try {
        const LabelFiles files(d, m_source.name, data, m_folder.filePath(u"preview.pdf"_s), copies, skip);
        for (const auto &[path, text] : {std::pair(files.script, files.scriptText), std::pair(files.data, files.dataText)}) {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size())
                throw Error(u"Cannot write %1"_s.arg(path));
        }
        const double inches = std::max(d.sheet ? d.pageWidth : d.width, d.sheet ? d.pageHeight : d.height)
            / (d.metric ? 25.4 : 1);
        const int resolution = std::clamp(int(1400 / inches), 72, 600);
        QStringList arguments = typstArguments(files.script, m_folder.filePath(u"preview.png"_s));
        arguments << u"--pages"_s << u"1"_s << u"--ppi"_s << QString::number(resolution);
        m_process->start(findTypst(), arguments);
    } catch (const Error &e) {
        m_preview->setText(e.message());
    }
}

void LabelDialog::showPreview()
{
    if (m_previewAgain) {
        m_previewAgain = false;
        updatePreview();
        return;
    }
    if (m_process->exitStatus() != QProcess::NormalExit || m_process->exitCode() != 0) {
        m_preview->setText(u"Typst could not make the preview:\n"_s
                           + QString::fromUtf8(m_process->readAll()).trimmed().left(1500));
        return;
    }
    m_process->readAll();
    QPixmap image(m_folder.filePath(u"preview.png"_s));
    const qreal ratio = devicePixelRatioF();
    const QSize space = (m_previewArea->viewport()->size() - QSize(24, 24)) * ratio;
    image = image.scaled(space, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    image.setDevicePixelRatio(ratio);
    m_preview->setPixmap(image);
}

void LabelDialog::listDesigns(const QString &current)
{
    m_design->clear();
    m_design->addItem(u"Standard"_s, QString());
    for (const QString &name : savedChoices(designGroup).keys())
        m_design->addItem(name, name);
    m_design->setCurrentIndex(std::max(0, m_design->findData(current)));
}

void LabelDialog::saveDesign()
{
    bool ok = false;
    const QString current = m_design->currentData().toString();
    const QString name = QInputDialog::getText(this, u"Save Design"_s, u"Name of the design:"_s, QLineEdit::Normal,
                                               current, &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    QJsonObject saved = savedChoices(designGroup);
    if (saved.contains(name) && name != current
        && QMessageBox::question(this, u"Save Design"_s, u"Replace the design \"%1\"?"_s.arg(name)) != QMessageBox::Yes)
        return;
    saved.insert(name, design().toJson());
    saveChoices(designGroup, saved);
    listDesigns(name);
    changed();
}

void LabelDialog::deleteDesign()
{
    const QString name = m_design->currentData().toString();
    if (name.isEmpty()
        || QMessageBox::question(this, u"Delete Design"_s, u"Delete the design \"%1\"?"_s.arg(name)) != QMessageBox::Yes)
        return;
    QJsonObject saved = savedChoices(designGroup);
    saved.remove(name);
    saveChoices(designGroup, saved);
    listDesigns({});
    changed();
}

void LabelDialog::createLabels()
{
    const QString folder = appSettings().value(u"labelFolder"_s).toString();
    QString pdf = QFileDialog::getSaveFileName(
        this, u"Create Labels"_s, (folder.isEmpty() ? QString() : folder + u'/') + m_source.name + u"_labels.pdf"_s,
        u"PDF Files (*.pdf)"_s);
    if (pdf.isEmpty())
        return;
    if (!pdf.endsWith(".pdf"_L1, Qt::CaseInsensitive))
        pdf += u".pdf"_s;
    const LabelDesign d = design();
    std::optional<LabelFiles> files;
    if (!attempt(this, u"Label Error"_s, [&] {
            files.emplace(d, m_source.name, m_data, pdf, m_copies->value(), d.sheet ? m_skip->value() : 0);
        }))
        return;
    if (const QStringList old = files->changedFiles(); !old.isEmpty()
        && QMessageBox::warning(this, u"Create Labels"_s,
                                u"These files are already there with other content, perhaps with changes you made:\n\n%1\n\n"
                                u"Replace them?"_s.arg(old.join(u'\n')),
                                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    if (!attempt(this, u"Label Error"_s, [&] { files->write(); }))
        return;
    appSettings().setValue(u"labelFolder"_s, QFileInfo(pdf).absolutePath());
    const QJsonObject used{{u"name"_s, m_design->currentData().toString()}, {u"design"_s, d.toJson()}};
    if (m_source.table.isEmpty()) {
        saveChoices(lastGroup, used);
    } else {
        QJsonObject tables = savedChoices(lastTableGroup);
        tables.insert(m_source.table, used);
        saveChoices(lastTableGroup, tables);
    }
    QMessageBox box(QMessageBox::Information, u"Labels Created"_s,
                    u"Saved in %1:\n\n%2 (the labels)\n%3 (the Typst script)\n%4 (the data)\n\n"
                    u"To change something later, edit the script or the data, then run in that folder:\n"
                    u"typst compile \"%3\""_s
                        .arg(QFileInfo(pdf).absolutePath(), QFileInfo(files->pdf).fileName(),
                             QFileInfo(files->script).fileName(), QFileInfo(files->data).fileName()),
                    QMessageBox::Ok, this);
    box.setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *open = box.addButton(u"Open PDF"_s, QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == open)
        QDesktopServices::openUrl(QUrl::fromLocalFile(files->pdf));
}
