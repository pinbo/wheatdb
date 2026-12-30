#include "pictures.h"

#include "database.h"

#include <QCryptographicHash>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>

using namespace Qt::StringLiterals;

namespace {

const QString removedFolder = u"Removed"_s;

QString folderOf(const QString &database)
{
    const QFileInfo info(database);
    return info.absolutePath() + u'/' + info.completeBaseName() + u"_pictures"_s;
}

QString ownerColumn(PictureOf kind)
{
    return kind == PictureOf::Line ? u"germplasm_id"_s : kind == PictureOf::Plot ? u"plot_id"_s : kind == PictureOf::Trial ? u"trial_id"_s : u"row_id"_s;
}

// Without the characters that a file name cannot have on some system.
QString fileNameText(QString text)
{
    static const QRegularExpression forbidden(u"[\\\\/:*?\"<>|\\x00-\\x1f]"_s);
    return text.replace(forbidden, u"_"_s).trimmed();
}

// What identifies a row, for the name of the file.
QString rowLabel(const UserTable &table, const QVariantList &values)
{
    QStringList parts;
    for (int i = 0; i < table.columns.size(); ++i) {
        if (table.columns[i].key)
            parts << cellText(values[i]);
    }
    for (int i = 0; i < table.columns.size() && parts.isEmpty(); ++i) {
        if (values[i].isValid())
            parts << cellText(values[i]);
    }
    return parts.isEmpty() ? table.name : parts.join(u'_');
}

bool needsConversion(const QString &file)
{
    return QStringList{u"heic"_s, u"heif"_s, u"tif"_s, u"tiff"_s}.contains(QFileInfo(file).suffix().toLower());
}

// Phones of Apple use HEIC, which not all systems can show. JPEG works everywhere.
QString asJpeg(const QString &file, const QTemporaryDir &folder)
{
#ifdef Q_OS_MACOS
    const QString path = folder.filePath(u"converted.jpg"_s);
    QFile::remove(path);
    QProcess sips;
    sips.start(u"/usr/bin/sips"_s, {u"-s"_s, u"format"_s, u"jpeg"_s, file, u"--out"_s, path});
    sips.waitForFinished(60000);
    if (sips.exitStatus() != QProcess::NormalExit || sips.exitCode() != 0 || !QFileInfo::exists(path))
        throw Error(u"cannot be converted to JPEG"_s);
    return path;
#else
    Q_UNUSED(folder)
    throw Error(u"%1 pictures cannot be read on this system. Save it as JPEG first"_s.arg(QFileInfo(file).suffix().toUpper()));
#endif
}

} // namespace

QStringList pictureSuffixes()
{
    QStringList list{u"jpg"_s, u"jpeg"_s, u"png"_s, u"bmp"_s};
#ifdef Q_OS_MACOS
    list << u"heic"_s << u"heif"_s << u"tif"_s << u"tiff"_s;
#endif
    return list;
}

QString pictureDate(const QString &file, const QString &name)
{
    const auto usable = [](const QDate &date) { return date.isValid() && date.year() >= 1990 && date <= QDate::currentDate().addDays(1); };
    // Cameras write dates as text near the start. The earliest is when it was taken, others are of later changes.
    QDate earliest;
    if (QFile f(file); f.open(QIODevice::ReadOnly)) {
        static const QRegularExpression exif(u"(\\d{4}:\\d\\d:\\d\\d) \\d\\d:\\d\\d:\\d\\d"_s);
        const QString start = QString::fromLatin1(f.read(256 * 1024));
        for (const QRegularExpressionMatch &m : exif.globalMatch(start)) {
            const QDate date = QDate::fromString(m.captured(1), u"yyyy:MM:dd"_s);
            if (usable(date) && (!earliest.isValid() || date < earliest))
                earliest = date;
        }
    }
    if (!earliest.isValid()) {
        static const QRegularExpression inName(u"(?<!\\d)(20\\d\\d)([-_.]?)(\\d\\d)\\2(\\d\\d)(?!\\d)"_s);
        for (const QRegularExpressionMatch &m : inName.globalMatch(name)) {
            const QDate date(m.captured(1).toInt(), m.captured(3).toInt(), m.captured(4).toInt());
            if (usable(date))
                earliest = date;
        }
    }
    return earliest.isValid() ? earliest.toString(Qt::ISODate) : QString();
}

