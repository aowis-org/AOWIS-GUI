#include "settings/controller_input_edit.h"

#include "config/live_ui_text.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>

namespace
{
constexpr int GiveUpMs = 6000;
}

ControllerInputEdit::ControllerInputEdit(const GuiControllerAction &action, QWidget *parent)
    : QWidget(parent), own_action(action)
{
    QHBoxLayout *const layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(1);
    this->choose_button = new QPushButton(this);
    this->choose_button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    this->add_button = new QToolButton(this);
    this->add_button->setText(QStringLiteral("+"));
    this->clear_button = new QToolButton(this);
    this->clear_button->setText(QStringLiteral("×"));
    layout->addWidget(this->choose_button, 1);
    layout->addWidget(this->add_button);
    layout->addWidget(this->clear_button);
    this->give_up_timer = new QTimer(this);
    this->give_up_timer->setSingleShot(true);
    this->give_up_timer->setInterval(GiveUpMs);
    LiveUiText::bind(this, [this]()
    {
        this->choose_button->setToolTip(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Click, then press a button or trigger on the controller, or push a stick.")));
        this->add_button->setToolTip(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Add a second controller input for the same action")));
        this->clear_button->setToolTip(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Use no controller input for this action")));
        refresh();
    });

    connect(this->give_up_timer, &QTimer::timeout, this, &ControllerInputEdit::end);
    connect(this->choose_button, &QPushButton::clicked, this, [this]() { this->waiting ? end() : begin(false); });
    connect(this->add_button, &QToolButton::clicked, this, [this]() { begin(true); });
    connect(this->clear_button, &QToolButton::clicked, this, [this]()
    {
        end();
        emit chosen({});
    });
    connect(&gameController(), &GameController::captured, this, [this](GameControllerInput input)
    {
        if (!this->waiting)
            return;
        QVector<GameControllerInput> inputs = this->adding ? guiControllerBindings().inputs(this->own_action) : QVector<GameControllerInput>();
        if (!inputs.contains(input))
            inputs.append(input);
        // Not from within the press, which would then do something already.
        QTimer::singleShot(0, this, [this, inputs]()
        {
            end();
            emit chosen(inputs);
        });
    });
    this->choose_button->installEventFilter(this);
    refresh();
}

ControllerInputEdit::~ControllerInputEdit()
{
    end();
}

void ControllerInputEdit::refresh()
{
    const QVector<GameControllerInput> inputs = guiControllerBindings().inputs(this->own_action);
    if (this->waiting)
        this->choose_button->setText(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Press a button…")));
    else
        this->choose_button->setText(inputs.isEmpty() ? QStringLiteral("—") : guiControllerBindings().displayText(inputs));
    const bool usable = gameController().connected();
    this->choose_button->setEnabled(usable || this->waiting);
    this->add_button->setEnabled(usable && !inputs.isEmpty() && inputs.size() < GuiControllerBindings::MaximumInputs);
    this->clear_button->setEnabled(!inputs.isEmpty());
}

void ControllerInputEdit::begin(bool add)
{
    if (this->waiting || !gameController().connected() || gameController().capturing())
        return;
    this->waiting = true;
    this->adding = add;
    gameController().setCapturing(true);
    this->give_up_timer->start();
    this->choose_button->setFocus();
    refresh();
}

void ControllerInputEdit::end()
{
    if (!this->waiting)
        return;
    this->waiting = false;
    this->give_up_timer->stop();
    gameController().setCapturing(false);
    refresh();
}

bool ControllerInputEdit::eventFilter(QObject *watched, QEvent *event)
{
    if (this->waiting && watched == this->choose_button)
    {
        if (event->type() == QEvent::FocusOut)
            end();
        else if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape)
        {
            end();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ControllerInputEdit::hideEvent(QHideEvent *event)
{
    end();
    QWidget::hideEvent(event);
}
