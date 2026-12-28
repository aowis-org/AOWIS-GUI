#pragma once

#include <QWidget>

class GroupBoxCollapsible;
class MapSymbologySlider;
class QLabel;
class QPushButton;
class RainfallSelectionPanel;
class StormSelector;
class StormStore;

// Drainage Editor sidebar: picks, creates, duplicates and deletes storms and has
// the tools for drawing their area, all in one collapsible group. Other parts of
// the drainage model get groups of their own below it. The StormInspector has
// everything else.
class StormEditorPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit StormEditorPanel(StormStore *storms, QWidget *parent = nullptr);

    // The area tools for the map.
    RainfallSelectionPanel *areaTools() const { return this->area_tools; }
    // In percent; 0 hides the result.
    int resultOpacity() const;

signals:
    // The user picked a storm to work on.
    void stormPicked();
    void resultOpacityChanged(int percent);

protected:
    void changeEvent(QEvent *event) override;

private:
    void buildUi();
    void connectControls();
    void retranslate();
    void refresh();
    void askToDelete();

    StormStore *storms;
    // Showing the area of a storm is not an edit.
    bool filling = false;

    GroupBoxCollapsible *storm_group = nullptr;
    StormSelector *selector = nullptr;
    QPushButton *new_button = nullptr;
    QPushButton *duplicate_button = nullptr;
    QPushButton *delete_button = nullptr;
    QLabel *problem = nullptr;
    RainfallSelectionPanel *area_tools = nullptr;
    QLabel *opacity_label = nullptr;
    MapSymbologySlider *opacity = nullptr;
};
