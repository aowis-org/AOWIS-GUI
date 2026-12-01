#pragma once

#include <QWidget>
#include <QUuid>

class HydraulicData;
class HydraulicLibrariesWidget;
class HydraulicControlsWidget;
class HydraulicSimpleControlsWidget;
class QListWidget;
class QStackedWidget;

// One navigation surface for the network's existing library and control editors.
class HydraulicLibrariesControlsWidget : public QWidget
{
public:
    explicit HydraulicLibrariesControlsWidget(HydraulicData *hydraulic_data,
                                              QWidget *parent = nullptr);

    ~HydraulicLibrariesControlsWidget() override;

    void openCollection(int collection, const QUuid &uuid = {});
    void openControl(bool rule, const QUuid &uuid = {});

private:
    void retranslateNavigation();
    void activateNavigationRow(int row);

    QListWidget *navigation = nullptr;
    QStackedWidget *pages = nullptr;
    HydraulicLibrariesWidget *libraries = nullptr;
    HydraulicControlsWidget *controls = nullptr;
    HydraulicSimpleControlsWidget *simple_controls = nullptr;
};
