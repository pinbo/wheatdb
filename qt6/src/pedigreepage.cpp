#include "pedigreepage.h"

#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QFileDialog>
#include <QGraphicsPathItem>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

using namespace Qt::StringLiterals;

namespace {

constexpr double boxWidth = 190, boxHeight = 30, columnStep = 270, rowStep = 42;
constexpr int largestDrawing = 3000;
const QColor femaleColor(190, 60, 110), maleColor(45, 105, 190), selectionColor(120, 120, 120);

QString doseLabel(int dose)
{
    return dose == 1 ? QString() : dose == 0 ? u"BC"_s : u"×%1"_s.arg(dose);
}

} // namespace

PedigreeView::PedigreeView(QWidget *parent) : QGraphicsView(parent)
{
    setScene(new QGraphicsScene(this));
    setRenderHint(QPainter::Antialiasing);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setBackgroundBrush(Qt::white); // the same on screen, in dark mode and on paper
}

void PedigreeView::draw(const PedigreeGraph &graph, const QSet<int> &shown, const QSet<int> &highlighted)
{
    scene()->clear();
    const PedigreeGraph::Layout layout = graph.layout(shown);
    const auto scaled = [](const QPointF &place) { return QPointF(place.x() * columnStep, place.y() * rowStep); };
    const auto position = [&](int node) { return scaled(layout.places[node]); };
    const auto connectParent = [&](int child, int parent, const QColor &color, int dose, double offset) {
        if (parent < 0 || !shown.contains(parent))
            return;
        const QPointF to = position(child) + QPointF(0, boxHeight / 2 + offset);
        QPainterPath path(position(parent) + QPointF(boxWidth, boxHeight / 2));
        const auto curveTo = [&path](const QPointF &end) {
            const QPointF start = path.currentPosition();
            const double bend = std::max(40.0, std::abs(end.x() - start.x()) / 2);
            path.cubicTo(start + QPointF(bend, 0), end - QPointF(bend, 0), end);
        };
        for (const QPointF &place : layout.bends.value({parent, child})) {
            const QPointF left = scaled(place) + QPointF(0, boxHeight / 2);
            curveTo(left);
            path.lineTo(left + QPointF(boxWidth, 0));
        }
        curveTo(to);
        scene()->addPath(path, QPen(color, dose == 1 ? 1.4 : 2.6))->setZValue(-1);
        if (dose != 1) {
            auto *label = scene()->addSimpleText(doseLabel(dose));
            label->setBrush(color);
            label->setPos(to + QPointF(-30, offset < 0 ? -17 : 1));
        }
    };
    for (int n : shown) {
        const PedigreeNode &node = graph.nodes()[n];
        const bool selection = node.male < 0;
        connectParent(n, node.female, selection ? selectionColor : femaleColor, node.femaleDose, selection ? 0 : -6);
        connectParent(n, node.male, maleColor, node.maleDose, 6);

        QPainterPath box;
        box.addRoundedRect(0, 0, boxWidth, boxHeight, 6, 6);
        const bool marked = highlighted.contains(n);
        QPen border(marked ? QColor(200, 120, 0) : QColor(110, 110, 110), marked ? 2.4 : 1);
        if (node.kind != PedigreeNode::Line)
            border.setStyle(Qt::DashLine);
        const QColor fill = marked ? QColor(255, 236, 190)
            : node.kind == PedigreeNode::Line ? QColor(214, 236, 214) : QColor(244, 244, 244);
        auto *item = scene()->addPath(box, border, fill);
        item->setPos(position(n));
        item->setData(0, n);
        const QString origin = node.kind == PedigreeNode::Line ? node.info
            : node.kind == PedigreeNode::Cross ? u"Cross named only in a pedigree"_s
                                               : u"Ancestor named only in a pedigree"_s;
        item->setToolTip((node.name + u'\n' + origin).trimmed());

        auto *text = new QGraphicsSimpleTextItem(item);
        QFont font = text->font();
        font.setPixelSize(12);
        font.setBold(node.kind == PedigreeNode::Line);
        text->setFont(font);
        text->setText(QFontMetricsF(font).elidedText(node.name, Qt::ElideMiddle, boxWidth - 14));
        text->setBrush(QColor(25, 25, 25));
        text->setPos(7, (boxHeight - text->boundingRect().height()) / 2);
    }
    setSceneRect(scene()->itemsBoundingRect().adjusted(-30, -30, 30, 30));
}

void PedigreeView::fit()
{
    if (scene()->items().isEmpty())
        return;
    fitInView(sceneRect(), Qt::KeepAspectRatio);
    if (transform().m11() > 1.2)
        setTransform(QTransform::fromScale(1.2, 1.2));
    else if (transform().m11() < 0.45) { // too small to read: start at the top left instead
        setTransform(QTransform::fromScale(0.7, 0.7));
        centerOn(sceneRect().topLeft());
    }
}

