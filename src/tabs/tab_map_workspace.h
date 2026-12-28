#pragma once

#include "tabs/map_workspace_mode.h"

#include <QList>
#include <QWidget>

class MapModeToolPanel;
class MapWorkspaceViewportPage;
class MapEditorContainer;
class MapMonitorContainer;
class MapWidget;
class MapModel;
class HydrologyServerClient;
class StormEditorPanel;
class StormInspector;
class StormInspectorDock;
class StormMonitorPanel;
class StormResultView;
class StormStore;
class QStackedWidget;
class QTabBar;

// Five map modes share one persistent viewport and camera. Distribution
// uses monitor/editor rendering profiles; drainage uses an independent overlay.
class MapWorkspaceWidget final : public QWidget
{
    Q_OBJECT

public:
    enum Mode
    {
        DistributionMonitor = 0,
        DistributionEditor = 1,
        DrainageMonitor = 2,
        DrainageEditor = 3,
        MapManagement = 4
    };
    Q_ENUM(Mode)
    // Keep Qt's meta-enum numeric values aligned with the independent mode
    // contract without asking moc to evaluate namespace constexpr symbols.
    static_assert(DistributionMonitor == MapWorkspace::DistributionMonitor);
    static_assert(DistributionEditor == MapWorkspace::DistributionEditor);
    static_assert(DrainageMonitor == MapWorkspace::DrainageMonitor);
    static_assert(DrainageEditor == MapWorkspace::DrainageEditor);
    static_assert(MapManagement == MapWorkspace::MapManagement);

    explicit MapWorkspaceWidget(MapEditorContainer *editor,
                                MapMonitorContainer *monitor,
                                QWidget *parent = nullptr);

    ~MapWorkspaceWidget() override;
    Mode currentMode() const;
    bool isDistributionEditorActive() const;
    bool isDistributionMonitorActive() const;

    // Non-owning access to the one persistent map and navigation model,
    // including while a drainage mode is active.
    MapWidget *activeMap() const;
    MapModel *activeModel() const;
    MapModeToolPanel *activeToolPanel() const;
    bool isDrainageActive() const;
    // The right sidebar of the drainage modes, for the main window to place.
    StormInspectorDock *createStormInspectorDock(QWidget *parent);

public slots:
    void setCurrentMode(int index);
    void setMapFullscreen(bool fullscreen);

signals:
    void languageChanged();
    // A provider was chosen in a drainage or management sidebar.
    void providerSelectionRequested();
    void currentModeChanged(int index);
    // A storm or a cell of its result was picked: show its properties.
    void stormInspectorRequested();

protected:
    void changeEvent(QEvent *event) override;

private:
    QWidget *createModeSelector(Mode mode);
    QWidget *createProviderSelector(QWidget *keyboard_focus_target, QWidget *parent);
    // Like the distribution modes' slider, for one drainage mode.
    QWidget *createBackgroundSlider(Mode mode, QWidget *parent);
    void createDrainageTools();
    // Gives the map what the drainage mode shows, or takes it away.
    void applyDrainageMode(int index);
    // How strongly the mode shows the result; not at all in the Editor at 0.
    void applyResultOpacity(int index);
    // Opens the inspector and moves the map to the storm unless it is in view.
    void showPickedStorm();

    Mode selected_mode = DistributionMonitor;
    MapMonitorContainer *monitor_controller = nullptr;
    MapEditorContainer *editor_controller = nullptr;
    QStackedWidget *mode_tool_stack = nullptr;
    MapWorkspaceViewportPage *viewport_page = nullptr;
    MapWidget *shared_map = nullptr;
    MapModeToolPanel *monitor_tools = nullptr;
    MapModeToolPanel *editor_tools = nullptr;
    MapModeToolPanel *management_tools = nullptr;
    MapModeToolPanel *drainage_monitor_tools = nullptr;
    MapModeToolPanel *drainage_editor_tools = nullptr;
    // One connection, one picked storm and one result for both drainage modes.
    HydrologyServerClient *hydrology = nullptr;
    StormStore *storms = nullptr;
    StormResultView *storm_result = nullptr;
    StormEditorPanel *storm_editor = nullptr;
    StormMonitorPanel *storm_monitor = nullptr;
    StormInspector *storm_inspector = nullptr;
    // How far each drainage mode fades the map, in percent.
    int drainage_monitor_background = 0;
    int drainage_editor_background = 0;
    QList<QTabBar *> mode_tabs;
};
