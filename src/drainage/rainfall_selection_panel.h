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

// The rainfall area and the rain of a storm. Knows nothing of the server: the
// owner fills it and listens to its signals.
class RainfallSelectionPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit RainfallSelectionPanel(QWidget *parent = nullptr);
    RainfallArea::Selection &selection() { return this->area; }
    const RainfallArea::Selection &selection() const { return this->area; }
    bool handleKey(QKeyEvent *event);
    // Exact values, also where a field shows fewer digits.
    const Rainfall::Parameters &parameters() const { return this->values; }
    // Neither emits a change for what is already shown, nor disturbs typing.
    void setParameters(const Rainfall::Parameters &parameters);
    void setArea(const RainfallArea::Ring &ring);

signals:
    void areaChanged();
    // Only what the pointer would do changed, not the area.
    void areaPreviewChanged();
    // The user changed the rain, or the runoff fraction.
    void rainChanged();
    void runoffChanged();

protected:
    void changeEvent(QEvent *event) override;

private:
    void refresh();
    void refreshParameterTexts();
    void refreshParameterStatus();
    RainfallArea::Selection area;
    Rainfall::Parameters values;
    QGroupBox *group;
    QPushButton *rectangle_button;
    QPushButton *polygon_button;
    QPushButton *clear_button;
    QLabel *status;
    QGroupBox *parameter_group;
    QLabel *intensity_label;
    QLabel *rain_duration_label;
    QLabel *terrain_label;
    QLabel *runoff_label;
    QLabel *depth_label;
    QLabel *parameter_status = nullptr;
    QDoubleSpinBox *intensity;
    QSpinBox *rain_duration;
    QDoubleSpinBox *runoff;
};
