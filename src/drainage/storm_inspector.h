#pragma once

#include <QWidget>

class MapSnapSlider;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class RainfallParametersPanel;
class StormResultView;
class StormStore;
struct Storm;

// The properties of the picked storm, on the right of the map like those of a
// pipe or a tank. The Drainage Editor edits and calculates the storm here;
// every edit is saved by itself, so there is no Save button. The Drainage
// Monitor shows the same read-only, with the result and the clicked cell.
class StormInspector final : public QWidget
{
    Q_OBJECT
public:
    StormInspector(StormStore *storms, StormResultView *view, QWidget *parent = nullptr);

    void setEditable(bool editable);
    // Ready to overwrite the name of a new storm.
    void focusName();

protected:
    void changeEvent(QEvent *event) override;

private:
    void buildUi();
    void connectControls();
    void retranslate();
    void refresh();
    void refreshCalculation(const Storm &storm);
    void calculateClicked();
    // The user has to agree to a calculation in chunks.
    void askForChunks();
    void refreshGrid(int coarsening);
    void refreshResult();
    void refreshBasin();
    void basinClicked();
    void saveName();
    // Why the storm cannot be calculated; empty when it can.
    QString missingText(const Storm &storm) const;
    QString editorStatusText(const Storm &storm) const;
    QString monitorStatusText(const Storm &storm) const;
    QString heatmapText() const;
    // How far the values on the map can be trusted.
    QString reliabilityText() const;
    QString gridText() const;
    QString cellText() const;
    // In place of a volume or speed that is not there.
    QString missingFlowText() const;
    QString speedText() const;
    QString basinText() const;

    StormStore *storms;
    StormResultView *view;
    bool editable = true;
    // The storm whose values the fields show.
    QString shown_id;
    // Filling the fields is not an edit.
    bool filling = false;

    QWidget *content = nullptr;
    QLabel *name_label = nullptr;
    QLineEdit *name = nullptr;
    QLabel *place = nullptr;
    QGroupBox *cell_group = nullptr;
    QLabel *marker_hint = nullptr;
    QLabel *cell = nullptr;
    QPushButton *basin_button = nullptr;
    QProgressBar *basin_progress = nullptr;
    QLabel *basin = nullptr;
    QLabel *basin_strength_label = nullptr;
    MapSnapSlider *basin_strength = nullptr;
    QGroupBox *reliability_group = nullptr;
    QLabel *reliability = nullptr;
    RainfallParametersPanel *rain = nullptr;
    QGroupBox *calculation_group = nullptr;
    QLabel *grid_label = nullptr;
    QComboBox *grid = nullptr;
    QLabel *estimate = nullptr;
    QPushButton *calculate_button = nullptr;
    QPushButton *abort_button = nullptr;
    QProgressBar *progress = nullptr;
    QLabel *status = nullptr;
    QGroupBox *result_group = nullptr;
    QLabel *details = nullptr;
};
