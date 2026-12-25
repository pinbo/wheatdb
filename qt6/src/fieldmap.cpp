#include "fieldmap.h"

#include <QHelpEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QScrollBar>
#include <QToolTip>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

constexpr QSizeF normalCell(110, 44);
constexpr double maxZoom = 3;
constexpr double smallestText = 7; // pixels

} // namespace

FieldMap::FieldMap(QWidget *parent) : QAbstractScrollArea(parent)
{
    viewport()->setCursor(Qt::OpenHandCursor);
    m_top = fontMetrics().height() + 8;
}

void FieldMap::setPlots(const QList<Plot> &plots)
{
    m_plots = plots;
    QRect field;
    for (const Plot &p : plots)
        field |= QRect(p.pass, p.range, 1, 1);
    m_left = fontMetrics().horizontalAdvance(u"Range %1"_s.arg(std::max(field.bottom(), 10))) + 12;
    if (field != m_field) {
        m_field = field;
        m_fit = true;
    }
    updateBars();
    emit zoomed();
}

void FieldMap::setEmptyText(const QString &text)
{
    m_emptyText = text;
    viewport()->update();
}

QSizeF FieldMap::fitSize() const
{
    if (m_field.isEmpty())
        return normalCell;
    const QSizeF space = maximumViewportSize() - QSize(m_left + 1, m_top + 1);
    return {std::clamp(space.width() / columns(), 0.5, normalCell.width()),
            std::clamp(space.height() / rows(), 0.5, normalCell.height())};
}

double FieldMap::fitZoom() const
{
    const QSizeF size = fitSize();
    return std::min(size.width() / normalCell.width(), size.height() / normalCell.height());
}

// Never smaller than needed in either direction: a long, narrow field keeps wide cells with readable names.
QSizeF FieldMap::cellSize() const
{
    return m_fit ? fitSize() : fitSize().expandedTo(normalCell * m_zoom);
}

void FieldMap::updateBars()
{
    const QSizeF cell = cellSize();
    const QSize content(int(std::ceil(m_left + cell.width() * columns())), int(std::ceil(m_top + cell.height() * rows())));
    const QSize space = maximumViewportSize();
    // A bar takes space, which may make the other one necessary.
    const int bar = horizontalScrollBar()->sizeHint().height();
    bool across = !m_fit && content.width() > space.width();
    const bool down = !m_fit && content.height() > space.height() - (across ? bar : 0);
    across = !m_fit && content.width() > space.width() - (down ? bar : 0);
    const QSize view = space - QSize(down ? bar : 0, across ? bar : 0);
    horizontalScrollBar()->setRange(0, across ? content.width() + 1 - view.width() : 0);
    verticalScrollBar()->setRange(0, down ? content.height() + 1 - view.height() : 0);
    horizontalScrollBar()->setPageStep(view.width());
    verticalScrollBar()->setPageStep(view.height());
    horizontalScrollBar()->setSingleStep(20);
    verticalScrollBar()->setSingleStep(20);
    viewport()->update();
}

void FieldMap::fit()
{
    m_fit = true;
    updateBars();
    emit zoomed();
}

bool FieldMap::canZoomIn() const
{
    return !m_field.isEmpty() && (m_fit ? fitZoom() : m_zoom) < maxZoom;
}

void FieldMap::zoomBy(double factor, const QPointF &fixedPoint)
{
    if (m_field.isEmpty() || !(factor > 0))
        return;
    const QSizeF before = cellSize();
    const double x = std::max(0.0, fixedPoint.x() - m_left + horizontalScrollBar()->value()) / before.width();
    const double y = std::max(0.0, fixedPoint.y() - m_top + verticalScrollBar()->value()) / before.height();
    const double zoom = std::min(maxZoom, (m_fit ? fitZoom() : m_zoom) * factor);
    m_fit = zoom <= fitZoom() * 1.0001;
    m_zoom = zoom;
    updateBars();
    const QSizeF after = cellSize();
    horizontalScrollBar()->setValue(qRound(x * after.width() + m_left - fixedPoint.x()));
    verticalScrollBar()->setValue(qRound(y * after.height() + m_top - fixedPoint.y()));
    emit zoomed();
}

// Range 1 is at the bottom, as seen from the front of the field.
QRectF FieldMap::plotRect(int range, int pass) const
{
    const QSizeF cell = cellSize();
    return {m_left + (pass - m_field.left()) * cell.width() - horizontalScrollBar()->value(),
            m_top + (m_field.bottom() - range) * cell.height() - verticalScrollBar()->value(), cell.width(), cell.height()};
}

