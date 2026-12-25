#pragma once

#include "aiclient.h"

#include <QDialog>
#include <QSet>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

// The AI services the user can choose from.
class AiSettingsDialog : public QDialog {
    Q_OBJECT
public:
    AiSettingsDialog(const QString &currentId, QWidget *parent);
    void accept() override;
    QString currentId() const; // empty without services

private:
    void add();
    void remove();
    void showProfile(int index);
    void keep(); // what was typed for the service that is shown
    AiService typed();
    void test(bool listModels);

    QList<AiProfile> m_profiles;
    QHash<QString, QString> m_keys; // those that were typed, by profile
    QSet<QString> m_removed;
    int m_shown = -1;
    AiClient *m_client;
    bool m_listing = false;
    QComboBox *m_list;
    QWidget *m_form;
    QLineEdit *m_name;
    QComboBox *m_url;
    QLineEdit *m_key;
    QComboBox *m_model;
    QPushButton *m_delete, *m_models, *m_test;
    QLabel *m_result;
};
