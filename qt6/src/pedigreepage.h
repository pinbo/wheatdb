#pragma once

#include "pages.h"

#include <QGraphicsView>

// Pedigree drawing with scroll, zoom and drag.
class PedigreeView : public QGraphicsView {
    Q_OBJECT
public:
    explicit PedigreeView(QWidget *parent = nullptr);
    void draw(const PedigreeGraph &graph, const QSet<int> &shown, const QSet<int> &highlighted);
    void fit();
    void zoom(double factor);

signals:
    void nodeActivated(int node);

protected:
    void wheelEvent(QWheelEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    bool viewportEvent(QEvent *event) override;
};

class PedigreePage : public Page {
    Q_OBJECT
public:
    explicit PedigreePage(Database &db);
    void refresh() override;
    void showLines(const QList<qint64> &germplasmIds);

private:
    enum Scope { OneLine, AllLines, ChosenLines, FirstTrial };
    void updateScopes();
    void draw();
    void exportImage();

    QComboBox *m_scope;
    QComboBox *m_line;
    QCheckBox *m_ancestors;
    QCheckBox *m_descendants;
    PedigreeView *m_view;
    QLabel *m_status;
    PedigreeGraph m_graph;
    QList<qint64> m_chosen;
};
