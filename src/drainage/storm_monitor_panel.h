#pragma once

#include <QTimer>
#include <QWidget>

class GroupBoxCollapsible;
class MapSnapSlider;
class MapSymbologySlider;
class QCheckBox;
class QLabel;
class QProgressBar;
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
    QString riverLimitText() const;
    // What the rivers are waiting for. Short waits show nothing, and what is
    // shown stays for a moment, so that nothing flashes while panning.
    void refreshRiverProgress();
    void showRiverProgress();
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
    QCheckBox *show_grid = nullptr;
    QLabel *waterways_label = nullptr;
    MapSnapSlider *waterways = nullptr;
    QLabel *river_detail_label = nullptr;
    MapSymbologySlider *river_detail = nullptr;
    // The smallest streams on the map.
    QLabel *river_limit = nullptr;
    QLabel *river_status = nullptr;
    QProgressBar *river_progress = nullptr;
    QTimer river_progress_delay;
    QTimer river_progress_hold;
    bool river_progress_shown = false;
    QCheckBox *show_directions = nullptr;
    QLabel *directions_status = nullptr;
};
