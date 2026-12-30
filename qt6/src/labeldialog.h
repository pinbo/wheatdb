#pragma once

#include "database.h"
#include "labels.h"

#include <QDialog>
#include <QTemporaryDir>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProcess;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QTableWidget;
class QTimer;

// What the labels are made of.
struct LabelSource {
    QString title; // of the window
    QString name;  // for the file
    QStringList orders;
    std::function<Table(int)> load; // in the order with this number
    LabelDesign standard = LabelDesign::standard();
    QString table = {}; // the last design is remembered for each table, and for all plots
};
// With a trial id of 0, for the plots of the subset.
LabelSource plotLabels(Database &db, qint64 trialId, const QString &trialCode);
LabelSource rowLabels(Database &db, const UserTable &table, const QList<qint64> &ids); // in this order

// Size and content of labels, with a preview made by Typst.
class LabelDialog : public QDialog {
    Q_OBJECT
public:
    LabelDialog(const LabelSource &source, QWidget *parent);

private:
    void showDesign(const LabelDesign &design);
    LabelDesign design() const;
    void addLine(const LabelLine &line);
    void moveLine(int step);
    void insertField(const QString &field);
    void loadData();
    void changed();
    void updatePreview();
    void showPreview();
    void listDesigns(const QString &current);
    void saveDesign();
    void deleteDesign();
    void createLabels();

    LabelSource m_source;
    Table m_data;
    bool m_loading = false; // while a design is put on screen
    QString m_sizeName;

    QComboBox *m_design;
    QPushButton *m_deleteDesign;
    QComboBox *m_size;
    QComboBox *m_unit;
    QComboBox *m_medium;
    QDoubleSpinBox *m_width, *m_height, *m_pageWidth, *m_pageHeight, *m_marginTop, *m_marginLeft, *m_gapX, *m_gapY,
        *m_insetTop, *m_insetBottom, *m_insetLeft, *m_insetRight, *m_qrSize, *m_barHeight, *m_barWidth, *m_qrRight, *m_qrDown, *m_barRight, *m_barDown, *m_textRight,
        *m_textDown, *m_textWidth;
    QSpinBox *m_columns, *m_rows;
    QWidget *m_sheetOptions;
    QTableWidget *m_lines;
    QCheckBox *m_qr, *m_bars, *m_outline;
    QComboBox *m_codeField;
    QComboBox *m_qrPlace, *m_barPlace; // row by row, three to a row
    QComboBox *m_textPlace;            // the same after Automatic
    QComboBox *m_order;
    QSpinBox *m_copies, *m_skip;
    QComboBox *m_previewKind;
    QScrollArea *m_previewArea;
    QLabel *m_preview;
    QLabel *m_status;
    QPushButton *m_create;
    QTimer *m_delay;
    QProcess *m_process;
    bool m_previewAgain = false;
    QTemporaryDir m_folder;
};
