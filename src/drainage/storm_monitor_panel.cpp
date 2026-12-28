#include "drainage/storm_monitor_panel.h"

#include "drainage/drainage_style.h"
#include "drainage/rainfall_heatmap.h"
#include "drainage/storm_result_view.h"
#include "drainage/storm_selector.h"
#include "drainage/storm_store.h"
#include "map/core/map_snap_slider.h"
#include "map/core/map_symbology_slider.h"
#include "widgets/group_box_collapsible.h"

#include <QCheckBox>
#include <QEvent>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QVBoxLayout>

#include <algorithm>

namespace
{
constexpr int RiverProgressDelayMilliseconds = 400;
constexpr int RiverProgressHoldMilliseconds = 600;
constexpr int RiverProgressHeight = 8;
}

StormMonitorPanel::StormMonitorPanel(StormStore *storms, StormResultView *view, QWidget *parent)
    : QWidget(parent), storms(storms), view(view)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);

    this->storm_group = new GroupBoxCollapsible(this);
    this->storm_group->setObjectName(QStringLiteral("stormGroup"));
    QVBoxLayout *group_layout = new QVBoxLayout();
    this->storm_group->setLayout(group_layout);
    // Expanding a group shows all its direct children, also those hidden for
    // a reason. Hence only one.
    QWidget *body = new QWidget(this->storm_group);
    group_layout->addWidget(body);
    QVBoxLayout *storm_layout = new QVBoxLayout(body);
    storm_layout->setContentsMargins(0, 0, 0, 0);
    storm_layout->setSpacing(4);
    this->selector = new StormSelector(storms, StormSelector::Offer::WithResult, body);
    this->selector->setObjectName(QStringLiteral("stormSelector"));
    this->status = new QLabel(body);
    this->status->setWordWrap(true);
    this->status->setTextFormat(Qt::PlainText);
    this->status->setObjectName(QStringLiteral("stormStatus"));
    this->retry_button = new QPushButton(body);
    this->retry_button->setObjectName(QStringLiteral("stormRetry"));
    storm_layout->addWidget(this->selector);
    storm_layout->addWidget(this->status);
    storm_layout->addWidget(this->retry_button);

    this->result_section = new QWidget(body);
    QVBoxLayout *result_layout = new QVBoxLayout(this->result_section);
    result_layout->setContentsMargins(0, 4, 0, 0);
    result_layout->setSpacing(4);
    this->result_title = new QLabel(this->result_section);
    QFont title_font = this->result_title->font();
    title_font.setBold(true);
    this->result_title->setFont(title_font);
    result_layout->addWidget(this->result_title);
    this->opacity_label = new QLabel(this->result_section);
    this->opacity = new MapSymbologySlider(0, 100, Rainfall::HeatmapStyle().opacity_percent,
                                           QString(), QStringLiteral(" %"), this->result_section);
    this->opacity->setObjectName(QStringLiteral("stormResultOpacity"));
    this->opacity_label->setBuddy(this->opacity);
    this->show_grid = new QCheckBox(this->result_section);
    this->show_grid->setObjectName(QStringLiteral("rainfallShowGrid"));
    this->waterways_label = new QLabel(this->result_section);
    this->waterways = new MapSnapSlider(DrainageStyle::MinimumWaterwayWidth, DrainageStyle::MaximumWaterwayWidth,
                                        DrainageStyle::DefaultWaterwayWidth, QString(), QStringLiteral(" %"),
                                        this->result_section);
    this->waterways->setObjectName(QStringLiteral("rainfallWaterways"));
    this->waterways->setActiveValue(view->waterwayWidth());
    this->waterways_label->setBuddy(this->waterways);
    this->river_detail_label = new QLabel(this->result_section);
    this->river_detail = new MapSymbologySlider(DrainageStyle::MinimumWaterwayDetail, DrainageStyle::MaximumWaterwayDetail,
                                                DrainageStyle::DefaultWaterwayDetail, QString(), QString(),
                                                this->result_section);
    this->river_detail->setObjectName(QStringLiteral("rainfallRiverDetail"));
    this->river_detail->setPageStep(2);
    this->river_detail->setValue(view->waterwayDetail());
    this->river_detail_label->setBuddy(this->river_detail);
    this->river_limit = new QLabel(this->result_section);
    this->river_limit->setWordWrap(true);
    this->river_limit->setTextFormat(Qt::PlainText);
    this->river_limit->setObjectName(QStringLiteral("rainfallRiverLimit"));
    this->river_status = new QLabel(this->result_section);
    this->river_status->setWordWrap(true);
    this->river_status->setTextFormat(Qt::PlainText);
    this->river_status->setObjectName(QStringLiteral("rainfallRiverStatus"));
    this->river_progress = new QProgressBar(this->result_section);
    this->river_progress->setObjectName(QStringLiteral("rainfallRiverProgress"));
    this->river_progress->setTextVisible(false);
    this->river_progress->setFixedHeight(RiverProgressHeight);
    this->river_progress->hide();
    this->river_progress_delay.setSingleShot(true);
    this->river_progress_delay.setInterval(RiverProgressDelayMilliseconds);
    this->river_progress_hold.setSingleShot(true);
    this->river_progress_hold.setInterval(RiverProgressHoldMilliseconds);
    this->show_directions = new QCheckBox(this->result_section);
    this->show_directions->setObjectName(QStringLiteral("rainfallShowDirections"));
    result_layout->addWidget(this->opacity_label);
    result_layout->addWidget(this->opacity);
    result_layout->addWidget(this->waterways_label);
    result_layout->addWidget(this->waterways);
    result_layout->addWidget(this->river_detail_label);
    result_layout->addWidget(this->river_detail);
    result_layout->addWidget(this->river_limit);
    result_layout->addWidget(this->river_status);
    result_layout->addWidget(this->river_progress);
    result_layout->addWidget(this->show_grid);
    result_layout->addWidget(this->show_directions);
    this->directions_status = new QLabel(this->result_section);
    this->directions_status->setWordWrap(true);
    this->directions_status->setTextFormat(Qt::PlainText);
    result_layout->addWidget(this->directions_status);
    storm_layout->addWidget(this->result_section);
    layout->addWidget(this->storm_group);
    layout->addStretch();

    connect(this->selector, &StormSelector::picked, this, &StormMonitorPanel::stormPicked);
    connect(this->retry_button, &QPushButton::clicked, view, &StormResultView::retry);
    connect(this->opacity, &QSlider::valueChanged, this, &StormMonitorPanel::resultOpacityChanged);
    connect(this->show_grid, &QCheckBox::toggled, view, &StormResultView::setShowGrid);
    connect(this->waterways, &QSlider::valueChanged, view,
            [this] { this->view->setWaterwayWidth(this->waterways->activeValue()); });
    connect(this->river_detail, &QSlider::valueChanged, view, &StormResultView::setWaterwayDetail);
    connect(this->show_directions, &QCheckBox::toggled, view, &StormResultView::setShowDirections);
    connect(storms, &StormStore::changed, this, &StormMonitorPanel::refresh);
    connect(view, &StormResultView::heatmapChanged, this, &StormMonitorPanel::refresh);
    connect(view, &StormResultView::toolsChanged, this, &StormMonitorPanel::refresh);
    connect(view, &StormResultView::detailChanged, this, &StormMonitorPanel::refresh);
    connect(&view->waterways(), &StormWaterways::progressChanged, this, &StormMonitorPanel::refreshRiverProgress);
    connect(&this->river_progress_delay, &QTimer::timeout, this, [this]
    {
        this->river_progress_shown = true;
        refreshRiverProgress();
    });
    connect(&this->river_progress_hold, &QTimer::timeout, this, [this]
    {
        this->river_progress_shown = false;
        refreshRiverProgress();
    });
    retranslate();
    refresh();
}

