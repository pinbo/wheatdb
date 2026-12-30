#include "picturedialogs.h"

#include "pictures.h"
#include "settings.h"
#include "widgets.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

constexpr QSize previewSize(190, 150);
constexpr int atOnce = 200;
const QString folderKey = u"pictureFolder"_s;

QString nameFilter()
{
    QStringList patterns;
    for (const QString &suffix : pictureSuffixes())
        patterns << u"*."_s + suffix << u"*."_s + suffix.toUpper();
    return u"Pictures (%1)"_s.arg(patterns.join(u' '));
}

QString amount(qsizetype n)
{
    return QLocale(QLocale::English).toString(n) + (n == 1 ? u" picture"_s : u" pictures"_s);
}

// Reads no more than needed, upright as the camera was held.
QImage readPicture(const QString &path, const QSize &size = {})
{
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    if (size.isValid() && reader.size().isValid()) {
        const bool turned = reader.transformation() & QImageIOHandler::TransformationRotate90;
        const QSize scaled = reader.size().scaled(turned ? size.transposed() : size, Qt::KeepAspectRatio);
        if (scaled.width() < reader.size().width())
            reader.setScaledSize(scaled.expandedTo({1, 1}));
    }
    return reader.read();
}

// The size stays the same, so that the names under the previews are in line.
QPixmap framed(const QImage &image, double ratio, const QPalette &palette, const QString &text = {})
{
    QPixmap pixmap(previewSize * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    const QRectF whole(QPointF(0, 0), QSizeF(previewSize));
    if (image.isNull()) {
        painter.setPen(palette.color(QPalette::Mid));
        painter.drawRect(whole.adjusted(0.5, 0.5, -0.5, -0.5));
        painter.setPen(palette.color(QPalette::PlaceholderText));
        painter.drawText(whole, Qt::AlignCenter | Qt::TextWordWrap, text);
    } else {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        QRectF place(QPointF(0, 0), QSizeF(image.size()).scaled(whole.size(), Qt::KeepAspectRatio));
        place.moveCenter(whole.center());
        painter.drawImage(place, image);
    }
    return pixmap;
}

// Where the picture is from, for a line or trial with pictures of its plots.
QString origin(const Picture &p)
{
    if (!p.ofPlot)
        return p.trial.isEmpty() ? p.line : p.trial;
    return p.plot;
}

QString details(const Picture &p)
{
    QStringList parts;
    if (p.ofPlot)
        parts << u"Plot "_s + p.plot;
    if (!p.line.isEmpty())
        parts << p.line;
    if (!p.trial.isEmpty())
        parts << p.trial << QString::number(p.year);
    if (!p.location.isEmpty())
        parts << p.location;
    return parts.join(u", "_s);
}

} // namespace

void withProgress(QWidget *parent, const QString &text, const std::function<void(const Database::Progress &)> &action)
{
    QProgressDialog window(text, u"Cancel"_s, 0, 0, parent);
    window.setWindowModality(Qt::WindowModal);
    window.setMinimumDuration(700);
    action([&window](int done, int total) {
        window.setMaximum(total);
        window.setValue(done);
        return !window.wasCanceled();
    });
}

bool showPictures(Database &db, PictureOf kind, qint64 id, const QString &name, QWidget *parent, const QString &table)
{
    PicturesDialog dialog(db, kind, id, name, parent, table);
    dialog.exec();
    return dialog.changed();
}

// ---- PicturesDialog ----

