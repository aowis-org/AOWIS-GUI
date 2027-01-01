#pragma once

#include "config/controller_bindings.h"

#include <QWidget>

class QPushButton;
class QTimer;
class QToolButton;

// The controller field of one action: a click, then the button, trigger or stick
// on the controller. "+" adds another input for the same, "×" removes all.
class ControllerInputEdit : public QWidget
{
    Q_OBJECT

public:
    explicit ControllerInputEdit(const GuiControllerAction &action, QWidget *parent = nullptr);
    ~ControllerInputEdit() override;

    GuiControllerAction action() const { return this->own_action; }
    void refresh();

signals:
    void chosen(const QVector<GameControllerInput> &inputs);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void begin(bool add);
    void end();

    GuiControllerAction own_action;
    QPushButton *choose_button = nullptr;
    QToolButton *add_button = nullptr;
    QToolButton *clear_button = nullptr;
    QTimer *give_up_timer = nullptr;
    bool waiting = false;
    bool adding = false;
};
