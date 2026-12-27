#pragma once

#include "drainage/rainfall_simulation.h"
#include <QGroupBox>

class RainfallSelectionPanel;
class QLabel;
class QPushButton;
class QProgressBar;
class QShowEvent;

class RainfallSimulationWidget final : public QGroupBox
{
    Q_OBJECT
public:
    explicit RainfallSimulationWidget(RainfallSelectionPanel *panel);
    RainfallSimulation &workflow() { return simulation; }
    HydrologyServerClient &serverClient() { return client; }

protected:
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void refresh();
    QString stageText() const;
    QString stateText() const;
    RainfallSelectionPanel *panel;
    HydrologyServerClient client;
    RainfallSimulation simulation;
    QPushButton *run_button = nullptr;
    QPushButton *cancel_button = nullptr;
    QLabel *status = nullptr;
    QLabel *job = nullptr;
    QProgressBar *progress = nullptr;
    bool started = false;
};