PicturesDialog::PicturesDialog(Database &db, PictureOf kind, qint64 id, const QString &name, QWidget *parent, const QString &table)
    : QDialog(parent), m_db(db), m_kind(kind), m_id(id), m_table(table)
{
    setWindowTitle(u"Pictures of %1 %2"_s.arg(kind == PictureOf::Line ? u"Line"_s : kind == PictureOf::Plot ? u"Plot"_s : kind == PictureOf::Trial ? u"Trial"_s : table, name));
    resize(940, 680);
    m_pool.setMaxThreadCount(2);

    m_count = new QLabel;
    m_count->setWordWrap(true);
    m_list = new QListWidget;
    m_list->setViewMode(QListView::IconMode);
    m_list->setIconSize(previewSize);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMovement(QListView::Static);
    m_list->setSpacing(8);
    m_list->setWordWrap(true);
    m_list->setUniformItemSizes(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // Also those that cannot be used, to say why
    acceptFiles(this, u"Drop pictures here to add them"_s, {{}, true}, [this](const QStringList &files) { add(files); });
    connect(m_list, &QListWidget::itemActivated, this, &PicturesDialog::openPicture);
    connect(m_list, &QListWidget::itemDoubleClicked, this, &PicturesDialog::openPicture);

    auto *buttons = new QHBoxLayout;
    const auto button = [&](const QString &text, const std::function<void()> &action) {
        auto *b = new QPushButton(text);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, action);
        buttons->addWidget(b);
        return b;
    };
    button(u"Add Pictures..."_s, [this] {
        const QStringList files = QFileDialog::getOpenFileNames(this, u"Add Pictures"_s, appSettings().value(folderKey).toString(), nameFilter());
        if (files.isEmpty())
            return;
        appSettings().setValue(folderKey, QFileInfo(files.constFirst()).absolutePath());
        add(files);
    });
    m_open = button(u"Open"_s, [this] { openPicture(); });
    m_edit = button(u"Date and Note..."_s, [this] { edit(); });
    m_remove = button(u"Remove..."_s, [this] { removeSelected(); });
    m_more = button(u"Show More"_s, [this] { showMore(); });
    buttons->addStretch();
    auto *close = button(u"Close"_s, [this] { accept(); });
    close->setDefault(true);
    connect(m_list, &QListWidget::itemSelectionChanged, this, [this] {
        const qsizetype count = m_list->selectedItems().size();
        m_open->setEnabled(count == 1);
        m_edit->setEnabled(count > 0);
        m_remove->setEnabled(count > 0);
    });

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_count);
    layout->addWidget(m_list, 1);
    layout->addLayout(buttons);
    load();
}

PicturesDialog::~PicturesDialog()
{
    m_pool.clear();
    m_pool.waitForDone(); // they send their result to this window
}

void PicturesDialog::load()
{
    m_pool.clear();
    ++m_round;
    m_list->clear();
    m_pictures.clear();
    attempt(this, u"Database Error"_s, [this] { m_pictures = m_db.pictures(m_kind, m_id, m_table); });
    if (m_pictures.isEmpty()) {
        m_count->setText(u"No pictures yet. Use Add Pictures, or drag files into this window."_s);
    } else {
        const qsizetype ofPlots = m_kind == PictureOf::Plot ? 0
            : std::count_if(m_pictures.cbegin(), m_pictures.cend(), [](const Picture &p) { return p.ofPlot; });
        m_count->setText(amount(m_pictures.size()) + (ofPlots ? u", %1 from its plots"_s.arg(ofPlots) : QString())
                         + u". Double-click one to see it larger, or drag files here to add them."_s);
    }
    showMore();
    emit m_list->itemSelectionChanged();
}

void PicturesDialog::showMore()
{
    const bool single = m_kind == PictureOf::Plot || m_kind == PictureOf::Row; // all are of the same
    const double ratio = devicePixelRatioF();
    const int first = m_list->count(), end = int(std::min<qsizetype>(m_pictures.size(), first + atOnce));
    for (int i = first; i < end; ++i) {
        const Picture &p = m_pictures[i];
        const QString path = m_db.pictureFile(p.file);
        QStringList text;
        if (!single)
            text << origin(p);
        if (p.ofPlot && m_kind == PictureOf::Line)
            text << u"%1, %2"_s.arg(p.trial, p.location);
        else if (p.ofPlot && m_kind == PictureOf::Trial)
            text << p.line;
        text << (p.date.isEmpty() ? u"No date"_s : p.date);
        if (!p.note.isEmpty())
            text << p.note;
        for (QString &line : text)
            line = fontMetrics().elidedText(line, Qt::ElideRight, previewSize.width());
        while (text.size() < (single ? 2 : 4))
            text << QString(); // the same height for all
        auto *item = new QListWidgetItem(framed({}, ratio, palette(), path.isEmpty() ? u"The file is missing"_s : QString()),
                                         text.join(u'\n'), m_list);
        item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        item->setToolTip((details(p) + (p.note.isEmpty() ? QString() : u'\n' + p.note) + u'\n' + p.original
                          + (path.isEmpty() ? u"\nExpected in "_s + m_db.pictureFolder() : QString())).trimmed());
        if (path.isEmpty())
            continue;
        m_pool.start([this, path, i, ratio, round = m_round] {
            const QImage image = readPicture(path, previewSize * ratio);
            QMetaObject::invokeMethod(this, [this, image, i, ratio, round] {
                if (round == m_round)
                    m_list->item(i)->setIcon(framed(image, ratio, palette(), u"This file cannot be shown"_s));
            }, Qt::QueuedConnection);
        });
    }
    m_more->setVisible(m_list->count() < m_pictures.size());
    m_more->setText(u"Show More (%1 of %2)"_s.arg(m_list->count()).arg(m_pictures.size()));
}

