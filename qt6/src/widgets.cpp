#include "widgets.h"

#include "filter.h"
#include "settings.h"

#include <QVBoxLayout>
#include <QScrollArea>
#include <QMimeData>
#include <QDropEvent>
#include <QFileInfo>
#include <QPdfWriter>
#include <QTextDocument>
#include <QTextDocumentWriter>
#include <QUrl>
#include <QTextFrame>
#include <QTextTable>
#include <QApplication>
#include <QCollator>
#include <QComboBox>
#include <QCompleter>
#include <QDate>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

using namespace Qt::StringLiterals;

bool attempt(QWidget *parent, const QString &errorTitle, const std::function<void()> &action)
{
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    try {
        action();
    } catch (const std::exception &e) {
        error = QString::fromUtf8(e.what());
        if (error.isEmpty())
            error = u"Unknown error"_s;
    }
    QApplication::restoreOverrideCursor();
    if (!error.isEmpty())
        QMessageBox::critical(parent, errorTitle, error);
    return error.isEmpty();
}

void showResult(QWidget *parent, const QString &title, const QString &text, const QStringList &warnings)
{
    QMessageBox box(warnings.isEmpty() ? QMessageBox::Information : QMessageBox::Warning, title, text,
                    QMessageBox::Ok, parent);
    if (!warnings.isEmpty()) {
        box.setInformativeText(u"%1 warning(s):\n%2%3"_s.arg(warnings.size()).arg(
            warnings.first(std::min<qsizetype>(5, warnings.size())).join(u'\n'),
            warnings.size() > 5 ? u"\n..."_s : QString()));
        if (warnings.size() > 5)
            box.setDetailedText(warnings.join(u'\n'));
    }
    box.exec();
}

void writePdf(QTextDocument &document, const QString &path, const QString &title)
{
    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QLocale().measurementSystem() == QLocale::ImperialUSSystem ? QPageSize::Letter : QPageSize::A4));
    writer.setPageOrientation(QPageLayout::Landscape);
    writer.setPageMargins(QMarginsF(12, 12, 12, 12), QPageLayout::Millimeter);
    writer.setTitle(title);
    document.print(&writer);
    if (!QFileInfo(path).size())
        throw Error(u"The file could not be written:\n"_s + path);
}

QString saveDocument(QWidget *parent, const QTextDocument &document, const QString &name)
{
    const QString pdf = u"PDF (*.pdf)"_s, word = u"Document for Word or LibreOffice (*.odt)"_s, markdown = u"Markdown (*.md)"_s;
    QString chosen = pdf;
    const QString path = QFileDialog::getSaveFileName(parent, u"Save"_s, QString(name).replace(u'/', u'_') + u".pdf"_s,
                                                      QStringList{pdf, word, markdown}.join(u";;"_s), &chosen);
    if (path.isEmpty())
        return {};
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (!attempt(parent, u"Save Error"_s, [&] {
            if (suffix == "pdf"_L1) {
                const std::unique_ptr<QTextDocument> copy(document.clone());
                QFont font = copy->defaultFont();
                font.setPointSizeF(8); // the tables are wide
                copy->setDefaultFont(font);
                writePdf(*copy, path, name);
                return;
            }
            if (suffix != "odt"_L1 && suffix != "md"_L1)
                throw Error(u"Use a name that ends with .pdf, .odt or .md."_s);
            QTextDocumentWriter writer(path, suffix == "odt"_L1 ? "ODF" : "markdown");
            if (!writer.write(&document))
                throw Error(u"The file could not be written:\n"_s + path);
        }))
        return {};
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    return path;
}

void styleTables(QTextDocument *document)
{
    const std::function<void(QTextFrame *)> style = [&](QTextFrame *frame) {
        if (auto *table = qobject_cast<QTextTable *>(frame)) {
            QTextTableFormat format = table->format();
            format.setBorder(1);
            format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            format.setBorderBrush(QColor(0xb5, 0xb5, 0xb5));
            format.setBorderCollapse(true);
            format.setCellSpacing(0);
            format.setCellPadding(3);
            format.setBottomMargin(12);
            format.setHeaderRowCount(1); // repeated on each page
            table->setFormat(format);
        }
        for (QTextFrame *child : frame->childFrames())
            style(child);
    };
    style(document->rootFrame());
}

