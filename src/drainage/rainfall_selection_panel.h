#pragma once

#include "drainage/rainfall_area_selection.h"

#include <QWidget>

class QGroupBox;
class QLabel;
class QPushButton;
class QKeyEvent;

// The tools that draw the rainfall area of a storm. Knows nothing of the server:
// the owner fills it and listens to its signals.
class RainfallSelectionPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit RainfallSelectionPanel(QWidget *parent = nullptr);
    RainfallArea::Selection &selection() { return this->area; }
    const RainfallArea::Selection &selection() const { return this->area; }
    bool handleKey(QKeyEvent *event);
    // What is already shown is no change.
    void setArea(const RainfallArea::Ring &ring);

signals:
    void areaChanged();
    // Only what the pointer would do changed, not the area.
    void areaPreviewChanged();

protected:
    void changeEvent(QEvent *event) override;

private:
    void refresh();
    RainfallArea::Selection area;
    QGroupBox *group;
    QPushButton *rectangle_button;
    QPushButton *polygon_button;
    QPushButton *clear_button;
    QLabel *status = nullptr;
};