void PedigreeView::zoom(double factor)
{
    const double scaled = transform().m11() * factor;
    if (scaled > 0.03 && scaled < 8)
        scale(factor, factor);
}

void PedigreeView::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        zoom(std::pow(1.0015, event->angleDelta().y()));
        event->accept();
    } else {
        QGraphicsView::wheelEvent(event);
    }
}

bool PedigreeView::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::NativeGesture) {
        const auto *gesture = static_cast<QNativeGestureEvent *>(event);
        if (gesture->gestureType() == Qt::ZoomNativeGesture) {
            zoom(1 + gesture->value());
            return true;
        }
    }
    return QGraphicsView::viewportEvent(event);
}

void PedigreeView::mouseDoubleClickEvent(QMouseEvent *event)
{
    for (const QGraphicsItem *item : items(event->pos())) {
        const QVariant node = item->data(0);
        if (node.isValid()) {
            emit nodeActivated(node.toInt());
            return;
        }
    }
}

PedigreePage::PedigreePage(Database &db) : Page(db)
{
    m_scope = new QComboBox;
    m_line = new QComboBox;
    m_line->setEditable(true);
    m_line->setInsertPolicy(QComboBox::NoInsert);
    m_line->completer()->setFilterMode(Qt::MatchContains);
    m_line->completer()->setCompletionMode(QCompleter::PopupCompletion);
    m_ancestors = new QCheckBox(u"Ancestors"_s);
    m_ancestors->setChecked(true);
    m_descendants = new QCheckBox(u"Descendants"_s);
    m_descendants->setChecked(true);
    connect(m_scope, &QComboBox::currentIndexChanged, this, &PedigreePage::draw);
    connect(m_line, &QComboBox::currentIndexChanged, this, &PedigreePage::draw);
    connect(m_ancestors, &QCheckBox::toggled, this, &PedigreePage::draw);
    connect(m_descendants, &QCheckBox::toggled, this, &PedigreePage::draw);

    m_view = new PedigreeView;
    connect(m_view, &PedigreeView::nodeActivated, this, [this](int node) {
        const QSignalBlocker scopeBlocker(m_scope), lineBlocker(m_line);
        m_scope->setCurrentIndex(m_scope->findData(int(OneLine)));
        m_line->setCurrentIndex(m_line->findData(node));
        draw();
    });

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(u"Show:"_s));
    top->addWidget(m_scope);
    top->addWidget(m_line, 1);
    top->addWidget(m_ancestors);
    top->addWidget(m_descendants);
    addButton(top, u"−"_s, [this] { m_view->zoom(1 / 1.25); })->setToolTip(u"Zoom out"_s);
    addButton(top, u"+"_s, [this] { m_view->zoom(1.25); })->setToolTip(u"Zoom in"_s);
    addButton(top, u"Fit"_s, [this] { m_view->fit(); });
    addButton(top, u"Export..."_s, [this] { exportImage(); });
    m_status = new QLabel;
    m_status->setWordWrap(true);
    auto *legend = new QLabel(u"<span style='color:#be3c6e'>━</span> female &nbsp; "
                              u"<span style='color:#2d69be'>━</span> male &nbsp; "
                              u"<span style='color:#787878'>━</span> selection &nbsp;|&nbsp; "
                              u"green: in the database, dashed: only named in a pedigree &nbsp;|&nbsp; "
                              u"double-click a box to focus on it, drag to move, pinch or Ctrl/Cmd-scroll to zoom"_s);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_status);
    layout->addWidget(legend);
}

void PedigreePage::updateScopes()
{
    const QSignalBlocker blocker(m_scope);
    const QVariant current = m_scope->count() ? m_scope->currentData() : QVariant(int(AllLines));
    m_scope->clear();
    m_scope->addItem(u"All lines"_s, int(AllLines));
    m_scope->addItem(u"One line"_s, int(OneLine));
    if (!m_chosen.isEmpty())
        m_scope->addItem(u"Selected lines (%1)"_s.arg(m_chosen.size()), int(ChosenLines));
    for (const QVariantList &trial : m_db.trials())
        m_scope->addItem(u"Entries of "_s + trial[1].toString(), FirstTrial + trial[0].toLongLong());
    m_scope->setCurrentIndex(std::max(0, m_scope->findData(current)));
}