QList<qsizetype> PicturesDialog::selected() const
{
    QList<qsizetype> rows;
    for (const QListWidgetItem *item : m_list->selectedItems())
        rows << m_list->row(item);
    std::sort(rows.begin(), rows.end());
    return rows;
}

void PicturesDialog::openPicture()
{
    if (const QList<qsizetype> rows = selected(); rows.size() == 1)
        PictureViewer(m_db, m_pictures, rows.constFirst(), this).exec();
}

void PicturesDialog::add(const QStringList &files)
{
    QList<NewPicture> pictures;
    for (const QString &file : files)
        pictures << NewPicture{m_kind, m_id, file, {}, {}, m_table};
    Database::AddedPictures result;
    if (!attempt(this, u"Pictures Not Added"_s, [&] {
            withProgress(this, u"Adding pictures..."_s, [&](const Database::Progress &progress) { result = m_db.addPictures(pictures, progress); });
        }))
        return;
    if (result.added > 0) {
        m_changed = true;
        load();
    }
    if (result.duplicates > 0 || !result.problems.isEmpty()) {
        QStringList text{u"%1 added."_s.arg(amount(result.added))};
        if (result.duplicates > 0)
            text << u"%1 already here, not added again."_s.arg(amount(result.duplicates));
        if (!result.problems.isEmpty())
            text << u"%1 could not be added."_s.arg(amount(result.problems.size()));
        showResult(this, u"Add Pictures"_s, text.join(u'\n'), result.problems);
    }
}

void PicturesDialog::edit()
{
    const QList<qsizetype> rows = selected();
    if (rows.isEmpty())
        return;
    const Picture &first = m_pictures[rows.constFirst()];
    const bool several = rows.size() > 1;
    const bool sameDate = std::all_of(rows.cbegin(), rows.cend(), [&](qsizetype i) { return m_pictures[i].date == first.date; });
    const bool sameNote = std::all_of(rows.cbegin(), rows.cend(), [&](qsizetype i) { return m_pictures[i].note == first.note; });
    FormDialog dialog(u"Date and Note"_s, {
        {u"date"_s, u"Taken on"_s, Field::Date, sameDate && !first.date.isEmpty() ? QVariant(first.date) : QVariant()},
        {u"note"_s, u"Note"_s, Field::Text, sameNote ? first.note : QString()},
    }, this, several ? u"For all %1. What is left blank stays as it is."_s.arg(amount(rows.size())) : QString());
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString date = dialog.values()[u"date"_s].toString(), note = dialog.values()[u"note"_s].toString();
    if (attempt(this, u"Save Error"_s, [&] {
            for (qsizetype i : rows) {
                const Picture &p = m_pictures[i];
                m_db.changePicture(p.id, several && date.isEmpty() ? p.date : date, several && note.isEmpty() ? p.note : note);
            }
        }))
        load();
}

void PicturesDialog::removeSelected()
{
    QList<qint64> ids;
    for (qsizetype i : selected())
        ids << m_pictures[i].id;
    if (ids.isEmpty()
        || QMessageBox::question(this, u"Remove Pictures"_s, u"Remove %1 from the database?\n\nThe files are kept in the folder Removed, in:\n%2"_s
                                     .arg(amount(ids.size()), m_db.pictureFolder()),
                                 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    if (attempt(this, u"Remove Error"_s, [&] { m_db.removePictures(ids); })) {
        m_changed = true;
        load();
    }
}

// ---- PictureViewer ----

PictureViewer::PictureViewer(const Database &db, const QList<Picture> &pictures, qsizetype current, QWidget *parent)
    : QDialog(parent), m_db(db), m_pictures(pictures)
{
    resize(1080, 780);
    m_text = new QLabel;
    m_text->setWordWrap(true);
    m_text->setTextFormat(Qt::PlainText);
    m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_picture = new QLabel;
    m_picture->setAlignment(Qt::AlignCenter);
    m_picture->installEventFilter(this);
    m_area = new QScrollArea;
    m_area->setAlignment(Qt::AlignCenter);
    m_area->setWidget(m_picture);
    m_area->setFocusPolicy(Qt::NoFocus);
    auto *buttons = new QHBoxLayout;
    const auto button = [&](const QString &text, const std::function<void()> &action) {
        auto *b = new QPushButton(text);
        b->setAutoDefault(false);
        b->setFocusPolicy(Qt::NoFocus); // the arrow keys go from picture to picture
        connect(b, &QPushButton::clicked, this, action);
        buttons->addWidget(b);
        return b;
    };
    m_previous = button(u"Previous"_s, [this] { showPicture(m_current - 1); });
    m_next = button(u"Next"_s, [this] { showPicture(m_current + 1); });
    m_size = button(u"Full Size"_s, [this] {
        m_whole = !m_whole;
        scale();
    });
    buttons->addStretch();
    m_other = button(u"Open in Another App"_s, [this] {
        if (!m_path.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_path));
    });
    button(u"Close"_s, [this] { accept(); });
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_text);
    layout->addWidget(m_area, 1);
    layout->addLayout(buttons);
    showPicture(current);
}

