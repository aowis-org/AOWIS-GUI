#pragma once

#include <QWidget>
#include <QUuid>

#include <array>

class HydraulicData;
class QListWidget;
class QPushButton;

// Transaction-safe editing surface for the eight NetworkHydraulicDistribution libraries.
// Does not write MODEL collections directly: all changes go through HydraulicData.
class HydraulicLibrariesWidget : public QWidget
{
public:
    explicit HydraulicLibrariesWidget(HydraulicData *hydraulic_data, QWidget *parent = nullptr);
    ~HydraulicLibrariesWidget() override;
    static constexpr int CollectionCount = 8;
    static QString collectionTitle(int index);
    int currentCollection() const;
    void setCollection(int index);
    void refresh(const QUuid &select_uuid = QUuid());

protected:
    void showEvent(QShowEvent *event) override;

private:
    void editEntry(bool creating);
    void deleteEntry();
    QUuid selectedUuid() const;
    void updateButtons();
    void updatePreview();

    HydraulicData *hydraulic_data = nullptr;
    int collection_index = 0;
    std::array<QUuid, CollectionCount> collection_selections{};
    QListWidget *entries = nullptr;
    QWidget *preview = nullptr;
    QPushButton *add_button = nullptr;
    QPushButton *edit_button = nullptr;
    QPushButton *delete_button = nullptr;
};
