#include "aichooser.h"

#include "aisettings.h"
#include "keystore.h"
#include "settings.h"
#include "widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>

using namespace Qt::StringLiterals;

static const QString currentKey = u"ai/current"_s;

AiChooser::AiChooser(QWidget *parent) : QWidget(parent)
{
    m_box = new QComboBox;
    m_box->setMinimumWidth(260);
    m_box->setPlaceholderText(u"Not set up"_s);
    connect(m_box, &QComboBox::activated, this, [this](int i) { appSettings().setValue(currentKey, m_services[i].id); });
    auto *settings = new QPushButton(u"AI Settings..."_s);
    connect(settings, &QPushButton::clicked, this, [this] {
        AiSettingsDialog dialog(appSettings().value(currentKey).toString(), this);
        if (dialog.exec() == QDialog::Accepted) {
            appSettings().setValue(currentKey, dialog.currentId());
            list();
            emit changed();
        }
    });
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(new QLabel(u"AI:"_s));
    layout->addWidget(m_box);
    layout->addWidget(settings);
    list();
}

void AiChooser::list()
{
    m_services = aiProfiles();
    m_box->clear();
    const QString current = appSettings().value(currentKey).toString();
    for (const AiProfile &p : std::as_const(m_services)) {
        const QUrl url(p.service.url);
        m_box->addItem(u"%1 (%2)"_s.arg(p.service.name, isThisComputer(url) ? u"on this computer"_s : url.host()), p.id);
    }
    m_box->setCurrentIndex(m_services.isEmpty() ? -1 : std::max(0, m_box->findData(current)));
}

AiService AiChooser::service(Use use, const QString &question, const QString &details)
{
    if (m_box->currentIndex() < 0) {
        QMessageBox::information(this, u"Assistant"_s, u"Set up an AI service or a local program with AI Settings first."_s);
        return {};
    }
    AiProfile &profile = m_services[m_box->currentIndex()];
    QUrl address;
    if (!attempt(this, u"Assistant"_s, [&] {
            address = aiAddress(profile.service.url, {});
            if (profile.service.model.isEmpty())
                throw Error(u"Choose a model in AI Settings."_s);
        }))
        return {};
    QString &agreed = use == Reports ? profile.agreed : profile.agreedQuestions;
    if (!isThisComputer(address) && agreed != address.host()) {
        QMessageBox box(QMessageBox::Question, u"Send Data"_s, question.arg(address.host()), QMessageBox::Cancel, this);
        box.setInformativeText(details + u" The provider's terms tell what happens to the data."_s);
        QPushButton *send = box.addButton(u"Send"_s, QMessageBox::AcceptRole);
        auto *always = new QCheckBox(u"Do not ask again for %1"_s.arg(address.host()));
        box.setCheckBox(always);
        box.exec();
        if (box.clickedButton() != send)
            return {};
        if (always->isChecked()) {
            agreed = address.host();
            saveAiProfiles(m_services);
        }
    }
    AiService service = profile.service;
    attempt(this, u"Assistant"_s, [&] { service.key = storedKey(profile.id); });
    return service;
}