QString spreadsheetFilter()
{
    return u"Excel and CSV Files (*.xlsx *.xlsm *.xls *.csv)"_s;
}

DroppedKinds oneSpreadsheet()
{
    return {{u"xlsx"_s, u"xlsm"_s, u"xls"_s, u"csv"_s}};
}

namespace {

// Filters the events of the application, because text boxes would take a file as text before their window sees it.
class FileDrop : public QObject {
public:
    FileDrop(QWidget *target, const QString &hint, const DroppedKinds &kinds, const std::function<void(const QStringList &)> &action)
        : QObject(target), m_target(target), m_kinds(kinds), m_action(action), m_hint(new QLabel(hint, target))
    {
        target->setAcceptDrops(true);
        m_hint->hide();
        m_hint->setAlignment(Qt::AlignCenter);
        m_hint->setWordWrap(true);
        m_hint->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_hint->setStyleSheet(u"background: rgba(31, 95, 168, 215); color: white; font-size: 20px; border: 3px dashed white; padding: 20px"_s);
        qApp->installEventFilter(this);
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::DragEnter:
        case QEvent::DragMove:
        case QEvent::Drop: {
            auto *widget = qobject_cast<QWidget *>(object);
            if (!widget || (widget != m_target && !m_target->isAncestorOf(widget)))
                return false;
            const QWidget *modal = QApplication::activeModalWidget();
            if (modal && modal != m_target->window())
                return false;
            auto *drop = static_cast<QDropEvent *>(event);
            const QStringList files = usable(drop->mimeData());
            if (files.isEmpty())
                return false;
            drop->setDropAction(Qt::CopyAction); // the program they come from must not remove them
            drop->accept();
            m_hint->setVisible(event->type() != QEvent::Drop);
            m_hint->setGeometry(m_target->rect());
            m_hint->raise();
            if (event->type() == QEvent::Drop) {
                QMetaObject::invokeMethod(this, [this, files] {
                    m_target->window()->activateWindow();
                    m_action(files);
                }, Qt::QueuedConnection);
            }
            return true;
        }
        case QEvent::DragLeave:
            m_hint->hide();
            return false;
        default:
            return false;
        }
    }

private:
    QStringList usable(const QMimeData *data) const // empty unless all can be used
    {
        QStringList files;
        for (const QUrl &url : data->urls()) {
            const QFileInfo file(url.toLocalFile());
            const bool fits = url.isLocalFile()
                && (file.isDir() ? m_kinds.folders
                                 : m_kinds.suffixes.isEmpty() || m_kinds.suffixes.contains(file.suffix().toLower()));
            if (!fits)
                return {};
            files << file.filePath();
        }
        return files.size() > 1 && !m_kinds.several ? QStringList() : files;
    }

    QWidget *m_target;
    DroppedKinds m_kinds;
    std::function<void(const QStringList &)> m_action;
    QLabel *m_hint;
};

} // namespace

void acceptFiles(QWidget *target, const QString &hint, const DroppedKinds &kinds, const std::function<void(const QStringList &)> &action)
{
    new FileDrop(target, hint, kinds, action);
}

QLineEdit *searchBox(const QString &placeholder)
{
    auto *edit = new QLineEdit;
    edit->setPlaceholderText(placeholder);
    edit->setClearButtonEnabled(true);
    return edit;
}

ValueItem::ValueItem(const QVariant &value) : QTableWidgetItem(cellText(value))
{
    setFlags(flags() & ~Qt::ItemIsEditable);
}

