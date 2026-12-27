#include "drainage/rainfall_selection_panel.h"

#include <QEvent>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QLocale>
#include <QGroupBox>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

RainfallSelectionPanel::RainfallSelectionPanel(QWidget *parent)
    : QWidget(parent), area([this] { refresh(); emit areaChanged(); })
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    group = new QGroupBox(this);
    auto *tools = new QVBoxLayout(group);
    rectangle_button = new QPushButton(group);
    polygon_button = new QPushButton(group);
    finish_button = new QPushButton(group);
    undo_button = new QPushButton(group);
    cancel_button = new QPushButton(group);
    clear_button = new QPushButton(group);
    status = new QLabel(group);
    status->setWordWrap(true);
    rectangle_button->setObjectName(QStringLiteral("rainfallRectangle"));
    polygon_button->setObjectName(QStringLiteral("rainfallPolygon"));
    finish_button->setObjectName(QStringLiteral("rainfallFinishPolygon"));
    rectangle_button->setCheckable(true);
    polygon_button->setCheckable(true);
    for (auto *button : {rectangle_button, polygon_button, finish_button, undo_button,
                         cancel_button, clear_button})
        tools->addWidget(button);
    tools->addWidget(status);
    layout->addWidget(group);

    parameter_group = new QGroupBox(this);
    auto *parameters_layout = new QVBoxLayout(parameter_group);
    // Stacked labels fit the existing fixed-width, scrollable map sidebar.
    auto addField = [parameters_layout, this](QLabel *&label, QWidget *editor) {
        label = new QLabel(parameter_group);
        label->setWordWrap(true);
        label->setBuddy(editor);
        parameters_layout->addWidget(label);
        parameters_layout->addWidget(editor);
    };

    const Rainfall::Parameters defaults;
    intensity = new QDoubleSpinBox(parameter_group);
    intensity->setObjectName(QStringLiteral("rainfallIntensity"));
    intensity->setDecimals(2);
    // One-minute minimum: allow the whole server event-depth range.
    intensity->setRange(0.0, Rainfall::maximum_depth_mm * 60.0);
    intensity->setSingleStep(1.0);
    intensity->setValue(defaults.intensity_mm_per_hour);
    intensity->setSuffix(QStringLiteral(" mm/h"));
    addField(intensity_label, intensity);

    rain_duration = new QSpinBox(parameter_group);
    rain_duration->setObjectName(QStringLiteral("rainfallDuration"));
    rain_duration->setRange(1, int(Rainfall::maximum_event_seconds / 60.0));
    rain_duration->setValue(int(defaults.rainfall_duration_seconds / 60.0));
    rain_duration->setSuffix(QStringLiteral(" min"));
    addField(rain_duration_label, rain_duration);

    runoff = new QDoubleSpinBox(parameter_group);
    runoff->setObjectName(QStringLiteral("rainfallRunoffFraction"));
    runoff->setDecimals(1);
    runoff->setRange(0.0, 100.0);
    runoff->setValue(defaults.effective_runoff_fraction * 100.0);
    runoff->setSuffix(QStringLiteral(" %"));
    addField(runoff_label, runoff);

    depth_label = new QLabel(parameter_group);
    depth_label->setObjectName(QStringLiteral("rainfallTotalDepth"));
    depth_label->setWordWrap(true);
    parameters_layout->addWidget(depth_label);

    simulation_duration = new QSpinBox(parameter_group);
    simulation_duration->setObjectName(QStringLiteral("rainfallSimulationDuration"));
    simulation_duration->setRange(1, int(Rainfall::maximum_event_seconds / 60.0));
    simulation_duration->setValue(int(defaults.simulation_duration_seconds / 60.0));
    simulation_duration->setSuffix(QStringLiteral(" min"));
    addField(simulation_duration_label, simulation_duration);

    resolution = new QSpinBox(parameter_group);
    resolution->setObjectName(QStringLiteral("rainfallResolution"));
    resolution->setRange(int(Rainfall::minimum_resolution_m), int(Rainfall::maximum_resolution_m));
    resolution->setValue(int(defaults.resolution_m));
    resolution->setSuffix(QStringLiteral(" m"));
    addField(resolution_label, resolution);

    parameter_status = new QLabel(parameter_group);
    parameter_status->setObjectName(QStringLiteral("rainfallParameterStatus"));
    parameter_status->setWordWrap(true);
    parameters_layout->addWidget(parameter_status);
    layout->addWidget(parameter_group);
    layout->addStretch();

    auto parameterChanged = [this] {
        refreshParameterStatus();
        emit parametersChanged();
    };
    for (auto *spin : {intensity, runoff}) {
        spin->setKeyboardTracking(false);
        connect(spin, &QDoubleSpinBox::valueChanged, this, parameterChanged);
    }
    for (auto *spin : {rain_duration, simulation_duration, resolution}) {
        spin->setKeyboardTracking(false);
        connect(spin, &QSpinBox::valueChanged, this, parameterChanged);
    }
    refreshParameterTexts();
    refreshParameterStatus();
    using RainfallArea::Mode;
    connect(rectangle_button, &QPushButton::clicked, this, [this] {
        area.start(area.mode() == Mode::Rectangle ? Mode::Idle : Mode::Rectangle);
    });
    connect(polygon_button, &QPushButton::clicked, this, [this] {
        area.start(area.mode() == Mode::Polygon ? Mode::Idle : Mode::Polygon);
    });
    connect(finish_button, &QPushButton::clicked, this, [this] { area.finishPolygon(); });
    connect(undo_button, &QPushButton::clicked, this, [this] { area.undoVertex(); });
    connect(cancel_button, &QPushButton::clicked, this, [this] { area.cancel(); });
    connect(clear_button, &QPushButton::clicked, this, [this] { area.clear(); });
    refresh();
}

