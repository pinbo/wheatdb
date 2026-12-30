#pragma once

#include "chartdata.h"
#include "tablereader.h"

#include <QPixmap>
#include <QWidget>

#include <functional>

// Everything needed to draw one chart.
struct Chart {
    enum Type { Empty, Box, Histogram, Scatter, Ranking, Matrix };

    struct Mark {
        double x = 0, y = 0; // a box point, a scatter point (both), or a ranked mean (x)
        QString name;        // shown beside the mark when labelled
        QString details;     // shown on hover, unless made by describe
        bool check = false;
        qsizetype record = -1; // for describe
    };
    struct Group {
        QString name;
        QList<Mark> marks;
        bool check = false;
    };

    Type type = Empty;
    QString title;
    QString subtitle;
    QString xTitle;
    QString yTitle;
    QList<Group> groups; // boxes, histogram panels, scatter series; one group for a ranking
    bool showPoints = false;
    bool showTrend = false;
    enum Labels { NoLabels, CheckLabels, AllLabels } labels = NoLabels;
    Bins bins;
    Trend trend{};
    double mean = 0;             // reference line of a ranking
    QStringList names;           // matrix
    QList<QList<Trend>> matrix;
    std::function<QString(const Mark &)> describe; // makes the text of a mark only when it is needed
    QString groupTitle;          // what the groups are, for the table with the numbers
    QStringList dataHeaders;     // of a scatter plot, whose table has a row for each point
    std::function<void(const RowSink &)> dataRows;
};

void orderByMedian(QList<Chart::Group> &groups, int order); // 1: high first, 2: low first, 0: as they are
// Three colors can be told apart safely. The largest groups get them, the others become one. Returns whether there were more.
bool keepThreeGroups(QList<Chart::Group> &groups);
QString chartNumber(double v);
QString pText(double p);

class ChartView : public QWidget {
    Q_OBJECT
public:
    explicit ChartView(QWidget *parent = nullptr);
    void setChart(const Chart &chart);
    bool isEmpty() const { return m_chart.type == Chart::Empty; }
    void save(const QString &path) const; // .png or .pdf
    QImage image(double scale) const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct Hit {
        QRectF area;
        QString text;
        bool point;
        const Chart::Mark *mark = nullptr; // in m_chart
    };
    void draw(QPainter &p, const QSizeF &size, QList<Hit> *hits) const;
    void drawBoxes(QPainter &p, const QRectF &area, QList<Hit> *hits) const;
    void drawHistogram(QPainter &p, const QRectF &area, QList<Hit> *hits) const;
    void drawScatter(QPainter &p, const QRectF &area, QList<Hit> *hits) const;
    void drawRanking(QPainter &p, const QRectF &area, QList<Hit> *hits) const;
    void drawMatrix(QPainter &p, const QRectF &area, QList<Hit> *hits) const;
    bool sideways() const; // boxes lie down when there are many

    Chart m_chart;
    QList<Hit> m_hits;
    QPixmap m_drawing; // kept while the mouse moves over it
    int m_hover = -1;
};
