#pragma once

#include <QDockWidget>

class QCloseEvent;
class StormInspector;
class StormStore;

// The right sidebar of the drainage modes, like the Entity Inspector of the
// distribution modes: there while a storm is picked, until it is closed.
class StormInspectorDock final : public QDockWidget
{
    Q_OBJECT
public:
    StormInspectorDock(StormInspector *inspector, StormStore *storms, QWidget *parent = nullptr);

    bool shouldBeVisible() const;
    void setDrainageActive(bool active);
    // Opens it again after it was closed.
    void reveal();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void updateVisibility();

    StormStore *storms;
    bool drainage_active = false;
    bool closed = false;
    // The main window may hide it with all other sidebars; only changes of
    // the reasons above touch the visibility.
    bool wanted = false;
};