namespace {

// Numbers as numbers, and before text and blanks.
bool cellLess(const QString &x, const QString &y)
{
    bool a = false, b = false;
    const double m = x.toDouble(&a), n = y.toDouble(&b);
    if (a && b)
        return m < n;
    if (a != b)
        return a;
    static const QCollator collator = [] { // LINE-2 before LINE-10
        QCollator c;
        c.setNumericMode(true);
        return c;
    }();
    return collator.compare(x, y) < 0;
}

} // namespace

bool ValueItem::operator<(const QTableWidgetItem &other) const
{
    return cellLess(text(), other.text());
}

// ---- FilterHeader ----

FilterHeader::FilterHeader(QWidget *parent) : QHeaderView(Qt::Horizontal, parent)
{
    setSectionsClickable(true);
    setHighlightSections(false);
    setStretchLastSection(true);
    setDefaultAlignment(Qt::AlignCenter);
    connect(this, &QHeaderView::sectionResized, this, &FilterHeader::placeEditors);
}

void FilterHeader::setColumns(const QStringList &names)
{
    if (names == m_names)
        return;
    QHash<QString, QString> old;
    for (qsizetype i = 0; i < m_editors.size(); ++i) {
        old.insert(m_names[i], m_editors[i]->text());
        m_editors[i]->deleteLater();
        m_editors[i]->hide();
    }
    m_editors.clear();
    m_names = names;
    for (const QString &name : names) {
        auto *edit = new QLineEdit(old.value(name), this);
        edit->setPlaceholderText(u"Filter"_s);
        edit->setClearButtonEnabled(true);
        edit->setToolTip(u"Text: contains (tam | jagger for either)\n=text exact, !=text does not contain\n"
                         u"Numbers: >80  <=95  80..95\n= blank cells, != filled cells"_s);
        connect(edit, &QLineEdit::textChanged, this, &FilterHeader::filtersChanged);
        m_editors << edit;
        edit->show();
    }
    updateGeometries();
}

QString FilterHeader::filter(int column) const
{
    return column < m_editors.size() ? m_editors[column]->text() : QString();
}

void FilterHeader::clearFilters()
{
    for (QLineEdit *edit : std::as_const(m_editors))
        edit->clear();
}

QSize FilterHeader::sizeHint() const
{
    QSize size = QHeaderView::sizeHint();
    if (!m_editors.isEmpty())
        size.rheight() += m_editors[0]->sizeHint().height();
    return size;
}

void FilterHeader::updateGeometries()
{
    setViewportMargins(0, 0, 0, m_editors.isEmpty() ? 0 : m_editors[0]->sizeHint().height());
    QHeaderView::updateGeometries();
    placeEditors();
}

void FilterHeader::placeEditors()
{
    for (int i = 0; i < m_editors.size() && i < count(); ++i) {
        const int height = m_editors[i]->sizeHint().height();
        m_editors[i]->setGeometry(sectionPosition(i) - offset(), this->height() - height, sectionSize(i), height);
    }
}

// ---- DataTable ----

namespace {

class ScaleDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        const QColor color = static_cast<const DataTable *>(parent())->scaleColor(index);
        if (color.isValid())
            option->backgroundBrush = color;
    }
};

QColor mix(const QColor &a, const QColor &b, double x)
{
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * x),
                            float(a.greenF() + (b.greenF() - a.greenF()) * x),
                            float(a.blueF() + (b.blueF() - a.blueF()) * x),
                            float(a.alphaF() + (b.alphaF() - a.alphaF()) * x));
}

} // namespace

