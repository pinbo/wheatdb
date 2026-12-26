#include "aisettings.h"

#include "keystore.h"
#include "widgets.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUuid>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

AiSettingsDialog::AiSettingsDialog(const QString &currentId, QWidget *parent)
    : QDialog(parent), m_profiles(aiProfiles()), m_client(new AiClient(this))
{
    setWindowTitle(u"AI Settings"_s);
    setMinimumWidth(600);
    auto *layout = new QVBoxLayout(this);
    auto *hint = new QLabel(u"Any service or program that works like the chat interface of OpenAI can be used. Programs such as Ollama "
                            u"and LM Studio run on this computer, so your data stay here."_s);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *top = new QHBoxLayout;
    m_list = new QComboBox;
    connect(m_list, &QComboBox::currentIndexChanged, this, [this](int index) {
        keep();
        showProfile(index);
    });
    top->addWidget(m_list, 1);
    auto *addNew = new QPushButton(u"Add"_s);
    connect(addNew, &QPushButton::clicked, this, &AiSettingsDialog::add);
    m_delete = new QPushButton(u"Delete"_s);
    connect(m_delete, &QPushButton::clicked, this, &AiSettingsDialog::remove);
    top->addWidget(addNew);
    top->addWidget(m_delete);
    layout->addLayout(top);

    m_form = new QWidget;
    auto *form = new QFormLayout(m_form);
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    m_name = new QLineEdit;
    m_url = new QComboBox;
    m_url->setEditable(true);
    m_url->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_url->addItems({u"http://localhost:11434/v1"_s, u"http://localhost:1234/v1"_s, u"https://api.openai.com/v1"_s,
                     u"https://openrouter.ai/api/v1"_s});
    const QStringList programs{u"Ollama on this computer"_s, u"LM Studio on this computer"_s, u"OpenAI"_s, u"OpenRouter"_s};
    for (int i = 0; i < programs.size(); ++i)
        m_url->setItemData(i, programs[i], Qt::ToolTipRole);
    m_url->setToolTip(u"The address your provider gives for OpenAI-compatible programs. The list has some common ones."_s);
    m_key = new QLineEdit;
    m_key->setEchoMode(QLineEdit::Password);
    m_model = new QComboBox;
    m_model->setEditable(true);
    m_model->setInsertPolicy(QComboBox::NoInsert);
    m_models = new QPushButton(u"Get List"_s);
    connect(m_models, &QPushButton::clicked, this, [this] { test(true); });
    auto *model = new QHBoxLayout;
    model->addWidget(m_model, 1);
    model->addWidget(m_models);
    form->addRow(u"Name:"_s, m_name);
    form->addRow(u"Base URL:"_s, m_url);
    form->addRow(u"API key:"_s, m_key);
    form->addRow(u"Model:"_s, model);
    layout->addWidget(m_form);

    auto *note = new QLabel(keysAreKept ? u"API keys are kept in the keychain of macOS or the Credential Manager of Windows. Programs on this computer usually need none."_s
                                        : u"API keys are forgotten when WheatDB is closed. Programs on this computer usually need none."_s);
    note->setWordWrap(true);
    layout->addWidget(note);
    m_result = new QLabel;
    m_result->setWordWrap(true);
    m_result->setTextFormat(Qt::PlainText);
    m_result->setMinimumHeight(m_result->fontMetrics().height() * 3);
    m_result->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout->addWidget(m_result, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_test = buttons->addButton(u"Test Connection"_s, QDialogButtonBox::ActionRole);
    m_test->setToolTip(u"Asks the model for one word. No data are sent."_s);
    connect(m_test, &QPushButton::clicked, this, [this] { test(false); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    for (QPushButton *button : findChildren<QPushButton *>())
        button->setAutoDefault(false);

    connect(m_client, &AiClient::models, this, [this](const QStringList &names) {
        const QString before = m_model->currentText();
        m_model->clear();
        m_model->addItems(names);
        m_model->setCurrentText(before.isEmpty() ? names[0] : before);
        m_result->setText(u"%1 models are available."_s.arg(names.size()));
    });
    connect(m_client, &AiClient::finished, this, [this](const QString &error) {
        m_models->setEnabled(true);
        m_test->setEnabled(true);
        if (!error.isEmpty())
            m_result->setText(error);
        else if (!m_listing)
            m_result->setText(u"It works. The model answered: "_s + m_client->text().left(100));
    });

    {
        const QSignalBlocker blocker(m_list);
        int current = 0;
        for (const AiProfile &p : std::as_const(m_profiles)) {
            if (p.id == currentId)
                current = m_list->count();
            m_list->addItem(p.service.name);
        }
        m_list->setCurrentIndex(m_profiles.isEmpty() ? -1 : current);
    }
    if (m_profiles.isEmpty())
        add();
    else
        showProfile(m_list->currentIndex());
}

QString AiSettingsDialog::currentId() const
{
    return m_shown < 0 ? QString() : m_profiles[m_shown].id;
}

void AiSettingsDialog::add()
{
    AiProfile profile;
    profile.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    profile.service.name = u"My AI"_s;
    for (int i = 2; std::any_of(m_profiles.cbegin(), m_profiles.cend(), [&](const AiProfile &p) { return p.service.name == profile.service.name; }); ++i)
        profile.service.name = u"My AI %1"_s.arg(i);
    profile.service.url = m_url->itemText(0);
    keep();
    m_profiles << profile;
    m_list->addItem(profile.service.name);
    m_list->setCurrentIndex(m_list->count() - 1);
    showProfile(m_list->currentIndex());
    m_name->setFocus();
    m_name->selectAll();
}

void AiSettingsDialog::remove()
{
    if (m_shown < 0)
        return;
    if (QMessageBox::question(this, u"Delete"_s, u"Delete \"%1\" and its API key?"_s.arg(m_name->text())) != QMessageBox::Yes)
        return;
    const int index = std::exchange(m_shown, -1);
    m_removed << m_profiles[index].id;
    m_keys.remove(m_profiles[index].id);
    m_profiles.removeAt(index);
    const QSignalBlocker blocker(m_list);
    m_list->removeItem(index);
    showProfile(m_list->currentIndex());
}

void AiSettingsDialog::showProfile(int index)
{
    m_client->stop();
    m_shown = index;
    m_form->setEnabled(index >= 0);
    m_delete->setEnabled(index >= 0);
    m_test->setEnabled(index >= 0);
    m_result->clear();
    m_model->clear();
    const AiProfile profile = m_profiles.value(index);
    m_name->setText(profile.service.name);
    m_url->setCurrentText(profile.service.url);
    m_model->setCurrentText(profile.service.model);
    m_key->setText(m_keys.value(profile.id));
    // Reading a key can make macOS ask for permission, so only do that when it is used.
    m_key->setPlaceholderText(u"Leave blank to keep the saved key, if there is one"_s);
}

void AiSettingsDialog::keep()
{
    if (m_shown < 0)
        return;
    AiProfile &p = m_profiles[m_shown];
    if (const QString name = m_name->text().trimmed(); !name.isEmpty())
        p.service.name = name;
    p.service.url = m_url->currentText().trimmed();
    p.service.model = m_model->currentText().trimmed();
    if (const QString key = m_key->text().trimmed(); !key.isEmpty())
        m_keys.insert(p.id, key);
    const QSignalBlocker blocker(m_list);
    m_list->setItemText(m_shown, p.service.name);
}

AiService AiSettingsDialog::typed()
{
    keep();
    AiService service = m_profiles[m_shown].service;
    const QString id = m_profiles[m_shown].id;
    if (m_keys.contains(id)) {
        service.key = m_keys[id];
        return service;
    }
    // A saved key belongs to the address it was saved with. It is not sent to another one.
    for (const AiProfile &saved : aiProfiles()) {
        if (saved.id != id)
            continue;
        if (QUrl(saved.service.url).host() == QUrl(service.url).host())
            service.key = storedKey(id);
        else
            m_result->setText(u"The address is new, so enter the API key again if it needs one."_s);
    }
    return service;
}

void AiSettingsDialog::test(bool listModels)
{
    if (m_shown < 0 || m_client->isRunning())
        return;
    m_listing = listModels;
    m_result->setText(u"Connecting..."_s);
    m_models->setEnabled(false);
    m_test->setEnabled(false);
    if (!attempt(this, u"AI Settings"_s, [&] {
            const AiService service = typed();
            if (listModels)
                m_client->listModels(service);
            else
                m_client->chat(service, u"You are testing a connection."_s, u"Answer with the word OK."_s);
        })) {
        m_result->clear();
        m_models->setEnabled(true);
        m_test->setEnabled(true);
    }
}

void AiSettingsDialog::accept()
{
    keep();
    if (attempt(this, u"AI Settings"_s, [this] {
            for (const AiProfile &p : std::as_const(m_profiles)) {
                try {
                    aiAddress(p.service.url, {});
                } catch (const Error &e) {
                    throw Error(p.service.name + u": "_s + e.message());
                }
            }
            // A key does not follow to a new address.
            for (const AiProfile &old : aiProfiles()) {
                for (const AiProfile &p : std::as_const(m_profiles)) {
                    if (p.id == old.id && QUrl(p.service.url).host() != QUrl(old.service.url).host() && !m_keys.contains(p.id))
                        storeKey(p.id, {});
                }
            }
            for (const QString &id : std::as_const(m_removed))
                storeKey(id, {});
            for (auto it = m_keys.cbegin(); it != m_keys.cend(); ++it)
                storeKey(it.key(), it.value());
            saveAiProfiles(m_profiles);
        }))
        QDialog::accept();
}
