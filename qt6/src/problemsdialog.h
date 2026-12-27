#pragma once

#include "tablereader.h"

#include <QDialog>

#include <functional>

// Lists what is wrong in a file, to fix all of it at once. Accepted means to read the file again.
class ProblemsDialog : public QDialog {
    Q_OBJECT
public:
    ProblemsDialog(const QList<ImportProblem> &problems, const QString &fileName, QWidget *parent);
};

// Shows the problems that check finds. Returns true if the file can be imported now. If the user has the file read again,
// it is checked again, and false is returned so that they can look at it first. Without always, problems that do not
// stop the import are not shown.
bool checkImport(QWidget *parent, const QString &fileName, bool always, const std::function<QList<ImportProblem>()> &check,
                 const std::function<bool()> &readAgain);
