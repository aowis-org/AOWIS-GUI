#pragma once

#include "drainage/rainfall_simulation.h"
#include "drainage/rainfall_depth_layer.h"
#include "drainage/rainfall_result_tools.h"
#include "network/network_symbology.h"
#include <QGroupBox>

class RainfallSelectionPanel;
class QLabel;
class QPushButton;
class QProgressBar;
class QShowEvent;
class QCheckBox;
class QComboBox;
class QSpinBox;

class RainfallSimulationWidget final : public QGroupBox
{
    Q_OBJECT
public:
    explicit RainfallSimulationWidget(RainfallSelectionPanel *panel);
    RainfallSimulation &workflow() { return simulation; }
    HydrologyServerClient &serverClient() { return client; }
    const Rainfall::DepthRaster *visibleDepthRaster() const;
    NetworkSymbologyPalette depthPalette() const;
    bool depthPaletteFlipped() const;
    void setDepthPalette(NetworkSymbologyPalette palette, bool flipped);
    int depthOpacity() const;
    Rainfall::DepthDisplayMode depthDisplayMode() const;
    Rainfall::RasterMetric rasterMetric() const;
    const RainfallResultTools &resultTools() const { return tools; }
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
    void refresh();
    void loadSelectedMetric();
    QString metricName() const;
    QString stageText() const;
    QString stateText() const;
    RainfallSelectionPanel *panel;
    HydrologyServerClient client;
    RainfallSimulation simulation;
    RainfallDepthLayer depth;
    RainfallResultTools tools;
    QPushButton *run_button = nullptr;
    QPushButton *cancel_button = nullptr;
    QLabel *status = nullptr;
    QLabel *job = nullptr;
    QProgressBar *progress = nullptr;
    QGroupBox *depth_controls = nullptr;
    QCheckBox *show_depth = nullptr;
    QComboBox *metric_combo = nullptr;
    QLabel *metric_label = nullptr;
    QLabel *depth_display_label = nullptr;
    QComboBox *depth_display = nullptr;
    NetworkSymbologyPalette depth_palette = NetworkSymbologyPalette::Viridis;
    bool flip_palette = false;
    QSpinBox *depth_opacity = nullptr;
    QLabel *opacity_label = nullptr;
    QPushButton *retry_depth = nullptr;
    QCheckBox *show_directions = nullptr;
    QCheckBox *show_grid = nullptr;
    QCheckBox *inspect_mode = nullptr;
    QLabel *inspection = nullptr;
    bool started = false;
};
