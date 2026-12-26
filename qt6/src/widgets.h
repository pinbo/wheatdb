#pragma once

#include "tablereader.h"

#include <QDialog>
#include <QHeaderView>
#include <QTableWidget>

#include <functional>

class QLineEdit;
class QTextDocument;

// Runs an action and shows any failure in a message box.
bool attempt(QWidget *parent, const QString &errorTitle, const std::function<void()> &action);

// Shows a result, with warnings (if any) in an expandable list.
void showResult(QWidget *parent, const QString &title, const QString &text, const QStringList &warnings = {});

// On landscape pages, for wide tables. Text is black whatever the colors of the screen are.
void writePdf(QTextDocument &document, const QString &path, const QString &title);
// Asks for a file and saves as PDF, OpenDocument or Markdown. Returns the path, empty if nothing was saved.
QString saveDocument(QWidget *parent, const QTextDocument &document, const QString &name);
void styleTables(QTextDocument *document); // thin lines around all cells

QString spreadsheetFilter(); // for file dialogs

struct DroppedKinds {
    QStringList suffixes = {}; // in lower case, empty for all files
    bool several = false;
    bool folders = false;
};
DroppedKinds oneSpreadsheet();

// Lets files be dragged into a window or page, anywhere, also onto its text boxes. Meanwhile the hint is shown.
// The action runs after the drop has ended, so that it may open windows.
void acceptFiles(QWidget *target, const QString &hint, const DroppedKinds &kinds,
                 const std::function<void(const QStringList &)> &action);

QLineEdit *searchBox(const QString &placeholder);

// Column headers with a filter box under each.
class FilterHeader : public QHeaderView {
    Q_OBJECT
public:
    explicit FilterHeader(QWidget *parent);
    void setColumns(const QStringList &names); // filters of columns that stay are kept
    const QStringList &names() const { return m_names; }
    int columns() const { return int(m_names.size()); }
    QString filter(int column) const;
    void clearFilters();
    QSize sizeHint() const override;
    void placeEditors();

signals:
    void filtersChanged();

protected:
    void updateGeometries() override;

private:
    QStringList m_names;
    QList<QLineEdit *> m_editors;
};

// Passes on all rows of a list, one at a time.
using RowSource = std::function<void(const RowSink &)>;

// Table of records with column filters, color scales, sorting by header click and CSV export.
class DataTable : public QTableWidget {
    Q_OBJECT
public:
    enum ColorScale { NoScale, GreenHigh, GreenLow, BlueHigh };
    // Set on items whose value must not take part in the color scale.
    static constexpr int NoScaleRole = Qt::UserRole + 2;

    // Color scales are remembered under this name.
    explicit DataTable(const QString &name = {}, QWidget *parent = nullptr);

    // The first value of each row is the record id and is not shown.
    void setRows(const QStringList &headers, const QList<QVariantList> &rows);
    // For lists that may be very long. At most limit rows are put on the screen, but filters, sorting and
    // exports read all rows from the source again if there are more.
    void setSource(const QStringList &headers, const RowSource &source, qsizetype limit = 5000);
    qint64 rowId(int row) const;
    QList<qint64> selectedIds() const; // in the order shown, without rows hidden by a filter
    qint64 selectedId() const;         // 0 unless exactly one row is selected
    int shownRows() const;
    qsizetype matchingRows() const { return m_partial ? m_matching : shownRows(); } // may be more than shown
    qsizetype totalRows() const { return m_partial ? m_total : rowCount(); }
    QString countText() const; // such as "120 of 3,000 rows"

    void setColorScale(int column, ColorScale scale);
    void colorAllNumbers(bool on);
    void clearFilters() { m_header->clearFilters(); }
    QColor scaleColor(const QModelIndex &index) const; // invalid if the cell has none

    bool isFiltered() const { return !filters().isEmpty(); }
    QList<qint64> matchingIds() const; // of all rows that match the filters, also those not shown

    // Asks for a file and writes the rows that match. Column names replace the headers if given.
    void exportCsv(const QString &fileName, const QStringList &columnNames = {}, bool selectedOnly = false);
    qsizetype writeCsv(const QString &path, const QStringList &columnNames = {},
                       bool selectedOnly = false); // returns the number of rows

signals:
    void filtered(); // also after new rows
    void filled();   // the cells are new, and may be styled

private:
    struct Range { double low, high; };
    using Filters = QList<std::pair<int, QString>>; // column, filter
    Filters filters() const;
    void applyFilters();
    void loadSource();
    void fill(const QStringList &headers, const QList<QVariantList> &rows);
    void showHeaderMenu(const QPoint &position);
    void storeColorScales();
    QString headerText(int column) const;

    FilterHeader *m_header;
    QString m_name;
    RowSource m_source;
    qsizetype m_limit = 0, m_total = 0, m_matching = 0;
    bool m_partial = false; // the source has more rows than are in the table
    int m_sortColumn = -1;
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;
    QHash<QString, ColorScale> m_scales; // by header text
    mutable QHash<int, Range> m_ranges;  // by column, worked out when first painted
};

// Cell that sorts numbers as numbers.
class ValueItem : public QTableWidgetItem {
public:
    explicit ValueItem(const QVariant &value);
    bool operator<(const QTableWidgetItem &other) const override;
};

struct Field {
    enum Kind { Text, Integer, Real, Choice, EditableChoice, Date };
    QString key;
    QString label;
    Kind kind = Text;
    QVariant value = {};
    QStringList options = {};
    bool required = false;
};

// A form built from a list of fields. Blank values are returned as invalid QVariants.
class FormDialog : public QDialog {
    Q_OBJECT
public:
    FormDialog(const QString &title, const QList<Field> &fields, QWidget *parent, const QString &hint = {});
    QVariantMap values() const { return m_values; }
    void accept() override;

private:
    QList<Field> m_fields;
    QList<QWidget *> m_editors;
    QVariantMap m_values;
};
