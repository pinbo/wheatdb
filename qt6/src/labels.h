#pragma once

#include "tablereader.h"

#include <QJsonObject>
#include <QRectF>

struct LabelLine {
    QString text; // may contain fields: "Entry {entry_number} | Rep {rep}"
    double size = 8; // points
    bool bold = false;
    QString align = QStringLiteral("left"); // left, center or right
};

// Where a code or the text goes between the margins of the label.
struct LabelPlace {
    int across = 0; // 0 left, 1 center, 2 right
    int down = 0;   // 0 top, 1 middle, 2 bottom
    double moveRight = 0, moveDown = 0; // from there; may be negative
};

// Measured from the top left corner of the label. Codes that are not printed are null.
struct LabelLayout {
    QRectF qr, bars;
    QRectF text;        // the space for the text
    QPointF textAnchor; // where the text goes in it, if its place is chosen
};

// Size and content of a label. Lengths are in inches, or in millimetres if metric.
struct LabelDesign {
    QString sizeName;
    bool metric = false;
    double width = 2.625, height = 1;
    bool sheet = true; // several labels on a page; otherwise a roll with one label per page
    double pageWidth = 8.5, pageHeight = 11;
    double marginTop = 0.5, marginLeft = 0.1875;
    double gapX = 0.125, gapY = 0;
    int columns = 3, rows = 10;

    // Between the edges of the label and its content
    double insetTop = 0.06, insetBottom = 0.06, insetLeft = 0.06, insetRight = 0.06;
    bool outline = false;
    QList<LabelLine> lines;
    bool textAuto = true; // the text fills the largest free space
    LabelPlace textPlace; // otherwise
    double textWidth = 0; // 0: as wide as needed
    bool qr = true;
    double qrSize = 0.6;
    LabelPlace qrPlace{2, 0};
    bool bars = false; // Code 128
    double barHeight = 0.3;
    double barWidth = 0; // 0: as wide as the margins allow
    LabelPlace barPlace{1, 2};
    QString codeField = QStringLiteral("plot_barcode");

    static LabelDesign standard();
    void setMetric(bool on); // converts all lengths
    void check() const;      // throws Error if the labels do not fit
    LabelLayout layout() const;
    double innerWidth() const { return width - insetLeft - insetRight; }
    double innerHeight() const { return height - insetTop - insetBottom; } // with the bars
    int perPage() const { return sheet ? columns * rows : 1; }
    QJsonObject toJson() const;
    static LabelDesign fromJson(const QJsonObject &json);
};

// Common label sizes. Only the size and the page layout are meaningful.
const QList<LabelDesign> &labelSizes();

// Fields named in the design that the data does not have.
QStringList unknownFields(const LabelDesign &design, const QStringList &fields);

// Width in millimetres of the thinnest bar of a Code 128 barcode with this text.
double thinnestBar(const LabelDesign &design, const QString &code);

// A complete Typst document that reads its data from a CSV file next to it.
QString labelScript(const LabelDesign &design, const QString &title, const QString &dataFile, int copies, int skip);
QByteArray labelCsv(const Table &data);

// The PDF, and next to it the script and the data it was made from.
struct LabelFiles {
    LabelFiles(const LabelDesign &design, const QString &title, const Table &data, const QString &pdf, int copies = 1,
               int skip = 0);
    QStringList changedFiles() const; // script or data already there with other content
    void write() const;               // replaces them and makes the PDF

    QString pdf, script, data;
    QByteArray scriptText, dataText;
};

QString findTypst();
QStringList typstArguments(const QString &script, const QString &output);
