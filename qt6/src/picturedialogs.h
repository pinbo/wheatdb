#pragma once

#include "database.h"

#include <QDialog>
#include <QImage>
#include <QPixmap>
#include <QThreadPool>

class DataTable;
class QLabel;
class QListWidget;
class QPushButton;
class QScrollArea;

// All pictures of a line, a plot or a trial, as small previews.
class PicturesDialog : public QDialog {
    Q_OBJECT
public:
    PicturesDialog(Database &db, PictureOf kind, qint64 id, const QString &name, QWidget *parent, const QString &table = {});
    ~PicturesDialog() override;
    bool changed() const { return m_changed; }
    void add(const QStringList &files);

private:
    void load();
    void showMore();
    void openPicture();
    void edit();
    void removeSelected();
    QList<qsizetype> selected() const;

    Database &m_db;
    PictureOf m_kind;
    qint64 m_id;
    QString m_table; // of a row
    bool m_changed = false;
    QList<Picture> m_pictures;
    QListWidget *m_list;
    QLabel *m_count;
    QPushButton *m_more;
    QPushButton *m_open;
    QPushButton *m_edit;
    QPushButton *m_remove;
    int m_round = 0; // previews of an earlier list are ignored
    QThreadPool m_pool;
};

// One picture at a time.
class PictureViewer : public QDialog {
    Q_OBJECT
public:
    PictureViewer(const Database &db, const QList<Picture> &pictures, qsizetype current, QWidget *parent);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void showPicture(qsizetype index);
    void scale();

    const Database &m_db;
    QList<Picture> m_pictures;
    qsizetype m_current = 0;
    bool m_whole = true; // or in its full size
    QString m_path;
    QPixmap m_pixmap;
    QScrollArea *m_area;
    QLabel *m_picture;
    QLabel *m_text;
    QPushButton *m_previous;
    QPushButton *m_next;
    QPushButton *m_size;
    QPushButton *m_other;
};

// Pictures of plots, or of the rows of a table, matched by file name.
class PictureImportDialog : public QDialog {
    Q_OBJECT
public:
    // Files, or folders with all in them. Without a table, for plots.
    PictureImportDialog(Database &db, const QStringList &paths, QWidget *parent, const QString &table = {});
    void accept() override;
    QString summary() const { return m_summary; }
    QStringList warnings() const { return m_warnings; }

private:
    Database &m_db;
    QList<NewPicture> m_new;
    QString m_summary;
    QStringList m_warnings;
};

// Asks for a folder if there are no paths. Returns whether pictures were added.
bool importPlotPictures(Database &db, QStringList paths, QWidget *parent, const QString &table = {});

// Shows the pictures. Returns whether something was changed.
bool showPictures(Database &db, PictureOf kind, qint64 id, const QString &name, QWidget *parent, const QString &table = {});

// Passes a window with progress and Cancel to the action, which appears if it takes long.
void withProgress(QWidget *parent, const QString &text, const std::function<void(const Database::Progress &)> &action);
