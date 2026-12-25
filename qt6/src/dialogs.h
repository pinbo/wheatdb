#pragma once

#include "database.h"
#include "widgets.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;

QStringList trialTypes();
QList<Field> traitFields(const QVariantMap &old); // the form for a trait

class NewCrossDialog : public QDialog {
    Q_OBJECT
public:
    explicit NewCrossDialog(const QStringList &designations, const QString &crossCode, QWidget *parent = nullptr);
    CrossRecord record() const;

private:
    void onCrossTypeChanged(const QString &type);
    void updatePreview();

    QLineEdit *m_crossCode;
    QComboBox *m_female;
    QComboBox *m_male;
    QComboBox *m_crossType;
    QLineEdit *m_backcross;
    QLineEdit *m_result;
    QLineEdit *m_generation;
    QSpinBox *m_seeds;
    QLabel *m_preview;
    QLineEdit *m_notes;
};
