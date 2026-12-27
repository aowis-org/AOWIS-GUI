#include "drainage/rainfall_selection_panel.h"

#include <QApplication>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QLabel>
#include <QEvent>
#include <QLocale>
#include <cstdio>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale::c());
    RainfallSelectionPanel panel;
    auto *intensity = panel.findChild<QDoubleSpinBox *>(QStringLiteral("rainfallIntensity"));
    auto *duration = panel.findChild<QSpinBox *>(QStringLiteral("rainfallDuration"));
    auto *simulation = panel.findChild<QSpinBox *>(QStringLiteral("rainfallSimulationDuration"));
    auto *resolution = panel.findChild<QSpinBox *>(QStringLiteral("rainfallResolution"));
    auto *runoff = panel.findChild<QDoubleSpinBox *>(QStringLiteral("rainfallRunoffFraction"));
    auto *depth = panel.findChild<QLabel *>(QStringLiteral("rainfallTotalDepth"));
    auto *status = panel.findChild<QLabel *>(QStringLiteral("rainfallParameterStatus"));
    if (!intensity || !duration || !simulation || !resolution || !runoff || !depth || !status)
        return 1;
    int notifications = 0;
    int area_notifications = 0;
    QObject::connect(&panel, &RainfallSelectionPanel::parametersChanged, [&] { ++notifications; });
    QObject::connect(&panel, &RainfallSelectionPanel::areaChanged, [&] { ++area_notifications; });
    panel.selection().start(RainfallArea::Mode::Rectangle);
    panel.selection().beginRectangle({8, 50});
    panel.selection().finishRectangle({9, 51});
    const auto ring = panel.selection().completed();
    const int initial_area_notifications = area_notifications;
    intensity->setValue(50);
    duration->setValue(30);
    simulation->setValue(90);
    resolution->setValue(60);
    runoff->setValue(65);
    const auto p = panel.parameters();
    if (p.depthMm() != 25 || p.rainfall_duration_seconds != 1800 ||
        p.simulation_duration_seconds != 5400 || p.resolution_m != 60 ||
        p.effective_runoff_fraction != 0.65 || notifications != 5 ||
        area_notifications != initial_area_notifications || panel.selection().completed() != ring ||
        !depth->text().contains(QStringLiteral("25")) || !status->isHidden())
        return 2;
    simulation->setValue(20);
    if (status->isHidden() || Rainfall::validate(panel.parameters()) !=
        Rainfall::ParameterError::InvalidSimulationDuration) return 3;
    simulation->setValue(30);
    if (!status->isHidden()) return 4;
    intensity->setValue(300000);
    if (status->isHidden() || Rainfall::validate(panel.parameters()) !=
        Rainfall::ParameterError::InvalidDepth) return 5;
    intensity->setValue(50);
    const int before_language = notifications;
    QEvent event(QEvent::LanguageChange);
    QApplication::sendEvent(&panel, &event);
    if (!status->isHidden() || panel.parameters().depthMm() != 25 ||
        notifications != before_language) return 6;
    panel.selection().clear();
    if (panel.parameters().depthMm() != 25 || notifications != before_language) return 7;
    std::puts("Rainfall selection panel parameters passed.");
}