DataTable::DataTable(const QString &name, QWidget *parent)
    : QTableWidget(parent), m_header(new FilterHeader(this)), m_name(name)
{
    setHorizontalHeader(m_header);
    setItemDelegate(new ScaleDelegate(this));
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setAlternatingRowColors(true);
    setWordWrap(false);
    verticalHeader()->setDefaultSectionSize(24);
    if (!name.isEmpty()) {
        for (const QString &entry : appSettings().value(u"colorScales/"_s + name).toStringList()) {
            const int scale = entry.section(u'|', 0, 0).toInt();
            if (scale > NoScale && scale <= BlueHigh)
                m_scales.insert(entry.section(u'|', 1), ColorScale(scale));
        }
    }

    // Sorting happens on request only, so rows do not move while values are edited.
    connect(m_header, &QHeaderView::sectionClicked, this, [this](int column) {
        m_sortOrder = column == m_sortColumn && m_sortOrder == Qt::AscendingOrder ? Qt::DescendingOrder
                                                                                 : Qt::AscendingOrder;
        m_sortColumn = column;
        m_header->setSortIndicatorShown(true);
        m_header->setSortIndicator(column, m_sortOrder);
        if (m_partial) {
            attempt(this, u"Database Error"_s, [this] { loadSource(); });
            return;
        }
        sortItems(column, m_sortOrder);
        applyFilters(); // hidden rows are remembered by position
    });
    auto *delay = new QTimer(this);
    delay->setSingleShot(true);
    delay->setInterval(200);
    connect(m_header, &FilterHeader::filtersChanged, delay, qOverload<>(&QTimer::start));
    connect(delay, &QTimer::timeout, this, [this] {
        if (m_partial)
            attempt(this, u"Database Error"_s, [this] { loadSource(); });
        else
            applyFilters();
    });
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, m_header, &FilterHeader::placeEditors);
    m_header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_header, &QWidget::customContextMenuRequested, this, &DataTable::showHeaderMenu);
    connect(this, &QTableWidget::itemChanged, this, [this] {
        m_ranges.clear();
        viewport()->update();
    });
}

QString DataTable::headerText(int column) const
{
    const QTableWidgetItem *item = horizontalHeaderItem(column);
    return item ? item->text() : QString();
}

DataTable::Filters DataTable::filters() const
{
    Filters list;
    for (int c = 0; c < m_header->columns(); ++c) {
        if (!m_header->filter(c).trimmed().isEmpty())
            list << std::pair(c, m_header->filter(c));
    }
    return list;
}

void DataTable::applyFilters()
{
    const Filters filters = this->filters();
    setUpdatesEnabled(false);
    for (int r = 0; r < rowCount(); ++r) {
        const bool hidden = std::any_of(filters.cbegin(), filters.cend(), [&](const auto &f) {
            return !matchesFilter(item(r, f.first) ? item(r, f.first)->text() : QString(), f.second);
        });
        if (isRowHidden(r) != hidden)
            setRowHidden(r, hidden);
    }
    setUpdatesEnabled(true);
    m_ranges.clear();
    viewport()->update();
    emit filtered();
}

QString DataTable::countText() const
{
    const QLocale locale(QLocale::English);
    const auto text = [&](qsizetype n) { return locale.toString(qlonglong(n)); };
    const QString found = matchingRows() < totalRows() ? u"%1 of %2 rows"_s.arg(text(matchingRows()), text(totalRows()))
                                                        : totalRows() == 1 ? u"1 row"_s : u"%1 rows"_s.arg(text(totalRows()));
    return shownRows() < matchingRows() ? found + u", first %1 shown"_s.arg(text(shownRows())) : found;
}

int DataTable::shownRows() const
{
    return rowCount() - verticalHeader()->hiddenSectionCount();
}

QColor DataTable::scaleColor(const QModelIndex &index) const
{
    const ColorScale scale = m_scales.isEmpty() ? NoScale : m_scales.value(headerText(index.column()), NoScale);
    if (scale == NoScale || index.data(NoScaleRole).toBool())
        return {};
    bool ok = false;
    const double value = index.data().toString().toDouble(&ok);
    if (!ok)
        return {};
    if (!m_ranges.contains(index.column())) {
        Range range{INFINITY, -INFINITY};
        for (int r = 0; r < rowCount(); ++r) {
            const QTableWidgetItem *cell = item(r, index.column());
            if (isRowHidden(r) || !cell || cell->data(NoScaleRole).toBool())
                continue;
            const double v = cell->text().toDouble(&ok);
            if (ok) {
                range.low = std::min(range.low, v);
                range.high = std::max(range.high, v);
            }
        }
        m_ranges.insert(index.column(), range);
    }
    const Range range = m_ranges[index.column()];
    if (!(range.high > range.low))
        return {};
    double x = std::clamp((value - range.low) / (range.high - range.low), 0.0, 1.0);
    if (scale == BlueHigh)
        return mix(QColor(40, 110, 200, 10), QColor(40, 110, 200, 170), x);
    if (scale == GreenLow)
        x = 1 - x;
    const QColor red(225, 80, 70, 130), yellow(250, 220, 90, 130), green(60, 170, 90, 150);
    return x < 0.5 ? mix(red, yellow, x * 2) : mix(yellow, green, x * 2 - 1);
}

