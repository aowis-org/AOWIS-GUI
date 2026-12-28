#include "drainage/rainfall_selection_panel.h"

#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

RainfallSelectionPanel::RainfallSelectionPanel(QWidget *parent)
    : QWidget(parent), area([this] { refresh(); emit areaChanged(); }, [this] { emit areaPreviewChanged(); })
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(4);
    this->title = new QLabel(this);
    QFont title_font = this->title->font();
    title_font.setBold(true);
    this->title->setFont(title_font);
    layout->addWidget(this->title);
    this->rectangle_button = new QPushButton(this);
    this->polygon_button = new QPushButton(this);
    this->clear_button = new QPushButton(this);
    this->status = new QLabel(this);
    this->status->setWordWrap(true);
    this->rectangle_button->setObjectName(QStringLiteral("rainfallRectangle"));
    this->polygon_button->setObjectName(QStringLiteral("rainfallPolygon"));
    this->clear_button->setObjectName(QStringLiteral("rainfallClearArea"));
    this->status->setObjectName(QStringLiteral("rainfallAreaStatus"));
    this->rectangle_button->setCheckable(true);
    this->polygon_button->setCheckable(true);
    for (QPushButton *button : {this->rectangle_button, this->polygon_button, this->clear_button})
        layout->addWidget(button);
    layout->addWidget(this->status);
    using RainfallArea::Mode;
    connect(this->rectangle_button, &QPushButton::clicked, this, [this] {
        this->area.start(this->area.mode() == Mode::Rectangle ? Mode::Idle : Mode::Rectangle);
    });
    connect(this->polygon_button, &QPushButton::clicked, this, [this] {
        this->area.start(this->area.mode() == Mode::Polygon ? Mode::Idle : Mode::Polygon);
    });
    connect(this->clear_button, &QPushButton::clicked, this, [this] { this->area.clear(); });
    refresh();
}

bool RainfallSelectionPanel::handleKey(QKeyEvent *event)
{
    using RainfallArea::Mode;
    if ((event->modifiers() != Qt::NoModifier && event->modifiers() != Qt::KeypadModifier))
        return false;
    const bool escape = event->key() == Qt::Key_Escape;
    if (!escape && event->key() != Qt::Key_Backspace) return false;
    // Without a tool, only what a moved corner needs.
    if (this->area.mode() == Mode::Idle && !this->area.dragging() && (escape || !this->area.canUndo()))
        return false;
    if (!event->isAutoRepeat())
    {
        // Escape first gives up a drag in progress, then the tool. Neither
        // touches the area as it was before the drag.
        if (!escape) this->area.undo();
        else if (this->area.dragging()) this->area.abandonDrag();
        else this->area.stop();
    }
    event->accept();
    return true;
}

void RainfallSelectionPanel::refresh()
{
    using RainfallArea::Mode;
    using RainfallArea::Error;
    this->title->setText(tr("Rainfall area"));
    this->rectangle_button->setText(tr("Rectangle"));
    this->polygon_button->setText(tr("Free area"));
    this->clear_button->setText(tr("Clear area"));
    const auto mode = this->area.mode();
    this->rectangle_button->setChecked(mode == Mode::Rectangle);
    this->polygon_button->setChecked(mode == Mode::Polygon);
    this->clear_button->setEnabled(!this->area.ring().empty());
    QString message;
    if (mode == Mode::Rectangle)
        message = RainfallArea::isRectangle(this->area.completed())
            ? tr("Drag a corner to resize the rectangle, or right-drag elsewhere to draw a new one. Backspace undoes; Esc stops.")
            : tr("Right-drag on the map to draw a rectangle.");
    else if (mode == Mode::Polygon)
        message = this->area.completed().empty()
            ? tr("Right-click three points on the map to create an area.")
            : tr("Right-click to stretch the nearest edge to the pointer. Drag a corner to move it. Backspace undoes; Esc stops.");
    else if (!this->area.completed().empty())
        message = tr("Rainfall area selected (%1 vertices). Drag a corner to change it.").arg(qulonglong(this->area.completed().size()));
    else message = tr("Choose a rainfall area tool.");
    switch (this->area.error())
    {
    case Error::None: break;
    case Error::InvalidCoordinate: message += QStringLiteral("\n") + tr("No valid geographic point at this position."); break;
    // The first corners of a free area are a draft, not an error.
    case Error::TooFewVertices: break;
    case Error::InvalidShape: message += QStringLiteral("\n") + tr("Area must be nonzero and must not intersect itself."); break;
    case Error::Antimeridian: message += QStringLiteral("\n") + tr("Selection crosses the antimeridian or spans 180 degrees."); break;
    }
    this->status->setText(message);
}

void RainfallSelectionPanel::setArea(const RainfallArea::Ring &ring)
{
    if (ring != this->area.completed()) this->area.load(ring);
}

void RainfallSelectionPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && this->status != nullptr)
        refresh();
}
