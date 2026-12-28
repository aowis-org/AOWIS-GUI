#include "drainage/storm_monitor_panel.h"

#include "drainage/rainfall_heatmap.h"
#include "drainage/rainfall_result_geometry.h"
#include "drainage/storm_result_view.h"
#include "drainage/storm_selector.h"
#include "drainage/storm_store.h"

#include <QCheckBox>
#include <QEvent>
#include <QGroupBox>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace
{
QLabel *createTextLabel(QWidget *parent)
{
    QLabel *label = new QLabel(parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

void setTextOrHide(QLabel *label, const QString &text)
{
    label->setText(text);
    label->setVisible(!text.isEmpty());
}
}

StormMonitorPanel::StormMonitorPanel(StormStore *storms, StormResultView *view, QWidget *parent)
    : QWidget(parent), storms(storms), view(view)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);

    this->storm_group = new QGroupBox(this);
    QVBoxLayout *storm_layout = new QVBoxLayout(this->storm_group);
    this->selector = new StormSelector(storms, StormSelector::Offer::WithResult, this->storm_group);
    this->selector->setObjectName(QStringLiteral("stormSelector"));
    this->status = createTextLabel(this->storm_group);
    this->status->setObjectName(QStringLiteral("stormStatus"));
    this->retry_button = new QPushButton(this->storm_group);
    this->retry_button->setObjectName(QStringLiteral("stormRetry"));
    storm_layout->addWidget(this->selector);
    storm_layout->addWidget(this->status);
    storm_layout->addWidget(this->retry_button);
    layout->addWidget(this->storm_group);

    this->result_group = new QGroupBox(this);
    QVBoxLayout *result_layout = new QVBoxLayout(this->result_group);
    this->opacity_label = new QLabel(this->result_group);
    this->opacity = new QSpinBox(this->result_group);
    this->opacity->setObjectName(QStringLiteral("rainfallDepthOpacity"));
    this->opacity->setRange(0, 100);
    this->opacity->setValue(view->heatmapStyle().opacity_percent);
    this->opacity->setSuffix(QStringLiteral(" %"));
    this->opacity_label->setBuddy(this->opacity);
    this->show_grid = new QCheckBox(this->result_group);
    this->show_grid->setObjectName(QStringLiteral("rainfallShowGrid"));
    this->show_directions = new QCheckBox(this->result_group);
    this->show_directions->setObjectName(QStringLiteral("rainfallShowDirections"));
    this->inspect_mode = new QCheckBox(this->result_group);
    this->inspect_mode->setObjectName(QStringLiteral("rainfallInspectCell"));
    this->inspection = createTextLabel(this->result_group);
    this->inspection->setObjectName(QStringLiteral("rainfallInspection"));
    this->inspection->setTextInteractionFlags(Qt::TextSelectableByMouse);
    this->details = createTextLabel(this->result_group);
    result_layout->addWidget(this->opacity_label);
    result_layout->addWidget(this->opacity);
    result_layout->addWidget(this->show_grid);
    result_layout->addWidget(this->show_directions);
    result_layout->addWidget(this->inspect_mode);
    result_layout->addWidget(this->inspection);
    result_layout->addWidget(this->details);
    layout->addWidget(this->result_group);
    layout->addStretch();

    connect(this->selector, &StormSelector::picked, this, &StormMonitorPanel::stormPicked);
    connect(this->retry_button, &QPushButton::clicked, view, &StormResultView::retry);
    connect(this->opacity, &QSpinBox::valueChanged, view, &StormResultView::setOpacityPercent);
    connect(this->show_grid, &QCheckBox::toggled, view, &StormResultView::setShowGrid);
    connect(this->show_directions, &QCheckBox::toggled, view, &StormResultView::setShowDirections);
    connect(this->inspect_mode, &QCheckBox::toggled, view, &StormResultView::setInspectMode);
    connect(storms, &StormStore::changed, this, &StormMonitorPanel::refresh);
    connect(view, &StormResultView::heatmapChanged, this, &StormMonitorPanel::refresh);
    connect(view, &StormResultView::toolsChanged, this, &StormMonitorPanel::refresh);
    retranslate();
    refresh();
}