int StormMonitorPanel::resultOpacity() const
{
    return this->opacity->value();
}

void StormMonitorPanel::retranslate()
{
    this->storm_group->setTitle(tr("Storm"));
    this->retry_button->setText(tr("Try again"));
    this->result_title->setText(tr("Result visualization"));
    this->opacity_label->setText(tr("Heatmap opacity"));
    this->opacity->setAccessibleName(tr("Heatmap opacity"));
    this->opacity->setDescription(tr("How strongly the heatmap covers the map; 0 hides it. Choose the quantity and colours in the map legend."));
    this->show_grid->setText(tr("Show simulation grid"));
    this->show_grid->setToolTip(tr("Native DEM cell boundaries, independent of the renderer's terrain wireframe. Zoom in to see individual cells."));
    this->waterways_label->setText(tr("Rivers and flow direction"));
    this->waterways->setAccessibleName(tr("Rivers and flow direction"));
    this->river_detail_label->setText(tr("River detail"));
    this->river_detail->setAccessibleName(tr("River detail"));
    this->river_detail->setDescription(tr("Higher values keep more small rivers visible when you zoom out, lower values show only the main rivers. The additional small ones are drawn thinner and get arrows when you zoom in."));
    this->show_directions->setText(tr("Show D8 flow directions"));
    this->show_directions->setToolTip(tr("Terrain-derived downstream links, not flow velocity. Arrows are sampled for readability."));
}

void StormMonitorPanel::refresh()
{
    const QString status_text = statusText();
    this->status->setText(status_text);
    this->status->setVisible(!status_text.isEmpty());
    this->retry_button->setVisible(this->storms->unavailableText().isEmpty()
                                   && !this->view->error().isEmpty());
    this->result_section->setVisible(this->view->hasResult());
    {
        // A failed download switches it off.
        const QSignalBlocker blocker(this->show_directions);
        this->show_directions->setChecked(this->view->directionsWanted());
    }
    const bool waterways = this->view->waterways().supported();
    this->waterways->setEnabled(waterways);
    this->waterways->setDescription(waterways
        ? tr("Width of the river lines. Arrows show where the water flows. You see the waterways that matter at this zoom; zoom in to see smaller ones. They follow from the terrain data. Man-made changes such as culverts and canals are not known.")
        : tr("This Hydrology server is too old to find waterways. Please update AOWIS-SERVER-HYDROLOGY."));
    const bool rivers = this->view->showWaterways();
    this->river_detail_label->setEnabled(rivers);
    this->river_detail->setEnabled(rivers);
    const QString limit_text = riverLimitText();
    this->river_limit->setText(limit_text);
    this->river_limit->setVisible(!limit_text.isEmpty());
    refreshRiverProgress();
    this->show_grid->setEnabled(this->view->resultTools().geometry().valid());
    const QString directions_text = toolsText();
    this->directions_status->setText(directions_text);
    this->directions_status->setVisible(!directions_text.isEmpty());
}