PlotNames::PlotNames(const QStringList &names)
{
    for (const QString &name : names) {
        const QString key = fileNameText(name).toLower();
        if (key.isEmpty())
            continue;
        if (m_names.contains(key))
            m_names.insert(key, QString()); // two plots, so it is not known which
        else
            m_names.insert(key, name);
    }
}

QString PlotNames::plotOf(const QString &fileName) const
{
    const QString name = QFileInfo(fileName).completeBaseName().toLower();
    for (qsizetype length = name.size(); length > 0; --length) {
        // PLOT12 is not the plot of PLOT123.jpg
        if (length < name.size() && name[length].isLetterOrNumber())
            continue;
        if (const auto it = m_names.constFind(name.first(length)); it != m_names.cend())
            return *it;
    }
    return {};
}

// ---- Database ----

QString Database::pictureFolder() const
{
    return folderOf(m_path);
}

QString Database::pictureFile(const QString &name) const
{
    QStringList folders{pictureFolder()};
    // A backup has no pictures of its own. It shows those of its database, also the ones removed since.
    static const QRegularExpression dated(u"^(.+)_\\d{4}-\\d\\d-\\d\\d_\\d{6}(_\\d+)?$"_s);
    const QFileInfo info(m_path);
    if (const auto match = dated.match(info.completeBaseName()); match.hasMatch() && info.dir().dirName() == "Backups"_L1)
        folders << folderOf(QFileInfo(info.absolutePath()).absolutePath() + u'/' + match.captured(1) + u".sqlite"_s);
    for (const QString &folder : std::as_const(folders)) {
        for (const QString &path : {folder + u'/' + name, folder + u'/' + removedFolder + u'/' + name}) {
            if (QFileInfo::exists(path))
                return path;
        }
    }
    return {};
}

bool Database::hasPictureTable()
{
    return scalar(u"SELECT 1 FROM main.sqlite_master WHERE type = 'table' AND name = ?"_s, {pictureTable()}).isValid();
}

bool Database::canHavePictures(const QString &table)
{
    // Only such a column keeps the numbers of the rows when the file is copied.
    const Rows keys = select(u"SELECT type FROM pragma_table_info(?) WHERE pk > 0"_s, {table});
    return keys.size() == 1 && keys[0][0].toString().toUpper() == "INTEGER"_L1;
}

QHash<qint64, int> Database::rowPictures(const QString &table)
{
    QHash<qint64, int> counts;
    if (hasPictureTable()) {
        each(u"SELECT row_id, COUNT(*) FROM wheatdb_pictures WHERE table_name = ? COLLATE NOCASE GROUP BY row_id"_s, {table},
             [&](const QVariantList &r) { counts.insert(r[0].toLongLong(), r[1].toInt()); });
    }
    return counts;
}

QHash<QString, qint64> Database::rowNames(const UserTable &table)
{
    QHash<QString, qint64> names;
    QList<int> keys;
    for (int i = 0; i < table.columns.size(); ++i) {
        if (table.columns[i].key)
            keys << i;
    }
    if (keys.isEmpty() && !table.columns.isEmpty())
        keys << 0;
    userRows(table, [&](const QVariantList &row) {
        QStringList parts;
        for (const int k : std::as_const(keys))
            parts << cellText(row[k + 1]);
        const QString name = parts.join(u'_');
        if (parts.contains(QString()))
            return;
        const auto it = names.find(name);
        if (it == names.end())
            names.insert(name, row[0].toLongLong());
        else
            *it = -1;
    });
    return names;
}