void PedigreePage::refresh()
{
    attempt(this, u"Database Error"_s, [this] {
        m_graph = m_db.pedigrees();
        updateScopes();
        const QSignalBlocker blocker(m_line);
        const QString current = m_line->currentText();
        m_line->clear();
        for (int i = 0; i < m_graph.nodes().size(); ++i)
            m_line->addItem(m_graph.nodes()[i].name, i);
        m_line->setCurrentIndex(std::max(0, m_line->findText(current, Qt::MatchExactly)));
    });
    draw();
}

void PedigreePage::showLines(const QList<qint64> &ids)
{
    m_chosen = ids;
    refresh();
    m_scope->setCurrentIndex(m_scope->findData(int(ChosenLines)));
}

void PedigreePage::draw()
{
    attempt(this, u"Pedigree Error"_s, [this] {
        const qint64 scope = m_scope->currentData().toLongLong();
        m_line->setEnabled(scope == OneLine);
        m_ancestors->setEnabled(scope != AllLines);
        m_descendants->setEnabled(scope != AllLines);

        QList<int> start;
        QSet<int> shown, highlighted;
        int alone = 0;
        if (scope == AllLines) {
            QSet<int> related;
            for (int i = 0; i < m_graph.nodes().size(); ++i) {
                const PedigreeNode &n = m_graph.nodes()[i];
                for (int parent : {n.female, n.male}) {
                    if (parent >= 0)
                        related << parent << i;
                }
            }
            shown = related;
            alone = int(m_graph.nodes().size() - shown.size());
        } else {
            if (scope == OneLine) {
                if (m_line->currentIndex() >= 0)
                    start << m_line->currentData().toInt();
            } else {
                for (qint64 id : scope == ChosenLines ? m_chosen : m_db.entriesOf(scope - FirstTrial)) {
                    if (const int node = m_graph.nodeOf(id); node >= 0)
                        start << node;
                }
            }
            highlighted = QSet<int>(start.cbegin(), start.cend());
            shown = m_graph.relatives(start, m_ancestors->isChecked(), m_descendants->isChecked());
        }

        if (shown.size() > largestDrawing) {
            m_view->draw(m_graph, {}, {});
            m_status->setText(u"%1 lines are too many to draw at once (limit %2). Choose one line or a trial, "
                              u"or select lines in Germplasm and click Pedigree Tree."_s
                                  .arg(shown.size()).arg(largestDrawing));
            return;
        }
        m_view->draw(m_graph, shown, highlighted);
        m_view->fit();
        int inDatabase = 0;
        for (int n : std::as_const(shown))
            inDatabase += m_graph.nodes()[n].kind == PedigreeNode::Line;
        QString status = u"%1 lines in the database, %2 ancestors and crosses named only in pedigrees."_s
                             .arg(inDatabase).arg(shown.size() - inDatabase);
        if (alone > 0)
            status += u" %1 line(s) without any pedigree are not drawn."_s.arg(alone);
        m_status->setText(status);
    });
}

void PedigreePage::exportImage()
{
    if (m_view->scene()->items().isEmpty())
        return;
    QString filter;
    QString path = QFileDialog::getSaveFileName(this, u"Export Pedigree"_s, u"pedigree.pdf"_s,
                                                u"PDF (*.pdf);;PNG Image (*.png)"_s, &filter);
    if (path.isEmpty())
        return;
    if (attempt(this, u"Export Error"_s, [&] {
            const QRectF area = m_view->sceneRect();
            const QString problem = u"Cannot write %1"_s.arg(path);
            if (path.endsWith(".png"_L1, Qt::CaseInsensitive)) {
                // Twice the screen size, less if the image would become too large.
                const double scale = std::min(2.0, 16000 / std::max(area.width(), area.height()));
                QImage image((area.size() * scale).toSize(), QImage::Format_RGB32);
                image.fill(Qt::white);
                QPainter painter(&image);
                painter.setRenderHint(QPainter::Antialiasing);
                m_view->scene()->render(&painter, {}, area);
                painter.end();
                if (!image.save(path))
                    throw Error(problem);
            } else {
                if (!path.endsWith(".pdf"_L1, Qt::CaseInsensitive))
                    path += u".pdf"_s;
                QPdfWriter pdf(path);
                // One page of the size of the drawing (at most the 200 inches PDF readers accept).
                const double points = std::min(1.0, 14000 / std::max(area.width(), area.height()));
                pdf.setPageSize(QPageSize(area.size() * points, QPageSize::Point, {}, QPageSize::ExactMatch));
                pdf.setPageMargins({});
                QPainter painter;
                if (!painter.begin(&pdf))
                    throw Error(problem);
                m_view->scene()->render(&painter, {}, area);
                painter.end();
            }
        }))
        showResult(this, u"Export Complete"_s, u"Saved to:\n"_s + path);
}
