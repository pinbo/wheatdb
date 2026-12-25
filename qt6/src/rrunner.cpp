#include "rrunner.h"

#include "settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

const QList<RTemplate> &rTemplates()
{
    static const QList<RTemplate> list{
        {u"ANOVA, assumptions and Tukey groups"_s, u"anova"_s},
        {u"BLUPs and heritability (one or more trials)"_s, u"blup"_s},
        {u"Field trend with maps (one trial)"_s, u"spatial"_s},
        {u"Stability over trials (Finlay-Wilkinson)"_s, u"stability"_s},
        {u"GGE biplot (3 or more trials)"_s, u"gge"_s},
        {u"Trait correlations and principal components"_s, u"traits"_s},
        {u"Mixed model with lme4"_s, u"lme4"_s},
        {u"Spatial model with SpATS (one trial)"_s, u"spats"_s},
        {u"Blank script"_s, u"blank"_s}};
    return list;
}

static QString resource(const QString &name)
{
    QFile file(u":/r/"_s + name + u".R"_s);
    if (!file.open(QIODevice::ReadOnly))
        throw Error(u"The script %1 is missing in the program."_s.arg(name));
    return QString::fromUtf8(file.readAll());
}

QString rTemplateText(const RTemplate &script)
{
    return resource(script.file);
}

QString findRscript()
{
    const QString chosen = appSettings().value(u"r/rscript"_s).toString();
    if (!chosen.isEmpty() && QFileInfo(chosen).isExecutable())
        return chosen;
    // Programs started from the Finder do not get the PATH of the terminal.
    QStringList folders{u"/usr/local/bin"_s, u"/opt/homebrew/bin"_s, u"/Library/Frameworks/R.framework/Resources/bin"_s,
                        u"/usr/bin"_s};
    const QDir windows(u"C:/Program Files/R"_s);
    for (const QString &version : windows.entryList({u"R-*"_s}, QDir::Dirs, QDir::Name | QDir::Reversed))
        folders << windows.filePath(version + u"/bin"_s);
    const QString found = QStandardPaths::findExecutable(u"Rscript"_s);
    return found.isEmpty() ? QStandardPaths::findExecutable(u"Rscript"_s, folders) : found;
}

void setRscript(const QString &path)
{
    if (path.isEmpty())
        appSettings().remove(u"r/rscript"_s);
    else
        appSettings().setValue(u"r/rscript"_s, path);
}

QString rText(const QString &text)
{
    QString escaped = text;
    escaped.replace(u'\\', "\\\\"_L1).replace(u'"', "\\\""_L1).replace(u'\n', "\\n"_L1);
    return u'"' + escaped + u'"';
}

RRunner::RRunner(QObject *parent) : QObject(parent)
{
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_process, &QProcess::readyRead, this, [this] { emit output(QString::fromUtf8(m_process.readAll())); });
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        end(code == 0 && status == QProcess::NormalExit);
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit output(u"R could not be started: %1\n"_s.arg(m_process.errorString()));
            end(false);
        }
    });
}

RRunner::~RRunner()
{
    m_process.disconnect(this);
    if (isRunning()) {
        m_process.kill();
        m_process.waitForFinished(2000);
    }
}

void RRunner::end(bool ok)
{
    if (m_ended)
        return;
    m_ended = true;
    emit finished(ok && !m_stopped, m_stopped);
}

void RRunner::write(Database &db, const QString &folder, const QList<qint64> &trialIds, bool subsetOnly,
                    const QString &trait, const QString &script)
{
    const auto save = [&folder](const QString &name, const std::function<void(QFile &)> &content) {
        QFile file(folder + u'/' + name);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            throw Error(u"Cannot write %1: %2"_s.arg(file.fileName(), file.errorString()));
        content(file);
        if (!file.flush() || file.error() != QFile::NoError)
            throw Error(u"Cannot write %1: %2"_s.arg(file.fileName(), file.errorString()));
    };
    QStringList traits;
    save(u"plots.csv"_s, [&](QFile &file) {
        bool first = true;
        db.plotTable(trialIds, [&](const QVariantList &row) {
            QStringList cells;
            for (const QVariant &v : row) // all digits of numbers
                cells << (v.typeId() == QMetaType::Double ? QString::number(v.toDouble(), 'g', 15) : v.toString());
            if (std::exchange(first, false))
                traits = cells.sliced(cells.indexOf(u"pass"_s) + 1);
            file.write(csvLine(cells).toUtf8());
        }, subsetOnly);
    });
    QStringList quoted;
    for (const QString &t : std::as_const(traits))
        quoted << rText(t);
    save(u"start.R"_s, [&](QFile &file) {
        file.write((resource(u"start"_s) + u"\ntraits <- c(%1)\ntrait <- %2\n"_s.arg(quoted.join(u", "_s), rText(trait))).toUtf8());
    });
    save(u"analysis.R"_s, [&](QFile &file) { file.write(("source(\"start.R\", encoding = \"UTF-8\")\n\n" + script + u'\n').toUtf8()); });
}

void RRunner::start(Database &db, const QList<qint64> &trialIds, bool subsetOnly, const QString &trait, const QString &script)
{
    if (isRunning())
        return;
    const QString program = findRscript();
    if (program.isEmpty())
        throw Error(u"R was not found on this computer. Install it from https://cran.r-project.org, or use \"Find R...\" if it is in an unusual place."_s);
    if (trialIds.isEmpty())
        throw Error(u"Select one or more trials first."_s);
    m_folder = std::make_unique<QTemporaryDir>();
    if (!m_folder->isValid())
        throw Error(m_folder->errorString());
    write(db, m_folder->path(), trialIds, subsetOnly, trait, script);
    QFile file(m_folder->filePath(u"run.R"_s));
    if (!file.open(QIODevice::WriteOnly))
        throw Error(file.errorString());
    // Values and plots appear as when typed in R. The result is saved even if a later step fails.
    file.write(R"(png("plot%03d.png", width = 1600, height = 1120, res = 180)
save_result <- function() if (exists("result", globalenv()) && is.data.frame(get("result", globalenv())))
  write.csv(get("result", globalenv()), "result.csv", row.names = FALSE, na = "", fileEncoding = "UTF-8")
tryCatch(source("analysis.R", encoding = "UTF-8", print.eval = TRUE), error = function(e) {
  save_result()
  cat("\nError", if (!is.null(conditionCall(e))) paste("in", deparse(conditionCall(e))[1]), ":", conditionMessage(e), "\n")
  invisible(dev.off())
  quit(status = 1)
})
save_result()
invisible(dev.off())
)");
    file.close();
    m_stopped = m_ended = false;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    if (!environment.contains(u"LANG"_s)) // also missing when started from the Finder; names may have accents
        environment.insert(u"LANG"_s, u"en_US.UTF-8"_s);
    m_process.setProcessEnvironment(environment);
    m_process.setWorkingDirectory(m_folder->path());
    m_process.start(program, {u"--no-save"_s, u"--no-restore"_s, u"run.R"_s});
}

void RRunner::stop()
{
    m_stopped = true;
    m_process.kill();
}

QStringList RRunner::plots() const
{
    QStringList files;
    if (m_folder) {
        const QDir folder(m_folder->path());
        for (const QFileInfo &file : folder.entryInfoList({u"plot*.png"_s}, QDir::Files, QDir::Name)) {
            if (file.size() > 0)
                files << file.absoluteFilePath();
        }
    }
    return files;
}

QString RRunner::resultFile() const
{
    const QString path = m_folder ? m_folder->filePath(u"result.csv"_s) : QString();
    return !path.isEmpty() && QFileInfo::exists(path) ? path : QString();
}