void DataTable::storeColorScales()
{
    m_ranges.clear();
    viewport()->update();
    if (m_name.isEmpty())
        return;
    QStringList entries;
    for (auto it = m_scales.cbegin(); it != m_scales.cend(); ++it)
        entries << u"%1|%2"_s.arg(int(it.value())).arg(it.key());
    appSettings().setValue(u"colorScales/"_s + m_name, entries);
}

void DataTable::setColorScale(int column, ColorScale scale)
{
    if (scale == NoScale)
        m_scales.remove(headerText(column));
    else
        m_scales.insert(headerText(column), scale);
    storeColorScales();
}

void DataTable::colorAllNumbers(bool on)
{
    // Numbers that are labels or positions, where high or low means nothing.
    static const QStringList labels{u"Entry"_s, u"Check"_s, u"Rep"_s, u"Block"_s, u"Range"_s, u"Pass"_s, u"Plot"_s, u"Rank"_s,
                                    u"Year"_s, u"Plots"_s, u"Trial Means"_s, u"Error df"_s, u"Latitude"_s,
                                    u"Longitude"_s, u"NOAA Station ID"_s, u"Position (bp)"_s, u"Min"_s, u"Max"_s,
                                    u"Accession/PI"_s, u"Designation"_s, u"Lot Barcode"_s, u"Barcode"_s, u"Notes"_s};
    for (int c = 0; c < columnCount(); ++c) {
        if (!on) {
            m_scales.remove(headerText(c));
            continue;
        }
        if (labels.contains(headerText(c)) || m_scales.contains(headerText(c)))
            continue;
        int numbers = 0, texts = 0;
        for (int r = 0; r < rowCount(); ++r) {
            const QString text = item(r, c) ? item(r, c)->text() : QString();
            bool ok = false;
            text.toDouble(&ok);
            numbers += ok;
            texts += !ok && !text.isEmpty();
        }
        if (numbers > 1 && texts == 0)
            m_scales.insert(headerText(c), GreenHigh);
    }
    storeColorScales();
}

void DataTable::showHeaderMenu(const QPoint &position)
{
    const int column = m_header->logicalIndexAt(position);
    if (column < 0)
        return;
    QMenu menu;
    menu.addSection(headerText(column));
    const ColorScale current = m_scales.value(headerText(column), NoScale);
    for (const auto &[scale, title] : {std::pair{GreenHigh, u"Color scale: green is high"_s},
                                       std::pair{GreenLow, u"Color scale: green is low (disease, height)"_s},
                                       std::pair{BlueHigh, u"Color scale: dark blue is high"_s},
                                       std::pair{NoScale, u"No color scale"_s}}) {
        QAction *action = menu.addAction(title, this, [this, column, scale] { setColorScale(column, scale); });
        action->setCheckable(true);
        action->setChecked(scale == current);
    }
    menu.addSeparator();
    menu.addAction(u"Color all number columns"_s, this, [this] { colorAllNumbers(true); });
    menu.addAction(u"Remove all color scales"_s, this, [this] { colorAllNumbers(false); });
    menu.addAction(u"Clear all filters"_s, this, &DataTable::clearFilters);
    menu.exec(m_header->mapToGlobal(position));
}

void DataTable::setRows(const QStringList &headers, const QList<QVariantList> &rows)
{
    m_source = {};
    m_partial = false;
    fill(headers, rows);
}

