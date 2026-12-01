#pragma once

#include <QWidget>

class HydraulicData;
class HydraulicLibrariesWidget;
class HydraulicControlsWidget;
class QListWidget;
class QStackedWidget;

// One navigation surface for the network's existing library and rule editors.
class HydraulicLibrariesControlsWidget : public QWidget
{
public:
    explicit HydraulicLibrariesControlsWidget(HydraulicData *hydraulic_data,
                                              QWidget *parent = nullptr);

private:
    void retranslateNavigation();
    void activateNavigationRow(int row);

    QListWidget *navigation = nullptr;
    QStackedWidget *pages = nullptr;
    HydraulicLibrariesWidget *libraries = nullptr;
    HydraulicControlsWidget *controls = nullptr;
};
