#pragma once

#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_parameters.h"
#include <QWidget>

class QDoubleSpinBox;
class QSpinBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QKeyEvent;

class RainfallSelectionPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit RainfallSelectionPanel(QWidget *parent = nullptr);
    RainfallArea::Selection &selection() { return this->area; }
    const RainfallArea::Selection &selection() const { return this->area; }
    bool handleKey(QKeyEvent *event);
    Rainfall::Parameters parameters() const;
    void setSimulationRunning(bool running);

signals:
    void areaChanged();
    // Only what the pointer would do changed, not the area.
    void areaPreviewChanged();
    void parametersChanged();

protected:
    void changeEvent(QEvent *event) override;

private:
    void refresh();
    void refreshParameterTexts();
    void refreshParameterStatus();
    RainfallArea::Selection area;
    QGroupBox *group;
    QPushButton *rectangle_button;
    QPushButton *polygon_button;
    QPushButton *clear_button;
    QLabel *status;
    QGroupBox *parameter_group;
    QLabel *intensity_label;
    QLabel *rain_duration_label;
    QLabel *simulation_duration_label;
    QLabel *terrain_label;
    QLabel *runoff_label;
    QLabel *depth_label;
    QLabel *parameter_status = nullptr;
    QDoubleSpinBox *intensity;
    QSpinBox *rain_duration;
    QSpinBox *simulation_duration;
    QDoubleSpinBox *runoff;
};
