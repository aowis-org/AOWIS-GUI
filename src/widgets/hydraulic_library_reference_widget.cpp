#include "widgets/hydraulic_library_reference_widget.h"
#include "config/live_ui_text.h"
#include "network/hydraulic_data.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVariant>
#include <utility>

namespace { constexpr int alternative_role = Qt::UserRole + 1; }

HydraulicLibraryReferenceWidget::HydraulicLibraryReferenceWidget(
    HydraulicData *data, int collection, Binding binding, QWidget *parent)
    : QWidget(parent), data(data), collection(collection), binding(std::move(binding))
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    this->selector = new QComboBox(this);
    this->selector->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    this->selector->setMinimumContentsLength(8);
    this->selector->setObjectName(this->binding.selectorObjectName.isEmpty()
        ? QStringLiteral("hydraulicLibraryReferenceSelector") : this->binding.selectorObjectName);
    this->edit_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Edit"), this);
    this->create_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "+ Add"), this);
    this->library_button = new QPushButton(this);
    LiveUiText::bind(this->library_button, [this]() {
        this->library_button->setText(QCoreApplication::translate("HydraulicLibrariesControlsWidget", "Libraries"));
    });
    // Keep the selector full-width even in the narrow map inspector dock.
    layout->setSpacing(4);
    layout->addWidget(this->selector);
    QHBoxLayout *actions = new QHBoxLayout();
    actions->setSpacing(4);
    actions->addWidget(this->edit_button);
    actions->addWidget(this->create_button);
    actions->addWidget(this->library_button);
    layout->addLayout(actions);
    connect(this->selector, &QComboBox::activated, this, [this](int index)
    {
        if (index < 0 || index >= this->selector->count() || !this->data->logicalEditCaptureEnabled() || !this->binding.assign || !this->binding.current)
            return;
        const QUuid uuid = this->selector->itemData(index).toUuid();
        const QVariant alternative = this->selector->itemData(index, alternative_role);
        const std::optional<QUuid> current = this->binding.current();
        const std::optional<int> current_alternative = this->binding.currentAlternative
            ? this->binding.currentAlternative() : std::nullopt;
        const QPointer<HydraulicLibraryReferenceWidget> guard(this);
        const std::function<bool(const QUuid &)> assign = this->binding.assign;
        const std::function<bool(int)> assign_alternative = this->binding.assignAlternative;
        if (current && alternative.isValid() && assign_alternative)
        {
            if (!current_alternative || *current_alternative != alternative.toInt())
                assign_alternative(alternative.toInt());
        }
        else if (current && !alternative.isValid() && (current_alternative || *current != uuid))
            assign(uuid);
        if (guard) guard->refresh();
    });
    connect(this->edit_button, &QPushButton::clicked, this, [this]() { editCurrent(); });
    connect(this->create_button, &QPushButton::clicked, this, [this]() { createAndAssign(); });
    connect(this->library_button, &QPushButton::clicked, this, [this]()
    {
        if (!this->binding.current) return;
        const std::optional<QUuid> current = this->binding.current();
        if (current) this->data->requestLibraryEntry(this->collection, current.value());
    });
    connect(this->data, &HydraulicData::signalNetworkLoaded, this,
            [this]() { refresh(); }, Qt::QueuedConnection);
    connect(this->data, &HydraulicData::signalLogicalEditCaptureChanged, this,
            [this]() { refresh(); });
    connect(this->data, &HydraulicData::signalLogicalEditRecorded, this,
            [this]() { refresh(); }, Qt::QueuedConnection);
    LiveUiText::bind(this, [this]() { refresh(); });
}

void HydraulicLibraryReferenceWidget::refresh()
{
    const QSignalBlocker blocker(this->selector);
    const std::optional<QUuid> current = this->binding.current ? this->binding.current() : std::nullopt;
    const std::optional<int> current_alternative = this->binding.currentAlternative
        ? this->binding.currentAlternative() : std::nullopt;
    this->selector->clear();
    if (this->binding.alternatives)
        for (const Alternative &alternative : this->binding.alternatives())
        {
            this->selector->addItem(alternative.text);
            this->selector->setItemData(this->selector->count() - 1, alternative.key, alternative_role);
        }
    const int unset_index = this->selector->count();
    this->selector->addItem(this->binding.unsetText ? this->binding.unsetText()
        : QCoreApplication::translate("LiveUiText", "[Not set]"), QUuid());
    for (const HydraulicLibraryEditor::Item &item : HydraulicLibraryEditor::items(
             this->data->networkHydraulicDistribution(), this->collection))
        this->selector->addItem(item.id.isEmpty() ? item.uuid.toString(QUuid::WithoutBraces) : item.id, item.uuid);
    int index = current ? (current->isNull() ? unset_index : this->selector->findData(*current)) : -1;
    if (current_alternative)
        index = this->selector->findData(*current_alternative, alternative_role);
    const bool resolved = !current_alternative && index > unset_index;
    // Retain unresolved references explicitly; never present them as unset.
    if (current && !current_alternative && !current->isNull() && index < 0)
    {
        this->selector->addItem(this->binding.missingText ? this->binding.missingText(*current)
            : current->toString(QUuid::WithoutBraces), *current);
        index = this->selector->count() - 1;
    }
    this->selector->setCurrentIndex(index);
    const bool writable = current.has_value() && this->data->logicalEditCaptureEnabled();
    this->selector->setEnabled(writable && static_cast<bool>(this->binding.assign));
    this->edit_button->setEnabled(writable && resolved);
    this->create_button->setEnabled(writable && static_cast<bool>(this->binding.createAndAssign));
    this->library_button->setEnabled(current.has_value());
}

void HydraulicLibraryReferenceWidget::editCurrent()
{
    if (!this->binding.current) return;
    const std::optional<QUuid> current = this->binding.current();
    if (!current || current->isNull()) return;
    const QPointer<HydraulicLibraryReferenceWidget> guard(this);
    HydraulicLibraryEditor::edit(this->data, this->collection, current.value(), this);
    if (guard) guard->refresh();
}

void HydraulicLibraryReferenceWidget::createAndAssign()
{
    if (!this->binding.current || !this->binding.current() || !this->binding.createAndAssign) return;
    const QPointer<HydraulicLibraryReferenceWidget> guard(this);
    const HydraulicLibraryEditor::Create create = this->binding.createAndAssign;
    HydraulicLibraryEditor::edit(this->data, this->collection, QUuid(), this,
        [guard, create](const HydraulicLibraryEditor::Entry &entry) -> QUuid
        {
            if (!guard || !guard->binding.current || !guard->binding.current()) return {};
            return create(entry);
        });
    if (guard) guard->refresh();
}