QList<Picture> Database::pictures(PictureOf kind, qint64 id, const QString &table)
{
    if (kind == PictureOf::Row) {
        QList<Picture> list;
        if (!hasPictureTable())
            return list;
        each(u"SELECT picture_id, file_name, original_name, taken_date, note FROM wheatdb_pictures WHERE table_name = ? COLLATE NOCASE AND row_id = ? "
             u"ORDER BY taken_date IS NULL, taken_date DESC, picture_id DESC"_s, {table, id}, [&](const QVariantList &r) {
            list << Picture{r[0].toLongLong(), r[1].toString(), r[2].toString(), r[3].toString(), r[4].toString(), false, {}, {}, {}, 0, {}};
        });
        return list;
    }
    QString where = u"x.%1 = ?"_s.arg(ownerColumn(kind));
    QVariantList values{id};
    if (kind != PictureOf::Plot) {
        where += u" OR x.plot_id IN (SELECT plot_id FROM plots WHERE %1 = ?)"_s.arg(ownerColumn(kind));
        values << id;
    }
    QList<Picture> list;
    each(u"SELECT x.picture_id, x.file_name, x.original_name, x.taken_date, x.note, x.plot_id IS NOT NULL, g.designation, "
         u"p.plot_barcode, t.trial_code, t.harvest_year, l.location_name FROM pictures x "
         u"LEFT JOIN plots p ON p.plot_id = x.plot_id "
         u"LEFT JOIN germplasm g ON g.germplasm_id = COALESCE(x.germplasm_id, p.germplasm_id) "
         u"LEFT JOIN trials t ON t.trial_id = COALESCE(x.trial_id, p.trial_id) "
         u"LEFT JOIN locations l ON l.location_id = t.location_id "
         u"WHERE %1 ORDER BY x.taken_date IS NULL, x.taken_date DESC, x.picture_id DESC"_s.arg(where), values,
         [&](const QVariantList &r) {
        list << Picture{r[0].toLongLong(), r[1].toString(), r[2].toString(), r[3].toString(), r[4].toString(), r[5].toBool(),
                        r[6].toString(), r[7].toString(), r[8].toString(), r[9].toInt(), r[10].toString()};
    });
    return list;
}

QHash<qint64, int> Database::linePictures()
{
    QHash<qint64, int> counts;
    each(u"SELECT line, COUNT(*) FROM (SELECT germplasm_id AS line FROM pictures WHERE germplasm_id IS NOT NULL UNION ALL "
         u"SELECT p.germplasm_id FROM pictures x JOIN plots p ON p.plot_id = x.plot_id) WHERE line IS NOT NULL GROUP BY line"_s, {},
         [&](const QVariantList &r) { counts.insert(r[0].toLongLong(), r[1].toInt()); });
    return counts;
}

QHash<qint64, int> Database::plotPictures(qint64 trialId)
{
    QHash<qint64, int> counts;
    each(u"SELECT p.plot_id, COUNT(*) FROM plots p JOIN pictures x ON x.plot_id = p.plot_id WHERE p.trial_id = ? GROUP BY p.plot_id"_s,
         {trialId}, [&](const QVariantList &r) { counts.insert(r[0].toLongLong(), r[1].toInt()); });
    return counts;
}

