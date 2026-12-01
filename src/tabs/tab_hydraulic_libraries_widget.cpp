#include "config/live_ui_text.h"
#include "config/unit_profile_manager.h"
#include "tabs/tab_hydraulic_libraries_widget.h"
#include "network/hydraulic_data.h"
#include "tabs/hydraulic_library_editor.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>
#include <QVariant>


namespace
{
const char *const collection_titles[] = {
    QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Pipe materials"),
    QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Time patterns"),
    QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Tank volume curves"),
    QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Pump head curves"),
    QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Pump efficiency curves"),
    QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Valve headloss curves"),
    QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Valve characteristic curves"),
    QT_TRANSLATE_NOOP("HydraulicLibrariesWidget", "Generic curves")
};

}

HydraulicLibrariesWidget::HydraulicLibrariesWidget(HydraulicData *hydraulic_data, QWidget *parent)
    : QWidget(parent), hydraulic_data(hydraulic_data)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    QLabel *description = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Hydraulic library items are saved through the current network's "
                       "editing transaction. Delete is blocked while an item is referenced."), this);
    description->setWordWrap(true);
    layout->addWidget(description);

    QHBoxLayout *selector = new QHBoxLayout();
    selector->addStretch(1);
    this->add_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "+ Add"), this);
    this->edit_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Edit"), this);
    this->delete_button = LiveUiText::caption<QPushButton>(QT_TRANSLATE_NOOP("LiveUiText", "Delete"), this);
    selector->addWidget(this->add_button);
    selector->addWidget(this->edit_button);
    selector->addWidget(this->delete_button);
    layout->addLayout(selector);
    QSplitter *content = new QSplitter(Qt::Horizontal, this);
    content->setChildrenCollapsible(false);
    this->entries = new QListWidget(content);
    this->entries->setSelectionMode(QAbstractItemView::SingleSelection);
    content->addWidget(this->entries);
    this->preview = HydraulicLibraryEditor::createPreview(content);
    this->preview->setObjectName(QStringLiteral("hydraulicLibrarySelectionPreview"));
    content->addWidget(this->preview);
    content->setStretchFactor(0, 1);
    content->setStretchFactor(1, 2);
    content->setSizes({260, 520});
    layout->addWidget(content, 1);

    connect(this->entries, &QListWidget::itemSelectionChanged,
            this, [this]() { updateButtons(); updatePreview(); });
    connect(this->entries, &QListWidget::currentItemChanged,
            this, [this]() { updateButtons(); updatePreview(); });
    connect(this->entries, &QListWidget::itemDoubleClicked,
            this, [this](QListWidgetItem *) { editEntry(false); });
    connect(this->add_button, &QPushButton::clicked,
            this, [this]() { editEntry(true); });
    connect(this->edit_button, &QPushButton::clicked,
            this, [this]() { editEntry(false); });
    connect(this->delete_button, &QPushButton::clicked,
            this, [this]() { deleteEntry(); });
    connect(this->hydraulic_data, &HydraulicData::signalNetworkLoaded,
            this, [this]() { refresh(); });
    connect(this->hydraulic_data, &HydraulicData::signalLogicalEditCaptureChanged,
            this, [this]() { updateButtons(); });
    connect(this->hydraulic_data, &HydraulicData::signalLogicalEditRecorded,
            this, [this]() { refresh(); }, Qt::QueuedConnection);
    UnitProfileManager::instance().presentation().subscribe(this,
        [this](UnitPresentationContext::Generation) { updatePreview(); });
    LiveUiText::bind(this->preview, [this]() { updatePreview(); });
    refresh();
}

HydraulicLibrariesWidget::~HydraulicLibrariesWidget()
{
    // QListWidget can change selection as it destroys its items. Do not call
    // back into the parent after the derived widget's members are gone.
    disconnect(this->entries, nullptr, this, nullptr);
}

QString HydraulicLibrariesWidget::collectionTitle(int index)
{
    static_assert(sizeof(collection_titles) / sizeof(collection_titles[0]) == CollectionCount);
    if (index < 0 || index >= CollectionCount)
        return QString();
    return QCoreApplication::translate("HydraulicLibrariesWidget", collection_titles[index]);
}

int HydraulicLibrariesWidget::currentCollection() const
{
    return this->collection_index;
}

void HydraulicLibrariesWidget::setCollection(int index)
{
    if (index < 0 || index >= CollectionCount || index == this->collection_index)
        return;
    this->collection_selections[this->collection_index] = selectedUuid();
    this->collection_index = index;
    const QSignalBlocker blocker(this->entries);
    this->entries->clear();
    refresh(this->collection_selections[index]);
}

void HydraulicLibrariesWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh(selectedUuid());
}

QUuid HydraulicLibrariesWidget::selectedUuid() const
{
    const QListWidgetItem *item = this->entries->currentItem();
    return item == nullptr || !item->isSelected() ? QUuid() : item->data(Qt::UserRole).toUuid();
}

void HydraulicLibrariesWidget::updateButtons()
{
    const bool has_selection = !selectedUuid().isNull();
    const bool writable = this->hydraulic_data->logicalEditCaptureEnabled();
    this->add_button->setEnabled(writable);
    this->edit_button->setEnabled(writable && has_selection);
    this->delete_button->setEnabled(writable && has_selection);
}

void HydraulicLibrariesWidget::updatePreview()
{
    HydraulicLibraryEditor::updatePreview(this->preview, this->hydraulic_data->networkHydraulicDistribution(),
                                          this->collection_index, selectedUuid());
}

void HydraulicLibrariesWidget::refresh(const QUuid &select_uuid)
{
    const QSignalBlocker blocker(this->entries);
    const QUuid uuid = select_uuid.isNull() ? selectedUuid() : select_uuid;
    this->entries->clear();
    for (const HydraulicLibraryEditor::Item &item : HydraulicLibraryEditor::items(
             this->hydraulic_data->networkHydraulicDistribution(), this->collection_index))
    {
        QListWidgetItem *row = new QListWidgetItem(item.id, this->entries);
        row->setData(Qt::UserRole, item.uuid);
        row->setToolTip(item.uuid.toString(QUuid::WithoutBraces));
    }
    for (int index = 0; index < this->entries->count(); ++index)
    {
        if (this->entries->item(index)->data(Qt::UserRole).toUuid() == uuid)
        {
            this->entries->setCurrentRow(index);
            break;
        }
    }
    updateButtons();
    updatePreview();
}

void HydraulicLibrariesWidget::editEntry(bool creating)
{
    const QUuid uuid = creating ? QUuid() : selectedUuid();
    if (!creating && uuid.isNull()) return;
    const QUuid saved = HydraulicLibraryEditor::edit(this->hydraulic_data, this->collection_index, uuid, this);
    if (!saved.isNull()) refresh(saved);
}

void HydraulicLibrariesWidget::deleteEntry()
{
    const QUuid uuid = selectedUuid();
    if (uuid.isNull() || !this->hydraulic_data->logicalEditCaptureEnabled())
        return;
    const int collection = this->collection_index;
    QMessageBox confirmation(QMessageBox::Question,
        QCoreApplication::translate("HydraulicLibrariesWidget", "Delete library item"),
        QCoreApplication::translate("HydraulicLibrariesWidget", "Delete the selected library entry? Referenced entries cannot be deleted."),
        QMessageBox::Yes | QMessageBox::No, this);
    confirmation.setDefaultButton(QMessageBox::No);
    connect(this->hydraulic_data, &HydraulicData::signalNetworkLoaded, &confirmation, &QDialog::reject);
    connect(this->hydraulic_data, &HydraulicData::signalLogicalEditCaptureChanged, &confirmation,
            [&confirmation](bool enabled) { if (!enabled) confirmation.reject(); });
    if (confirmation.exec() != QMessageBox::Yes)
        return;
    if (!this->hydraulic_data->logicalEditCaptureEnabled()) return;
    bool removed = false;
    switch (collection)
    {
    case 0: removed = this->hydraulic_data->removePipeMaterial(uuid); break;
    case 1: removed = this->hydraulic_data->removePatternTime(uuid); break;
    case 2: removed = this->hydraulic_data->removeCurveTankVolume(uuid); break;
    case 3: removed = this->hydraulic_data->removeCurvePumpHead(uuid); break;
    case 4: removed = this->hydraulic_data->removeCurvePumpEfficiency(uuid); break;
    case 5: removed = this->hydraulic_data->removeCurveValveHeadloss(uuid); break;
    case 6: removed = this->hydraulic_data->removeCurveValveCharacteristic(uuid); break;
    case 7: removed = this->hydraulic_data->removeCurveGeneric(uuid); break;
    default: break;
    }
    if (!removed)
    {
        QMessageBox::warning(this, QCoreApplication::translate("HydraulicLibrariesWidget", "Cannot delete library item"),
            QCoreApplication::translate("HydraulicLibrariesWidget", "The entry is still referenced or its UUID is invalid."));
        return;
    }
    refresh();
}