void DataTable::setSource(const QStringList &headers, const RowSource &source, qsizetype limit)
{
    if (headers != m_header->names())
        m_sortColumn = -1;
    m_header->setColumns(headers);
    m_source = source;
    m_limit = limit;
    loadSource();
}

void DataTable::loadSource()
{
    // Without all rows in the table, it gets the first ones in the chosen order that match the filters.
    struct Match {
        QVariantList row;
        QString key;
        qsizetype place;
    };
    const auto before = [this](const Match &a, const Match &b) {
        if (m_sortColumn >= 0) {
            const Match &first = m_sortOrder == Qt::AscendingOrder ? a : b, &second = &first == &a ? b : a;
            if (cellLess(first.key, second.key))
                return true;
            if (cellLess(second.key, first.key))
                return false;
        }
        return a.place < b.place;
    };
    const Filters filters = this->filters();
    const size_t limit = size_t(m_limit);
    QList<QVariantList> all;
    std::vector<Match> matches;
    std::optional<Match> last; // of the first ones so far
    qsizetype total = 0, matching = 0;
    const auto trim = [&] {
        std::sort(matches.begin(), matches.end(), before);
        if (matches.size() > limit)
            matches.resize(limit);
    };
    m_source([&](const QVariantList &row) {
        if (++total <= m_limit)
            all << row;
        else
            all.clear();
        for (const auto &[column, filter] : filters) {
            if (!matchesFilter(cellText(row.value(column + 1)), filter))
                return;
        }
        ++matching;
        if (m_sortColumn < 0 && matches.size() >= limit)
            return;
        Match match{row, m_sortColumn >= 0 ? cellText(row.value(m_sortColumn + 1)) : QString(), total};
        if (last && !before(match, *last))
            return;
        matches.push_back(std::move(match));
        if (matches.size() >= limit * 2) {
            trim();
            last = matches.back();
        }
    });
    m_total = total;
    m_matching = matching;
    m_partial = total > m_limit;
    if (m_partial) {
        trim();
        all.clear();
        for (const Match &m : matches)
            all << m.row;
    }
    fill(m_header->names(), all);
}

void DataTable::fill(const QStringList &headers, const QList<QVariantList> &rows)
{
    const QList<qint64> selected = selectedIds();
    QStringList oldHeaders;
    for (int c = 0; c < columnCount(); ++c)
        oldHeaders << (horizontalHeaderItem(c) ? horizontalHeaderItem(c)->text() : QString());

    setUpdatesEnabled(false);
    QSignalBlocker blocker(this);
    clear();
    setColumnCount(int(headers.size()));
    setRowCount(int(rows.size()));
    setHorizontalHeaderLabels(headers);
    m_header->setColumns(headers);
    {
        // Without this, macOS accessibility copies the whole table again for every single cell.
        const QSignalBlocker modelBlocker(model());
        for (int r = 0; r < rows.size(); ++r) {
            for (int c = 0; c < headers.size(); ++c) {
                auto *item = new ValueItem(rows[r].value(c + 1));
                item->setData(Qt::UserRole, rows[r][0]);
                setItem(r, c, item);
            }
        }
    }
    if (oldHeaders != headers) {
        m_sortColumn = -1;
        horizontalHeader()->setSortIndicatorShown(false);
    } else if (m_sortColumn >= 0 && !m_partial) {
        sortItems(m_sortColumn, m_sortOrder);
    }
    if (!m_partial || oldHeaders != headers) { // otherwise the columns would jump with every filter
        resizeColumnsToContents();
        for (int c = 0; c < columnCount() - 1; ++c) // the last one fills the rest
            setColumnWidth(c, std::clamp(columnWidth(c) + 8, 64, 320));
    }
    applyFilters();

    clearSelection();
    if (!selected.isEmpty()) {
        QItemSelection selection;
        for (int r = 0; r < rowCount(); ++r) {
            if (selected.contains(rowId(r)))
                selection.select(model()->index(r, 0), model()->index(r, columnCount() - 1));
        }
        selectionModel()->select(selection, QItemSelectionModel::Select);
    }
    setUpdatesEnabled(true);
    blocker.unblock();
    emit filled();
    emit filtered();
}

