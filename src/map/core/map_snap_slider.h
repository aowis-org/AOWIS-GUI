#pragma once

#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QString>

// A slider that also switches off what it sizes: next to its left end it snaps
// to Off, and beyond that it starts with the smallest useful value.
class MapSnapSlider final : public QSlider
{
public:
    MapSnapSlider(int active_minimum, int active_maximum, int value_default,
                  const QString &description, const QString &unit_suffix,
                  QWidget *parent = nullptr, double display_scale = 1.0,
                  int display_decimals = 0)
        : QSlider(Qt::Horizontal, parent)
    {
        setConfiguration(active_minimum, active_maximum, value_default, value_default,
                         description, unit_suffix, display_scale, display_decimals);
        connect(this, &QSlider::valueChanged, this, [this]
        {
            const bool was_off = this->off;
            this->off = value() <= this->off_detent_steps;
            if (value() > 0 && this->off)
            {
                // A key or the wheel would never get past the detent in small steps.
                setValue(was_off && !isSliderDown() ? this->off_detent_steps + 1 : 0);
                return;
            }

            updateToolTip();
        });
    }

    void setConfiguration(int active_minimum, int active_maximum, int value_default,
                          int value, const QString &description, const QString &unit_suffix,
                          double display_scale = 1.0, int display_decimals = 0)
    {
        const QSignalBlocker blocker(this);
        this->active_minimum = active_minimum;
        this->active_maximum = active_maximum;
        this->value_default = qBound(active_minimum, value_default, active_maximum);
        this->description = description;
        this->unit_suffix = unit_suffix;
        this->display_scale = display_scale;
        this->display_decimals = display_decimals;
        const int active_position_count = active_maximum - active_minimum + 1;
        this->off_detent_steps = qMax(1, qRound(active_position_count / 19.0));
        setRange(0, this->off_detent_steps + active_position_count);
        setSingleStep(1);
        setPageStep(1);
        setValue(positionForValue(value));
        this->off = activeValue() == 0;
        updateToolTip();
    }

    // Changes the tooltip only.
    void setDescription(const QString &text)
    {
        this->description = text;
        updateToolTip();
    }

    // The chosen value, or 0 for Off. Not the position of the slider.
    int activeValue() const
    {
        if (value() <= this->off_detent_steps)
            return 0;
        return this->active_minimum + value() - this->off_detent_steps - 1;
    }

    void setActiveValue(int value)
    {
        if (activeValue() != value)
            setValue(positionForValue(value));
    }

protected:
    void changeEvent(QEvent *event) override
    {
        QSlider::changeEvent(event);
        if (event->type() == QEvent::LanguageChange)
            updateToolTip();
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::RightButton)
        {
            setValue(positionForValue(this->value_default));
            event->accept();
            return;
        }

        QSlider::mousePressEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent *event) override
    {
        setValue(positionForValue(this->value_default));
        event->accept();
    }

private:
    int positionForValue(int value) const
    {
        if (value <= 0)
            return 0;
        return qBound(this->off_detent_steps + 1,
                      this->off_detent_steps + value - this->active_minimum + 1,
                      maximum());
    }

    QString displayValue(int value) const
    {
        return QString::number(value * this->display_scale, 'f', this->display_decimals);
    }

    void updateToolTip()
    {
        const int value = activeValue();
        const QString current = value == 0
            ? QCoreApplication::translate("MapMonitorMenuWidget", "Off")
            : QStringLiteral("%1%2").arg(displayValue(value), this->unit_suffix);
        setToolTip(QCoreApplication::translate("MapMonitorMenuWidget",
            "%1\nThe far-left detent is Off; crossing it snaps between Off and the minimum useful size.\n"
            "Current: %2\nActive range: %3%5 to %4%5\nDefault: %6%5\nRight-click to reset.")
            .arg(QCoreApplication::translate("MapMonitorMenuWidget", this->description.toUtf8().constData()))
            .arg(current)
            .arg(displayValue(this->active_minimum))
            .arg(displayValue(this->active_maximum))
            .arg(this->unit_suffix)
            .arg(displayValue(this->value_default)));
    }

    int active_minimum = 1;
    int active_maximum = 1;
    int value_default = 1;
    int off_detent_steps = 1;
    bool off = false;
    QString description;
    QString unit_suffix;
    double display_scale = 1.0;
    int display_decimals = 0;
};
