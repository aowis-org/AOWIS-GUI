#include "drainage/rainfall_simulation_widget.h"
#include "drainage/rainfall_selection_panel.h"

#include <QEvent>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>

RainfallSimulationWidget::RainfallSimulationWidget(RainfallSelectionPanel *panel)
    : QGroupBox(panel), panel(panel), simulation(&client)
{
    auto *layout = new QVBoxLayout(this);
    run_button = new QPushButton(this);
    run_button->setObjectName(QStringLiteral("rainfallRunSimulation"));
    cancel_button = new QPushButton(this);
    cancel_button->setObjectName(QStringLiteral("rainfallCancelSimulation"));
    progress = new QProgressBar(this);
    progress->setRange(0, 0); // Server exposes stages, not fractional progress.
    progress->setTextVisible(false);
    status = new QLabel(this);
    status->setObjectName(QStringLiteral("rainfallSimulationStatus"));
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    job = new QLabel(this);
    job->setWordWrap(true);
    job->setTextFormat(Qt::PlainText);
    job->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(run_button);
    layout->addWidget(cancel_button);
    layout->addWidget(progress);
    layout->addWidget(status);
    layout->addWidget(job);

    connect(run_button, &QPushButton::clicked, this, [this] {
        if (this->panel->selection().mode() == RainfallArea::Mode::Idle)
            simulation.start(this->panel->selection().completed(), this->panel->parameters());
    });
    connect(cancel_button, &QPushButton::clicked, &simulation, &RainfallSimulation::cancel);
    connect(panel, &RainfallSelectionPanel::areaChanged, this, &RainfallSimulationWidget::refresh);
    connect(panel, &RainfallSelectionPanel::parametersChanged, this, &RainfallSimulationWidget::refresh);
    connect(&client, &HydrologyServerClient::statusChanged, this, &RainfallSimulationWidget::refresh);
    connect(&simulation, &RainfallSimulation::changed, this, &RainfallSimulationWidget::refresh);
    refresh();
}

void RainfallSimulationWidget::showEvent(QShowEvent *event)
{
    QGroupBox::showEvent(event);
    if (!started) {
        started = true;
        client.start();
    }
}

void RainfallSimulationWidget::changeEvent(QEvent *event)
{
    QGroupBox::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && progress) refresh();
}

QString RainfallSimulationWidget::stageText() const
{
    using Phase = RainfallSimulation::Phase;
    switch (simulation.phase()) {
    case Phase::Terrain: return tr("1/4: Terrain analysis");
    case Phase::Rainfall: return tr("2/4: Rainfall runoff");
    case Phase::Redistribution: return tr("3/4: Runoff redistribution");
    case Phase::Inundation: return tr("4/4: Standing-water reconstruction");
    default: return {};
    }
}

QString RainfallSimulationWidget::stateText() const
{
    const QString state = simulation.serverState();
    if (simulation.canceling() || state == QStringLiteral("cancel_requested"))
        return tr("Cancellation requested");
    if (state == QStringLiteral("submitting")) return tr("Submitting");
    if (state == QStringLiteral("queued")) return tr("Queued");
    if (state == QStringLiteral("fetching-terrain")) return tr("Fetching terrain");
    if (state == QStringLiteral("analyzing")) return tr("Analyzing terrain");
    if (state == QStringLiteral("analyzing-basins")) return tr("Analyzing basins");
    if (state == QStringLiteral("saving")) return tr("Saving");
    if (state == QStringLiteral("reconnecting")) return tr("Retrying status request");
    if (state == QStringLiteral("completed")) return tr("Verifying result");
    return tr("Running");
}

void RainfallSimulationWidget::refresh()
{
    using Phase = RainfallSimulation::Phase;
    using State = HydrologyServerClient::State;
    setTitle(tr("Rainfall simulation"));
    run_button->setText(tr("Run Simulation"));
    cancel_button->setText(tr("Cancel Simulation"));
    // The static solver uses an open analysis envelope, not an entire watershed.
    run_button->setToolTip(tr("Static standing-water simulation. The terrain domain extends around the rainfall area; runoff may leave the domain."));
    const bool running = simulation.running();
    const bool authenticated = client.capabilities().value(QStringLiteral("authentication_required")).toBool();
    const bool ready = client.state() == State::Healthy && !client.endpoint().isEmpty() && !authenticated;
    const bool has_area = panel->selection().mode() == RainfallArea::Mode::Idle &&
                         !panel->selection().completed().empty();
    const bool valid = Rainfall::validate(panel->parameters()) == Rainfall::ParameterError::None;
    run_button->setEnabled(!running && ready && has_area && valid);
    cancel_button->setEnabled(running && !simulation.canceling());
    progress->setVisible(running);
    panel->setSimulationRunning(running);
    QString text;
    if (running) {
        text = stageText() + QStringLiteral("\n") + stateText();
    } else {
        const auto &result = simulation.result();
        switch (simulation.phase()) {
        case Phase::Completed:
            text = result.depthAvailable()
                ? tr("Completed. Static water depth is ready.")
                : tr("Completed. No water-depth raster is available for this model outcome.");
            if (result.inundation.value(QStringLiteral("allocation_assumed")).toBool())
                text += QStringLiteral("\n") + tr("Pond allocation is conditional on the static model.");
            break;
        case Phase::Canceled: text = tr("Simulation stopped. Completed server artifacts are retained."); break;
        case Phase::Failed: text = tr("Simulation failed: %1").arg(simulation.error()); break;
        default: break;
        }
        QString readiness;
        if (authenticated) readiness = tr("The server requires authentication; this GUI does not support it yet.");
        else if (!ready) readiness = client.state() == State::Checking
            ? tr("Checking Hydrology connection.")
            : tr("Hydrology server unavailable: %1").arg(client.error());
        else if (!has_area) readiness = tr("Complete a rainfall area to run.");
        else if (!valid) readiness = tr("Correct the rainfall parameters to run.");
        if (!readiness.isEmpty()) {
            if (!text.isEmpty()) text += QStringLiteral("\n");
            text += readiness;
        }
    }
    status->setText(text);
    job->setText(simulation.result().job_id.isEmpty()
        ? QString() : tr("Terrain job: %1").arg(simulation.result().job_id));
    job->setVisible(!simulation.result().job_id.isEmpty());
}