void StormMonitorPanel::retranslate()
{
    this->storm_group->setTitle(tr("Storm"));
    this->retry_button->setText(tr("Try again"));
    this->result_group->setTitle(tr("Result visualization"));
    this->opacity_label->setText(tr("Opacity"));
    this->show_grid->setText(tr("Show simulation grid"));
    this->show_grid->setToolTip(tr("Native DEM cell boundaries, independent of the renderer's terrain wireframe. Zoom in to see individual cells."));
    this->show_directions->setText(tr("Show D8 flow directions"));
    this->show_directions->setToolTip(tr("Terrain-derived downstream links, not flow velocity. Arrows are sampled for readability."));
    this->inspect_mode->setText(tr("Inspect cells"));
}

void StormMonitorPanel::refresh()
{
    setTextOrHide(this->status, statusText());
    this->retry_button->setVisible(this->storms->unavailableText().isEmpty()
                                   && !this->view->error().isEmpty());
    this->result_group->setVisible(this->view->hasResult());
    {
        // A failed download and Escape on the map switch these off.
        const QSignalBlocker block_directions(this->show_directions);
        const QSignalBlocker block_inspect(this->inspect_mode);
        this->show_directions->setChecked(this->view->directionsWanted());
        this->inspect_mode->setChecked(this->view->inspectWanted());
    }
    this->show_grid->setEnabled(this->view->resultTools().geometry().valid());
    setTextOrHide(this->inspection, inspectionText());
    QStringList lines{heatmapText(), gridText()};
    lines.removeAll(QString());
    setTextOrHide(this->details, lines.join(QLatin1Char('\n')));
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
    const Storm *storm = this->storms->selected();
    if (storm == nullptr)
        return QString();

    QStringList lines;
    if (storm->state == Storm::State::Calculating)
        lines << stormStageText(*storm) << stormRemainingText(*storm);
    else if (storm->state == Storm::State::Failed)
        lines << stormFailureText(*storm);
    if (!storm->result)
    {
        if (storm->state == Storm::State::NotCalculated)
            lines << tr("This storm is not calculated yet. Calculate it in the Drainage Editor.");
        lines.removeAll(QString());
        return lines.join(QLatin1Char('\n'));
    }
    lines << tr("Calculated: %1").arg(locale().toString(
        storm->result->calculated_at.toLocalTime(), QLocale::ShortFormat));
    if (storm->state == Storm::State::Outdated)
        lines << tr("The storm has been edited since. Calculate it again in the Drainage Editor.");
    if (storm->result->verifying)
        lines << tr("The server is checking the saved result…");
    else if (!this->view->error().isEmpty())
        lines << tr("Raster display failed: %1").arg(this->view->error());
    if (!storm->result->depth_available)
        lines << tr("No water-depth raster is available for this model outcome.");
    if (storm->result->allocation_assumed)
        lines << tr("Pond allocation is conditional on the static model.");
    lines.removeAll(QString());
    return lines.join(QLatin1Char('\n'));
}

QString StormMonitorPanel::heatmapText() const
{
    const Rainfall::LegendState state = this->view->legendState();
    if (!state.quantity)
        return QString();
    const QString title = Rainfall::quantityTitle(*state.quantity, state.per_node);
    if (state.raster == nullptr)
        return state.download == Rainfall::LegendState::Download::Running
            ? tr("Downloading %1: %2%").arg(title).arg(state.download_percent) : QString();
    QStringList lines{tr("Maximum — %1: %2").arg(
        title, locale().toString(double(state.raster->maximum()), 'g', 6))};
    if (state.raster->hasNativeNodeDepths())
        lines << (state.style.mode == Rainfall::DepthDisplayMode::Smooth
            ? tr("Smooth heatmap: visual interpolation and edge fading only; overview uses maxima. Inspect a DEM node for its exact value.")
            : tr("Native mesh heatmap: interpolated node depths; overview uses maxima. Inspect a DEM node for its exact value."));
    else if (state.raster->cornerMaximumDisplay())
        lines << tr("Native mesh heatmap: maximum of four corner results per quad. Inspect a DEM node for its exact value.");
    if (this->view->overviewStride() > 1)
        lines << tr("Large result: the map shows the maximum of every %1 × %1 cells. Inspect a cell for its exact value.")
                     .arg(this->view->overviewStride());
    if (*state.quantity == Rainfall::RasterMetric::StandingDepth && !(state.raster->maximum() > 0))
        lines << tr("No retained standing water in this simulation.");
    return lines.join(QLatin1Char('\n'));
}

