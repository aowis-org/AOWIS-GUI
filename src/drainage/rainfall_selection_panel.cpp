#include "drainage/rainfall_selection_panel.h"

#include <QEvent>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QLocale>
#include <QGroupBox>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <cmath>

RainfallSelectionPanel::RainfallSelectionPanel(QWidget *parent)
    : QWidget(parent), area([this] { refresh(); emit areaChanged(); }, [this] { emit areaPreviewChanged(); })
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    this->group = new QGroupBox(this);
    QVBoxLayout *tools = new QVBoxLayout(this->group);
    this->rectangle_button = new QPushButton(this->group);
    this->polygon_button = new QPushButton(this->group);
    this->clear_button = new QPushButton(this->group);
    this->status = new QLabel(this->group);
    this->status->setWordWrap(true);
    this->rectangle_button->setObjectName(QStringLiteral("rainfallRectangle"));
    this->polygon_button->setObjectName(QStringLiteral("rainfallPolygon"));
    this->clear_button->setObjectName(QStringLiteral("rainfallClearArea"));
    this->status->setObjectName(QStringLiteral("rainfallAreaStatus"));
    this->rectangle_button->setCheckable(true);
    this->polygon_button->setCheckable(true);
    for (QPushButton *button : {this->rectangle_button, this->polygon_button, this->clear_button})
        tools->addWidget(button);
    tools->addWidget(this->status);
    layout->addWidget(this->group);

    this->parameter_group = new QGroupBox(this);
    QVBoxLayout *parameters_layout = new QVBoxLayout(this->parameter_group);
    // Stacked labels fit the existing fixed-width, scrollable map sidebar.
    auto addField = [parameters_layout, this](QLabel *&label, QWidget *editor) {
        label = new QLabel(this->parameter_group);
        label->setWordWrap(true);
        label->setBuddy(editor);
        parameters_layout->addWidget(label);
        parameters_layout->addWidget(editor);
    };

    const Rainfall::Parameters &defaults = this->values;
    this->intensity = new QDoubleSpinBox(this->parameter_group);
    this->intensity->setObjectName(QStringLiteral("rainfallIntensity"));
    this->intensity->setDecimals(2);
    // One-minute minimum: allow the whole server event-depth range.
    this->intensity->setRange(0.0, Rainfall::maximum_depth_mm * 60.0);
    this->intensity->setSingleStep(1.0);
    this->intensity->setValue(defaults.intensity_mm_per_hour);
    this->intensity->setSuffix(QStringLiteral(" mm/h"));
    addField(this->intensity_label, this->intensity);

    this->rain_duration = new QSpinBox(this->parameter_group);
    this->rain_duration->setObjectName(QStringLiteral("rainfallDuration"));
    this->rain_duration->setRange(1, int(Rainfall::maximum_event_seconds / 60.0));
    this->rain_duration->setValue(int(defaults.rainfall_duration_seconds / 60.0));
    this->rain_duration->setSuffix(QStringLiteral(" min"));
    addField(this->rain_duration_label, this->rain_duration);

    this->runoff = new QDoubleSpinBox(this->parameter_group);
    this->runoff->setObjectName(QStringLiteral("rainfallRunoffFraction"));
    this->runoff->setDecimals(1);
    this->runoff->setRange(0.0, 100.0);
    this->runoff->setValue(defaults.effective_runoff_fraction * 100.0);
    this->runoff->setSuffix(QStringLiteral(" %"));
    addField(this->runoff_label, this->runoff);

    this->depth_label = new QLabel(this->parameter_group);
    this->depth_label->setObjectName(QStringLiteral("rainfallTotalDepth"));
    this->depth_label->setWordWrap(true);
    parameters_layout->addWidget(this->depth_label);

    this->terrain_label = new QLabel(this->parameter_group);
    this->terrain_label->setObjectName(QStringLiteral("rainfallNativeGrid"));
    this->terrain_label->setWordWrap(true);
    parameters_layout->addWidget(this->terrain_label);

    this->parameter_status = new QLabel(this->parameter_group);
    this->parameter_status->setObjectName(QStringLiteral("rainfallParameterStatus"));
    this->parameter_status->setWordWrap(true);
    parameters_layout->addWidget(this->parameter_status);
    layout->addWidget(this->parameter_group);

    this->intensity->setKeyboardTracking(false);
    this->rain_duration->setKeyboardTracking(false);
    this->runoff->setKeyboardTracking(false);
    connect(this->intensity, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        this->values.intensity_mm_per_hour = value;
        refreshParameterStatus();
        emit rainChanged();
    });
    connect(this->rain_duration, &QSpinBox::valueChanged, this, [this](int minutes) {
        this->values.rainfall_duration_seconds = minutes * 60.0;
        refreshParameterStatus();
        emit rainChanged();
    });
    connect(this->runoff, &QDoubleSpinBox::valueChanged, this, [this](double percent) {
        this->values.effective_runoff_fraction = percent / 100.0;
        refreshParameterStatus();
        emit runoffChanged();
    });
    refreshParameterTexts();
    refreshParameterStatus();
    using RainfallArea::Mode;
    connect(this->rectangle_button, &QPushButton::clicked, this, [this] {
        this->area.start(this->area.mode() == Mode::Rectangle ? Mode::Idle : Mode::Rectangle);
    });
    connect(this->polygon_button, &QPushButton::clicked, this, [this] {
        this->area.start(this->area.mode() == Mode::Polygon ? Mode::Idle : Mode::Polygon);
    });
    connect(this->clear_button, &QPushButton::clicked, this, [this] { this->area.clear(); });
    refresh();
}