Database::AddedPictures Database::addPictures(const QList<NewPicture> &pictures, const Progress &progress)
{
    AddedPictures result;
    if (pictures.isEmpty())
        return result;
    const QString folder = pictureFolder();
    if (!QDir().mkpath(folder))
        throw Error(u"Cannot create folder %1"_s.arg(folder));
    const QTemporaryDir converted;
    QStringList written;
    try {
        transaction([&] {
            QStringList owners;
            int done = 0;
            if (m_kind == Kind::Generic) {
                run(u"CREATE TABLE IF NOT EXISTS wheatdb_pictures (picture_id INTEGER PRIMARY KEY, table_name TEXT NOT NULL, row_id INTEGER NOT NULL, "
                    u"file_name TEXT NOT NULL, original_name TEXT, content_hash TEXT NOT NULL, taken_date TEXT, note TEXT)"_s);
                run(u"CREATE INDEX IF NOT EXISTS wheatdb_pictures_row ON wheatdb_pictures (row_id)"_s);
            }
            QHash<QString, UserTable> tables;
            for (const NewPicture &p : pictures) {
                if (progress && !progress(done++, int(pictures.size())))
                    throw Error(u"Stopped. No pictures were added."_s);
                QString label;
                if (p.kind == PictureOf::Row) {
                    if (!tables.contains(p.table)) {
                        if (!canHavePictures(p.table))
                            throw Error(u"Rows of this table cannot have pictures, because it has no column that numbers them."_s);
                        tables.insert(p.table, userTable(p.table));
                    }
                    label = rowLabel(tables[p.table], userRow(tables[p.table], p.id));
                } else {
                    const QVariantMap owner = record(p.kind == PictureOf::Line ? u"germplasm"_s
                                                     : p.kind == PictureOf::Plot ? u"plots"_s : u"trials"_s, p.id);
                    label = owner.value(p.kind == PictureOf::Line ? u"designation"_s
                                        : p.kind == PictureOf::Plot ? u"plot_barcode"_s : u"trial_code"_s).toString();
                }
                const QString original = QFileInfo(p.file).fileName();
                QString source = p.file, suffix;
                try {
                    if (needsConversion(p.file))
                        source = asJpeg(p.file, converted);
                    QImageReader reader(source);
                    reader.setDecideFormatFromContent(true);
                    if (!reader.canRead())
                        throw Error(QFileInfo::exists(source) ? u"is not a picture that can be shown"_s : u"was not found"_s);
                    suffix = QString::fromLatin1(reader.format());
                } catch (const Error &e) {
                    result.problems << u"%1: %2"_s.arg(original, e.message());
                    continue;
                }
                if (suffix == "jpeg"_L1)
                    suffix = u"jpg"_s;
                QCryptographicHash hash(QCryptographicHash::Sha256);
                // Of the file as it was, because a conversion does not give the same bytes each time.
                if (QFile f(p.file); !f.open(QIODevice::ReadOnly) || !hash.addData(&f)) {
                    result.problems << u"%1: cannot be read"_s.arg(original);
                    continue;
                }
                const QString content = QString::fromLatin1(hash.result().toHex());
                const QVariantList table = p.kind == PictureOf::Row ? QVariantList{tables[p.table].name} : QVariantList();
                if (scalar(u"SELECT COUNT(*) FROM %1 WHERE %2 = ? AND content_hash = ?%3"_s
                               .arg(pictureTable(), ownerColumn(p.kind), table.isEmpty() ? QString() : u" AND table_name = ?"_s),
                           QVariantList{p.id, content} + table).toInt() > 0) {
                    ++result.duplicates;
                    continue;
                }
                const QString name = u"%1_%2.%3"_s.arg(fileNameText(label).left(80), content.first(16), suffix);
                const QString path = folder + u'/' + name;
                if (!QFileInfo::exists(path)) {
                    QFile file(source);
                    written << path; // also if only a part was written
                    if (!file.copy(path))
                        throw Error(u"Cannot copy %1 to %2: %3"_s.arg(original, folder, file.errorString()));
                    QFile::setPermissions(path, QFile::permissions(path) | QFile::WriteOwner);
                }
                const QString date = p.date.isEmpty() ? pictureDate(source, original) : p.date;
                run(u"INSERT INTO %1 (%2, file_name, original_name, content_hash, taken_date, note%3) VALUES (?, ?, ?, ?, ?, ?%4)"_s
                        .arg(pictureTable(), ownerColumn(p.kind), table.isEmpty() ? QString() : u", table_name"_s,
                             table.isEmpty() ? QString() : u", ?"_s),
                    QVariantList{p.id, name, original, content, date.isEmpty() ? QVariant() : QVariant(date),
                                 p.note.trimmed().isEmpty() ? QVariant() : QVariant(p.note.trimmed())} + table);
                ++result.added;
                if (!owners.contains(label))
                    owners << label;
            }
            if (result.added > 0) {
                const qsizetype more = owners.size() - 10;
                log(u"Add"_s, u"%1 picture%2"_s.arg(result.added).arg(result.added == 1 ? QString() : u"s"_s),
                    owners.first(std::min<qsizetype>(10, owners.size())).join(u", "_s)
                        + (more > 0 ? u" and %1 more"_s.arg(more) : QString()));
            }
        });
    } catch (...) {
        for (const QString &path : std::as_const(written))
            QFile::remove(path);
        QDir().rmdir(folder); // only if it is empty
        throw;
    }
    return result;
}