qint64 DataTable::rowId(int row) const
{
    const QTableWidgetItem *cell = item(row, 0);
    return cell ? cell->data(Qt::UserRole).toLongLong() : 0;
}

QList<qint64> DataTable::selectedIds() const
{
    QList<int> rows;
    for (const QModelIndex &index : selectionModel()->selectedRows()) {
        if (!isRowHidden(index.row()))
            rows << index.row();
    }
    std::sort(rows.begin(), rows.end());
    QList<qint64> ids;
    for (int row : std::as_const(rows))
        ids << rowId(row);
    return ids;
}

qint64 DataTable::selectedId() const
{
    const QList<qint64> ids = selectedIds();
    return ids.size() == 1 ? ids[0] : 0;
}

QList<qint64> DataTable::matchingIds() const
{
    QList<qint64> ids;
    if (!m_partial) {
        for (int r = 0; r < rowCount(); ++r) {
            if (!isRowHidden(r))
                ids << rowId(r);
        }
        return ids;
    }
    m_source([&, filters = filters()](const QVariantList &row) {
        if (std::all_of(filters.cbegin(), filters.cend(),
                        [&](const auto &f) { return matchesFilter(cellText(row.value(f.first + 1)), f.second); }))
            ids << row[0].toLongLong();
    });
    return ids;
}

