#include "drainage/storm_editor_panel.h"

#include "drainage/rainfall_selection_panel.h"
#include "drainage/storm_selector.h"
#include "drainage/storm_store.h"

#include <QCheckBox>
#include <QEvent>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QVBoxLayout>

StormEditorPanel::StormEditorPanel(StormStore *storms, QWidget *parent)
    : QWidget(parent), storms(storms)
{
    buildUi();
    connectControls();
    retranslate();
    refresh();
}

void StormEditorPanel::buildUi()
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);

    this->storm_group = new QGroupBox(this);
    QGridLayout *storm_layout = new QGridLayout(this->storm_group);
    this->selector = new StormSelector(this->storms, StormSelector::Offer::All, this->storm_group);
    this->selector->setObjectName(QStringLiteral("stormSelector"));
    this->new_button = new QPushButton(this->storm_group);
    this->new_button->setObjectName(QStringLiteral("stormNew"));
    this->duplicate_button = new QPushButton(this->storm_group);
    this->duplicate_button->setObjectName(QStringLiteral("stormDuplicate"));
    this->delete_button = new QPushButton(this->storm_group);
    this->delete_button->setObjectName(QStringLiteral("stormDelete"));
    this->problem = new QLabel(this->storm_group);
    this->problem->setObjectName(QStringLiteral("stormProblem"));
    this->problem->setWordWrap(true);
    this->problem->setTextFormat(Qt::PlainText);
    storm_layout->addWidget(this->selector, 0, 0, 1, 2);
    storm_layout->addWidget(this->new_button, 1, 0, 1, 2);
    storm_layout->addWidget(this->duplicate_button, 2, 0);
    storm_layout->addWidget(this->delete_button, 2, 1);
    storm_layout->addWidget(this->problem, 3, 0, 1, 2);
    layout->addWidget(this->storm_group);

    this->area_tools = new RainfallSelectionPanel(this);
    layout->addWidget(this->area_tools);

    this->show_result = new QCheckBox(this);
    this->show_result->setObjectName(QStringLiteral("stormShowResult"));
    this->show_result->setChecked(true);
    layout->addWidget(this->show_result);
    layout->addStretch();
}

void StormEditorPanel::connectControls()
{
    connect(this->storms, &StormStore::changed, this, &StormEditorPanel::refresh);
    connect(this->selector, &StormSelector::picked, this, &StormEditorPanel::stormPicked);
    connect(this->new_button, &QPushButton::clicked, this->storms, &StormStore::create);
    connect(this->duplicate_button, &QPushButton::clicked, this->storms, &StormStore::duplicate);
    connect(this->delete_button, &QPushButton::clicked, this, &StormEditorPanel::askToDelete);
    connect(this->show_result, &QCheckBox::toggled, this, &StormEditorPanel::resultWantedChanged);
    connect(this->area_tools, &RainfallSelectionPanel::areaChanged, this, [this]
    {
        const Storm *storm = this->storms->selected();
        const RainfallArea::Selection &area = this->area_tools->selection();
        if (!this->filling && storm != nullptr && !area.dragging() && area.completed() != storm->ring)
            this->storms->edit(stormAreaChange(area.completed()));
    });
}

bool StormEditorPanel::resultWanted() const
{
    return this->show_result->isChecked();
}

void StormEditorPanel::askToDelete()
{
    const Storm *storm = this->storms->selected();
    if (storm == nullptr)
        return;
    QMessageBox *box = new QMessageBox(QMessageBox::Warning, tr("Delete storm?"),
        tr("“%1” and its calculated result will be deleted from the Hydrology server. This cannot be undone.")
            .arg(storm->name), QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    const QPushButton *confirm = box->addButton(tr("Delete"), QMessageBox::DestructiveRole);
    QPushButton *cancel = box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(cancel);
    box->setEscapeButton(cancel);
    connect(confirm, &QPushButton::clicked, this, [this, id = storm->id]
    {
        if (this->storms->selectedId() == id)
            this->storms->removeSelected();
    });
    box->open();
}

// --- Texts and control states -----------------------------------------------------

void StormEditorPanel::retranslate()
{
    this->storm_group->setTitle(tr("Storm"));
    this->new_button->setText(tr("New storm"));
    this->duplicate_button->setText(tr("Duplicate"));
    this->delete_button->setText(tr("Delete"));
    this->show_result->setText(tr("Show result on map"));
    this->show_result->setToolTip(tr("Choose the quantity and colours in the map legend."));
}

void StormEditorPanel::refresh()
{
    const QScopedValueRollback<bool> guard(this->filling, true);
    const QString unavailable = this->storms->unavailableText();
    const Storm *storm = this->storms->selected();
    const bool ready = unavailable.isEmpty();

    // Without a storm there is nothing on the map to edit.
    this->area_tools->setArea(storm != nullptr ? storm->ring : RainfallArea::Ring());
    if (storm == nullptr && this->area_tools->selection().mode() != RainfallArea::Mode::Idle)
        this->area_tools->selection().stop();

    this->new_button->setEnabled(ready && this->storms->listed());
    for (QWidget *widget : {static_cast<QWidget *>(this->duplicate_button),
                            static_cast<QWidget *>(this->delete_button),
                            static_cast<QWidget *>(this->area_tools)})
    {
        widget->setVisible(storm != nullptr);
        widget->setEnabled(ready);
    }
    const QString text = ready ? this->storms->error() : unavailable;
    this->problem->setText(text);
    this->problem->setVisible(!text.isEmpty());
    this->show_result->setVisible(storm != nullptr && storm->result);
}

void StormEditorPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->show_result != nullptr)
    {
        retranslate();
        refresh();
    }
}
