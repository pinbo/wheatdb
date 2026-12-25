#pragma once

#include <QAbstractScrollArea>
#include <QColor>
#include <QList>
#include <QString>

// A trial as seen from the front of the field, from the whole field in the window to single plots.
class FieldMap : public QAbstractScrollArea {
    Q_OBJECT
public:
    struct Plot {
        int range = 0, pass = 0;
        QString name, value; // two lines
        QString brief;       // when there is only space for one
        QString tip;
        QColor color; // invalid for none
        bool bold = false, struck = false;
    };
    explicit FieldMap(QWidget *parent = nullptr);
    void setPlots(const QList<Plot> &plots); // the zoom stays if the field has the same size

    void setEmptyText(const QString &text); // shown without plots

    void fit(); // the whole field, also when the window changes
    void zoomBy(double factor) { zoomBy(factor, viewport()->rect().center()); }
    void zoomBy(double factor, const QPointF &fixedPoint);
    bool isFit() const { return m_fit; }
    bool canZoomIn() const;
    QRectF plotRect(int range, int pass) const; // in the viewport

signals:
    void zoomed();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool viewportEvent(QEvent *event) override;

private:
    int columns() const { return m_field.width(); }
    int rows() const { return m_field.height(); }
    double fitZoom() const;
    QSizeF fitSize() const;
    QSizeF cellSize() const;
    void updateBars();

    QList<Plot> m_plots;
    QRect m_field; // passes and ranges in use
    bool m_fit = true;
    double m_zoom = 1; // of the normal size
    int m_left = 0, m_top = 0; // headers
    QPoint m_dragged;
    QString m_emptyText = QStringLiteral("The plots of this trial have no ranges and passes.");
};