qsizetype DataTable::writeCsv(const QString &path, const QStringList &columnNames, bool selectedOnly)
{
    QSaveFile file(path);
    const auto write = [&](const QByteArray &text) {
        if (file.write(text) != text.size())
            throw Error(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
    };
    if (!file.open(QIODevice::WriteOnly))
        throw Error(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
    QStringList cells;
    for (int c = 0; c < columnCount(); ++c)
        cells << columnNames.value(c, headerText(c));
    write("\xEF\xBB\xBF" + csvLine(cells).toUtf8()); // the mark makes Excel read the file as UTF-8

    qsizetype count = 0;
    if (!m_partial || selectedOnly) {
        for (int r = 0; r < rowCount(); ++r) {
            if (isRowHidden(r) || (selectedOnly && !selectionModel()->isRowSelected(r)))
                continue;
            cells.clear();
            for (int c = 0; c < columnCount(); ++c)
                cells << (item(r, c) ? item(r, c)->text() : QString());
            write(csvLine(cells).toUtf8());
            ++count;
        }
    } else {
        const Filters filters = this->filters();
        std::vector<std::pair<QString, QByteArray>> sorted; // key and line, if a column was sorted
        m_source([&](const QVariantList &row) {
            cells.clear();
            for (int c = 0; c < columnCount(); ++c)
                cells << cellText(row.value(c + 1));
            for (const auto &[column, filter] : filters) {
                if (!matchesFilter(cells[column], filter))
                    return;
            }
            ++count;
            if (m_sortColumn < 0)
                write(csvLine(cells).toUtf8());
            else
                sorted.emplace_back(cells[m_sortColumn], csvLine(cells).toUtf8());
        });
        std::stable_sort(sorted.begin(), sorted.end(), [this](const auto &a, const auto &b) {
            return m_sortOrder == Qt::AscendingOrder ? cellLess(a.first, b.first) : cellLess(b.first, a.first);
        });
        for (const auto &line : sorted)
            write(line.second);
    }
    if (!file.commit())
        throw Error(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
    return count;
}

void DataTable::exportCsv(const QString &fileName, const QStringList &columnNames, bool selectedOnly)
{
    const QString path = QFileDialog::getSaveFileName(this, u"Export CSV"_s, fileName, u"CSV Files (*.csv)"_s);
    if (path.isEmpty())
        return;
    qsizetype count = 0;
    if (attempt(this, u"Export Error"_s, [&] { count = writeCsv(path, columnNames, selectedOnly); }))
        showResult(this, u"Export Complete"_s, (count < totalRows() ? u"Saved %1 of %2 rows to:\n%3"_s
                                                    .arg(count).arg(totalRows()).arg(path)
                                              : u"Saved %1 rows to:\n%2"_s.arg(count).arg(path)));
}

FormDialog::FormDialog(const QString &title, const QList<Field> &fields, QWidget *parent, const QString &hint)
    : QDialog(parent), m_fields(fields)
{
    setWindowTitle(title);
    setMinimumWidth(460);
    auto *outer = new QVBoxLayout(this);
    auto *form = new QWidget;
    auto *layout = new QFormLayout(form);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    if (fields.size() > 16) { // more than fits on the screen
        auto *scroll = new QScrollArea;
        scroll->setWidget(form);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        outer->addWidget(scroll, 1);
        resize(560, 640);
    } else {
        outer->addWidget(form);
    }
    if (!hint.isEmpty()) {
        auto *label = new QLabel(hint);
        label->setWordWrap(true);
        layout->addRow(label);
    }
    for (const Field &field : fields) {
        const QString text = cellText(field.value);
        QWidget *editor = nullptr;
        if (field.kind == Field::Choice || field.kind == Field::EditableChoice) {
            auto *combo = new QComboBox;
            combo->addItems(field.options);
            combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            if (field.kind == Field::EditableChoice) {
                combo->setEditable(true);
                combo->setInsertPolicy(QComboBox::NoInsert);
                combo->completer()->setFilterMode(Qt::MatchContains);
                combo->completer()->setCompletionMode(QCompleter::PopupCompletion);
                combo->setCurrentText(text);
            } else {
                if (!text.isEmpty() && combo->findText(text) < 0)
                    combo->addItem(text);
                combo->setCurrentIndex(std::max(0, combo->findText(text)));
            }
            editor = combo;
        } else {
            auto *edit = new QLineEdit(text);
            if (field.kind == Field::Date)
                edit->setPlaceholderText(u"YYYY-MM-DD"_s);
            editor = edit;
        }
        m_editors << editor;
        auto *label = new QLabel(field.label + (field.required ? u" *:"_s : u":"_s));
        label->setTextFormat(Qt::PlainText);
        if (fields.size() > 16) { // names from files can be long
            label->setWordWrap(true);
            label->setFixedWidth(220);
        }
        label->setBuddy(editor);
        layout->addRow(label, editor);
        if (auto *edit = qobject_cast<QLineEdit *>(editor))
            edit->setCursorPosition(0);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &FormDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    outer->addWidget(buttons);
}

void FormDialog::accept()
{
    QVariantMap result;
    for (qsizetype i = 0; i < m_fields.size(); ++i) {
        const Field &field = m_fields[i];
        const auto *combo = qobject_cast<QComboBox *>(m_editors[i]);
        const QString text = (combo ? combo->currentText() : static_cast<QLineEdit *>(m_editors[i])->text()).trimmed();
        QString problem;
        QVariant value;
        if (text.isEmpty()) {
            if (field.required)
                problem = u"%1 is required."_s;
        } else if (field.kind == Field::Integer) {
            bool ok = false;
            value = text.toLongLong(&ok);
            if (!ok)
                problem = u"%1 must be a whole number."_s;
        } else if (field.kind == Field::Real) {
            bool ok = false;
            const double number = text.toDouble(&ok);
            value = number;
            if (!ok || !std::isfinite(number))
                problem = u"%1 must be a number."_s;
        } else if (field.kind == Field::Date) {
            value = text;
            if (!QDate::fromString(text, Qt::ISODate).isValid())
                problem = u"%1 must be a date such as 2026-06-15."_s;
        } else {
            value = text;
        }
        if (!problem.isEmpty()) {
            QMessageBox::warning(this, windowTitle(), problem.arg(field.label));
            m_editors[i]->setFocus();
            return;
        }
        result.insert(field.key, value);
    }
    m_values = result;
    QDialog::accept();
}