void PictureViewer::showPicture(qsizetype index)
{
    if (index < 0 || index >= m_pictures.size())
        return;
    m_current = index;
    const Picture &p = m_pictures[index];
    m_path = m_db.pictureFile(p.file);
    m_pixmap = m_path.isEmpty() ? QPixmap() : QPixmap::fromImage(readPicture(m_path));
    m_text->setText(details(p) + u"\n"_s + (p.date.isEmpty() ? u"No date"_s : p.date) + (p.note.isEmpty() ? QString() : u" — "_s + p.note));
    setWindowTitle(u"Picture %1 of %2"_s.arg(index + 1).arg(m_pictures.size()));
    m_previous->setEnabled(index > 0);
    m_next->setEnabled(index + 1 < m_pictures.size());
    m_other->setEnabled(!m_path.isEmpty());
    m_whole = true;
    scale();
}

void PictureViewer::scale()
{
    m_size->setText(m_whole ? u"Full Size"_s : u"Whole Picture"_s);
    m_size->setEnabled(!m_pixmap.isNull());
    if (m_pixmap.isNull()) {
        m_picture->setText(m_path.isEmpty() ? u"The file is missing. It was expected in:\n%1"_s.arg(m_db.pictureFolder())
                                            : u"This file cannot be shown."_s);
        m_picture->adjustSize();
        return;
    }
    const double ratio = devicePixelRatioF();
    QPixmap shown = m_pixmap;
    if (m_whole) {
        const QSize space = m_area->maximumViewportSize() * ratio;
        if (m_pixmap.width() > space.width() || m_pixmap.height() > space.height())
            shown = m_pixmap.scaled(space, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    shown.setDevicePixelRatio(ratio);
    m_picture->setPixmap(shown);
    m_picture->adjustSize();
}

void PictureViewer::resizeEvent(QResizeEvent *event)
{
    QDialog::resizeEvent(event);
    if (m_whole)
        scale();
}

void PictureViewer::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)
        showPicture(m_current + (event->key() == Qt::Key_Right ? 1 : -1));
    else
        QDialog::keyPressEvent(event);
}

bool PictureViewer::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonDblClick && !m_pixmap.isNull()) {
        // The same place stays in the middle.
        const QPointF at = static_cast<QMouseEvent *>(event)->position();
        const double x = at.x() / m_picture->width(), y = at.y() / m_picture->height();
        m_whole = !m_whole;
        scale();
        m_area->ensureVisible(int(x * m_picture->width()), int(y * m_picture->height()), m_area->viewport()->width() / 2,
                              m_area->viewport()->height() / 2);
        return true;
    }
    return QDialog::eventFilter(object, event);
}

// ---- PictureImportDialog ----

