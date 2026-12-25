#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

// Reads the cells of an Excel 97-2004 workbook (.xls, BIFF8).
class XlsWorkbook {
public:
    explicit XlsWorkbook(const QString &path); // throws Error

    struct Cell {
        int row = 0; // from 0
        int column = 0;
        int format = 0; // number format id
        QVariant value; // QString, double or bool
    };

    QStringList sheetNames() const { return m_names; }
    QList<Cell> cells(const QString &sheet) const;
    QHash<int, QString> customFormats() const { return m_formats; }
    bool date1904() const { return m_date1904; }

private:
    QByteArray workbookStream(const QByteArray &file) const;
    void readGlobals();
    [[noreturn]] void damaged() const;

    QString m_path;
    QByteArray m_data;
    QStringList m_names;
    QList<quint32> m_offsets;
    QStringList m_strings;
    QHash<int, QString> m_formats;
    QList<int> m_cellFormats; // number format of each cell style
    bool m_date1904 = false;
};
