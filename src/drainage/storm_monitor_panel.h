#pragma once

#include <QWidget>

class GroupBoxCollapsible;
class MapSnapSlider;
class MapSymbologySlider;
class QCheckBox;
class QLabel;
class QPushButton;
class StormResultView;
class StormSelector;
class StormStore;

// Drainage Monitor sidebar: picks a calculated storm and how to show its result,
// all in one collapsible group. Other parts of the drainage model get groups of
// their own below it.
// Nothing here changes a storm. The StormInspector describes it.
class StormMonitorPanel final : public QWidget
{
    Q_OBJECT
public:
    StormMonitorPanel(StormStore *storms, StormResultView *view, QWidget *parent = nullptr);

    // In percent; 0 hides the heatmap.
    int resultOpacity() const;

signals:
    // The user picked a storm to look at.
    void stormPicked();
    void resultOpacityChanged(int percent);

protected:
    void changeEvent(QEvent *event) override;

private:
    void retranslate();
    void refresh();
    QString statusText() const;
    // How far the values on the map can be trusted.
    QString reliabilityText() const;
    QString riverLimitText() const;
    QString toolsText() const;

    StormStore *storms;
    StormResultView *view;
    GroupBoxCollapsible *storm_group = nullptr;
    StormSelector *selector = nullptr;
    QLabel *status = nullptr;
    QPushButton *retry_button = nullptr;
    QWidget *result_section = nullptr;
    QLabel *result_title = nullptr;
    QLabel *opacity_label = nullptr;
    MapSymbologySlider *opacity = nullptr;
    QLabel *reliability = nullptr;
    QCheckBox *show_grid = nullptr;
    QLabel *waterways_label = nullptr;
    MapSnapSlider *waterways = nullptr;
    QLabel *river_detail_label = nullptr;
    MapSymbologySlider *river_detail = nullptr;
    // The smallest streams on the map.
    QLabel *river_limit = nullptr;
    QCheckBox *show_directions = nullptr;
    QLabel *directions_status = nullptr;
};