void FieldMap::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    const QRect view = viewport()->rect();
    painter.fillRect(view, palette().base());
    if (m_field.isEmpty()) {
        painter.drawText(view, Qt::AlignCenter, m_emptyText);
        return;
    }
    const QSizeF cell = cellSize();
    QColor line = palette().color(QPalette::Text);
    line.setAlpha(cell.width() < 6 || cell.height() < 6 ? 0 : 50);

    // The largest text that fits: both lines, only the value, or none when seen from afar.
    double nameWidth = 1, briefWidth = 1;
    QFont bold = font();
    bold.setPixelSize(100);
    bold.setBold(true);
    const QFontMetricsF metrics(bold);
    for (const Plot &p : std::as_const(m_plots)) {
        nameWidth = std::max(nameWidth, metrics.horizontalAdvance(p.name) / 100);
        nameWidth = std::max(nameWidth, metrics.horizontalAdvance(p.value) / 100);
        briefWidth = std::max(briefWidth, metrics.horizontalAdvance(p.brief) / 100);
    }
    const double normalText = QFontInfo(font()).pixelSize() * std::max(1.0, m_fit ? 1.0 : m_zoom);
    const auto textSize = [&](double width, int lines) {
        return std::min({normalText, (cell.width() - 4) / width, (cell.height() - 2) / (1.25 * lines)});
    };
    bool both = true;
    double size = std::min(normalText, (cell.height() - 2) / 2.5);
    if (const double whole = textSize(nameWidth, 2); whole >= smallestText)
        size = whole;
    else if (size < smallestText || cell.width() < 60) { // long names are shortened in wide cells
        both = false;
        size = textSize(briefWidth, 1);
    }

    painter.setClipRect(view.adjusted(m_left, m_top, 0, 0));
    for (const Plot &p : std::as_const(m_plots)) {
        const QRectF r = plotRect(p.range, p.pass);
        if (!r.intersects(view))
            continue;
        if (p.color.isValid())
            painter.fillRect(r, p.color);
        painter.setPen(line);
        painter.drawRect(r);
        if (size < smallestText)
            continue;
        QFont f = font();
        f.setPixelSize(int(size));
        f.setBold(p.bold);
        f.setStrikeOut(p.struck);
        painter.setFont(f);
        painter.setPen(p.color.isValid() ? QColor(Qt::black) : palette().color(QPalette::Text));
        const QString name = both ? QFontMetricsF(f).elidedText(p.name, Qt::ElideRight, cell.width() - 4) : QString();
        painter.drawText(r, Qt::AlignCenter, both ? name + u'\n' + p.value : p.brief);
    }

    // Headers stay in view. Numbers are left out where they would overlap.
    painter.setFont(font());
    const auto header = [&](const QRect &area) {
        painter.setClipRect(area);
        painter.fillRect(area, palette().window());
        painter.setPen(palette().color(QPalette::WindowText));
    };
    const auto every = [](double space, double needed) {
        for (int step : {1, 2, 5, 10, 20, 50, 100, 200, 500})
            if (step * space >= needed)
                return step;
        return 1000;
    };
    const double passWidth = fontMetrics().horizontalAdvance(u"Pass %1"_s.arg(m_field.right()));
    const double numberWidth = fontMetrics().horizontalAdvance(QString::number(m_field.right()));
    const bool words = cell.width() >= passWidth + 6;
    header({m_left, 0, view.width() - m_left, m_top});
    for (int pass = m_field.left(), step = every(cell.width(), numberWidth + 6); pass <= m_field.right(); ++pass) {
        const QRectF r = plotRect(m_field.bottom(), pass);
        if (step == 1 || pass % step == 0)
            painter.drawText(QRectF((m_fit ? std::min(r.center().x(), view.width() - numberWidth / 2 - 2) : r.center().x()) - 100, 0, 200, m_top), Qt::AlignCenter,
                             words ? u"Pass %1"_s.arg(pass) : QString::number(pass));
    }
    header({0, m_top, m_left, view.height() - m_top});
    const auto headerCenter = [&, half = fontMetrics().height() / 2.0](double y) { // not cut off at the ends of the field
        return m_fit ? std::clamp(y, m_top + half, view.height() - half) : y;
    };
    for (int range = m_field.top(), step = every(cell.height(), fontMetrics().height()); range <= m_field.bottom(); ++range) {
        const QRectF r = plotRect(range, m_field.left());
        if (step == 1 || range % step == 0)
            painter.drawText(QRectF(0, headerCenter(r.center().y()) - 20, m_left - 6, 40), Qt::AlignRight | Qt::AlignVCenter,
                             u"Range %1"_s.arg(range));
    }
    header({0, 0, m_left, m_top});
    if (!words)
        painter.drawText(QRect(0, 0, m_left - 6, m_top), Qt::AlignRight | Qt::AlignVCenter, u"Pass"_s);
}

void FieldMap::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    if (!m_fit && m_zoom <= fitZoom())
        m_fit = true;
    updateBars();
    emit zoomed();
}

void FieldMap::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) // Cmd on a Mac
        zoomBy(std::pow(1.0015, event->angleDelta().y()), event->position());
    else
        QAbstractScrollArea::wheelEvent(event);
}

void FieldMap::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragged = event->pos();
        viewport()->setCursor(Qt::ClosedHandCursor);
    }
}

void FieldMap::mouseMoveEvent(QMouseEvent *event)
{
    if (!(event->buttons() & Qt::LeftButton))
        return;
    const QPoint moved = event->pos() - m_dragged;
    m_dragged = event->pos();
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - moved.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() - moved.y());
}

void FieldMap::mouseReleaseEvent(QMouseEvent *)
{
    viewport()->setCursor(Qt::OpenHandCursor);
}

bool FieldMap::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::NativeGesture) {
        const auto *gesture = static_cast<QNativeGestureEvent *>(event);
        if (gesture->gestureType() == Qt::ZoomNativeGesture) {
            zoomBy(1 + gesture->value(), gesture->position());
            return true;
        }
    } else if (event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        if (help->pos().x() >= m_left && help->pos().y() >= m_top) {
            for (const Plot &p : std::as_const(m_plots)) {
                const QRectF r = plotRect(p.range, p.pass);
                if (r.contains(help->pos())) {
                    QToolTip::showText(help->globalPos(), p.tip, viewport(), r.toAlignedRect());
                    return true;
                }
            }
        }
        QToolTip::hideText();
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}