void Database::changePicture(qint64 id, const QString &date, const QString &note)
{
    run(u"UPDATE "_s + pictureTable() + u" SET taken_date = ?, note = ? WHERE picture_id = ?"_s,
        {date.isEmpty() ? QVariant() : QVariant(date), note.trimmed().isEmpty() ? QVariant() : QVariant(note.trimmed()), id});
}

void Database::removePictures(const QList<qint64> &ids)
{
    QStringList files;
    transaction([&] {
        for (qint64 id : ids)
            files += takePictures(u"picture_id = ?"_s, id);
        log(u"Delete"_s, u"%1 picture%2"_s.arg(files.size()).arg(files.size() == 1 ? QString() : u"s"_s), files.join(u", "_s).left(500));
    });
    putAway(files);
}

QStringList Database::takePictures(const QString &condition, const QVariant &value)
{
    QStringList files;
    for (const QVariantList &r : select(u"SELECT file_name FROM "_s + pictureTable() + u" WHERE "_s + condition, {value}))
        files << r[0].toString();
    if (!files.isEmpty())
        run(u"DELETE FROM "_s + pictureTable() + u" WHERE "_s + condition, {value});
    return files;
}

void Database::forgetLostPictures()
{
    if (!hasPictureTable())
        return;
    QStringList files;
    transaction([&] {
        const QStringList tables = userTables();
        for (const QVariantList &t : select(u"SELECT DISTINCT table_name FROM wheatdb_pictures"_s)) {
            if (tables.contains(t[0].toString(), Qt::CaseInsensitive)) // another name may have been given to the table
                files += takePictures(u"table_name = ? AND row_id NOT IN (SELECT rowid FROM main."_s + quotedName(t[0].toString()) + u')', t[0]);
        }
    });
    putAway(files);
}

void Database::putAway(const QStringList &files)
{
    const QString folder = pictureFolder(), removed = folder + u'/' + removedFolder;
    for (const QString &name : files) {
        if (!QFileInfo::exists(folder + u'/' + name)
            || scalar(u"SELECT COUNT(*) FROM "_s + pictureTable() + u" WHERE file_name = ?"_s, {name}).toInt() > 0)
            continue;
        // If one of this name is there already, it has the same content, and both can stay.
        QDir().mkpath(removed);
        QFile::rename(folder + u'/' + name, removed + u'/' + name);
    }
}

int Database::copyPictures(const QString &database, const Progress &progress, QStringList *written)
{
    if (!hasPictureTable())
        return 0;
    const QString folder = folderOf(database);
    const Rows files = select(u"SELECT DISTINCT file_name FROM "_s + pictureTable());
    if (files.isEmpty())
        return 0;
    if (QDir(folder).exists() && !QDir(folder).isEmpty())
        throw Error(u"The folder %1 already has files. Choose another name."_s.arg(folder));
    if (!QDir().mkpath(folder))
        throw Error(u"Cannot create folder %1"_s.arg(folder));
    int done = 0, missing = 0;
    for (const QVariantList &r : files) {
        if (progress && !progress(done++, int(files.size()))) {
            QDir().rmdir(folder); // if it is still empty
            throw Error(u"Stopped. The database was not saved under the new name."_s);
        }
        const QString source = pictureFile(r[0].toString());
        if (source.isEmpty()) {
            ++missing;
            continue;
        }
        const QString path = folder + u'/' + r[0].toString();
        QFile file(source);
        *written << path;
        if (!file.copy(path))
            throw Error(u"Cannot copy the picture %1: %2"_s.arg(source, file.errorString()));
    }
    return missing;
}