QString StormMonitorPanel::riverLimitText() const
{
    const StormWaterways &waterways = this->view->waterways();
    const double area = waterways.minimumArea();
    if (!this->view->showWaterways() || !(area > 0.0))
        return QString();
    const int decimals = area < 0.995 ? 2 : area < 9.95 ? 1 : 0;
    const QString text = tr("Rivers draining at least %1 km²").arg(QLocale().toString(area, 'f', decimals));
    return waterways.smallest()
        ? text + QLatin1Char('\n') + tr("The terrain data shows no smaller ones.") : text;
}

void StormMonitorPanel::refreshRiverProgress()
{
    const StormWaterways &waterways = this->view->waterways();
    const bool rivers = this->view->showWaterways();
    const bool failed = !waterways.error().isEmpty();
    this->river_status->setVisible(rivers);
    // Keeps its place while hidden, so that the controls below do not jump.
    QSizePolicy policy = this->river_progress->sizePolicy();
    if (policy.retainSizeWhenHidden() != rivers)
    {
        policy.setRetainSizeWhenHidden(rivers);
        this->river_progress->setSizePolicy(policy);
    }
    if (!rivers || failed)
    {
        // A failure is not a wait, although it is tried again.
        this->river_progress_delay.stop();
        this->river_progress_hold.stop();
        this->river_progress_shown = false;
        this->river_progress->hide();
        this->river_status->setText(failed
            ? tr("Waterways are not available: %1").arg(waterways.error()) + QLatin1Char('\n')
                + tr("Trying again automatically.")
            : QString());
        return;
    }
    if (waterways.loading())
    {
        this->river_progress_hold.stop();
        if (this->river_progress_shown)
            showRiverProgress();
        else if (!this->river_progress_delay.isActive())
            this->river_progress_delay.start();
        return;
    }
    this->river_progress_delay.stop();
    if (this->river_progress_shown)
    {
        if (!this->river_progress_hold.isActive())
            this->river_progress_hold.start();
        return;
    }
    this->river_progress->hide();
    // Otherwise the next request follows at once.
    if (waterways.upToDate())
        this->river_status->setText(tr("Rivers are up to date."));
}

void StormMonitorPanel::showRiverProgress()
{
    const StormWaterways &waterways = this->view->waterways();
    const std::optional<int> prepared = waterways.preparedPercent();
    const std::optional<int> percent = prepared ? prepared : waterways.loadedPercent();
    this->river_status->setText(prepared ? tr("Preparing rivers: %1%").arg(*prepared)
        : !waterways.receiving() ? tr("Server is finding rivers…")
        : percent ? tr("Receiving rivers: %1%").arg(*percent) : tr("Receiving rivers…"));
    // Without a percentage the bar only shows that something is going on.
    this->river_progress->setRange(0, percent ? 100 : 0);
    if (percent)
        this->river_progress->setValue(*percent);
    this->river_progress->show();
}

QString StormMonitorPanel::toolsText() const
{
    const RainfallResultTools &tools = this->view->resultTools();
    if (tools.work() == RainfallResultTools::Work::Directions)
        return tr("Downloading directions: %1%").arg(tools.progress());
    // The inspector names what went wrong with a cell.
    if (!tools.error.isEmpty() && !tools.selected)
        return tr("Result query failed: %1").arg(tools.error);
    if (!this->view->detailError().isEmpty())
        return tr("Full resolution is not available: %1").arg(this->view->detailError());
    return QString();
}

QString StormMonitorPanel::statusText() const
{
    const QString unavailable = this->storms->unavailableText();
    if (!unavailable.isEmpty())
        return unavailable;
    if (!this->storms->error().isEmpty())
        return this->storms->error();
    if (this->storms->selectedId().isEmpty())
    {
        const QList<Storm> &storms = this->storms->storms();
        const bool any = std::any_of(storms.cbegin(), storms.cend(),
                                     [](const Storm &storm) { return storm.result.has_value(); });
        return any || !this->storms->listed() ? QString()
            : tr("There is no calculated storm yet. Create and calculate one in the Drainage Editor.");
    }
    return this->view->error().isEmpty() ? QString()
        : tr("Raster display failed: %1").arg(this->view->error());
}

void StormMonitorPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->directions_status != nullptr)
    {
        retranslate();
        refresh();
    }
}
