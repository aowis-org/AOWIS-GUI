#pragma once

#include <aowis/model/hydraulic/network_hydraulic_distribution.h>
#include <functional>
#include <variant>
#include <QList>
#include <QString>
#include <QUuid>

class HydraulicData;
class QWidget;

// Shared editor for the central workspace and contextual asset inspectors.
// A custom create handler must perform the complete atomic create-and-assign.
// A null result means rejected, cancelled or unsupported; no fallback create.
class HydraulicLibraryEditor final
{
public:
    using Entry = std::variant<HydraulicPipeMaterial, HydraulicPatternTime,
        HydraulicCurveTankVolume, HydraulicCurvePumpHead, HydraulicCurvePumpEfficiency,
        HydraulicCurveValveHeadloss, HydraulicCurveValveCharacteristic, HydraulicCurveGeneric>;
    using Create = std::function<QUuid(const Entry &)>;
    struct Item { QUuid uuid; QString id; };
    static QList<Item> items(const NetworkHydraulicDistribution &network, int collection);
    static int referenceCount(const NetworkHydraulicDistribution &network, int collection,
                              const QUuid &uuid);
    // Read-only plot for the central workspace; uses the same rendering and
    // quantity conversion as the editable draft.
    static QWidget *createPreview(QWidget *parent);
    static void updatePreview(QWidget *widget, const NetworkHydraulicDistribution &network,
                              int collection, const QUuid &uuid);
    static QUuid edit(HydraulicData *hydraulic_data, int collection, const QUuid &uuid,
                      QWidget *parent, const Create &create = {});
};