PictureImportDialog::PictureImportDialog(Database &db, const QStringList &paths, QWidget *parent, const QString &table) : QDialog(parent), m_db(db)
{
    const bool ofRows = !table.isEmpty();
    setWindowTitle(ofRows ? u"Import Pictures of "_s + table : u"Import Pictures of Plots"_s);
    resize(760, 560);
    QHash<QString, Database::PlotPlace> places;
    QStringList keys;
    if (ofRows) {
        const UserTable shape = db.userTable(table);
        keys = shape.keyColumns().isEmpty() ? QStringList{shape.columns.value(0).name} : shape.keyColumns();
        const QHash<QString, qint64> rows = db.rowNames(shape);
        for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
            if (*it >= 0) // otherwise it is not known which row
                places.insert(it.key(), {*it, table});
        }
    } else {
        places = db.plotPlaces();
    }
    const PlotNames names(places);
    const QString one = ofRows ? u"row"_s : u"plot"_s;
    const QStringList suffixes = pictureSuffixes();
    Rows rows;
    QSet<QString> trials;
    QSet<qint64> plots;
    qsizetype unknown = 0;
    QFileInfoList files;
    for (const QString &path : paths) {
        if (!QFileInfo(path).isDir()) {
            files << QFileInfo(path);
            continue;
        }
        QDirIterator folder(path, QDir::Files, QDirIterator::Subdirectories);
        while (folder.hasNext())
            files << QFileInfo(folder.next());
    }
    for (const QFileInfo &file : std::as_const(files)) {
        if (!suffixes.contains(file.suffix().toLower()))
            continue;
        const QString plot = names.plotOf(file.fileName());
        if (plot.isEmpty()) {
            ++unknown;
            m_warnings << file.fileName() + u": no single "_s + one + u" with this name"_s;
            rows << QVariantList{0, file.fileName(), u"(no "_s + one + u" found)"_s, QVariant()};
            continue;
        }
        const Database::PlotPlace place = places[plot];
        m_new << NewPicture{ofRows ? PictureOf::Row : PictureOf::Plot, place.id, file.filePath(), {}, {}, table};
        trials << place.trial;
        plots << place.id;
        rows << QVariantList{place.id, file.fileName(), plot, place.trial};
    }
    std::stable_sort(rows.begin(), rows.end(), [](const QVariantList &a, const QVariantList &b) {
        return (a[0].toLongLong() == 0) > (b[0].toLongLong() == 0); // the ones to look at first
    });
    QStringList text;
    if (rows.isEmpty()) {
        text << u"There are no pictures here."_s;
    } else {
        text << (ofRows ? amount(m_new.size()) + u" for %1 row%2 will be added."_s.arg(plots.size()).arg(plots.size() == 1 ? QString() : u"s"_s)
                        : u"%1 for %2 plot%3 in %4 trial%5 will be added."_s.arg(amount(m_new.size())).arg(plots.size())
                    .arg(plots.size() == 1 ? QString() : u"s"_s).arg(trials.size()).arg(trials.size() == 1 ? QString() : u"s"_s));
        if (unknown > 0)
            text << amount(unknown) + u" will be skipped, because no single "_s + one + u" has this name."_s;
    }
    text << (ofRows ? u"A file name must start with what is in "_s + keys.join(u" and "_s) + (keys.size() > 1 ? u", with _ between them"_s : QString())
                          + u", such as A12.jpg, A12_1.jpg or A12 front.jpg for A12."_s
                    : u"A file name must start with the barcode of the plot, such as PLOT123.jpg, PLOT123_1.jpg or PLOT123 spike.jpg."_s);
    auto *label = new QLabel(text.join(u'\n'));
    label->setWordWrap(true);
    auto *list = new DataTable;
    list->setSource({u"File"_s, ofRows ? u"Row"_s : u"Plot"_s, ofRows ? u"Table"_s : u"Trial"_s}, [rows](const RowSink &sink) {
        for (const QVariantList &row : rows)
            sink(row);
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->addButton(u"Import"_s, QDialogButtonBox::AcceptRole)->setEnabled(!m_new.isEmpty());
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(label);
    layout->addWidget(list, 1);
    layout->addWidget(buttons);
}

void PictureImportDialog::accept()
{
    Database::AddedPictures result;
    if (!attempt(this, u"Pictures Not Added"_s, [&] {
            withProgress(this, u"Adding pictures..."_s, [&](const Database::Progress &progress) { result = m_db.addPictures(m_new, progress); });
        }))
        return;
    m_summary = u"%1 added."_s.arg(amount(result.added));
    if (result.duplicates > 0)
        m_summary += u"\n%1 had been added before."_s.arg(amount(result.duplicates));
    if (!m_warnings.isEmpty() || !result.problems.isEmpty())
        m_summary += u"\n%1 skipped."_s.arg(amount(m_warnings.size() + result.problems.size()));
    m_warnings += result.problems;
    QDialog::accept();
}

bool importPlotPictures(Database &db, QStringList paths, QWidget *parent, const QString &table)
{
    if (paths.isEmpty()) {
        const QString folder = QFileDialog::getExistingDirectory(parent, table.isEmpty() ? u"Folder with Pictures of Plots"_s : u"Folder with Pictures"_s, appSettings().value(folderKey).toString());
        if (folder.isEmpty())
            return false;
        appSettings().setValue(folderKey, folder);
        paths << folder;
    }
    bool added = false;
    attempt(parent, u"Import Error"_s, [&] {
        PictureImportDialog dialog(db, paths, parent, table);
        if (dialog.exec() != QDialog::Accepted)
            return;
        added = true;
        showResult(parent, u"Import Complete"_s, dialog.summary(), dialog.warnings());
    });
    return added;
}
