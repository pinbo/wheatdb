#include "dialogs.h"

#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>

using namespace Qt::StringLiterals;

namespace {

void addButtons(QDialog *dialog, QFormLayout *layout)
{
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addRow(buttons);
}

QComboBox *editableCombo(const QStringList &items)
{
    auto *combo = new QComboBox;
    combo->setEditable(true);
    combo->setInsertPolicy(QComboBox::NoInsert);
    combo->addItems(items);
    combo->completer()->setFilterMode(Qt::MatchContains);
    combo->completer()->setCompletionMode(QCompleter::PopupCompletion);
    combo->setCurrentText({});
    return combo;
}

} // namespace

QStringList trialTypes()
{
    return {u"Yield Trial"_s, u"Observation Nursery"_s, u"Head-Row"_s, u"Crossing Block"_s,
            u"DH Induction"_s, u"Seed Increase"_s};
}

QList<Field> traitFields(const QVariantMap &old)
{
    return {
        {u"trait_name"_s, u"Name"_s, Field::Text, old[u"trait_name"_s], {}, true},
        {u"trait_code"_s, u"Code (column name in field books)"_s, Field::Text, old[u"trait_code"_s], {}, true},
        {u"protocol_notes"_s, u"Description"_s, Field::Text, old[u"protocol_notes"_s]},
        {u"category"_s, u"Category"_s, Field::EditableChoice, old.value(u"category"_s, u"Agronomic"_s),
         {u"Agronomic"_s, u"Disease"_s, u"Imaging"_s, u"Quality"_s, u"Yield Component"_s}, true},
        {u"unit"_s, u"Unit"_s, Field::Text, old[u"unit"_s]},
        {u"data_type"_s, u"Data type"_s, Field::Choice, old.value(u"data_type"_s, u"NUMERIC"_s),
         {u"NUMERIC"_s, u"INTEGER"_s, u"TEXT"_s, u"CATEGORICAL"_s}, true},
        {u"min_valid"_s, u"Lowest valid value"_s, Field::Real, old[u"min_valid"_s]},
        {u"max_valid"_s, u"Highest valid value"_s, Field::Real, old[u"max_valid"_s]},
        {u"ontology_id"_s, u"Ontology ID (such as CO_321:0001218)"_s, Field::Text, old[u"ontology_id"_s]},
        {u"index_weight"_s, u"Selection index weight"_s, Field::Real, old.value(u"index_weight"_s, 0)},
    };
}

NewCrossDialog::NewCrossDialog(const QStringList &designations, const QString &crossCode, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(u"Record Cross & Build Pedigree"_s);
    resize(480, 360);

    m_crossCode = new QLineEdit(crossCode);
    m_female = editableCombo(designations);
    m_male = editableCombo(designations);
    m_crossType = new QComboBox;
    m_crossType->addItems({u"Single Cross"_s, u"Three-Way Cross"_s, u"Backcross"_s,
                           u"Wheat x Maize DH"_s, u"Self/Selection"_s});
    m_backcross = new QLineEdit;
    m_backcross->setPlaceholderText(u"e.g., BC1F1 (optional)"_s);
    m_result = new QLineEdit(u"TX%1-F1"_s.arg(crossCode));
    m_generation = new QLineEdit(u"F1"_s);
    m_seeds = new QSpinBox;
    m_seeds->setRange(0, 5000);
    m_seeds->setValue(25);
    m_preview = new QLabel;
    m_preview->setTextFormat(Qt::PlainText);
    m_preview->setStyleSheet(u"font-weight: bold; color: #2e7d32;"_s);
    m_notes = new QLineEdit;

    auto *layout = new QFormLayout(this);
    layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addRow(u"Cross Code:"_s, m_crossCode);
    layout->addRow(u"Female Parent (♀):"_s, m_female);
    layout->addRow(u"Male Parent (♂):"_s, m_male);
    layout->addRow(u"Cross Type:"_s, m_crossType);
    layout->addRow(u"Backcross Gen:"_s, m_backcross);
    layout->addRow(u"Resulting Designation:"_s, m_result);
    layout->addRow(u"Filial Generation:"_s, m_generation);
    layout->addRow(u"Seeds Harvested:"_s, m_seeds);
    layout->addRow(u"Pedigree Preview:"_s, m_preview);
    layout->addRow(u"Notes:"_s, m_notes);
    addButtons(this, layout);

    connect(m_female, &QComboBox::currentTextChanged, this, &NewCrossDialog::updatePreview);
    connect(m_male, &QComboBox::currentTextChanged, this, &NewCrossDialog::updatePreview);
    connect(m_backcross, &QLineEdit::textChanged, this, &NewCrossDialog::updatePreview);
    connect(m_crossType, &QComboBox::currentTextChanged, this, &NewCrossDialog::onCrossTypeChanged);
    updatePreview();
}

CrossRecord NewCrossDialog::record() const
{
    return {
        .crossCode = m_crossCode->text().trimmed(),
        .female = m_female->currentText().trimmed(),
        .male = m_male->currentText().trimmed(),
        .crossType = m_crossType->currentText(),
        .resultingDesignation = m_result->text().trimmed(),
        .filialGeneration = m_generation->text().trimmed(),
        .backcrossGeneration = m_backcross->text().trimmed(),
        .seedsHarvested = m_seeds->value(),
        .notes = m_notes->text().trimmed(),
    };
}

void NewCrossDialog::onCrossTypeChanged(const QString &type)
{
    if (type == "Wheat x Maize DH"_L1) {
        m_generation->setText(u"DH0"_s);
        if (m_male->currentText().isEmpty())
            m_male->setCurrentText(u"Maize Inducer"_s);
    } else if (type == "Backcross"_L1) {
        m_generation->setText(u"BC1F1"_s);
    } else {
        m_generation->setText(u"F1"_s);
    }
    updatePreview();
}

void NewCrossDialog::updatePreview()
{
    const CrossRecord r = record();
    m_preview->setText(buildPedigree(r.female.isEmpty() ? u"?"_s : r.female,
                                     r.male.isEmpty() ? u"?"_s : r.male,
                                     r.crossType, r.backcrossGeneration));
}
