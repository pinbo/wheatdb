#pragma once

#include "aiclient.h"

#include <QWidget>

class QComboBox;

// The AI service in use, with a button for the settings.
class AiChooser : public QWidget {
    Q_OBJECT
public:
    explicit AiChooser(QWidget *parent = nullptr);
    bool isEmpty() const { return m_services.isEmpty(); }
    // The service with its key, after the user agreed that data may be sent there. Empty without a model if there
    // is none, or if the user did not agree. A service on this computer needs no agreement.
    enum Use { Reports, Questions };
    AiService service(Use use, const QString &question, const QString &details);

signals:
    void changed(); // after the settings

private:
    void list();

    QList<AiProfile> m_services;
    QComboBox *m_box;
};