bool RainfallSelectionPanel::handleKey(QKeyEvent *event)
{
    using RainfallArea::Mode;
    if (area.mode() == Mode::Idle || (event->modifiers() != Qt::NoModifier && event->modifiers() != Qt::KeypadModifier))
        return false;
    const bool escape = event->key() == Qt::Key_Escape;
    const bool finish = area.mode() == Mode::Polygon &&
        (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter);
    const bool undo = area.mode() == Mode::Polygon && event->key() == Qt::Key_Backspace;
    if (!escape && !finish && !undo) return false;
    if (!event->isAutoRepeat())
    {
        if (escape) area.cancel();
        else if (finish) area.finishPolygon();
        else area.undoVertex();
    }
    event->accept();
    return true;
}

void RainfallSelectionPanel::refresh()
{
    using RainfallArea::Mode;
    using RainfallArea::Error;
    group->setTitle(tr("Rainfall area"));
    rectangle_button->setText(tr("Rectangle"));
    polygon_button->setText(tr("Free area"));
    finish_button->setText(tr("Finish polygon"));
    undo_button->setText(tr("Undo vertex"));
    cancel_button->setText(tr("Cancel selection"));
    clear_button->setText(tr("Clear area"));
    const auto mode = area.mode();
    rectangle_button->setChecked(mode == Mode::Rectangle);
    polygon_button->setChecked(mode == Mode::Polygon);
    finish_button->setEnabled(mode == Mode::Polygon && area.draft().size() >= 3);
    undo_button->setEnabled(mode == Mode::Polygon && !area.draft().empty());
    cancel_button->setEnabled(mode != Mode::Idle);
    clear_button->setEnabled(!area.completed().empty() || mode != Mode::Idle);
    QString message;
    if (mode == Mode::Rectangle) message = tr("Right-drag on the map to draw a rectangle.");
    else if (mode == Mode::Polygon)
        message = tr("Right-click to place vertices. Enter finishes; Backspace removes the last vertex.");
    else if (!area.completed().empty())
        message = tr("Rainfall area selected (%1 vertices).").arg(qulonglong(area.completed().size()));
    else message = tr("Choose a rainfall area tool.");
    switch (area.error())
    {
    case Error::None: break;
    case Error::InvalidCoordinate: message += QStringLiteral("\n") + tr("No valid geographic point at this position."); break;
    case Error::TooFewVertices: message += QStringLiteral("\n") + tr("At least three vertices are required."); break;
    case Error::InvalidShape: message += QStringLiteral("\n") + tr("Area must be nonzero and must not intersect itself."); break;
    case Error::Antimeridian: message += QStringLiteral("\n") + tr("Selection crosses the antimeridian or spans 180 degrees."); break;
    }
    status->setText(message);
}

Rainfall::Parameters RainfallSelectionPanel::parameters() const
{
    return {intensity->value(),
            rain_duration->value() * 60.0,
            simulation_duration->value() * 60.0,
            double(resolution->value()),
            runoff->value() / 100.0};
}

void RainfallSelectionPanel::setSimulationRunning(bool running)
{
    group->setEnabled(!running);
    parameter_group->setEnabled(!running);
}

void RainfallSelectionPanel::refreshParameterTexts()
{
    parameter_group->setTitle(tr("Rainfall parameters"));
    intensity_label->setText(tr("Rainfall intensity"));
    rain_duration_label->setText(tr("Rainfall duration"));
    runoff_label->setText(tr("Effective runoff fraction"));
    runoff->setToolTip(tr("Percentage of rainfall that becomes surface runoff. This is an assumption, not a soil infiltration model."));
    simulation_duration_label->setText(tr("Simulation duration (time-dependent)"));
    simulation_duration->setToolTip(tr("Total time from rainfall start, including any time after rainfall ends. Static inundation uses only event-total rainfall."));
    resolution_label->setText(tr("Terrain resolution"));
    resolution->setToolTip(tr("Requested terrain grid spacing. The terrain source determines the actual available detail."));
}

void RainfallSelectionPanel::refreshParameterStatus()
{
    const auto p = parameters();
    depth_label->setText(tr("Total rainfall depth: %1 mm").arg(
        locale().toString(p.depthMm(), 'g', 8)));
    QString message;
    using Rainfall::ParameterError;
    switch (Rainfall::validate(p)) {
    case ParameterError::None: break;
    case ParameterError::InvalidSimulationDuration:
        message = tr("Simulation duration must be at least the rainfall duration.");
        break;
    case ParameterError::InvalidDepth:
        message = tr("Total rainfall depth exceeds the solver limit (%1 mm).").arg(
            locale().toString(Rainfall::maximum_depth_mm, 'f', 0));
        break;
    default:
        message = tr("Invalid rainfall parameters.");
        break;
    }
    parameter_status->setText(message);
    parameter_status->setVisible(!message.isEmpty());
}

void RainfallSelectionPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (!parameter_status) return;
    if (event->type() == QEvent::LanguageChange) {
        refresh();
        refreshParameterTexts();
        refreshParameterStatus();
    } else if (event->type() == QEvent::LocaleChange) {
        refreshParameterStatus();
    }
}
