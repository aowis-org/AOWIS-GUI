#pragma once

#include <QWidget>

class QCheckBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QSpinBox;
class StormResultView;
class StormSelector;
class StormStore;

// Drainage Monitor sidebar: picks a calculated storm and how to show its result.
// Nothing here changes a storm. The StormInspector describes it.
class StormMonitorPanel final : public QWidget
{
    Q_OBJECT
public:
    StormMonitorPanel(StormStore *storms, StormResultView *view, QWidget *parent = nullptr);

signals:
    // The user picked a storm to look at.
    void stormPicked();

protected:
    void changeEvent(QEvent *event) override;

private:
    void retranslate();
    void refresh();
    QString statusText() const;
    // How far the values on the map can be trusted.
    QString reliabilityText() const;
    QString toolsText() const;

    StormStore *storms;
    StormResultView *view;
    QGroupBox *storm_group = nullptr;
    StormSelector *selector = nullptr;
    QLabel *status = nullptr;
    QPushButton *retry_button = nullptr;
    QGroupBox *result_group = nullptr;
    QLabel *opacity_label = nullptr;
    QSpinBox *opacity = nullptr;
    QLabel *reliability = nullptr;
    QCheckBox *show_grid = nullptr;
    QCheckBox *show_waterways = nullptr;
    QCheckBox *show_directions = nullptr;
    QLabel *directions_status = nullptr;
};
