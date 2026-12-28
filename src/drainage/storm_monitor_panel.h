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

// Drainage Monitor sidebar: picks a calculated storm and shows its result.
// Nothing here changes a storm.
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
    QString heatmapText() const;
    QString gridText() const;
    QString inspectionText() const;

    StormStore *storms;
    StormResultView *view;
    QGroupBox *storm_group = nullptr;
    StormSelector *selector = nullptr;
    QLabel *status = nullptr;
    QPushButton *retry_button = nullptr;
    QGroupBox *result_group = nullptr;
    QLabel *opacity_label = nullptr;
    QSpinBox *opacity = nullptr;
    QCheckBox *show_grid = nullptr;
    QCheckBox *show_directions = nullptr;
    QCheckBox *inspect_mode = nullptr;
    QLabel *inspection = nullptr;
    QLabel *details = nullptr;
};
