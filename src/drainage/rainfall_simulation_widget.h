#pragma once

#include "drainage/rainfall_depth_layer.h"
#include "drainage/rainfall_heatmap.h"
#include "drainage/rainfall_legend_content.h"
#include "drainage/rainfall_result_tools.h"
#include "drainage/rainfall_simulation.h"

#include <QGroupBox>

#include <optional>

class RainfallSelectionPanel;
class QCheckBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QShowEvent;
class QSpinBox;

// Runs the rainfall simulation from the Drainage Editor sidebar and owns its
// result. The quantity, colours and depth display of the heatmap are chosen
// on the map's HUD legend, like in the Distribution Monitor; the map
// controller passes those choices to the setters below.
class RainfallSimulationWidget final : public QGroupBox
{
    Q_OBJECT
public:
    explicit RainfallSimulationWidget(RainfallSelectionPanel *panel);

    // The area of the current or last completed run where the area on the map
    // now differs from it, else null.
    const RainfallArea::Ring *outdatedArea() const;

    // --- Heatmap ----------------------------------------------------------
    // A completed run is available: the HUD legend is shown for it.
    bool hasResult() const;
    Rainfall::LegendState legendState() const;
    // The raster to draw, or null (none chosen, still loading, transparent).
    const Rainfall::DepthRaster *heatmapRaster() const;
    Rainfall::HeatmapStyle heatmapStyle() const;
    // Empty hides the heatmap. Choosing a quantity whose download failed
    // tries again.
    void setHeatmapQuantity(std::optional<Rainfall::RasterMetric> quantity);
    void setHeatmapPalette(NetworkSymbologyPalette palette, bool flipped);
    void setDepthDisplayMode(Rainfall::DepthDisplayMode mode);

    // --- Result tools -----------------------------------------------------
    const RainfallResultTools &resultTools() const { return this->tools; }
    bool showDirections() const;
    bool showGrid() const;
    bool inspectMode() const;
    bool inspectAt(double lon, double lat);
    void stopInspect();

signals:
    void depthVisualizationChanged();
    void resultToolsChanged();

protected:
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void buildUi();
    void connectControls();
    void onSimulationChanged();
    void cancelCurrentWork();
    // The chosen quantity, or runoff when the model has no depth raster.
    std::optional<Rainfall::RasterMetric> heatmapQuantity() const;
    // The downloaded raster of the chosen quantity, independent of opacity.
    const Rainfall::DepthRaster *quantityRaster() const;
    // Downloads the chosen quantity unless it is already there, on its way
    // or failed. Waits while a result tool uses the connection.
    void loadHeatmap();
    void retryHeatmap();
    bool heatmapLoading() const;
    // Results belong to DEM nodes; older jobs reported raster cells.
    bool nodeResults() const;
    bool serverReady() const;

    void retranslate();
    void refresh();
    void refreshRunControls();
    void refreshResultControls();
    QString stageText() const;
    QString serverStateText() const;
    QString outcomeText() const;
    QString readinessText() const;
    QString heatmapText() const;
    QString inspectionText() const;
    QString jobText() const;

    RainfallSelectionPanel *panel;
    HydrologyServerClient client;
    RainfallSimulation simulation;
    RainfallDepthLayer depth;
    RainfallResultTools tools;

    std::optional<Rainfall::RasterMetric> quantity = Rainfall::HeatmapQuantities.front();
    Rainfall::DepthDisplayMode display_mode = Rainfall::DepthDisplayMode::Engineering;
    NetworkSymbologyPalette palette;
    bool palette_flipped;
    // The run whose result has been handed to the heatmap and the tools.
    QString presented_scenario;
    bool started = false;

    QPushButton *run_button = nullptr;
    QPushButton *cancel_button = nullptr;
    QProgressBar *progress = nullptr;
    QLabel *status = nullptr;
    QLabel *job = nullptr;
    QGroupBox *result_controls = nullptr;
    QLabel *opacity_label = nullptr;
    QSpinBox *opacity = nullptr;
    QCheckBox *show_grid = nullptr;
    QCheckBox *show_directions = nullptr;
    QCheckBox *inspect_mode = nullptr;
    QLabel *inspection = nullptr;
    QPushButton *retry_button = nullptr;
};
