#include "drainage/rainfall_area_picking.h"
#include "drainage/rainfall_parameters_panel.h"
#include "drainage/rainfall_selection_panel.h"

#include <QApplication>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QLabel>
#include <QEvent>
#include <QKeyEvent>
#include <QPushButton>
#include <QLocale>
#include <cstdio>

// The pointer against a square of 100 px sides, drawn north up.
static bool pickingWorks()
{
    using namespace RainfallArea;
    using RainfallAreaPicking::hoverAt;
    const auto project = [](Point p, QPointF *out) {
        *out = QPointF((p.longitude - 8) * 100, (51 - p.latitude) * 100);
        return true;
    };
    const auto at = [&](const Selection &selection, double x, double y) {
        return hoverAt(selection, QPointF(x, y), Point{8 + x / 100, 51 - y / 100}, project, false);
    };
    Selection area;
    area.start(Mode::Polygon);
    if (at(area, 50, 50) != Hover{}) return false;
    area.addVertex({8, 50});
    if (at(area, 50, 50).kind != Hover::Kind::Edge) return false;
    area.addVertex({9, 50});
    area.addVertex({9, 51});
    area.addVertex({8, 51});
    // Corners: south-west, south-east, north-east, north-west.
    const Hover corner = at(area, 106, 5);
    if (corner.kind != Hover::Kind::Node || corner.index != 2) return false;
    const Hover east = at(area, 130, 50), south = at(area, 50, 80), west = at(area, -30, 60);
    if (east.kind != Hover::Kind::Edge || east.index != 1 || south.index != 0 || west.index != 3) return false;
    // Beyond the north-east corner, equally near to both of its edges.
    if (at(area, 180, -20).index != 1 || at(area, 120, -80).index != 2) return false;
    // The outline of a storm: near its edges, not inside it.
    const auto outline = [&](double x, double y) {
        return RainfallAreaPicking::outlineDistance(area.ring(), QPointF(x, y), project, false);
    };
    if (outline(103, 40) != 3 || outline(50, 98) != 2 || outline(50, 50) != 50) return false;
    // No ground under the pointer: corners only.
    if (hoverAt(area, QPointF(50, 50), std::nullopt, project, false) != Hover{}) return false;
    area.start(Mode::Rectangle);
    if (at(area, 50, 50) != Hover{} || at(area, 0, 100).kind != Hover::Kind::Node) return false;
    area.stop();
    // Without a tool: corners only.
    return at(area, 0, 100).kind == Hover::Kind::Node && at(area, 130, 50) == Hover{};
}

