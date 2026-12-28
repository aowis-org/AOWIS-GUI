#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class RainfallSelectionPanel;
class StormSelector;
class StormStore;
struct Storm;

// Drainage Editor sidebar: creates, names, edits, duplicates, calculates and
// deletes storms. Every edit is saved by itself, so there is no Save button.
class StormEditorPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit StormEditorPanel(StormStore *storms, QWidget *parent = nullptr);

    // The area tools for the map.
    RainfallSelectionPanel *rainPanel() const { return this->rain; }
    bool resultWanted() const;

signals:
    // The user picked a storm to work on.
    void stormPicked();
    void resultWantedChanged(bool wanted);

protected:
    void changeEvent(QEvent *event) override;

private:
    void buildUi();
    void connectControls();
    void retranslate();
    void refresh();
    void refreshCalculation(const Storm *storm);
    void refreshGrid(int coarsening);
    // Why the storm cannot be calculated; empty when it can.
    QString missingText(const Storm &storm) const;
    QString statusText(const Storm &storm) const;
    void saveName();
    void askToDelete();

    StormStore *storms;
    // The storm whose values the fields show.
    QString shown_id;
    // Filling the fields is not an edit.
    bool filling = false;

    QGroupBox *storm_group = nullptr;
    StormSelector *selector = nullptr;
    QLineEdit *name = nullptr;
    QPushButton *new_button = nullptr;
    QPushButton *duplicate_button = nullptr;
    QPushButton *delete_button = nullptr;
    QLabel *problem = nullptr;
    RainfallSelectionPanel *rain = nullptr;
    QGroupBox *calculation_group = nullptr;
    QLabel *grid_label = nullptr;
    QComboBox *grid = nullptr;
    QLabel *estimate = nullptr;
    QPushButton *calculate_button = nullptr;
    QPushButton *abort_button = nullptr;
    QProgressBar *progress = nullptr;
    QLabel *status = nullptr;
    QCheckBox *show_result = nullptr;
};
