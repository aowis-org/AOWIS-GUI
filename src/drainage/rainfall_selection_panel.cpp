#include "drainage/rainfall_selection_panel.h"

#include <QEvent>
#include <QGroupBox>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

RainfallSelectionPanel::RainfallSelectionPanel(QWidget *parent)
    : QWidget(parent), area([this] { refresh(); emit areaChanged(); })
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    group = new QGroupBox(this);
    auto *tools = new QVBoxLayout(group);
    rectangle_button = new QPushButton(group);
    polygon_button = new QPushButton(group);
    finish_button = new QPushButton(group);
    undo_button = new QPushButton(group);
    cancel_button = new QPushButton(group);
    clear_button = new QPushButton(group);
    status = new QLabel(group);
    status->setWordWrap(true);
    rectangle_button->setObjectName(QStringLiteral("rainfallRectangle"));
    polygon_button->setObjectName(QStringLiteral("rainfallPolygon"));
    finish_button->setObjectName(QStringLiteral("rainfallFinishPolygon"));
    rectangle_button->setCheckable(true);
    polygon_button->setCheckable(true);
    for (auto *button : {rectangle_button, polygon_button, finish_button, undo_button,
                         cancel_button, clear_button})
        tools->addWidget(button);
    tools->addWidget(status);
    layout->addWidget(group);
    layout->addStretch();
    using RainfallArea::Mode;
    connect(rectangle_button, &QPushButton::clicked, this, [this] {
        area.start(area.mode() == Mode::Rectangle ? Mode::Idle : Mode::Rectangle);
    });
    connect(polygon_button, &QPushButton::clicked, this, [this] {
        area.start(area.mode() == Mode::Polygon ? Mode::Idle : Mode::Polygon);
    });
    connect(finish_button, &QPushButton::clicked, this, [this] { area.finishPolygon(); });
    connect(undo_button, &QPushButton::clicked, this, [this] { area.undoVertex(); });
    connect(cancel_button, &QPushButton::clicked, this, [this] { area.cancel(); });
    connect(clear_button, &QPushButton::clicked, this, [this] { area.clear(); });
    refresh();
}

bool RainfallSelectionPanel::handleKey(QKeyEvent *event)
{
    using RainfallArea::Mode;
    if (area.mode() == Mode::Idle || (event->modifiers() != Qt::NoModifier && event->modifiers() != Qt::KeypadModifier))
        return false;
    const bool escape = event->key() == Qt::Key_Escape;
    const bool finish = area.mode() == Mode::Polygon &&
        (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter);
    const bool undo = area.mode() == Mode::Polygon && event->key() == Qt::Key_Backspace;
    if (!escape && !finish && !undo) return false;
    if (!event->isAutoRepeat())
    {
        if (escape) area.cancel();
        else if (finish) area.finishPolygon();
        else area.undoVertex();
    }
    event->accept();
    return true;
}

void RainfallSelectionPanel::refresh()
{
    using RainfallArea::Mode;
    using RainfallArea::Error;
    group->setTitle(tr("Rainfall area"));
    rectangle_button->setText(tr("Rectangle"));
    polygon_button->setText(tr("Free area"));
    finish_button->setText(tr("Finish polygon"));
    undo_button->setText(tr("Undo vertex"));
    cancel_button->setText(tr("Cancel selection"));
    clear_button->setText(tr("Clear area"));
    const auto mode = area.mode();
    rectangle_button->setChecked(mode == Mode::Rectangle);
    polygon_button->setChecked(mode == Mode::Polygon);
    finish_button->setEnabled(mode == Mode::Polygon && area.draft().size() >= 3);
    undo_button->setEnabled(mode == Mode::Polygon && !area.draft().empty());
    cancel_button->setEnabled(mode != Mode::Idle);
    clear_button->setEnabled(!area.completed().empty() || mode != Mode::Idle);
    QString message;
    if (mode == Mode::Rectangle) message = tr("Right-drag on the map to draw a rectangle.");
    else if (mode == Mode::Polygon)
        message = tr("Right-click to place vertices. Enter finishes; Backspace removes the last vertex.");
    else if (!area.completed().empty())
        message = tr("Rainfall area selected (%1 vertices).").arg(qulonglong(area.completed().size()));
    else message = tr("Choose a rainfall area tool.");
    switch (area.error())
    {
    case Error::None: break;
    case Error::InvalidCoordinate: message += QStringLiteral("\n") + tr("No valid geographic point at this position."); break;
    case Error::TooFewVertices: message += QStringLiteral("\n") + tr("At least three vertices are required."); break;
    case Error::InvalidShape: message += QStringLiteral("\n") + tr("Area must be nonzero and must not intersect itself."); break;
    case Error::Antimeridian: message += QStringLiteral("\n") + tr("Selection crosses the antimeridian or spans 180 degrees."); break;
    }
    status->setText(message);
}

void RainfallSelectionPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) refresh();
}
