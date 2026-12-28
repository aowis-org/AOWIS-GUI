#include "drainage/rainfall_parameters_panel.h"

#include <QAbstractSpinBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGroupBox>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

RainfallParametersPanel::RainfallParametersPanel(QWidget *parent)
    : QWidget(parent)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    this->group = new QGroupBox(this);
    QVBoxLayout *fields = new QVBoxLayout(this->group);
    auto addField = [fields, this](QLabel *&label, QWidget *editor) {
        label = new QLabel(this->group);
        label->setWordWrap(true);
        label->setBuddy(editor);
        fields->addWidget(label);
        fields->addWidget(editor);
    };

    const Rainfall::Parameters &defaults = this->values;
    this->intensity = new QDoubleSpinBox(this->group);
    this->intensity->setObjectName(QStringLiteral("rainfallIntensity"));
    this->intensity->setDecimals(2);
    // One-minute minimum: allow the whole server event-depth range.
    this->intensity->setRange(0.0, Rainfall::maximum_depth_mm * 60.0);
    this->intensity->setSingleStep(1.0);
    this->intensity->setValue(defaults.intensity_mm_per_hour);
    this->intensity->setSuffix(QStringLiteral(" mm/h"));
    addField(this->intensity_label, this->intensity);

    this->rain_duration = new QSpinBox(this->group);
    this->rain_duration->setObjectName(QStringLiteral("rainfallDuration"));
    this->rain_duration->setRange(1, int(Rainfall::maximum_event_seconds / 60.0));
    this->rain_duration->setValue(int(defaults.rainfall_duration_seconds / 60.0));
    this->rain_duration->setSuffix(QStringLiteral(" min"));
    addField(this->rain_duration_label, this->rain_duration);

    this->runoff = new QDoubleSpinBox(this->group);
    this->runoff->setObjectName(QStringLiteral("rainfallRunoffFraction"));
    this->runoff->setDecimals(1);
    this->runoff->setRange(0.0, 100.0);
    this->runoff->setValue(defaults.effective_runoff_fraction * 100.0);
    this->runoff->setSuffix(QStringLiteral(" %"));
    addField(this->runoff_label, this->runoff);

    this->depth_label = new QLabel(this->group);
    this->depth_label->setObjectName(QStringLiteral("rainfallTotalDepth"));
    this->depth_label->setWordWrap(true);
    fields->addWidget(this->depth_label);

    this->status = new QLabel(this->group);
    this->status->setObjectName(QStringLiteral("rainfallParameterStatus"));
    this->status->setWordWrap(true);
    fields->addWidget(this->status);
    layout->addWidget(this->group);

    this->intensity->setKeyboardTracking(false);
    this->rain_duration->setKeyboardTracking(false);
    this->runoff->setKeyboardTracking(false);
    connect(this->intensity, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        this->values.intensity_mm_per_hour = value;
        refreshStatus();
        emit rainChanged();
    });
    connect(this->rain_duration, &QSpinBox::valueChanged, this, [this](int minutes) {
        this->values.rainfall_duration_seconds = minutes * 60.0;
        refreshStatus();
        emit rainChanged();
    });
    connect(this->runoff, &QDoubleSpinBox::valueChanged, this, [this](double percent) {
        this->values.effective_runoff_fraction = percent / 100.0;
        refreshStatus();
        emit runoffChanged();
    });
    retranslate();
    refreshStatus();
}

void RainfallParametersPanel::setParameters(const Rainfall::Parameters &parameters)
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
    refreshStatus();
}

void RainfallParametersPanel::setReadOnly(bool read_only)
{
    for (QAbstractSpinBox *field : {static_cast<QAbstractSpinBox *>(this->intensity),
                                    static_cast<QAbstractSpinBox *>(this->rain_duration),
                                    static_cast<QAbstractSpinBox *>(this->runoff)})
    {
        field->setReadOnly(read_only);
        field->setButtonSymbols(read_only ? QAbstractSpinBox::NoButtons : QAbstractSpinBox::UpDownArrows);
    }
}

void RainfallParametersPanel::retranslate()
{
    this->group->setTitle(tr("Rainfall parameters"));
    this->intensity_label->setText(tr("Rainfall intensity"));
    this->rain_duration_label->setText(tr("Rainfall duration"));
    this->runoff_label->setText(tr("Effective runoff fraction"));
    this->runoff->setToolTip(tr("Percentage of rainfall that becomes surface runoff. This is an assumption, not a soil infiltration model."));
}

void RainfallParametersPanel::refreshStatus()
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
    this->status->setText(message);
    this->status->setVisible(!message.isEmpty());
}

void RainfallParametersPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (this->status == nullptr)
        return;
    if (event->type() == QEvent::LanguageChange)
        retranslate();
    if (event->type() == QEvent::LanguageChange || event->type() == QEvent::LocaleChange)
        refreshStatus();
}
