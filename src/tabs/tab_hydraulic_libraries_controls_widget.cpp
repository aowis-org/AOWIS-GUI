#include "tabs/tab_hydraulic_libraries_controls_widget.h"

#include "config/live_ui_text.h"
#include "tabs/tab_hydraulic_controls_widget.h"
#include "tabs/tab_hydraulic_libraries_widget.h"

#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QListWidget>
#include <QSignalBlocker>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>

namespace
{
constexpr int libraries_header_row = 0;
constexpr int first_collection_row = libraries_header_row + 1;
constexpr int controls_header_row = first_collection_row + HydraulicLibrariesWidget::CollectionCount;
constexpr int rules_row = controls_header_row + 1;
constexpr int simple_row = rules_row + 1;

void addSectionHeader(QListWidget *navigation)
{
    QListWidgetItem *item = new QListWidgetItem(navigation);
    item->setFlags(Qt::ItemIsEnabled); // A heading, not an editor page.
    QFont font = item->font();
    font.setBold(true);
    item->setFont(font);
}
}

HydraulicLibrariesControlsWidget::HydraulicLibrariesControlsWidget(
    HydraulicData *hydraulic_data, QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("hydraulicLibrariesControlsWorkspace"));
    QHBoxLayout *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    QSplitter *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    layout->addWidget(splitter);

    this->navigation = new QListWidget(splitter);
    this->navigation->setObjectName(QStringLiteral("hydraulicLibrariesControlsNavigation"));
    this->navigation->setSelectionMode(QAbstractItemView::SingleSelection);
    this->navigation->setEditTriggers(QAbstractItemView::NoEditTriggers);
    this->navigation->setMinimumWidth(180);
    addSectionHeader(this->navigation);
    for (int index = 0; index < HydraulicLibrariesWidget::CollectionCount; ++index)
        new QListWidgetItem(this->navigation);
    addSectionHeader(this->navigation);
    new QListWidgetItem(this->navigation);
    new QListWidgetItem(this->navigation);

    this->pages = new QStackedWidget(splitter);
    this->pages->setObjectName(QStringLiteral("hydraulicLibrariesControlsPages"));
    this->libraries = new HydraulicLibrariesWidget(hydraulic_data, this->pages);
    this->libraries->setObjectName(QStringLiteral("hydraulicLibrariesPage"));
    this->controls = new HydraulicControlsWidget(hydraulic_data, this->pages);
    this->controls->setObjectName(QStringLiteral("hydraulicRuleControlsPage"));
    this->pages->addWidget(this->libraries);
    this->pages->addWidget(this->controls);
    this->simple_controls = new HydraulicSimpleControlsWidget(hydraulic_data, this->pages);
    this->simple_controls->setObjectName(QStringLiteral("hydraulicSimpleControlsPage"));
    this->pages->addWidget(this->simple_controls);
    splitter->addWidget(this->navigation);
    splitter->addWidget(this->pages);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({260, 800});

    LiveUiText::bind(this->navigation, [this]() { retranslateNavigation(); });
    connect(this->navigation, &QListWidget::currentRowChanged, this,
            [this](int row) { activateNavigationRow(row); });
    this->navigation->setCurrentRow(first_collection_row);
}

HydraulicLibrariesControlsWidget::~HydraulicLibrariesControlsWidget()
{
    disconnect(this->navigation, nullptr, this, nullptr);
}

void HydraulicLibrariesControlsWidget::retranslateNavigation()
{
    const QSignalBlocker blocker(this->navigation);
    this->navigation->item(libraries_header_row)->setText(
        QCoreApplication::translate("HydraulicLibrariesControlsWidget", "Libraries"));
    for (int index = 0; index < HydraulicLibrariesWidget::CollectionCount; ++index)
        this->navigation->item(first_collection_row + index)->setText(
            HydraulicLibrariesWidget::collectionTitle(index));
    this->navigation->item(controls_header_row)->setText(
        QCoreApplication::translate("HydraulicLibrariesControlsWidget", "Controls"));
    this->navigation->item(rules_row)->setText(
        QCoreApplication::translate("HydraulicControlsWidget", "Rule controls"));
    this->navigation->item(simple_row)->setText(
        QCoreApplication::translate("HydraulicControlsWidget", "Simple controls"));
    // Keep long translated captions readable, including after a live switch.
    int caption_width = 0;
    for (int row = 0; row < this->navigation->count(); ++row)
    {
        const QListWidgetItem *item = this->navigation->item(row);
        const QFontMetrics metrics(item->font().resolve(this->navigation->font()));
        caption_width = qMax(caption_width, metrics.horizontalAdvance(item->text()));
    }
    this->navigation->setMinimumWidth(qMax(180, caption_width
        + this->navigation->verticalScrollBar()->sizeHint().width() + 24));
}

void HydraulicLibrariesControlsWidget::activateNavigationRow(int row)
{
    if (row >= first_collection_row && row < controls_header_row)
    {
        this->libraries->setCollection(row - first_collection_row);
        this->pages->setCurrentWidget(this->libraries);
    }
    else if (row == rules_row)
    {
        this->pages->setCurrentWidget(this->controls);
    }
    else if (row == simple_row)
    {
        this->simple_controls->refresh();
        this->pages->setCurrentWidget(this->simple_controls);
    }
    else
    {
        // Clicking a non-selectable section title must not lose the active row.
        const QSignalBlocker blocker(this->navigation);
        this->navigation->setCurrentRow(this->pages->currentWidget() == this->controls
            ? rules_row : this->pages->currentWidget() == this->simple_controls
                ? simple_row : first_collection_row + this->libraries->currentCollection());
    }
}

void HydraulicLibrariesControlsWidget::openCollection(int collection, const QUuid &uuid)
{
    if (collection < 0 || collection >= HydraulicLibrariesWidget::CollectionCount)
        return;
    this->navigation->setCurrentRow(first_collection_row + collection);
    this->libraries->refresh(uuid);
}

void HydraulicLibrariesControlsWidget::openControl(bool rule, const QUuid &uuid)
{
    this->navigation->setCurrentRow(rule ? rules_row : simple_row);
    if (rule) this->controls->refresh(uuid);
    else this->simple_controls->refresh(uuid);
}
