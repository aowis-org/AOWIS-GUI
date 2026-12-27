#pragma once

#include "drainage/rainfall_area_selection.h"
#include <QWidget>

class QGroupBox;
class QLabel;
class QPushButton;
class QKeyEvent;

class RainfallSelectionPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit RainfallSelectionPanel(QWidget *parent = nullptr);
    RainfallArea::Selection &selection() { return area; }
    const RainfallArea::Selection &selection() const { return area; }
    bool handleKey(QKeyEvent *event);

signals:
    void areaChanged();

protected:
    void changeEvent(QEvent *event) override;

private:
    void refresh();
    RainfallArea::Selection area;
    QGroupBox *group;
    QPushButton *rectangle_button;
    QPushButton *polygon_button;
    QPushButton *finish_button;
    QPushButton *undo_button;
    QPushButton *cancel_button;
    QPushButton *clear_button;
    QLabel *status;
};