bool RainfallSelectionPanel::handleKey(QKeyEvent *event)
{
    using RainfallArea::Mode;
    if ((event->modifiers() != Qt::NoModifier && event->modifiers() != Qt::KeypadModifier))
        return false;
    const bool escape = event->key() == Qt::Key_Escape;
    if (!escape && event->key() != Qt::Key_Backspace) return false;
    // Without a tool, only what a moved corner needs.
    if (this->area.mode() == Mode::Idle && !this->area.dragging() && (escape || !this->area.canUndo()))
        return false;
    if (!event->isAutoRepeat())
    {
        // Escape first gives up a drag in progress, then the tool. Neither
        // touches the area as it was before the drag.
        if (!escape) this->area.undo();
        else if (this->area.dragging()) this->area.abandonDrag();
        else this->area.stop();
    }
    event->accept();
    return true;
}

void RainfallSelectionPanel::refresh()
{
    using RainfallArea::Mode;
    using RainfallArea::Error;
    this->group->setTitle(tr("Rainfall area"));
    this->rectangle_button->setText(tr("Rectangle"));
    this->polygon_button->setText(tr("Free area"));
    this->clear_button->setText(tr("Clear area"));
    const auto mode = this->area.mode();
    this->rectangle_button->setChecked(mode == Mode::Rectangle);
    this->polygon_button->setChecked(mode == Mode::Polygon);
    this->clear_button->setEnabled(!this->area.ring().empty());
    QString message;
    if (mode == Mode::Rectangle)
        message = RainfallArea::isRectangle(this->area.completed())
            ? tr("Drag a corner to resize the rectangle, or right-drag elsewhere to draw a new one. Backspace undoes; Esc stops.")
            : tr("Right-drag on the map to draw a rectangle.");
    else if (mode == Mode::Polygon)
        message = this->area.completed().empty()
            ? tr("Right-click three points on the map to create an area.")
            : tr("Right-click to stretch the nearest edge to the pointer. Drag a corner to move it. Backspace undoes; Esc stops.");
    else if (!this->area.completed().empty())
        message = tr("Rainfall area selected (%1 vertices). Drag a corner to change it.").arg(qulonglong(this->area.completed().size()));
    else message = tr("Choose a rainfall area tool.");
    switch (this->area.error())
    {
    case Error::None: break;
    case Error::InvalidCoordinate: message += QStringLiteral("\n") + tr("No valid geographic point at this position."); break;
    // The first corners of a free area are a draft, not an error.
    case Error::TooFewVertices: break;
    case Error::InvalidShape: message += QStringLiteral("\n") + tr("Area must be nonzero and must not intersect itself."); break;
    case Error::Antimeridian: message += QStringLiteral("\n") + tr("Selection crosses the antimeridian or spans 180 degrees."); break;
    }
    this->status->setText(message);
}

void RainfallSelectionPanel::setParameters(const Rainfall::Parameters &parameters)
{
    const Rainfall::Parameters previous = this->values;
    if (parameters == previous) return;
    this->values = parameters;
    const QSignalBlocker block_intensity(this->intensity);
    const QSignalBlocker block_duration(this->rain_duration);
    const QSignalBlocker block_runoff(this->runoff);
    if (parameters.intensity_mm_per_hour != previous.intensity_mm_per_hour)
        this->intensity->setValue(parameters.intensity_mm_per_hour);
    if (parameters.rainfall_duration_seconds != previous.rainfall_duration_seconds)
        this->rain_duration->setValue(int(std::lround(parameters.rainfall_duration_seconds / 60.0)));
    if (parameters.effective_runoff_fraction != previous.effective_runoff_fraction)
        this->runoff->setValue(parameters.effective_runoff_fraction * 100.0);
    refreshParameterStatus();
}

void RainfallSelectionPanel::setArea(const RainfallArea::Ring &ring)
{
    if (ring != this->area.completed()) this->area.load(ring);
}

void RainfallSelectionPanel::refreshParameterTexts()
{
    this->parameter_group->setTitle(tr("Rainfall parameters"));
    this->intensity_label->setText(tr("Rainfall intensity"));
    this->rain_duration_label->setText(tr("Rainfall duration"));
    this->runoff_label->setText(tr("Effective runoff fraction"));
    this->runoff->setToolTip(tr("Percentage of rainfall that becomes surface runoff. This is an assumption, not a soil infiltration model."));
    this->terrain_label->setText(tr("Terrain grid: Native DEM"));
    this->terrain_label->setToolTip(tr("Uses the original DEM sample positions and spacing supplied by the Map server."));
}

void RainfallSelectionPanel::refreshParameterStatus()
{
    const Rainfall::Parameters &p = this->values;
    this->depth_label->setText(tr("Total rainfall depth: %1 mm").arg(
        locale().toString(p.depthMm(), 'g', 8)));
    QString message;
    using Rainfall::ParameterError;
    switch (Rainfall::validate(p)) {
    case ParameterError::None: break;
    case ParameterError::InvalidDepth:
        message = tr("Total rainfall depth exceeds the solver limit (%1 mm).").arg(
            locale().toString(Rainfall::maximum_depth_mm, 'f', 0));
        break;
    default:
        message = tr("Invalid rainfall parameters.");
        break;
    }
    this->parameter_status->setText(message);
    this->parameter_status->setVisible(!message.isEmpty());
}

void RainfallSelectionPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (!this->parameter_status) return;
    if (event->type() == QEvent::LanguageChange) {
        refresh();
        refreshParameterTexts();
        refreshParameterStatus();
    } else if (event->type() == QEvent::LocaleChange) {
        refreshParameterStatus();
    }
}