QString StormMonitorPanel::gridText() const
{
    const std::optional<Rainfall::DepthGeometry> grid =
        Rainfall::nativeResultGeometry(this->view->result().terrain);
    if (!grid)
        return QString();
    constexpr double metres_per_degree = 111195.08;
    const double latitude = (grid->north + grid->south()) * 0.5;
    const double width = grid->step_lon * metres_per_degree
        * std::cos(latitude * std::numbers::pi / 180.0);
    const double height = grid->step_lat * metres_per_degree;
    return (grid->sample_centres ? tr("Native grid: %1 × %2 DEM nodes") : tr("Native grid: %1 × %2 cells"))
            .arg(grid->columns).arg(grid->rows)
        + QLatin1Char('\n')
        + tr("Approx. cell size: %1 × %2 m")
            .arg(locale().toString(width, 'f', 1), locale().toString(height, 'f', 1));
}

QString StormMonitorPanel::inspectionText() const
{
    const RainfallResultTools &tools = this->view->resultTools();
    if (tools.work() == RainfallResultTools::Work::Directions)
        return tr("Downloading directions: %1%").arg(tools.progress());
    if (tools.work() == RainfallResultTools::Work::Inspect)
        return tr("Reading result cell…");
    if (!tools.error.isEmpty())
        return tr("Result query failed: %1").arg(tools.error);
    if (!tools.inspected || !tools.selected)
        return this->view->inspectMode() ? tr("Right-click a cell on the map.") : QString();
    if (tools.area && *tools.area == 0)
        return tr("No terrain data at this cell.");

    const std::array<QString, 9> direction_names = {{
        tr("No downstream link"), tr("N"), tr("NE"), tr("E"), tr("SE"),
        tr("S"), tr("SW"), tr("W"), tr("NW")
    }};
    const auto number = [this](const std::optional<double> &value)
    {
        return value ? locale().toString(*value, 'g', 8) : tr("Unavailable");
    };
    const Rainfall::DepthGeometry &grid = tools.geometry();
    const Rainfall::Cell cell = *tools.selected;
    const double longitude = grid.west + (cell.x + 0.5) * grid.step_lon;
    const double latitude = grid.north - (cell.y + 0.5) * grid.step_lat;
    std::optional<double> elevation_change;
    if (tools.original_elevation && tools.conditioned_elevation)
        elevation_change = *tools.conditioned_elevation - *tools.original_elevation;

    const QStringList lines{
        (grid.sample_centres ? tr("DEM node %1, %2") : tr("Cell %1, %2")).arg(cell.x).arg(cell.y),
        tr("Center (lat, lon): %1, %2").arg(locale().toString(latitude, 'f', 7),
                                             locale().toString(longitude, 'f', 7)),
        tr("Original elevation [m]: %1").arg(number(tools.original_elevation)),
        tr("Conditioned elevation [m]: %1").arg(number(tools.conditioned_elevation)),
        tr("Elevation change [m]: %1").arg(number(elevation_change)),
        tr("Vertical datum: %1").arg(
            this->view->result().terrain.value(QStringLiteral("vertical_datum")).toString()),
        tr("Water depth [m]: %1").arg(number(tools.depth)),
        (grid.sample_centres ? tr("Generated runoff [m³/node]: %1")
                             : tr("Generated runoff [m³/cell]: %1")).arg(number(tools.runoff)),
        tr("Contributing area [m²]: %1").arg(number(tools.area)),
        tr("D8 direction: %1").arg(tools.downstream
            ? direction_names.at(*tools.downstream) : tr("Unavailable"))
    };
    return lines.join(QLatin1Char('\n'));
}

void StormMonitorPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->details != nullptr)
    {
        retranslate();
        refresh();
    }
}
