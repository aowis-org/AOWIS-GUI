#pragma once

#include "drainage/rainfall_simulation.h"
#include "drainage/rainfall_depth_layer.h"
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
    int depthOpacity() const;
    Rainfall::RasterMetric rasterMetric() const;

signals:
    void depthVisualizationChanged();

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
    QPushButton *run_button = nullptr;
    QPushButton *cancel_button = nullptr;
    QLabel *status = nullptr;
    QLabel *job = nullptr;
    QProgressBar *progress = nullptr;
    QGroupBox *depth_controls = nullptr;
    QCheckBox *show_depth = nullptr;
    QComboBox *metric_combo = nullptr;
    QLabel *metric_label = nullptr;
    QComboBox *depth_palette = nullptr;
    QCheckBox *flip_palette = nullptr;
    QSpinBox *depth_opacity = nullptr;
    QLabel *palette_label = nullptr;
    QLabel *opacity_label = nullptr;
    QPushButton *retry_depth = nullptr;
    bool started = false;
};