static bool press(RainfallSelectionPanel &panel, int key)
{
    QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
    return panel.handleKey(&event);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale::c());
    RainfallSelectionPanel panel;
    RainfallParametersPanel rain;
    QDoubleSpinBox *intensity = rain.findChild<QDoubleSpinBox *>(QStringLiteral("rainfallIntensity"));
    QSpinBox *duration = rain.findChild<QSpinBox *>(QStringLiteral("rainfallDuration"));
    QDoubleSpinBox *runoff = rain.findChild<QDoubleSpinBox *>(QStringLiteral("rainfallRunoffFraction"));
    QLabel *depth = rain.findChild<QLabel *>(QStringLiteral("rainfallTotalDepth"));
    QLabel *status = rain.findChild<QLabel *>(QStringLiteral("rainfallParameterStatus"));
    if (!intensity || !duration || !runoff || !depth || !status)
        return 1;
    int notifications = 0;
    int area_notifications = 0;
    QObject::connect(&rain, &RainfallParametersPanel::rainChanged, [&] { ++notifications; });
    QObject::connect(&rain, &RainfallParametersPanel::runoffChanged, [&] { ++notifications; });
    QObject::connect(&panel, &RainfallSelectionPanel::areaChanged, [&] { ++area_notifications; });
    panel.selection().start(RainfallArea::Mode::Rectangle);
    panel.selection().beginRectangle({8, 50});
    panel.selection().finishDrag({9, 51});
    const auto ring = panel.selection().completed();
    const int initial_area_notifications = area_notifications;
    intensity->setValue(50);
    duration->setValue(30);
    runoff->setValue(65);
    const auto p = rain.parameters();
    if (p.depthMm() != 25 || p.rainfall_duration_seconds != 1800 ||
        p.effective_runoff_fraction != 0.65 || notifications != 3 ||
        area_notifications != initial_area_notifications || panel.selection().completed() != ring ||
        !depth->text().contains(QStringLiteral("25")) || !status->isHidden())
        return 2;
    intensity->setValue(300000);
    if (status->isHidden() || Rainfall::validate(rain.parameters()) !=
        Rainfall::ParameterError::InvalidDepth) return 5;
    intensity->setValue(50);
    const int before_language = notifications;
    QEvent event(QEvent::LanguageChange);
    QApplication::sendEvent(&panel, &event);
    QApplication::sendEvent(&rain, &event);
    if (!status->isHidden() || rain.parameters().depthMm() != 25 ||
        notifications != before_language) return 6;
    panel.selection().clear();
    if (rain.parameters().depthMm() != 25 || notifications != before_language) return 7;

    if (!pickingWorks()) return 8;
    QPushButton *rectangle = panel.findChild<QPushButton *>(QStringLiteral("rainfallRectangle"));
    QPushButton *polygon = panel.findChild<QPushButton *>(QStringLiteral("rainfallPolygon"));
    QPushButton *clear = panel.findChild<QPushButton *>(QStringLiteral("rainfallClearArea"));
    if (!rectangle || !polygon || !clear || panel.findChildren<QPushButton *>().size() != 3) return 9;
    int previews = 0;
    QObject::connect(&panel, &RainfallSelectionPanel::areaPreviewChanged, [&] { ++previews; });
    RainfallArea::Selection &area = panel.selection();
    area.stop();
    polygon->click();
    if (!polygon->isChecked() || clear->isEnabled()) return 10;
    for (RainfallArea::Point p : RainfallArea::Ring{{8, 50}, {9, 50}, {9, 51}}) area.addVertex(p);
    const int before_preview = area_notifications;
    area.setHover({RainfallArea::Hover::Kind::Edge, 2, {8, 51}, RainfallArea::Error::None});
    if (previews != 1 || area_notifications != before_preview || !clear->isEnabled()) return 11;
    area.addVertex({8, 51}, 2);
    if (!press(panel, Qt::Key_Backspace) || area.completed().size() != 3) return 12;
    area.beginMove(0);
    area.updateDrag({7, 50});
    if (!press(panel, Qt::Key_Escape) || !polygon->isChecked() || area.dragging()) return 13;
    if (!press(panel, Qt::Key_Escape) || polygon->isChecked() || area.completed().size() != 3) return 14;
    if (press(panel, Qt::Key_Escape) || press(panel, Qt::Key_Backspace)) return 15;
    // Without a tool, the keys act on a moved corner only.
    const RainfallArea::Ring before_move = area.completed();
    area.beginMove(0);
    if (!press(panel, Qt::Key_Escape) || area.dragging()) return 16;
    area.beginMove(0);
    area.finishDrag({7, 50});
    if (area.completed() == before_move || !press(panel, Qt::Key_Backspace) ||
        area.completed() != before_move) return 17;
    // Filled by its owner: no edit is reported, exact values are kept.
    rectangle->click();
    const int before_filling = notifications;
    Rainfall::Parameters exact;
    exact.intensity_mm_per_hour = 100.0 / 3.0;
    exact.rainfall_duration_seconds = 90.0;
    exact.effective_runoff_fraction = 0.12345;
    rain.setParameters(exact);
    if (notifications != before_filling || !(rain.parameters() == exact) ||
        intensity->value() != 33.33 || duration->value() != 2) return 18;
    runoff->setValue(50);
    if (rain.parameters().intensity_mm_per_hour != exact.intensity_mm_per_hour ||
        rain.parameters().effective_runoff_fraction != 0.5) return 19;
    // Repeating what is shown leaves the tool on; another area is a new start.
    panel.setArea(area.completed());
    if (!rectangle->isChecked()) return 20;
    panel.setArea({});
    if (rectangle->isChecked() || !area.ring().empty() || area.canUndo()) return 21;
    rain.setReadOnly(true);
    if (!intensity->isReadOnly() || !duration->isReadOnly() || !runoff->isReadOnly()) return 22;
    std::puts("Rainfall selection panel parameters passed.");
}
