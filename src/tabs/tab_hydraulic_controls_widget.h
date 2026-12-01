#pragma once

#include <QWidget>
#include <QUuid>

class HydraulicData;
class QListWidget;
class QPushButton;

// GUI rule controls for the current NetworkHydraulicDistribution. All persistent edits are
// routed through HydraulicData (HC-02.7), never through mutable list access.
class HydraulicControlsWidget : public QWidget
{
public:
    explicit HydraulicControlsWidget(HydraulicData *hydraulic_data, QWidget *parent = nullptr,
                                     const QUuid &entity_filter = {}, bool node_filter = false);
    ~HydraulicControlsWidget() override;
    void refresh(const QUuid &select_uuid = QUuid());

protected:
    void showEvent(QShowEvent *event) override;

private:
    QUuid selectedUuid() const;
    void updateButtons();
    void editEntry(bool creating);
    void deleteEntry();
    void locateEntry();

    HydraulicData *hydraulic_data = nullptr;
    QUuid entity_filter;
    bool node_filter = false;
    QListWidget *entries = nullptr;
    QPushButton *add_button = nullptr;
    QPushButton *locate_button = nullptr;
    QPushButton *workspace_button = nullptr;
    QPushButton *edit_button = nullptr;
    QPushButton *delete_button = nullptr;
};

// One editor for all simple controls, optionally scoped to a trigger node or action link.
class HydraulicSimpleControlsWidget : public QWidget
{
public:
    explicit HydraulicSimpleControlsWidget(HydraulicData *hydraulic_data,
                                           QWidget *parent = nullptr,
                                           const QUuid &entity_filter = {}, bool node_filter = false);
    ~HydraulicSimpleControlsWidget() override;
    void refresh(const QUuid &select_uuid = {});

private:
    QUuid selectedUuid() const;
    void updateButtons();
    void editEntry(bool creating);
    void deleteEntry();
    void locateEntry();

    HydraulicData *hydraulic_data = nullptr;
    QUuid entity_filter;
    bool node_filter = false;
    QListWidget *entries = nullptr;
    QPushButton *add_button = nullptr;
    QPushButton *edit_button = nullptr;
    QPushButton *delete_button = nullptr;
    QPushButton *locate_button = nullptr;
    QPushButton *workspace_button = nullptr;
};
