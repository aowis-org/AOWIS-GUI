#pragma once

#include "config/unit_profile_manager.h"
#include <QDialog>
#include <QTableWidget>
#include <QJsonObject>

namespace HydraulicLibraryTableTest
{
// The older fixtures are written in model units. Make those units explicit
// instead of depending on the machine's active local/project profile.
inline void useCanonicalFixtureUnits()
{
    UnitPresentationContext &context = UnitProfileManager::instance().presentation();
    QJsonObject units = context.effectiveUnits();
    units.insert(QStringLiteral("water_level"), QStringLiteral("m"));
    units.insert(QStringLiteral("volume"), QStringLiteral("m3"));
    units.insert(QStringLiteral("volumetric_flow_rate"), QStringLiteral("m3/h"));
    units.insert(QStringLiteral("head_gain"), QStringLiteral("m"));
    units.insert(QStringLiteral("head_loss"), QStringLiteral("m"));
    units.insert(QStringLiteral("efficiency"), QStringLiteral("%"));
    units.insert(QStringLiteral("valve_position"), QStringLiteral("%"));
    units.insert(QStringLiteral("darcy_weisbach_roughness_height"), QStringLiteral("mm"));
    units.insert(QStringLiteral("hazen_williams_roughness_coefficient"), QStringLiteral("1"));
    units.insert(QStringLiteral("chezy_manning_roughness_coefficient"), QStringLiteral("1"));
    context.update(units);
    context.setLocale(QLocale::c());
}

inline QTableWidget *table(QDialog *dialog)
{
    return dialog->findChild<QTableWidget *>(QStringLiteral("hydraulicLibraryValues"));
}

// Translate the compact test fixture notation into actual editable table cells.
// This is test-only; the application no longer parses comma-separated rows.
inline bool fill(QTableWidget *table, const QString &fixture)
{
    if (!table) return false;
    const QStringList lines = fixture.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    table->setRowCount(lines.size());
    for (int row = 0; row < lines.size(); ++row)
    {
        const QStringList cells = lines.at(row).split(QLatin1Char(','));
        if (cells.size() != table->columnCount()) return false;
        for (int col = 0; col < cells.size(); ++col)
        {
            QTableWidgetItem *item = table->item(row, col);
            if (!item) { item = new QTableWidgetItem(); table->setItem(row, col, item); }
            const QString value = cells.at(col).trimmed();
            item->setText(value == QStringLiteral("-") ? QString() : value);
        }
    }
    return true;
}
}
