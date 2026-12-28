#pragma once

#include "drainage/rainfall_parameters.h"

#include <QWidget>

class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QSpinBox;

// The rain of a storm. Knows nothing of the server: the owner fills it and
// listens to its signals.
class RainfallParametersPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit RainfallParametersPanel(QWidget *parent = nullptr);
    // Exact values, also where a field shows fewer digits.
    const Rainfall::Parameters &parameters() const { return this->values; }
    // Neither emits a change for what is already shown, nor disturbs typing.
    void setParameters(const Rainfall::Parameters &parameters);
    void setReadOnly(bool read_only);

signals:
    // The user changed the rain, or the runoff fraction.
    void rainChanged();
    void runoffChanged();

protected:
    void changeEvent(QEvent *event) override;

private:
    void retranslate();
    void refreshStatus();

    Rainfall::Parameters values;
    QGroupBox *group = nullptr;
    QLabel *intensity_label = nullptr;
    QLabel *rain_duration_label = nullptr;
    QLabel *runoff_label = nullptr;
    QLabel *depth_label = nullptr;
    QLabel *status = nullptr;
    QDoubleSpinBox *intensity = nullptr;
    QSpinBox *rain_duration = nullptr;
    QDoubleSpinBox *runoff = nullptr;
};
