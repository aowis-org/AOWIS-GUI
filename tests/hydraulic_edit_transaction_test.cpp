#include "network/hydraulic_data.h"
#include "network/hydraulic_edit_transaction_capture.h"
#include "network/hydraulic_network_editor.h"
#include "network/map_annotation_export.h"
#include "map/core/map_annotation_distribution_targets.h"
#include "projects/personal_edit_queue.h"
#include "projects/hydraulic_draft_event_adapter.h"
#include "projects/hydraulic_draft_entity_registry.h"
#include "projects/personal_draft_edit_stage.h"
#include "test_harness.h"

#include <aowis/model/edit/model_edit_transaction.h>
#include <aowis/model/edit/hydraulic_distribution_root_edit.h>
#include <aowis/model/serialization/model_codec.h>

#include <QCoreApplication>
#include <QObject>
#include <QTemporaryDir>
#include <aowis/model/uuid.h>

#include <cmath>
#include <limits>
#include <optional>
#include <functional>
#include <utility>

namespace
{
AowisTestHarness test_harness;

CoordinateWGS84 coordinate(double latitude, double longitude)
{
    CoordinateWGS84 result;
    result.latitude_deg = latitude;
    result.longitude_deg = longitude;
    return result;
}

std::optional<aowis::model::ModelEditTransaction> decoded(const QByteArray &bytes)
{
    QString error;
    const std::optional<aowis::model::ModelEditTransaction> transaction =
        aowis::model::ModelEditTransactionCodec::decode(bytes, &error);
    test_harness.expectTrue(transaction.has_value() && error.isEmpty(),
                            "transaction decodes with the canonical MODEL codec");
    return transaction;
}

void testTerrainRelativeNodeCreationIsAtomic()
{
    HydraulicData data;
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);

    const QUuid junction_uuid = data.addJunction(coordinate(50.0, 8.0), 0.0);
    const std::optional<HydraulicNodeJunction> junction = data.junction(junction_uuid);
    test_harness.expectTrue(junction.has_value() &&
        junction->elevation_input_type == HydraulicNodeElevationInputType::TerrainElevationAndOffset &&
        junction->terrain_elevation_m == 0.0 && junction->elevation_offset_m == 0.0,
        "3D junction accepts sea-level DEM and starts in terrain + zero-offset mode");

    const QUuid tank_uuid = data.addTank(coordinate(50.1, 8.1), 152.25);
    const std::optional<HydraulicNodeTank> tank = data.tank(tank_uuid);
    test_harness.expectTrue(tank.has_value() &&
        tank->elevation_input_type == HydraulicNodeTankElevationInputType::TerrainElevationAndOffset &&
        tank->terrain_elevation_m == 152.25 && tank->bottom_offset_m == 0.0,
        "3D tank bottom uses sampled terrain without creating a separate visual height");

    const QUuid reservoir_uuid = data.addReservoir(coordinate(50.2, 8.2), -4.5);
    const std::optional<HydraulicNodeReservoir> reservoir = data.reservoir(reservoir_uuid);
    test_harness.expectTrue(reservoir.has_value() &&
        reservoir->head_input_type == HydraulicNodeElevationInputType::TerrainElevationAndOffset &&
        reservoir->terrain_elevation_m == -4.5 && reservoir->hydraulic_head_offset_m == 0.0,
        "3D reservoir uses the terrain-relative hydraulic-head rule");

    test_harness.expectTrue(events.size() == 3,
        "each 3D node is created in exactly one hydraulic logical edit");
    for (const QByteArray &bytes : events)
    {
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(bytes);
        test_harness.expectTrue(event.has_value() && event->edits.size() == 1 &&
            !event->edits.first().before.has_value() &&
            event->edits.first().after.has_value(),
            "terrain-relative node creation is one reversible insertion");
    }

    const int previous_events = events.size();
    const double invalid_height = std::numeric_limits<double>::quiet_NaN();
    test_harness.expectTrue(data.addJunction(coordinate(51.0, 9.0), invalid_height).isNull() &&
        data.addReservoir(coordinate(51.0, 9.0), invalid_height).isNull() &&
        data.addTank(coordinate(51.0, 9.0), invalid_height).isNull() &&
        events.size() == previous_events,
        "nonfinite DEM heights reject the entire creation without partial writes");

    const QUuid flat_uuid = data.addJunction(coordinate(51.0, 9.0));
    const std::optional<HydraulicNodeJunction> flat = data.junction(flat_uuid);
    test_harness.expectTrue(flat.has_value() &&
        flat->elevation_input_type != HydraulicNodeElevationInputType::TerrainElevationAndOffset,
        "existing 2D junction creation retains its original elevation mode");
}

void test3dSharedLinkCreationKeepsHydraulicElevations()
{
    HydraulicData data;
    const QUuid junction = data.addJunction(coordinate(50.0, 8.0), 127.5);
    const QUuid tank = data.addTank(coordinate(50.2, 8.2), 168.0);
    const QUuid reservoir = data.addReservoir(coordinate(50.4, 8.4), 205.0);
    test_harness.expectTrue(!junction.isNull() && !tank.isNull() && !reservoir.isNull(),
                            "3D shared link test starts with valid terrain-relative nodes");
    test_harness.expectTrue(data.setJunctionElevationOffsetM(junction, 4.0) &&
                            data.setTankBottomOffsetM(tank, 7.0) &&
                            data.setReservoirHeadOffsetM(reservoir, 13.0),
                            "link endpoints have nonzero hydraulic offsets");

    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);

    QList<CoordinateWGS84> bends;
    bends.append(coordinate(50.1, 8.1));
    bends.append(coordinate(50.15, 8.15));
    const QUuid pipe_id = data.addPipe(junction, tank, bends);
    const QUuid pump_id = data.addPump(tank, reservoir, coordinate(50.3, 8.3));
    const QUuid valve_id = data.addValve(reservoir, junction, coordinate(50.2, 8.2));
    const std::optional<HydraulicLinkPipe> pipe = data.pipe(pipe_id);
    const std::optional<HydraulicLinkPump> pump = data.pump(pump_id);
    const std::optional<HydraulicLinkValve> valve = data.valve(valve_id);
    test_harness.expectTrue(pipe.has_value() && pipe->node_uuid_from == junction &&
                            pipe->node_uuid_to == tank && pipe->vertices.size() == 2 &&
                            pipe->vertices.at(0).coordinate_wgs84.longitude_deg == 8.1 &&
                            pipe->vertices.at(1).coordinate_wgs84.longitude_deg == 8.15,
                            "pipe completion persists both endpoints and all intermediate bends");
    test_harness.expectTrue(pump.has_value() && pump->node_uuid_from == tank &&
                            pump->node_uuid_to == reservoir &&
                            valve.has_value() && valve->node_uuid_from == reservoir &&
                            valve->node_uuid_to == junction,
                            "pump and valve creation use the same hydraulic link operations as 2D");
    test_harness.expectTrue(events.size() == 3,
                            "three completed links record exactly three reversible logical edits");
    for (const QByteArray &bytes : events)
    {
        const std::optional<aowis::model::ModelEditTransaction> transaction = decoded(bytes);
        test_harness.expectTrue(transaction.has_value() && transaction->edits.size() == 1 &&
                                !transaction->edits.first().before.has_value() &&
                                transaction->edits.first().after.has_value(),
                                "each completed link is one reversible creation event");
    }

    const std::optional<HydraulicNodeJunction> junction_after = data.junction(junction);
    const std::optional<HydraulicNodeTank> tank_after = data.tank(tank);
    const std::optional<HydraulicNodeReservoir> reservoir_after = data.reservoir(reservoir);
    test_harness.expectTrue(junction_after.has_value() &&
                            junction_after->terrain_elevation_m == 127.5 &&
                            junction_after->elevation_offset_m == 4.0 &&
                            tank_after.has_value() &&
                            tank_after->terrain_elevation_m == 168.0 &&
                            tank_after->bottom_offset_m == 7.0 &&
                            reservoir_after.has_value() &&
                            reservoir_after->terrain_elevation_m == 205.0 &&
                            reservoir_after->hydraulic_head_offset_m == 13.0,
                            "link placement never modifies node terrain elevations or offsets");
}

void testTerrainAwareNodeMovementIsAtomic()
{
    HydraulicData data;
    const QUuid junction_uuid = data.addJunction(coordinate(50.0, 8.0), 100.0);
    const QUuid tank_uuid = data.addTank(coordinate(50.1, 8.1), 120.0);
    const QUuid reservoir_uuid = data.addReservoir(coordinate(50.2, 8.2), 140.0);
    const QUuid fixed_uuid = data.addJunction(coordinate(50.3, 8.3));
    const QUuid pipe_uuid = data.addPipe(junction_uuid, fixed_uuid, {});
    const std::optional<HydraulicLinkPipe> original_pipe = data.pipe(pipe_uuid);
    test_harness.expectTrue(!pipe_uuid.isNull() && original_pipe.has_value(),
        "connected pipe exists before the 3D node move");
    test_harness.expectTrue(!junction_uuid.isNull() && !tank_uuid.isNull() &&
        !reservoir_uuid.isNull() && !fixed_uuid.isNull(),
        "created terrain-relative and absolute nodes for move tests");

    test_harness.expectTrue(data.setJunctionElevationOffsetM(junction_uuid, 3.5) &&
        data.setTankBottomOffsetM(tank_uuid, 8.0) &&
        data.setReservoirHeadOffsetM(reservoir_uuid, 12.0) &&
        data.setJunctionElevationM(fixed_uuid, 175.0),
        "established offsets and absolute elevation before moving");

    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);

    HydraulicGeometryBatch batch;
    batch.node_coordinates.insert(junction_uuid, coordinate(51.0, 9.0));
    batch.node_terrain_elevations_m.insert(junction_uuid, 160.0);
    batch.node_coordinates.insert(tank_uuid, coordinate(51.1, 9.1));
    batch.node_terrain_elevations_m.insert(tank_uuid, 180.0);
    batch.node_coordinates.insert(reservoir_uuid, coordinate(51.2, 9.2));
    batch.node_terrain_elevations_m.insert(reservoir_uuid, 200.0);
    batch.node_coordinates.insert(fixed_uuid, coordinate(51.3, 9.3));
    test_harness.expectTrue(data.applyGeometryBatch(batch),
        "one hydraulic geometry batch updates coordinates and sampled terrain");

    const std::optional<HydraulicNodeJunction> junction = data.junction(junction_uuid);
    const std::optional<HydraulicNodeTank> tank = data.tank(tank_uuid);
    const std::optional<HydraulicNodeReservoir> reservoir = data.reservoir(reservoir_uuid);
    const std::optional<HydraulicNodeJunction> fixed = data.junction(fixed_uuid);
    test_harness.expectTrue(junction.has_value() &&
        junction->coordinate_wgs84.longitude_deg == 9.0 &&
        junction->terrain_elevation_m == 160.0 && junction->elevation_offset_m == 3.5 &&
        junction->elevation_input_type == HydraulicNodeElevationInputType::TerrainElevationAndOffset,
        "junction follows new terrain but preserves offset and input mode");
    test_harness.expectTrue(tank.has_value() &&
        tank->coordinate_wgs84.longitude_deg == 9.1 &&
        tank->terrain_elevation_m == 180.0 && tank->bottom_offset_m == 8.0,
        "tank follows new terrain but preserves bottom offset");
    test_harness.expectTrue(reservoir.has_value() &&
        reservoir->coordinate_wgs84.longitude_deg == 9.2 &&
        reservoir->terrain_elevation_m == 200.0 && reservoir->hydraulic_head_offset_m == 12.0,
        "reservoir terrain component follows move without changing head offset");
    test_harness.expectTrue(fixed.has_value() &&
        fixed->coordinate_wgs84.longitude_deg == 9.3 &&
        fixed->elevation_input_type == HydraulicNodeElevationInputType::TotalElevation &&
        fixed->elevation_m == 175.0,
        "absolute elevation remains locked during horizontal movement");
    const std::optional<HydraulicLinkPipe> moved_pipe = data.pipe(pipe_uuid);
    test_harness.expectTrue(original_pipe.has_value() && moved_pipe.has_value() &&
        original_pipe->length_calculated_m != moved_pipe->length_calculated_m,
        "a node move recalculates its connected pipe length");
    test_harness.expectTrue(events.size() == 1,
        "a multi-node geometry and terrain move emits exactly one edit transaction");
    if (events.size() == 1)
    {
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(events.first());
        test_harness.expectTrue(event.has_value() && event->edits.size() == 5,
            "one transaction captures four nodes and the connected pipe");
    }

    HydraulicGeometryBatch invalid;
    invalid.node_coordinates.insert(junction_uuid, coordinate(52.0, 10.0));
    invalid.node_terrain_elevations_m.insert(junction_uuid,
        std::numeric_limits<double>::quiet_NaN());
    test_harness.expectTrue(!data.applyGeometryBatch(invalid) &&
        data.junction(junction_uuid)->coordinate_wgs84.longitude_deg == 9.0 &&
        data.junction(junction_uuid)->terrain_elevation_m == 160.0 && events.size() == 1,
        "invalid DEM height aborts the entire move without any partial changes");

    HydraulicGeometryBatch wrong_mode;
    wrong_mode.node_coordinates.insert(fixed_uuid, coordinate(52.3, 10.3));
    wrong_mode.node_terrain_elevations_m.insert(fixed_uuid, 195.0);
    test_harness.expectTrue(!data.applyGeometryBatch(wrong_mode) &&
        data.junction(fixed_uuid)->elevation_m == 175.0 &&
        data.junction(fixed_uuid)->coordinate_wgs84.longitude_deg == 9.3 &&
        events.size() == 1,
        "DEM edits cannot silently alter an absolute-elevation node");

    HydraulicGeometryBatch zero_terrain;
    zero_terrain.node_coordinates.insert(junction_uuid, coordinate(53.0, 11.0));
    zero_terrain.node_terrain_elevations_m.insert(junction_uuid, 0.0);
    test_harness.expectTrue(data.applyGeometryBatch(zero_terrain) &&
        data.junction(junction_uuid)->terrain_elevation_m == 0.0 &&
        data.junction(junction_uuid)->elevation_offset_m == 3.5 && events.size() == 2,
        "zero-metre DEM is valid and preserves the node offset");
}

void test3dSelectedGroupGeometryIsAtomic()
{
    HydraulicData data;
    const QUuid relative = data.addJunction(coordinate(50.0, 8.0), 110.0);
    const QUuid absolute = data.addTank(coordinate(50.1, 8.1));
    const QUuid demand = data.addDemandPoint(coordinate(50.05, 8.05));
    QList<CoordinateWGS84> original_bends;
    original_bends.append(coordinate(50.04, 8.04));
    const QUuid pipe = data.addPipe(relative, absolute, original_bends);
    test_harness.expectTrue(!relative.isNull() && !absolute.isNull() &&
                            !demand.isNull() && !pipe.isNull(),
        "selected-group fixture contains nodes, demand point and a bent pipe");
    test_harness.expectTrue(data.setJunctionElevationOffsetM(relative, 6.5) &&
                            data.setTankBottomElevationM(absolute, 175.0),
        "group fixture has a terrain offset and fixed tank bottom height");

    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);

    HydraulicGeometryBatch moved;
    moved.node_coordinates.insert(relative, coordinate(51.0, 9.0));
    moved.node_terrain_elevations_m.insert(relative, 133.0);
    moved.node_coordinates.insert(absolute, coordinate(51.1, 9.1));
    moved.demand_point_coordinates.insert(demand, coordinate(51.05, 9.05));
    QList<CoordinateWGS84> moved_bends;
    moved_bends.append(coordinate(51.04, 9.04));
    moved.pipe_vertices.insert(pipe, moved_bends);
    test_harness.expectTrue(data.applyGeometryBatch(moved) && events.size() == 1,
        "entire selected-group geometry commits in one logical edit");

    const std::optional<HydraulicNodeJunction> junction_after = data.junction(relative);
    const std::optional<HydraulicNodeTank> tank_after = data.tank(absolute);
    const std::optional<HydraulicDemandPoint> demand_after = data.demandPoint(demand);
    const std::optional<HydraulicLinkPipe> pipe_after = data.pipe(pipe);
    test_harness.expectTrue(junction_after.has_value() &&
        junction_after->coordinate_wgs84.longitude_deg == 9.0 &&
        junction_after->terrain_elevation_m == 133.0 &&
        junction_after->elevation_offset_m == 6.5 &&
        tank_after.has_value() && tank_after->coordinate_wgs84.longitude_deg == 9.1 &&
        tank_after->bottom_elevation_m == 175.0 &&
        demand_after.has_value() && demand_after->coordinate_wgs84.longitude_deg == 9.05 &&
        pipe_after.has_value() && pipe_after->vertices.size() == 1 &&
        pipe_after->vertices.first().coordinate_wgs84.longitude_deg == 9.04,
        "group move preserves absolute height and offset while translating geometry");
    if (events.size() == 1)
    {
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(events.first());
        test_harness.expectTrue(event.has_value() && event->edits.size() == 4,
            "group transaction captures both nodes, the demand point and the bent pipe");
    }

    HydraulicGeometryBatch invalid;
    invalid.node_coordinates.insert(relative, coordinate(52.0, 10.0));
    invalid.node_terrain_elevations_m.insert(relative,
        std::numeric_limits<double>::quiet_NaN());
    invalid.node_coordinates.insert(absolute, coordinate(52.1, 10.1));
    invalid.demand_point_coordinates.insert(demand, coordinate(52.05, 10.05));
    invalid.pipe_vertices.insert(pipe, original_bends);
    test_harness.expectTrue(!data.applyGeometryBatch(invalid) && events.size() == 1 &&
        data.junction(relative)->coordinate_wgs84.longitude_deg == 9.0 &&
        data.tank(absolute)->coordinate_wgs84.longitude_deg == 9.1 &&
        data.demandPoint(demand)->coordinate_wgs84.longitude_deg == 9.05 &&
        data.pipe(pipe)->vertices.first().coordinate_wgs84.longitude_deg == 9.04,
        "invalid DEM for one selected node prevents ALL group geometry writes");
}

void testCaptureOnlyTouchedEntities()
{
    NetworkHydraulicDistribution network;
    HydraulicNetworkEditor editor(network);
    HydraulicEditTransactionCapture create(QStringLiteral("hydraulic.junction.create"));
    const QUuid junction = editor.addJunction(coordinate(50.1, 8.4));
    test_harness.expectTrue(!junction.isNull(), "creates a junction");
    test_harness.expectTrue(create.watchCreated(junction), "captures entity creation");
    const std::optional<QByteArray> created = create.finish(network);
    test_harness.expectTrue(created.has_value(), "creation emits a reversible event");
    if (!created.has_value())
        return;
    const std::optional<QByteArray> repeated = create.finish(network);
    test_harness.expectTrue(repeated.has_value() && repeated.value() == created.value(),
                            "re-encoding same captured operation keeps UUID and exact bytes");
    const std::optional<aowis::model::ModelEditTransaction> transaction = decoded(created.value());
    if (!transaction.has_value() || transaction->edits.size() != 1)
    {
        test_harness.expectTrue(false, "creation is one edit");
        return;
    }
    const aowis::model::ModelEntityEdit &edit = transaction->edits.first();
    test_harness.expectTrue(edit.entityId == junction && !edit.before.has_value() &&
                            edit.after.has_value(), "creation has only after image");
    if (edit.after.has_value())
    {
        const std::optional<HydraulicNodeJunction> decoded_entity =
            aowis::model::ModelCodec<HydraulicNodeJunction>::decode(edit.after.value());
        test_harness.expectTrue(decoded_entity.has_value() && decoded_entity->uuid == junction,
                                "creation contains typed canonical junction bytes");
    }

    HydraulicEditTransactionCapture no_change(QStringLiteral("hydraulic.junction.rename"));
    test_harness.expectTrue(no_change.watch(network, junction), "watch existing junction");
    test_harness.expectTrue(!no_change.finish(network).has_value(),
                            "unchanged entity emits no edit");

    HydraulicEditTransactionCapture update(QStringLiteral("hydraulic.junction.rename"));
    update.watch(network, junction);
    test_harness.expectTrue(editor.setNodeId(junction, QStringLiteral("J-17")), "rename succeeds");
    const std::optional<QByteArray> updated = update.finish(network);
    test_harness.expectTrue(updated.has_value(), "mutation emits an event");
    if (updated.has_value())
    {
        const std::optional<aowis::model::ModelEditTransaction> update_tx = decoded(updated.value());
        test_harness.expectTrue(update_tx.has_value() && update_tx->edits.size() == 1 &&
                                update_tx->edits.first().before.has_value() &&
                                update_tx->edits.first().after.has_value(),
                                "mutation has both before and after images");
    }

    HydraulicEditTransactionCapture duplicate(QStringLiteral("hydraulic.junction.create"));
    duplicate.watch(network, junction);
    test_harness.expectTrue(!duplicate.watchCreated(junction), "duplicate UUID watch is rejected");
    QString error;
    test_harness.expectTrue(!duplicate.finish(network, &error).has_value() && !error.isEmpty(),
                            "invalid capture fails explicitly");
}

void expectCollection(bool condition, const char *type, const char *detail)
{
    const QByteArray message = QStringLiteral("HC-01 %1: %2")
        .arg(QString::fromLatin1(type), QString::fromLatin1(detail)).toUtf8();
    test_harness.expectTrue(condition, message.constData());
}

template<typename T>
void testCollectionCapture(QList<T> NetworkHydraulicDistribution::*collection,
                           const char *type, quint16 kind, quint16 ordinal)
{
    NetworkHydraulicDistribution before;
    before.uuid = createUuidV7();
    before.id = QStringLiteral("HC-01 network");
    NetworkHydraulicDistribution live = before;
    NetworkHydraulicDistribution staged = before;
    T entity;
    entity.uuid = createUuidV7();
    entity.id = QStringLiteral("HC01-original");
    const QUuid entity_id = entity.uuid;
    const QByteArray entity_bytes = aowis::model::ModelCodec<T>::encode(entity);
    expectCollection(!entity_bytes.isEmpty(), type, "canonical entity image is available");
    if (entity_bytes.isEmpty()) return;

    // Creation: before-image is absent, after-image carries the exact MODEL
    // type and canonical bytes, with one corresponding DVMDB membership intent.
    HydraulicEditTransactionCapture creation(QStringLiteral("hc01.create"));
    expectCollection(creation.watchCreated(entity_id), type, "watchCreated accepts UUIDv7");
    (live.*collection).append(entity);
    QString error;
    const std::optional<QByteArray> create_bytes = creation.finish(live, &error);
    expectCollection(create_bytes.has_value() && error.isEmpty(), type, "create transaction encoded");
    if (!create_bytes.has_value()) return;
    const std::optional<aowis::model::ModelEditTransaction> created = decoded(*create_bytes);
    const bool correct_creation = created.has_value() && created->edits.size() == 1 &&
        created->edits.first().entityId == entity_id &&
        created->edits.first().entityType == QString::fromLatin1(type) &&
        !created->edits.first().before.has_value() &&
        created->edits.first().after == std::optional<QByteArray>(entity_bytes);
    expectCollection(correct_creation, type, "create contains the correct typed canonical after-image");

    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    const bool added = HydraulicDraftEventAdapter::prepareWithMembership(
        *create_bytes, staged, records, membership, &error);
    expectCollection(added, type, "create replays against the canonical draft");
    if (!added) return;
    expectCollection(records.size() == 1 && records.first().kind == kind &&
        records.first().payload == entity_bytes && !records.first().deleted &&
        membership.size() == 1 && membership.first().kind == kind &&
        membership.first().collection_index == ordinal && membership.first().inserted &&
        membership.first().entity_id == entity_id && membership.first().network_id == before.uuid,
        type, "create maps to the exact DVMDB record kind and collection ordinal");
    expectCollection(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                     aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(live),
                     type, "create replay equals the edited network");

    // No-op must produce neither a new event nor a changed membership.
    HydraulicEditTransactionCapture noop(QStringLiteral("hc01.noop"));
    expectCollection(noop.watch(live, entity_id), type, "existing entity can be watched");
    error.clear();
    expectCollection(!noop.finish(live, &error).has_value() && error.isEmpty(),
                     type, "unchanged entity produces no transaction");

    // Updates must contain *both* images; replay must reject a stale repeat.
    HydraulicEditTransactionCapture update(QStringLiteral("hc01.update"));
    expectCollection(update.watch(live, entity_id), type, "update captures before-image");
    (live.*collection).first().id = QStringLiteral("HC01-updated");
    const QByteArray updated_bytes = aowis::model::ModelCodec<T>::encode((live.*collection).first());
    const std::optional<QByteArray> update_bytes = update.finish(live, &error);
    expectCollection(update_bytes.has_value() && error.isEmpty(), type, "update transaction encoded");
    if (!update_bytes.has_value()) return;
    const std::optional<aowis::model::ModelEditTransaction> changed = decoded(*update_bytes);
    expectCollection(changed.has_value() && changed->edits.size() == 1 &&
        changed->edits.first().entityId == entity_id &&
        changed->edits.first().entityType == QString::fromLatin1(type) &&
        changed->edits.first().before == std::optional<QByteArray>(entity_bytes) &&
        changed->edits.first().after == std::optional<QByteArray>(updated_bytes),
        type, "update has canonical before/after images");
    const bool updated = HydraulicDraftEventAdapter::prepareWithMembership(
        *update_bytes, staged, records, membership, &error);
    expectCollection(updated && membership.isEmpty() && records.size() == 1 &&
        records.first().kind == kind && !records.first().deleted &&
        records.first().payload == updated_bytes,
        type, "update replays without a membership mutation");
    if (!updated) return;
    const QByteArray staged_after_update = aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged);
    const QList<PersonalWorkingCopyChange> old_records = records;
    const QList<HydraulicDraftMembershipEdit> old_membership = membership;
    error.clear();
    expectCollection(!HydraulicDraftEventAdapter::prepareWithMembership(
        *update_bytes, staged, records, membership, &error) && !error.isEmpty() &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) == staged_after_update &&
        records.size() == old_records.size() &&
        membership.size() == old_membership.size(),
        type, "stale repeat is rejected without modifying staged model or outputs");
    expectCollection(staged_after_update == aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(live),
                     type, "update replay equals the edited network");

    // Deletion: carries the typed before-image and a removal intent.
    HydraulicEditTransactionCapture deletion(QStringLiteral("hc01.delete"));
    expectCollection(deletion.watch(live, entity_id), type, "delete captures before-image");
    (live.*collection).clear();
    error.clear();
    const std::optional<QByteArray> delete_bytes = deletion.finish(live, &error);
    expectCollection(delete_bytes.has_value() && error.isEmpty(), type, "delete transaction encoded");
    if (!delete_bytes.has_value()) return;
    const std::optional<aowis::model::ModelEditTransaction> removed = decoded(*delete_bytes);
    expectCollection(removed.has_value() && removed->edits.size() == 1 &&
        removed->edits.first().entityType == QString::fromLatin1(type) &&
        removed->edits.first().before == std::optional<QByteArray>(updated_bytes) &&
        !removed->edits.first().after.has_value(),
        type, "delete retains canonical before-image only");
    const bool deleted = HydraulicDraftEventAdapter::prepareWithMembership(
        *delete_bytes, staged, records, membership, &error);
    expectCollection(deleted && records.size() == 1 && records.first().deleted &&
        records.first().kind == kind && membership.size() == 1 &&
        !membership.first().inserted && membership.first().collection_index == ordinal,
        type, "delete replays with the exact membership removal");
    if (deleted)
        expectCollection(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                         aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(before),
                         type, "create/update/delete returns to the canonical base");
}

void testAllHydraulicEntityCollectionCapture()
{
    constexpr int collection_count = 0
#define COUNT_HYDRAULIC_COLLECTION(name, type, kind, ordinal) + 1
        AOWIS_HYDRAULIC_DRAFT_ENTITY_TYPES(COUNT_HYDRAULIC_COLLECTION)
#undef COUNT_HYDRAULIC_COLLECTION
        ;
    static_assert(collection_count == 17, "Hydraulic capture must cover every MODEL entity collection");
#define TEST_HYDRAULIC_COLLECTION(name, type, kind, ordinal) \
    testCollectionCapture<type>(&NetworkHydraulicDistribution::name, #type, kind, ordinal);
    AOWIS_HYDRAULIC_DRAFT_ENTITY_TYPES(TEST_HYDRAULIC_COLLECTION)
#undef TEST_HYDRAULIC_COLLECTION
}

void testAmbiguousAndNullHydraulicCapture()
{
    NetworkHydraulicDistribution network;
    network.uuid = createUuidV7();
    network.id = QStringLiteral("HC01-ambiguous");
    const QUuid shared = createUuidV7();
    HydraulicNodeJunction junction;
    junction.uuid = shared;
    junction.id = QStringLiteral("junction");
    HydraulicPipeMaterial material;
    material.uuid = shared;
    material.id = QStringLiteral("material");
    network.nodes_junctions.append(junction);
    network.pipe_materials.append(material);
    HydraulicEditTransactionCapture ambiguous(QStringLiteral("hc01.ambiguous"));
    QString error;
    test_harness.expectTrue(!ambiguous.watch(network, shared) &&
                            !ambiguous.finish(network, &error).has_value() && !error.isEmpty(),
                            "HC-01 duplicated UUID across different collections fails closed");
    HydraulicEditTransactionCapture created(QStringLiteral("hc01.duplicate"));
    test_harness.expectTrue(created.watchCreated(shared), "HC-01 creation watch is initially valid");
    test_harness.expectTrue(!created.finish(network, &error).has_value() &&
                            error.contains(QStringLiteral("Duplicate")),
                            "HC-01 duplicate UUID detected even for a created entity");
    network.pipe_materials.clear();
    network.nodes_junctions.append(junction);
    HydraulicEditTransactionCapture same_type(QStringLiteral("hc01.same-type-duplicate"));
    test_harness.expectTrue(!same_type.watch(network, shared),
                            "HC-01 duplicate UUID within one collection is rejected");
    HydraulicEditTransactionCapture null_uuid(QStringLiteral("hc01.null"));
    test_harness.expectTrue(!null_uuid.watchCreated(QUuid()) &&
                            !null_uuid.finish(network, &error).has_value() && !error.isEmpty(),
                            "HC-01 null UUID never produces an event");
}

void testHydraulicDataLogicalOperations()
{
    HydraulicData data;
    QList<QByteArray> events;
    QString capture_error;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    QObject::connect(&data, &HydraulicData::signalLogicalEditCaptureFailed,
                     &data, [&capture_error](const QString &error) { capture_error = error; });

    test_harness.expectTrue(!data.logicalEditCaptureEnabled(),
                            "example browsing does not record history by default");
    data.setLogicalEditCaptureEnabled(true);
    const QUuid first = data.addJunction(coordinate(50.1, 8.4));
    const QUuid second = data.addJunction(coordinate(50.2, 8.5));
    test_harness.expectTrue(!first.isNull() && !second.isNull() && events.size() == 2,
                            "junction creation produces two separate user actions");

    QList<CoordinateWGS84> vertices;
    vertices.append(coordinate(50.15, 8.45));
    const QUuid pipe_uuid = data.addPipe(first, second, vertices);
    test_harness.expectTrue(!pipe_uuid.isNull() && events.size() == 3,
                            "pipe creation produces one event");
    test_harness.expectTrue(data.setPipeDiameterMm(pipe_uuid, 220.0),
                            "pipe property mutation succeeds");
    test_harness.expectTrue(events.size() == 4, "property edit produces one event");

    HydraulicGeometryBatch batch;
    batch.node_coordinates.insert(first, coordinate(50.12, 8.42));
    batch.node_coordinates.insert(second, coordinate(50.22, 8.52));
    test_harness.expectTrue(data.applyGeometryBatch(batch), "geometry batch succeeds");
    test_harness.expectTrue(events.size() == 5, "multi-node geometry batch produces one undo step");
    if (events.size() == 5)
    {
        const std::optional<aowis::model::ModelEditTransaction> batch_tx = decoded(events.last());
        test_harness.expectTrue(batch_tx.has_value() && batch_tx->edits.size() >= 2,
                                "geometry batch groups both node changes");
    }

    const QUuid inserted = data.addJunction(coordinate(50.15, 8.45));
    const int before_split = events.size();
    const QUuid second_pipe = data.splitPipeAtVertex(pipe_uuid, 0, inserted);
    test_harness.expectTrue(!second_pipe.isNull() && events.size() == before_split + 1,
                            "pipe split produces exactly one logical event");
    if (events.size() == before_split + 1)
    {
        const std::optional<aowis::model::ModelEditTransaction> split_tx = decoded(events.last());
        test_harness.expectTrue(split_tx.has_value() && split_tx->edits.size() == 2,
                                "pipe split contains original and newly created pipe");
    }
    const int before_invalid = events.size();
    test_harness.expectTrue(!data.setPipeDiameterMm(QUuid::createUuid(), 150.0),
                            "invalid pipe edit is rejected");
    test_harness.expectTrue(events.size() == before_invalid,
                            "failed operation is not journaled");
    test_harness.expectTrue(data.deletePipe(second_pipe), "deleting a pipe succeeds");
    test_harness.expectTrue(events.size() == before_invalid + 1,
                            "deletion produces one logical event");
    if (events.size() == before_invalid + 1)
    {
        const std::optional<aowis::model::ModelEditTransaction> deletion = decoded(events.last());
        test_harness.expectTrue(deletion.has_value() && deletion->edits.size() == 1 &&
                                deletion->edits.first().before.has_value() &&
                                !deletion->edits.first().after.has_value(),
                                "deletion contains a reversible before image");
    }
    test_harness.expectTrue(capture_error.isEmpty(), "no encoding errors in covered operations");
    data.replaceNetworkHydraulicDistribution(NetworkHydraulicDistribution{}, {});
    test_harness.expectTrue(!data.logicalEditCaptureEnabled(),
                            "switching model disables history capture until new working copy is bound");
}
// The private draft stage and DVMDB append a created entity to the end of its
// collection. Every editor operation must do the same, or the live model and
// the replayed candidate differ in order (and private editing blocks). A pipe
// split of a pipe that is not the last one is the case that used to differ.
void testPipeSplitKeepsCanonicalCollectionOrder()
{
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("Split order");
    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(base, {});
    const QUuid first = data.addJunction(coordinate(50.1, 8.4));
    const QUuid middle = data.addJunction(coordinate(50.2, 8.5));
    const QUuid last = data.addJunction(coordinate(50.3, 8.6));
    QList<CoordinateWGS84> vertices;
    vertices.append(coordinate(50.15, 8.45));
    const QUuid split_pipe = data.addPipe(first, middle, vertices);
    const QUuid trailing_pipe = data.addPipe(middle, last, {});
    test_harness.expectTrue(!split_pipe.isNull() && !trailing_pipe.isNull() &&
                            data.networkHydraulicDistribution().links_pipes.size() == 2 &&
                            data.networkHydraulicDistribution().links_pipes.first().uuid == split_pipe,
                            "split pipe is not the last pipe");

    const NetworkHydraulicDistribution verified = data.networkHydraulicDistribution();
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);
    const QUuid inserted = data.addJunction(coordinate(50.15, 8.45));
    const QUuid created_pipe = data.splitPipeAtVertex(split_pipe, 0, inserted);
    test_harness.expectTrue(!created_pipe.isNull() && events.size() == 2,
                            "junction and split are two captured events");
    test_harness.expectTrue(data.networkHydraulicDistribution().links_pipes.size() == 3 &&
                            data.networkHydraulicDistribution().links_pipes.last().uuid == created_pipe,
                            "the pipe created by a split is appended");

    NetworkHydraulicDistribution staged = verified;
    for (const QByteArray &event : events)
    {
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        QString error;
        test_harness.expectTrue(HydraulicDraftEventAdapter::prepareWithMembership(
                                    event, staged, records, membership, &error),
                                "captured split events replay on the verified candidate");
    }
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                            "replayed candidate equals the live model byte for byte after a split");
}

// An event DVMDB can never accept (here 130 created junctions in one
// operation) must be refused before it reaches the durable queue; otherwise
// every reopen would replay it and fail to save it again.
void testDraftStageRefusesUnsaveableEvent()
{
    QTemporaryDir root;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("Bulk guard");
    NetworkHydraulicDistribution live = base;
    HydraulicNetworkEditor editor(live);
    HydraulicEditTransactionCapture bulk(QStringLiteral("hydraulic.junction.bulk"));
    for (int index = 0; index < 130; ++index)
    {
        const QUuid junction = editor.addJunction(coordinate(50.0 + index * 0.001, 8.4));
        bulk.watchCreated(junction);
    }
    const std::optional<QByteArray> event = bulk.finish(live);
    test_harness.expectTrue(event.has_value(), "bulk operation is one captured event");
    if (!event.has_value())
        return;
    QString error;
    PersonalDraftEditStage stage;
    test_harness.expectTrue(stage.open(root.path(), repository, draft, base, {}, &error),
                            "stage opens on the verified candidate");
    test_harness.expectTrue(!stage.append(*event, &error) &&
                            error.contains(QStringLiteral("at most 128")),
                            "an event beyond the DVMDB save bounds is refused");
    test_harness.expectTrue(stage.pendingCount() == 0 && !stage.isBlocked(),
                            "the refused event is not queued");
    stage.close();
    PersonalEditQueue raw;
    test_harness.expectTrue(raw.open(root.path(), repository, draft, &error) &&
                            raw.pending().isEmpty(),
                            "nothing durable refers to the refused event");
}

void testPropertyCaptureAndNoop()
{
    HydraulicData data;
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &event) { events.append(event); });
    data.setLogicalEditCaptureEnabled(true);
    const QUuid first = data.addJunction(coordinate(50.0, 8.0));
    const QUuid second = data.addJunction(coordinate(50.1, 8.1));
    const QUuid pipe = data.addPipe(first, second, {});
    const QUuid demand_point = data.addDemandPoint(coordinate(50.05, 8.05));
    test_harness.expectTrue(!first.isNull() && !second.isNull() &&
                            !pipe.isNull() && !demand_point.isNull(),
                            "entities for property capture created");
    if (pipe.isNull() || demand_point.isNull())
        return;

    const int baseline = events.size();
    test_harness.expectTrue(data.setNodeId(first, QStringLiteral("A-17")),
                            "node ID change succeeds");
    test_harness.expectTrue(events.size() == baseline + 1,
                            "node ID produces one reversible transaction");
    if (events.size() > baseline)
    {
        const std::optional<aowis::model::ModelEditTransaction> tx = decoded(events.last());
        test_harness.expectTrue(tx.has_value() && tx->edits.size() == 1 &&
                                tx->edits.first().entityId == first &&
                                tx->edits.first().before.has_value() &&
                                tx->edits.first().after.has_value(),
                                "node ID records only changed node");
    }
    const int after_rename = events.size();
    test_harness.expectTrue(data.setNodeId(first, QStringLiteral("A-17")),
                            "same value accepted by editor");
    test_harness.expectTrue(events.size() == after_rename,
                            "no-op property change creates no undo step");

    test_harness.expectTrue(data.setDemandPointDescription(demand_point,
                                                           QStringLiteral("Street demand")),
                            "demand point description succeeds");
    test_harness.expectTrue(events.size() == after_rename + 1,
                            "demand point property captured");
    if (events.size() > after_rename)
    {
        const std::optional<aowis::model::ModelEditTransaction> tx = decoded(events.last());
        test_harness.expectTrue(tx.has_value() && tx->edits.size() == 1 &&
                                tx->edits.first().entityId == demand_point,
                                "demand point property journaled under its own UUID");
    }

    const int before_pipe = events.size();
    test_harness.expectTrue(data.setPipeMinorLoss(pipe, 0.25),
                            "pipe minor loss succeeds");
    test_harness.expectTrue(events.size() == before_pipe + 1,
                            "previously uncovered pipe property captured");
    const int before_failed = events.size();
    test_harness.expectTrue(!data.setNodeId(QUuid::createUuid(), QStringLiteral("missing")),
                            "invalid node change fails");
    test_harness.expectTrue(events.size() == before_failed && data.logicalEditCaptureEnabled(),
                            "failed mutation is not journaled and capture remains enabled");
}

void testCascadingNodeDeletionIsOneTransaction()
{
    HydraulicData data;
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &event) { events.append(event); });
    data.setLogicalEditCaptureEnabled(true);
    const QUuid first = data.addJunction(coordinate(50.0, 8.0));
    const QUuid second = data.addJunction(coordinate(50.1, 8.1));
    const QUuid pipe = data.addPipe(first, second, {});
    const QUuid point = data.addDemandPoint(coordinate(50.02, 8.02));
    test_harness.expectTrue(data.attachDemandPointToPipe(point, pipe, 0.5),
                            "demand point attaches to soon-deleted pipe");
    const int before_delete = events.size();
    test_harness.expectTrue(data.deleteJunction(first), "delete junction succeeds");
    test_harness.expectTrue(events.size() == before_delete + 1,
                            "cascading node deletion creates one logical undo step");
    if (events.size() != before_delete + 1)
        return;
    const std::optional<aowis::model::ModelEditTransaction> tx = decoded(events.last());
    if (!tx.has_value())
        return;
    test_harness.expectTrue(tx->edits.size() == 3,
                            "node, connected pipe and attachment are one atomic event");
    bool found_node = false;
    bool found_pipe = false;
    bool found_point = false;
    for (const aowis::model::ModelEntityEdit &edit : tx->edits)
    {
        if (edit.entityId == first)
            found_node = edit.before.has_value() && !edit.after.has_value();
        if (edit.entityId == pipe)
            found_pipe = edit.before.has_value() && !edit.after.has_value();
        if (edit.entityId == point)
            found_point = edit.before.has_value() && edit.after.has_value();
    }
    test_harness.expectTrue(found_node && found_pipe && found_point,
                            "delete event preserves all reversible before/after images");
}

void testOrderedHydraulicDraftRecordMapping()
{
    HydraulicData data;
    // A checked-out hydraulic model always has a persistent network identity.
    // An empty HydraulicData instance is only an editor scratch model and is
    // intentionally rejected by MODEL's dependency validator.
    NetworkHydraulicDistribution initial_network;
    initial_network.uuid = createUuidV7();
    initial_network.id = QStringLiteral("draft-adapter-regression");
    data.replaceNetworkHydraulicDistribution(std::move(initial_network), {});
    const QUuid a = data.addJunction(coordinate(50.0, 8.0));
    const QUuid b = data.addJunction(coordinate(50.1, 8.1));
    const QUuid pipe = data.addPipe(a, b, {});
    test_harness.expectTrue(!a.isNull() && !b.isNull() && !pipe.isNull(),
                            "initial hydraulic model exists without history capture");
    if (pipe.isNull())
        return;
    NetworkHydraulicDistribution staged = data.networkHydraulicDistribution();
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);
    test_harness.expectTrue(data.setNodeId(a, QStringLiteral("A-draft")),
                            "renaming real junction emits a MODEL event");
    test_harness.expectTrue(data.setPipeDiameterMm(pipe, 225.0),
                            "changing real pipe diameter emits a MODEL event");
    test_harness.expectTrue(events.size() == 2, "two logical edits captured in order");
    if (events.size() != 2)
        return;

    QList<PersonalWorkingCopyChange> records;
    QString error;
    const bool first_prepared = HydraulicDraftEventAdapter::prepare(
        events.at(0), staged, records, &error);
    const QByteArray first_message =
        (QStringLiteral("first event maps to a canonical DVMDB model record: ") + error).toUtf8();
    test_harness.expectTrue(first_prepared, first_message.constData());
    if (!first_prepared)
        return;
    test_harness.expectTrue(records.size() == 1 &&
                            records.at(0).uuid == a.toString(QUuid::WithoutBraces) &&
                            records.at(0).kind == 201 && records.at(0).references.isEmpty(),
                            "junction uses native DVMDB kind and no outgoing entity references");
    const QByteArray first_payload = records.isEmpty() ? QByteArray() : records.first().payload;
    const bool second_prepared = HydraulicDraftEventAdapter::prepare(
        events.at(1), staged, records, &error);
    const QByteArray second_message =
        (QStringLiteral("second event maps after advancing the staged candidate: ") + error).toUtf8();
    test_harness.expectTrue(second_prepared, second_message.constData());
    if (!second_prepared)
        return;
    QStringList endpoints{a.toString(QUuid::WithoutBraces), b.toString(QUuid::WithoutBraces)};
    endpoints.sort(Qt::CaseSensitive);
    test_harness.expectTrue(records.size() == 1 &&
                            records.at(0).uuid == pipe.toString(QUuid::WithoutBraces) &&
                            records.at(0).kind == 204 && records.at(0).references == endpoints,
                            "pipe's canonical references are sorted endpoint UUIDs");
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                            "ordered event replay reaches the exact edited network");

    QByteArray corrupted = events.at(1);
    corrupted[corrupted.size() - 1] = static_cast<char>(
        corrupted.at(corrupted.size() - 1) ^ 1);
    NetworkHydraulicDistribution corrupted_staged = staged;
    test_harness.expectTrue(!HydraulicDraftEventAdapter::prepare(
                                corrupted, corrupted_staged, records, &error) && !error.isEmpty(),
                            "corrupt event digest fails before any candidate update");

    NetworkHydraulicDistribution stale = staged;
    const QList<PersonalWorkingCopyChange> old_records = records;
    test_harness.expectTrue(!HydraulicDraftEventAdapter::prepare(events.at(0), stale, records, &error) &&
                            !error.isEmpty(),
                            "replayed stale event is rejected, not applied twice");
    test_harness.expectTrue(records.size() == old_records.size() &&
                            !records.isEmpty() && !old_records.isEmpty() &&
                            records.first().payload == old_records.first().payload &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(stale) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged),
                            "failed replay leaves candidate model and caller records untouched");

    // A new member also needs a DVMDB membership-chunk update; the adapter
    // must not silently acknowledge a record that a revision loader cannot see.
    const QUuid added = data.addJunction(coordinate(50.3, 8.3));
    test_harness.expectTrue(!added.isNull() && events.size() == 3,
                            "entity creation is recorded as a reversible event");
    if (events.size() == 3)
    {
        test_harness.expectTrue(!HydraulicDraftEventAdapter::prepare(events.at(2), staged, records, &error) &&
                                error.contains(QStringLiteral("membership")),
                                "new entities cannot bypass DVMDB network membership");
    }
    test_harness.expectTrue(!first_payload.isEmpty(), "first record contains canonical MODEL bytes");
}

void testHydraulicDraftMembershipIntents()
{
    HydraulicData data;
    NetworkHydraulicDistribution initial;
    initial.uuid = createUuidV7();
    initial.id = QStringLiteral("membership-regression");
    data.replaceNetworkHydraulicDistribution(std::move(initial), {});
    const QUuid first = data.addJunction(coordinate(50.0, 8.0));
    const QUuid second = data.addJunction(coordinate(50.1, 8.1));
    const QUuid pipe = data.addPipe(first, second, {});
    const QUuid demand = data.addDemandPoint(coordinate(50.02, 8.02));
    if (first.isNull() || second.isNull() || pipe.isNull() || demand.isNull() ||
        !data.attachDemandPointToPipe(demand, pipe, 0.5))
    {
        test_harness.expectTrue(false, "base hydraulic model for membership test is valid");
        return;
    }
    NetworkHydraulicDistribution staged = data.networkHydraulicDistribution();
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);

    const QUuid new_junction = data.addJunction(coordinate(50.3, 8.3));
    test_harness.expectTrue(!new_junction.isNull() && events.size() == 1,
                            "junction creation is one logical transaction");
    if (events.size() != 1)
        return;
    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    QString error;
    const bool created = HydraulicDraftEventAdapter::prepareWithMembership(
        events.first(), staged, records, membership, &error);
    const QByteArray created_message =
        (QStringLiteral("membership insertion prepares: ") + error).toUtf8();
    test_harness.expectTrue(created, created_message.constData());
    if (!created)
        return;
    test_harness.expectTrue(records.size() == 1 &&
                            !records.first().deleted && records.first().kind == 201 &&
                            records.first().uuid == new_junction.toString(QUuid::WithoutBraces) &&
                            !records.first().payload.isEmpty(),
                            "created entity has one canonical insert record");
    test_harness.expectTrue(membership.size() == 1 && membership.first().inserted &&
                            membership.first().network_id == staged.uuid &&
                            membership.first().entity_id == new_junction &&
                            membership.first().kind == 201 &&
                            membership.first().collection_index == 9,
                            "insertion carries network ownership and canonical collection ordinal");
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                            "prepared insertion advances exactly to the editor model");

    // Entity-only /save-events cannot materialize the membership chunks.
    NetworkHydraulicDistribution incomplete = data.networkHydraulicDistribution();
    incomplete.nodes_junctions.removeLast();
    QList<PersonalWorkingCopyChange> sentinel;
    PersonalWorkingCopyChange old;
    old.uuid = QStringLiteral("sentinel");
    sentinel.append(old);
    const QByteArray before_incomplete = aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(incomplete);
    test_harness.expectTrue(!HydraulicDraftEventAdapter::prepare(
                                events.first(), incomplete, sentinel, &error) &&
                            error.contains(QStringLiteral("membership")),
                            "record-only API refuses to acknowledge insertion");
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(incomplete) ==
                            before_incomplete && sentinel.size() == 1 &&
                            sentinel.first().uuid == QStringLiteral("sentinel"),
                            "refused insertion leaves staged state and records intact");

    // One deletion cascades to the pipe while changing the demand attachment;
    // both memberships and the dependent entity update remain one event.
    test_harness.expectTrue(data.deleteJunction(first),
                            "cascading deletion succeeds in the hydraulic editor");
    test_harness.expectTrue(events.size() == 2,
                            "cascading deletion produces exactly one additional event");
    if (events.size() != 2)
        return;
    const bool deleted = HydraulicDraftEventAdapter::prepareWithMembership(
        events.last(), staged, records, membership, &error);
    const QByteArray deleted_message =
        (QStringLiteral("cascading membership removal prepares: ") + error).toUtf8();
    test_harness.expectTrue(deleted, deleted_message.constData());
    if (!deleted)
        return;
    bool removed_junction = false;
    bool removed_pipe = false;
    bool updated_demand = false;
    for (const PersonalWorkingCopyChange &record : records)
    {
        if (record.uuid == first.toString(QUuid::WithoutBraces))
            removed_junction = record.deleted && record.kind == 201;
        else if (record.uuid == pipe.toString(QUuid::WithoutBraces))
            removed_pipe = record.deleted && record.kind == 204;
        else if (record.uuid == demand.toString(QUuid::WithoutBraces))
            updated_demand = !record.deleted && record.kind == 207 &&
                             !record.payload.isEmpty();
    }
    test_harness.expectTrue(records.size() == 3 && removed_junction &&
                            removed_pipe && updated_demand,
                            "one event includes both tombstones and related attachment update");
    bool membership_junction = false;
    bool membership_pipe = false;
    for (const HydraulicDraftMembershipEdit &intent : membership)
    {
        if (intent.entity_id == first)
            membership_junction = !intent.inserted && intent.collection_index == 9;
        if (intent.entity_id == pipe)
            membership_pipe = !intent.inserted && intent.collection_index == 12;
    }
    test_harness.expectTrue(membership.size() == 2 && membership_junction && membership_pipe,
                            "only removed members have membership delete intents");
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                            "cascading operation replays exactly against staged model");
}

// HC-02.4: library UUID references cannot name missing or wrong-type records.
// Invalid attempts must leave canonical bytes unchanged and emit no edit.
void testHydraulicLibraryReferenceValidation()
{
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("library-reference-guard");
    const QUuid missing = createUuidV7();

    HydraulicPipeMaterial material;
    material.uuid = createUuidV7();
    material.id = QStringLiteral("material");
    base.pipe_materials.append(material);
    HydraulicPatternTime pattern;
    pattern.uuid = createUuidV7();
    pattern.id = QStringLiteral("pattern");
    base.patterns_time.append(pattern);
    HydraulicCurveTankVolume tank_curve;
    tank_curve.uuid = createUuidV7();
    tank_curve.id = QStringLiteral("tank-curve");
    base.curves_tank_volume.append(tank_curve);
    HydraulicCurvePumpEfficiency efficiency_curve;
    efficiency_curve.uuid = createUuidV7();
    efficiency_curve.id = QStringLiteral("efficiency-curve");
    base.curves_pump_efficiency.append(efficiency_curve);
    HydraulicCurveValveHeadloss headloss_curve;
    headloss_curve.uuid = createUuidV7();
    headloss_curve.id = QStringLiteral("headloss-curve");
    base.curves_valve_headloss.append(headloss_curve);
    HydraulicCurveValveCharacteristic characteristic_curve;
    characteristic_curve.uuid = createUuidV7();
    characteristic_curve.id = QStringLiteral("characteristic-curve");
    base.curves_valve_characteristic.append(characteristic_curve);

    HydraulicNodeJunction junction;
    junction.uuid = createUuidV7();
    junction.id = QStringLiteral("J-1");
    junction.demands.append(HydraulicDemand{});
    base.nodes_junctions.append(junction);
    HydraulicNodeReservoir reservoir;
    reservoir.uuid = createUuidV7();
    reservoir.id = QStringLiteral("R-1");
    base.nodes_reservoirs.append(reservoir);
    HydraulicNodeTank tank;
    tank.uuid = createUuidV7();
    tank.id = QStringLiteral("T-1");
    base.nodes_tanks.append(tank);
    HydraulicDemandPoint demand_point;
    demand_point.uuid = createUuidV7();
    demand_point.id = QStringLiteral("DP-1");
    demand_point.demands.append(HydraulicDemand{});
    base.demand_points.append(demand_point);
    HydraulicLinkPipe pipe;
    pipe.uuid = createUuidV7();
    pipe.id = QStringLiteral("P-1");
    pipe.node_uuid_from = junction.uuid;
    pipe.node_uuid_to = reservoir.uuid;
    base.links_pipes.append(pipe);
    HydraulicLinkPump pump;
    pump.uuid = createUuidV7();
    pump.id = QStringLiteral("PU-1");
    pump.node_uuid_from = reservoir.uuid;
    pump.node_uuid_to = tank.uuid;
    base.links_pumps.append(pump);
    HydraulicLinkValve valve;
    valve.uuid = createUuidV7();
    valve.id = QStringLiteral("V-1");
    valve.node_uuid_from = tank.uuid;
    valve.node_uuid_to = junction.uuid;
    base.links_valves.append(valve);

    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(base, {});
    QList<QByteArray> events;
    QString capture_error;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &event) { events.append(event); });
    QObject::connect(&data, &HydraulicData::signalLogicalEditCaptureFailed, &data,
                     [&capture_error](const QString &message) { capture_error = message; });
    data.setLogicalEditCaptureEnabled(true);
    const QByteArray before = aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution());
    const bool rejected =
        !data.setDemandPointDemandPatternUuid(demand_point.uuid, 0, missing) &&
        !data.setJunctionDemandPatternUuid(junction.uuid, 0, missing) &&
        !data.setNodeQualitySourcePatternUuid(junction.uuid, missing) &&
        !data.setReservoirHeadPatternUuid(reservoir.uuid, missing) &&
        !data.setTankVolumeCurveUuid(tank.uuid, missing) &&
        !data.setPipeMaterialUuid(pipe.uuid, missing) &&
        !data.setPumpSpeedPatternUuid(pump.uuid, missing) &&
        !data.setPumpEfficiencyInput(pump.uuid, HydraulicLinkPumpEfficiencyInputType{}, missing) &&
        !data.setPumpEnergyPriceInput(pump.uuid, HydraulicLinkPumpEnergyPriceInputType{}, missing) &&
        !data.setValveHeadLossCurveUuid(valve.uuid, missing) &&
        !data.setValveCharacteristicCurveUuid(valve.uuid, missing);
    test_harness.expectTrue(rejected && events.isEmpty() && capture_error.isEmpty() &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()) == before,
                            "all eleven missing library references are rejected without mutation or autosave");

    // A known UUID from the wrong library must not accidentally pass.
    test_harness.expectTrue(!data.setTankVolumeCurveUuid(tank.uuid, efficiency_curve.uuid) &&
                            !data.setValveHeadLossCurveUuid(valve.uuid, characteristic_curve.uuid) &&
                            events.isEmpty(),
                            "references to the wrong hydraulic library type are rejected");

    const bool accepted =
        data.setPipeMaterialUuid(pipe.uuid, material.uuid) &&
        data.setPumpSpeedPatternUuid(pump.uuid, pattern.uuid) &&
        data.setTankVolumeCurveUuid(tank.uuid, tank_curve.uuid) &&
        data.setValveHeadLossCurveUuid(valve.uuid, headloss_curve.uuid) &&
        data.setValveCharacteristicCurveUuid(valve.uuid, characteristic_curve.uuid);
    test_harness.expectTrue(accepted && events.size() == 5 && capture_error.isEmpty(),
                            "five valid library references produce five canonical autosave transactions");
    if (!accepted || events.size() != 5)
        return;

    NetworkHydraulicDistribution staged = base;
    QString error;
    bool replayed = true;
    for (const QByteArray &event : events)
    {
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        if (!HydraulicDraftEventAdapter::prepareWithMembership(
                event, staged, records, membership, &error) || records.size() != 1 || !membership.isEmpty())
        {
            replayed = false;
            break;
        }
    }
    test_harness.expectTrue(replayed && error.isEmpty() &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                            "valid library reference edits replay to exactly the live canonical network");
}

// HC-02.5: exercise the real HydraulicData CRUD endpoints, rather than
// constructing MODEL edits directly as the HC-01 registry tests do.
template<typename Entity>
void testLibraryCrud(const char *name, quint16 kind, quint16 ordinal,
                     QList<Entity> NetworkHydraulicDistribution::*collection,
                     QUuid (HydraulicData::*create)(Entity),
                     bool (HydraulicData::*update)(const Entity &),
                     bool (HydraulicData::*remove)(const QUuid &))
{
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("HC025 library");
    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(base, {});
    QList<QByteArray> events;
    QString capture_error;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &bytes) { events.append(bytes); });
    QObject::connect(&data, &HydraulicData::signalLogicalEditCaptureFailed, &data,
                     [&capture_error](const QString &message) { capture_error = message; });
    data.setLogicalEditCaptureEnabled(true);
    Entity original;
    original.id = QStringLiteral("Library original");
    original.uuid = createUuidV7(); // add must replace this with a fresh ID
    const QUuid created = (data.*create)(original);
    expectCollection(!created.isNull() && created != original.uuid &&
                     (created.toRfc4122().at(6) & 0xf0) == 0x70 && events.size() == 1 &&
                     capture_error.isEmpty(), name, "create assigns UUIDv7 and emits one event");
    if (events.size() != 1 || created.isNull()) return;
    NetworkHydraulicDistribution staged = base;
    QString error;
    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    const bool inserted = HydraulicDraftEventAdapter::prepareWithMembership(
        events.at(0), staged, records, membership, &error);
    expectCollection(inserted && records.size() == 1 && !records.first().deleted &&
                     records.first().kind == kind && membership.size() == 1 &&
                     membership.first().inserted && membership.first().kind == kind &&
                     membership.first().collection_index == ordinal &&
                     membership.first().entity_id == created &&
                     (staged.*collection).size() == 1,
                     name, "create replays with correct membership insertion");
    if (!inserted) return;
    Entity changed = (data.networkHydraulicDistribution().*collection).first();
    changed.id = QStringLiteral("Library updated");
    const bool updated = (data.*update)(changed);
    expectCollection(updated && events.size() == 2 && capture_error.isEmpty(),
                     name, "update emits one canonical edit");
    if (events.size() != 2) return;
    const bool replayed_update = HydraulicDraftEventAdapter::prepareWithMembership(
        events.at(1), staged, records, membership, &error);
    expectCollection(replayed_update && records.size() == 1 && !records.first().deleted &&
                     records.first().kind == kind && membership.isEmpty() &&
                     aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                     aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                     name, "update preserves membership and matches canonical live network");
    const int count_before_noop = events.size();
    const bool noop = (data.*update)(changed);
    expectCollection(noop && events.size() == count_before_noop,
                     name, "no-op update emits nothing");
    Entity wrong_identity = changed;
    wrong_identity.uuid = createUuidV7();
    expectCollection(!(data.*update)(wrong_identity) && events.size() == count_before_noop,
                     name, "update rejects an unknown UUID without an event");
    const bool removed = (data.*remove)(created);
    expectCollection(removed && events.size() == 3 && capture_error.isEmpty(),
                     name, "delete emits one canonical event");
    if (events.size() != 3) return;
    const bool replayed_delete = HydraulicDraftEventAdapter::prepareWithMembership(
        events.at(2), staged, records, membership, &error);
    expectCollection(replayed_delete && records.size() == 1 && records.first().deleted &&
                     records.first().kind == kind && membership.size() == 1 &&
                     !membership.first().inserted && membership.first().collection_index == ordinal &&
                     aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                     aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()) &&
                     aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                     aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(base),
                     name, "delete removes membership and reconstructs the original network");
    expectCollection(!(data.*remove)(created) && events.size() == 3,
                     name, "second delete is rejected without event");
}

void testHydraulicLibraryCrud()
{
    // Native member kinds match the DVMDB hydraulic manifest (201..217).
    // Keep explicit expected kinds independent of the GUI registry, so an
    // accidental registry change fails these end-to-end CRUD/replay checks.
    testLibraryCrud<HydraulicPipeMaterial>("HydraulicPipeMaterial", 208, 0,
        &NetworkHydraulicDistribution::pipe_materials, &HydraulicData::addPipeMaterial,
        &HydraulicData::updatePipeMaterial, &HydraulicData::removePipeMaterial);
    testLibraryCrud<HydraulicPatternTime>("HydraulicPatternTime", 209, 1,
        &NetworkHydraulicDistribution::patterns_time, &HydraulicData::addPatternTime,
        &HydraulicData::updatePatternTime, &HydraulicData::removePatternTime);
    testLibraryCrud<HydraulicCurveTankVolume>("HydraulicCurveTankVolume", 210, 2,
        &NetworkHydraulicDistribution::curves_tank_volume, &HydraulicData::addCurveTankVolume,
        &HydraulicData::updateCurveTankVolume, &HydraulicData::removeCurveTankVolume);
    testLibraryCrud<HydraulicCurvePumpHead>("HydraulicCurvePumpHead", 211, 3,
        &NetworkHydraulicDistribution::curves_pump_head, &HydraulicData::addCurvePumpHead,
        &HydraulicData::updateCurvePumpHead, &HydraulicData::removeCurvePumpHead);
    testLibraryCrud<HydraulicCurvePumpEfficiency>("HydraulicCurvePumpEfficiency", 212, 4,
        &NetworkHydraulicDistribution::curves_pump_efficiency, &HydraulicData::addCurvePumpEfficiency,
        &HydraulicData::updateCurvePumpEfficiency, &HydraulicData::removeCurvePumpEfficiency);
    testLibraryCrud<HydraulicCurveValveHeadloss>("HydraulicCurveValveHeadloss", 213, 5,
        &NetworkHydraulicDistribution::curves_valve_headloss, &HydraulicData::addCurveValveHeadloss,
        &HydraulicData::updateCurveValveHeadloss, &HydraulicData::removeCurveValveHeadloss);
    testLibraryCrud<HydraulicCurveValveCharacteristic>("HydraulicCurveValveCharacteristic", 214, 6,
        &NetworkHydraulicDistribution::curves_valve_characteristic, &HydraulicData::addCurveValveCharacteristic,
        &HydraulicData::updateCurveValveCharacteristic, &HydraulicData::removeCurveValveCharacteristic);
    testLibraryCrud<HydraulicCurveGeneric>("HydraulicCurveGeneric", 215, 7,
        &NetworkHydraulicDistribution::curves_generic, &HydraulicData::addCurveGeneric,
        &HydraulicData::updateCurveGeneric, &HydraulicData::removeCurveGeneric);
}

void testHydraulicLibraryCreateAndAssign()
{
    HydraulicData data;
    NetworkHydraulicDistribution root;
    root.uuid = createUuidV7();
    root.id = QStringLiteral("Atomic library assignment");
    data.replaceNetworkHydraulicDistribution(root, {});
    const QUuid junction = data.addJunction(coordinate(50.0, 8.0));
    const QUuid tank = data.addTank(coordinate(50.1, 8.1));
    const QUuid pipe = data.addPipe(junction, tank, {});
    test_harness.expectTrue(!junction.isNull() && !tank.isNull() && !pipe.isNull(),
                            "valid library assignment fixture");
    if (junction.isNull() || tank.isNull() || pipe.isNull()) return;
    const NetworkHydraulicDistribution base = data.networkHydraulicDistribution();
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    HydraulicPipeMaterial material;
    material.id = QStringLiteral("HDPE");
    HydraulicPipeMaterialRoughnessAtAge roughness;
    roughness.age_years = 0;
    roughness.roughness_hazen_williams = 120.0;
    material.roughness_by_age.append(roughness);
    HydraulicCurveTankVolume curve;
    curve.id = QStringLiteral("Tank volume");
    HydraulicCurveTankVolumePoint first;
    first.water_level_m = 0.0;
    first.volume_m3 = 0.0;
    HydraulicCurveTankVolumePoint second;
    second.water_level_m = 5.0;
    second.volume_m3 = 100.0;
    curve.points.append(first);
    curve.points.append(second);
    test_harness.expectTrue(data.addPipeMaterialAndAssign(material, pipe).isNull() && events.isEmpty(),
                            "read-only create-and-assign is refused");
    data.setLogicalEditCaptureEnabled(true);
    test_harness.expectTrue(data.addPipeMaterialAndAssign(material, tank).isNull() &&
                            data.addCurveTankVolumeAndAssign(curve, pipe).isNull() &&
                            data.addPipeMaterialAndAssign(material, createUuidV7()).isNull() &&
                            events.isEmpty() && data.networkHydraulicDistribution().pipe_materials.isEmpty() &&
                            data.networkHydraulicDistribution().curves_tank_volume.isEmpty(),
                            "wrong or missing asset leaves no orphan library entry or event");
    const QUuid material_uuid = data.addPipeMaterialAndAssign(material, pipe);
    const QUuid curve_uuid = data.addCurveTankVolumeAndAssign(curve, tank);
    test_harness.expectTrue(!material_uuid.isNull() && !curve_uuid.isNull() && events.size() == 2 &&
                            data.pipe(pipe)->material_uuid == material_uuid &&
                            data.tank(tank)->volume_curve_uuid == curve_uuid,
                            "two create-and-assign operations each generate one event");
    if (events.size() != 2 || material_uuid.isNull() || curve_uuid.isNull()) return;
    NetworkHydraulicDistribution staged = base;
    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    QString error;
    for (const QByteArray &bytes : events)
    {
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(bytes);
        test_harness.expectTrue(event && event->edits.size() == 2,
                                "library creation and asset assignment are in the same transaction");
        const bool prepared = HydraulicDraftEventAdapter::prepareWithMembership(
            bytes, staged, records, membership, &error);
        test_harness.expectTrue(prepared && records.size() == 2 && membership.size() == 1 &&
                                membership.first().inserted,
                                "DVMDB preparation emits two records and one insertion intent");
        if (!prepared) return;
    }
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                            "both events replay to the exact live network");
    for (int index = events.size() - 1; index >= 0; --index)
    {
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(events.at(index));
        if (!event) return;
        aowis::model::ModelEditTransaction inverse = *event;
        inverse.transactionId = createUuidV7();
        for (aowis::model::ModelEntityEdit &edit : inverse.edits)
            std::swap(edit.before, edit.after);
        const bool reverted = HydraulicDraftEventAdapter::prepareWithMembership(
            aowis::model::ModelEditTransactionCodec::encode(inverse), staged, records, membership, &error);
        test_harness.expectTrue(reverted && records.size() == 2 && membership.size() == 1 &&
                                !membership.first().inserted,
                                "undo removes the library entry and restores its asset reference together");
        if (!reverted) return;
    }
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(base),
                            "undo reconstructs the original network exactly");
}

// Each contextual pump/valve assignment must replay independently, including
// its mode changes, and restore the exact prior network on inverse replay.
void testPumpValveLibraryAssignmentReplay()
{
    HydraulicData data;
    NetworkHydraulicDistribution root;
    root.uuid = createUuidV7();
    root.id = QStringLiteral("Pump and valve assignment replay");
    data.replaceNetworkHydraulicDistribution(root, {});
    const QUuid a = data.addJunction(coordinate(50.0, 8.0));
    const QUuid b = data.addJunction(coordinate(50.1, 8.1));
    const QUuid c = data.addJunction(coordinate(50.2, 8.2));
    const QUuid pump = data.addPump(a, b, coordinate(50.0, 8.0));
    const QUuid valve = data.addValve(b, c, coordinate(50.1, 8.1));
    const bool fixture = !pump.isNull() && !valve.isNull() &&
        data.setPumpDefinitionType(pump, HydraulicLinkPumpDefinitionType::Library) &&
        data.setValveType(valve, HydraulicLinkValveType::GPV);
    test_harness.expectTrue(fixture, "valid pump and valve assignment fixture");
    if (!fixture) return;

    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &event) { events.append(event); });
    data.setLogicalEditCaptureEnabled(true);
    const std::function<void(const std::function<QUuid()> &, int, int, const QUuid &)> check =
        [&](const std::function<QUuid()> &assign, int kind, int ordinal, const QUuid &asset) {
        const NetworkHydraulicDistribution before = data.networkHydraulicDistribution();
        const int count = events.size();
        const QUuid created = assign();
        test_harness.expectTrue(!created.isNull() && events.size() == count + 1,
                                "contextual assignment emits exactly one event");
        if (created.isNull() || events.size() != count + 1) return;
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(events.last());
        if (!event) return;
        test_harness.expectTrue(event->edits.size() == 2, "assignment captures both entities");
        NetworkHydraulicDistribution staged = before;
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        QString error;
        const bool prepared = HydraulicDraftEventAdapter::prepareWithMembership(
            events.last(), staged, records, membership, &error);
        test_harness.expectTrue(prepared && records.size() == 2 && membership.size() == 1 &&
                                membership.first().inserted && membership.first().kind == kind &&
                                membership.first().collection_index == ordinal &&
                                membership.first().entity_id == created,
                                "assignment replay has one correct library membership insertion");
        if (!prepared) return;
        const int asset_kind = asset == pump ? 205 : 206;
        bool correct_asset = false;
        for (const PersonalWorkingCopyChange &record : records)
            if (record.kind == asset_kind && !record.deleted && QUuid(record.uuid) == asset)
                correct_asset = true;
        test_harness.expectTrue(correct_asset &&
            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
            "assignment replay matches exact live model and asset kind");
        aowis::model::ModelEditTransaction inverse = *event;
        inverse.transactionId = createUuidV7();
        for (aowis::model::ModelEntityEdit &edit : inverse.edits)
            std::swap(edit.before, edit.after);
        const bool reverted = HydraulicDraftEventAdapter::prepareWithMembership(
            aowis::model::ModelEditTransactionCodec::encode(inverse), staged, records, membership, &error);
        test_harness.expectTrue(reverted && records.size() == 2 && membership.size() == 1 &&
                                !membership.first().inserted && membership.first().entity_id == created &&
                                aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                                aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(before),
                                "assignment inverse removes the new entry and restores exact prior model");
    };
    HydraulicCurvePumpHead head;
    head.id = QStringLiteral("Head");
    HydraulicCurvePumpHeadPoint head_point;
    head_point.flow_m3_per_h = 5.0;
    head_point.head_gain_m = 40.0;
    head.points.append(head_point);
    check([&]() { return data.addCurvePumpHeadAndAssign(head, pump); }, 211, 3, pump);
    HydraulicCurvePumpEfficiency efficiency;
    efficiency.id = QStringLiteral("Efficiency");
    HydraulicCurvePumpEfficiencyPoint efficiency_point;
    efficiency_point.flow_m3_per_h = 5.0;
    efficiency_point.efficiency_percent = 75.0;
    efficiency.points.append(efficiency_point);
    check([&]() { return data.addCurvePumpEfficiencyAndAssign(efficiency, pump); }, 212, 4, pump);
    HydraulicPatternTime pattern;
    pattern.id = QStringLiteral("Speed");
    pattern.multipliers = {1.0, 0.8};
    check([&]() { return data.addPumpSpeedPatternAndAssign(pattern, pump); }, 209, 1, pump);
    pattern.id = QStringLiteral("Price");
    check([&]() { return data.addPumpPricePatternAndAssign(pattern, pump); }, 209, 1, pump);
    HydraulicCurveValveHeadloss headloss;
    headloss.id = QStringLiteral("Loss");
    HydraulicCurveValveHeadlossPoint headloss_point;
    headloss_point.flow_m3_per_h = 5.0;
    headloss_point.head_loss_m = 0.4;
    headloss.points.append(headloss_point);
    check([&]() { return data.addCurveValveHeadlossAndAssign(headloss, valve); }, 213, 5, valve);
    const bool changed_type = data.setValveType(valve, HydraulicLinkValveType::PCV);
    test_harness.expectTrue(changed_type, "PCV fixture mode change");
    if (!changed_type) return;
    HydraulicCurveValveCharacteristic characteristic;
    characteristic.id = QStringLiteral("Characteristic");
    HydraulicCurveValveCharacteristicPoint characteristic_point;
    characteristic_point.position_percent = 50.0;
    characteristic_point.relative_flow_percent = 70.0;
    characteristic.points.append(characteristic_point);
    check([&]() { return data.addCurveValveCharacteristicAndAssign(characteristic, valve); }, 214, 6, valve);
}

void testHydraulicPatternCreateAndAssign()
{
    HydraulicData data;
    NetworkHydraulicDistribution root;
    root.uuid = createUuidV7();
    root.id = QStringLiteral("Atomic pattern assignments");
    data.replaceNetworkHydraulicDistribution(root, {});
    const QUuid junction = data.addJunction(coordinate(50.0, 8.0));
    const QUuid reservoir = data.addReservoir(coordinate(50.1, 8.1));
    const QUuid tank = data.addTank(coordinate(50.2, 8.2));
    const QUuid point = data.addDemandPoint(coordinate(50.3, 8.3));
    HydraulicDemand first;
    first.category_name = QStringLiteral("First");
    HydraulicDemand second;
    second.category_name = QStringLiteral("Second");
    if (!data.addJunctionDemand(junction, first) || !data.addJunctionDemand(junction, second) ||
        !data.addDemandPointDemand(point, first) || !data.addDemandPointDemand(point, second) ||
        !data.setNodeQualitySourceType(junction, HydraulicNodeQualitySourceType::Concentration) ||
        !data.setNodeQualitySourceType(reservoir, HydraulicNodeQualitySourceType::Concentration) ||
        !data.setNodeQualitySourceType(tank, HydraulicNodeQualitySourceType::Concentration))
    {
        test_harness.expectTrue(false, "valid pattern assignment fixture");
        return;
    }
    const NetworkHydraulicDistribution base = data.networkHydraulicDistribution();
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&events](const QByteArray &event) { events.append(event); });
    int nodes_changed = 0;
    int points_changed = 0;
    int links_changed = 0;
    QObject::connect(&data, &HydraulicData::signalNodeChanged, &data,
                     [&nodes_changed](InfrastructureEntity, const QUuid &) { ++nodes_changed; });
    QObject::connect(&data, &HydraulicData::signalDemandPointChanged, &data,
                     [&points_changed](const QUuid &) { ++points_changed; });
    QObject::connect(&data, &HydraulicData::signalLinkChanged, &data,
                     [&links_changed](InfrastructureEntity, const QUuid &) { ++links_changed; });
    HydraulicPatternTime pattern;
    pattern.id = QStringLiteral("Pattern");
    pattern.multipliers.append(1.0);
    test_harness.expectTrue(data.addReservoirHeadPatternAndAssign(pattern, reservoir).isNull(),
                            "read-only pattern creation refused");
    data.setLogicalEditCaptureEnabled(true);
    test_harness.expectTrue(data.addJunctionDemandPatternAndAssign(pattern, junction, 2).isNull() &&
                            data.addDemandPointDemandPatternAndAssign(pattern, point, -1).isNull() &&
                            data.addNodeQualitySourcePatternAndAssign(pattern, point).isNull() &&
                            !data.setReservoirHeadPattern(reservoir, HydraulicTimePatternMode::TimePattern, createUuidV7()) &&
                            !data.setJunctionDemandPattern(junction, 0, HydraulicTimePatternMode::TimePattern, createUuidV7()) &&
                            !data.setDemandPointDemandPattern(point, 0, HydraulicTimePatternMode::TimePattern, createUuidV7()) &&
                            events.isEmpty() && data.networkHydraulicDistribution().patterns_time.isEmpty(),
                            "invalid targets and missing references do not mutate the model");
    const QUuid head = data.addReservoirHeadPatternAndAssign(pattern, reservoir);
    pattern.id = QStringLiteral("Junction demand");
    const QUuid demand = data.addJunctionDemandPatternAndAssign(pattern, junction, 1);
    pattern.id = QStringLiteral("Point demand");
    const QUuid point_pattern = data.addDemandPointDemandPatternAndAssign(pattern, point, 1);
    pattern.id = QStringLiteral("Junction quality");
    const QUuid junction_quality = data.addNodeQualitySourcePatternAndAssign(pattern, junction);
    pattern.id = QStringLiteral("Reservoir quality");
    const QUuid reservoir_quality = data.addNodeQualitySourcePatternAndAssign(pattern, reservoir);
    pattern.id = QStringLiteral("Tank quality");
    const QUuid tank_quality = data.addNodeQualitySourcePatternAndAssign(pattern, tank);
    const bool created = !head.isNull() && !demand.isNull() && !point_pattern.isNull() &&
        !junction_quality.isNull() && !reservoir_quality.isNull() && !tank_quality.isNull();
    test_harness.expectTrue(created && events.size() == 6 && nodes_changed == 5 &&
                            points_changed == 1 && links_changed == 0,
                            "six atomic creations notify the correct asset families");
    if (!created || events.size() != 6) return;
    test_harness.expectTrue(data.reservoir(reservoir)->head_pattern_mode == HydraulicTimePatternMode::TimePattern &&
                            data.reservoir(reservoir)->head_pattern_uuid == head &&
                            data.junction(junction)->demands.at(1).pattern_uuid == demand &&
                            data.junction(junction)->demands.at(1).pattern_mode == HydraulicTimePatternMode::TimePattern &&
                            data.junction(junction)->demands.at(0).pattern_uuid.isNull() &&
                            data.demandPoint(point)->demands.at(1).pattern_uuid == point_pattern &&
                            data.demandPoint(point)->demands.at(1).pattern_mode == HydraulicTimePatternMode::TimePattern &&
                            data.demandPoint(point)->demands.at(0).pattern_uuid.isNull() &&
                            data.junction(junction)->quality_source.pattern_uuid == junction_quality &&
                            data.reservoir(reservoir)->quality_source.pattern_uuid == reservoir_quality &&
                            data.tank(tank)->quality_source.pattern_uuid == tank_quality,
                            "references and demand indices preserved");
    test_harness.expectTrue(data.setReservoirHeadPattern(reservoir, HydraulicTimePatternMode::Constant, {}) &&
                            data.setJunctionDemandPattern(junction, 1, HydraulicTimePatternMode::Constant, {}) &&
                            data.setDemandPointDemandPattern(point, 1, HydraulicTimePatternMode::Constant, {}) &&
                            events.size() == 9 && data.reservoir(reservoir)->head_pattern_uuid.isNull() &&
                            data.junction(junction)->demands.at(1).pattern_uuid.isNull() &&
                            data.demandPoint(point)->demands.at(1).pattern_uuid.isNull(),
                            "clearing mode and UUID is one transaction per asset");
    if (events.size() != 9) return;
    NetworkHydraulicDistribution staged = base;
    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    QString error;
    for (int index = 0; index < events.size(); ++index)
    {
        const QByteArray bytes = events.at(index);
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(bytes);
        const bool creating = index < 6;
        test_harness.expectTrue(event && event->edits.size() == (creating ? 2 : 1), "pattern edit transaction size");
        const bool prepared = HydraulicDraftEventAdapter::prepareWithMembership(bytes, staged, records, membership, &error);
        test_harness.expectTrue(prepared && records.size() == (creating ? 2 : 1) &&
                                membership.size() == (creating ? 1 : 0), "pattern transaction replay");
        if (!prepared) return;
    }
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
                            "pattern replay matches live model");
    for (int index = events.size() - 1; index >= 0; --index)
    {
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(events.at(index));
        if (!event) return;
        aowis::model::ModelEditTransaction inverse = *event;
        inverse.transactionId = createUuidV7();
        for (aowis::model::ModelEntityEdit &edit : inverse.edits)
            std::swap(edit.before, edit.after);
        const bool reverted = HydraulicDraftEventAdapter::prepareWithMembership(
            aowis::model::ModelEditTransactionCodec::encode(inverse), staged, records, membership, &error);
        test_harness.expectTrue(reverted, "pattern edit inverse replay");
        if (!reverted) return;
    }
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(base),
                            "pattern undo reconstructs original network exactly");
}

// A deletion must be refused if the library UUID is still used anywhere in
// the NetworkHydraulicDistribution model (including the network-root options).
void testHydraulicLibraryDeleteReferences()
{
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("HC025 references");
    HydraulicPipeMaterial material;
    material.uuid = createUuidV7();
    base.pipe_materials.append(material);
    HydraulicPatternTime pattern;
    pattern.uuid = createUuidV7();
    base.patterns_time.append(pattern);
    HydraulicCurveTankVolume tank_curve;
    tank_curve.uuid = createUuidV7();
    base.curves_tank_volume.append(tank_curve);
    HydraulicCurvePumpHead head_curve;
    head_curve.uuid = createUuidV7();
    base.curves_pump_head.append(head_curve);
    HydraulicCurvePumpEfficiency efficiency;
    efficiency.uuid = createUuidV7();
    base.curves_pump_efficiency.append(efficiency);
    HydraulicCurveValveHeadloss head_loss;
    head_loss.uuid = createUuidV7();
    base.curves_valve_headloss.append(head_loss);
    HydraulicCurveValveCharacteristic characteristic;
    characteristic.uuid = createUuidV7();
    base.curves_valve_characteristic.append(characteristic);
    HydraulicLinkPipe pipe;
    pipe.uuid = createUuidV7();
    pipe.material_uuid = material.uuid;
    base.links_pipes.append(pipe);
    HydraulicNodeTank tank;
    tank.uuid = createUuidV7();
    tank.volume_curve_uuid = tank_curve.uuid;
    base.nodes_tanks.append(tank);
    HydraulicLinkPump pump;
    pump.uuid = createUuidV7();
    pump.head_curve_uuid = head_curve.uuid;
    pump.efficiency_curve_uuid = efficiency.uuid;
    pump.speed_pattern_uuid = pattern.uuid;
    base.links_pumps.append(pump);
    HydraulicLinkValve valve;
    valve.uuid = createUuidV7();
    valve.head_loss_curve_uuid = head_loss.uuid;
    valve.characteristic_curve_uuid = characteristic.uuid;
    base.links_valves.append(valve);
    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(base, {});
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);
    const QByteArray unchanged = aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(base);
    const bool refused =
        !data.removePipeMaterial(material.uuid) &&
        !data.removePatternTime(pattern.uuid) &&
        !data.removeCurveTankVolume(tank_curve.uuid) &&
        !data.removeCurvePumpHead(head_curve.uuid) &&
        !data.removeCurvePumpEfficiency(efficiency.uuid) &&
        !data.removeCurveValveHeadloss(head_loss.uuid) &&
        !data.removeCurveValveCharacteristic(characteristic.uuid);
    test_harness.expectTrue(refused && events.isEmpty() &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()) == unchanged,
        "HC02.5 refuses all seven referenced library deletions without dirtying model");
    // Network-root references cannot yet be saved by HC-02, but they must
    // still prevent deletion of a pattern in HC-02.5.
    base.links_pumps.clear();
    base.options_hydraulic.default_demand_pattern_uuid = pattern.uuid;
    data.replaceNetworkHydraulicDistribution(base, {});
    data.setLogicalEditCaptureEnabled(true);
    test_harness.expectTrue(!data.removePatternTime(pattern.uuid) && events.isEmpty(),
                            "HC02.5 network-root default-demand pattern blocks deletion");
}

void testCapturedOperationsEnterDurableQueue()
{
    QTemporaryDir root;
    QString error;
    PersonalEditQueue queue;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    test_harness.expectTrue(queue.open(root.path(), repository, draft, &error),
                            "verified draft's local edit queue opens");
    HydraulicData data;
    bool persisted = true;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded, &data,
                     [&queue, &persisted](const QByteArray &event)
    {
        QString write_error;
        if (!queue.append(event, &write_error))
            persisted = false;
    });
    // Explicit test binding only: general editing remains capture-disabled.
    data.setLogicalEditCaptureEnabled(true);
    const QUuid junction = data.addJunction(coordinate(50.1, 8.4));
    test_harness.expectTrue(!junction.isNull() && data.setNodeId(junction, QStringLiteral("J-offline")),
                            "real editor operations produce queued events");
    test_harness.expectTrue(persisted && queue.pending().size() == 2,
                            "each operation is persisted synchronously before network access");
    const QList<PersonalEditQueue::Entry> written = queue.pending();
    queue.close();
    PersonalEditQueue recovered;
    test_harness.expectTrue(recovered.open(root.path(), repository, draft, &error),
                            "draft events survive editor teardown");
    const QList<PersonalEditQueue::Entry> events = recovered.pending();
    const bool exact_recovery = events.size() == 2 && written.size() == 2 &&
        events.at(0).encoded_transaction == written.at(0).encoded_transaction &&
        events.at(1).encoded_transaction == written.at(1).encoded_transaction;
    test_harness.expectTrue(exact_recovery,
                            "the original MODEL transaction bytes are recoverable after restart");
    // No acknowledgement: DVMDB has not yet saved the logical undo journal.
}


void testVerifiedDraftStageReplayAndAck()
{
    QTemporaryDir root;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("Draft Network");
    NetworkHydraulicDistribution live = base;
    HydraulicNetworkEditor editor(live);
    QString error;

    HydraulicEditTransactionCapture create(QStringLiteral("hydraulic.junction.create"));
    const QUuid junction = editor.addJunction(coordinate(50.1, 8.4));
    test_harness.expectTrue(!junction.isNull() && create.watchCreated(junction),
                            "draft stage test creates a junction");
    const std::optional<QByteArray> created = create.finish(live, &error);
    test_harness.expectTrue(created.has_value() && error.isEmpty(),
                            "first transaction captured with canonical MODEL codec");
    if (!created.has_value()) return;

    HydraulicEditTransactionCapture rename(QStringLiteral("hydraulic.junction.rename"));
    test_harness.expectTrue(rename.watch(live, junction), "capture before-image of junction");
    test_harness.expectTrue(editor.setNodeId(junction, QStringLiteral("J-local")),
                            "update the same junction while creation is not yet saved remotely");
    const std::optional<QByteArray> updated = rename.finish(live, &error);
    test_harness.expectTrue(updated.has_value() && error.isEmpty(),
                            "second transaction captured");
    if (!updated.has_value()) return;

    PersonalDraftEditStage stage;
    test_harness.expectTrue(stage.open(root.path(), repository, draft, base, {}, &error),
                            "open staging boundary against a verified remote candidate");
    test_harness.expectTrue(stage.append(*created, &error) && stage.append(*updated, &error),
                            "two events durably queued before remote submission");
    test_harness.expectTrue(stage.pendingCount() == 2 && stage.persistedNetwork().nodes_junctions.isEmpty(),
                            "server candidate remains unchanged while live model has pending edits");
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(stage.visibleNetwork()) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(live),
                            "local replay reaches the exact live edited network");

    NetworkHydraulicDistribution first_candidate;
    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    test_harness.expectTrue(stage.prepareOldest(first_candidate, records, membership, &error),
                            "prepare oldest event against server candidate rather than live model");
    test_harness.expectTrue(first_candidate.nodes_junctions.size() == 1 &&
                            first_candidate.nodes_junctions.first().id != QStringLiteral("J-local") &&
                            records.size() == 1 && membership.size() == 1 && membership.first().inserted,
                            "first Save proposes only the junction creation and membership");
    test_harness.expectTrue(!stage.acknowledgeOldest(*updated, &error) &&
                            stage.pendingCount() == 2,
                            "a confirmation for a newer transaction cannot delete the oldest event");

    // Simulated power cut after DVMDB has persisted the first transaction but
    // before the GUI deleted the locally durable event.
    stage.close();
    PersonalDraftEditStage recovered;
    test_harness.expectTrue(recovered.open(root.path(), repository, draft,
                                            first_candidate, *created, &error),
                            "authoritative journal tail allows recovery of a lost Save acknowledgement");
    test_harness.expectTrue(recovered.pendingCount() == 1 &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(recovered.visibleNetwork()) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(live),
                            "recovery drops only saved event and replays later pending edits");
    NetworkHydraulicDistribution second_candidate;
    test_harness.expectTrue(recovered.prepareOldest(second_candidate, records, membership, &error),
                            "prepare pending update from verified post-create candidate");
    test_harness.expectTrue(membership.isEmpty() && records.size() == 1 &&
                            !second_candidate.nodes_junctions.isEmpty() &&
                            second_candidate.nodes_junctions.first().id == QStringLiteral("J-local"),
                            "second Save is a property update without duplicate membership insertion");
    test_harness.expectTrue(recovered.acknowledgeOldest(*updated, &error) &&
                            recovered.pendingCount() == 0,
                            "confirmed second journal event advances remote candidate and empties local queue");
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(recovered.persistedNetwork()) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(live),
                            "verified and live models converge after both acknowledgements");
}

void testStructuralDraftRecoveryAcrossRestart()
{
    QTemporaryDir root;
    test_harness.expectTrue(root.isValid(), "structural draft queue storage exists");
    if (!root.isValid())
        return;

    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("structural-draft-restart");
    HydraulicData live;
    live.replaceNetworkHydraulicDistribution(base, {});
    QList<QByteArray> events;
    QString capture_error;
    QObject::connect(&live, &HydraulicData::signalLogicalEditRecorded, &live,
                     [&events](const QByteArray &event) { events.append(event); });
    QObject::connect(&live, &HydraulicData::signalLogicalEditCaptureFailed, &live,
                     [&capture_error](const QString &error) { capture_error = error; });
    live.setLogicalEditCaptureEnabled(true);

    const QUuid first = live.addJunction(coordinate(50.1, 8.4));
    const QUuid second = live.addJunction(coordinate(50.2, 8.5));
    const QUuid pipe = live.addPipe(first, second, {});
    const bool renamed = live.setNodeId(second, QStringLiteral("J-after-restart"));
    const bool deleted = live.deleteJunction(first);
    test_harness.expectTrue(!first.isNull() && !second.isNull() && !pipe.isNull() &&
                            renamed && deleted && capture_error.isEmpty() && events.size() == 5,
                            "five real editor operations capture creation, connection, update and cascade deletion");
    if (events.size() != 5 || !capture_error.isEmpty())
        return;

    PersonalDraftEditStage stage;
    QString error;
    test_harness.expectTrue(stage.open(root.path(), repository, draft, base, {}, &error),
                            "stage structural edits against empty verified network");
    if (!stage.isOpen())
        return;
    for (const QByteArray &event : events)
    {
        if (!stage.append(event, &error))
        {
            test_harness.expectTrue(false, "all captured structural edits must be durably queued");
            return;
        }
    }
    const QByteArray expected = aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(
        live.networkHydraulicDistribution());
    test_harness.expectTrue(stage.pendingCount() == 5 &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(
                                stage.visibleNetwork()) == expected,
                            "offline replay reproduces final network including cascade deletion");

    // Simulate two successful server Saves, with later local events still pending.
    NetworkHydraulicDistribution candidate;
    QList<PersonalWorkingCopyChange> changes;
    QList<HydraulicDraftMembershipEdit> membership;
    for (int index = 0; index < 2; ++index)
    {
        if (!stage.prepareOldest(candidate, changes, membership, &error))
        {
            test_harness.expectTrue(false, "prepare structural creation for remote Save");
            return;
        }
        test_harness.expectTrue(changes.size() == 1 && membership.size() == 1 &&
                                membership.first().inserted &&
                                membership.first().collection_index == 9,
                                "each created junction has one atomic membership insertion");
        if (!stage.acknowledgeOldest(events.at(index), &error))
        {
            test_harness.expectTrue(false, "acknowledge verified junction Save");
            return;
        }
    }
    test_harness.expectTrue(stage.pendingCount() == 3,
                            "only acknowledged events are removed before restart");
    const NetworkHydraulicDistribution verified_after_two = stage.persistedNetwork();
    stage.close();

    PersonalDraftEditStage restarted;
    test_harness.expectTrue(restarted.open(root.path(), repository, draft,
                                            verified_after_two, events.at(1), &error),
                            "restart replays pending pipe creation, rename and cascade removal");
    if (!restarted.isOpen())
        return;
    test_harness.expectTrue(restarted.pendingCount() == 3 &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(
                                restarted.visibleNetwork()) == expected,
                            "restart reconstructs identical complete network from persisted candidate and queue");
    if (!restarted.prepareOldest(candidate, changes, membership, &error))
    {
        test_harness.expectTrue(false, "prepare pipe creation after restart");
        return;
    }
    const QString first_reference = first.toString(QUuid::WithoutBraces);
    const QString second_reference = second.toString(QUuid::WithoutBraces);
    test_harness.expectTrue(changes.size() == 1 && changes.first().kind == 204 &&
                            changes.first().references.contains(first_reference) &&
                            changes.first().references.contains(second_reference) &&
                            membership.size() == 1 && membership.first().inserted &&
                            membership.first().collection_index == 12,
                            "pipe Save retains canonical endpoint references and atomic membership insertion");

    // Simulate DVMDB persisting the pipe and the process dying before the
    // local acknowledgement: only the exact journal-tail event can be retired.
    restarted.close();
    PersonalDraftEditStage recovered;
    test_harness.expectTrue(recovered.open(root.path(), repository, draft,
                                            candidate, events.at(2), &error),
                            "lost pipe acknowledgement is reconciled from authoritative journal tail");
    if (!recovered.isOpen())
        return;
    test_harness.expectTrue(recovered.pendingCount() == 2 &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(
                                recovered.visibleNetwork()) == expected,
                            "recovery retires only confirmed pipe event and retains later edits");
    if (!recovered.prepareOldest(candidate, changes, membership, &error))
    {
        test_harness.expectTrue(false, "prepare junction rename after restart");
        return;
    }
    test_harness.expectTrue(changes.size() == 1 && membership.isEmpty(),
                            "property-only Save does not mutate membership");
    if (!recovered.acknowledgeOldest(events.at(3), &error) ||
        !recovered.prepareOldest(candidate, changes, membership, &error))
    {
        test_harness.expectTrue(false, "prepare final cascade deletion");
        return;
    }
    int removals = 0;
    for (const HydraulicDraftMembershipEdit &entry : membership)
        if (!entry.inserted)
            ++removals;
    test_harness.expectTrue(changes.size() == 2 && membership.size() == 2 && removals == 2,
                            "cascading junction/pipe deletion sends two atomic membership removals");
    test_harness.expectTrue(recovered.acknowledgeOldest(events.at(4), &error) &&
                            recovered.pendingCount() == 0 &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(
                                recovered.persistedNetwork()) == expected,
                            "all five remote acknowledgements converge to exact live hydraulic model");
    const NetworkHydraulicDistribution authoritative_final = recovered.persistedNetwork();
    recovered.close();
    PersonalDraftEditStage final_reopen;
    test_harness.expectTrue(final_reopen.open(root.path(), repository, draft,
                                              authoritative_final, events.at(4), &error) &&
                            final_reopen.pendingCount() == 0 &&
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(
                                final_reopen.visibleNetwork()) == expected,
                            "second restart leaves no duplicates, ghost links or unsaved transactions");
}

void testPumpSimpleControlCaptureAndCascades()
{
    NetworkHydraulicDistribution initial;
    initial.uuid = createUuidV7();
    initial.id = QStringLiteral("HC02 controls");
    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(std::move(initial), {});
    const QUuid trigger = data.addJunction(coordinate(50.0, 8.0));
    const QUuid other = data.addJunction(coordinate(50.1, 8.1));
    const QUuid pump = data.addPump(trigger, other, coordinate(50.05, 8.05));
    test_harness.expectTrue(!trigger.isNull() && !other.isNull() && !pump.isNull(),
                            "HC02 creates a valid pump and trigger node");
    if (pump.isNull())
        return;
    NetworkHydraulicDistribution staged = data.networkHydraulicDistribution();
    QList<QByteArray> events;
    QString capture_error;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    QObject::connect(&data, &HydraulicData::signalLogicalEditCaptureFailed,
                     &data, [&capture_error](const QString &error) { capture_error = error; });
    data.setLogicalEditCaptureEnabled(true);

    const QUuid control_uuid = data.addPumpSimpleControl(
        pump, HydraulicControlSimpleType::LowLevel, trigger);
    test_harness.expectTrue(!control_uuid.isNull() && events.size() == 1,
                            "HC02 adding a pump control records one transaction");
    if (control_uuid.isNull() || events.size() != 1)
        return;
    const QByteArray control_id_bytes = control_uuid.toRfc4122();
    test_harness.expectTrue(control_id_bytes.size() == 16 &&
                            ((static_cast<unsigned char>(control_id_bytes.at(6)) >> 4) == 7),
                            "HC02 new pump controls use UUIDv7");
    const std::optional<aowis::model::ModelEditTransaction> added = decoded(events.last());
    test_harness.expectTrue(added.has_value() && added->edits.size() == 1 &&
                            added->edits.first().entityId == control_uuid &&
                            added->edits.first().entityType == QStringLiteral("HydraulicControlSimple") &&
                            !added->edits.first().before.has_value() &&
                            added->edits.first().after.has_value(),
                            "HC02 control creation captures the control, not its pump");

    HydraulicControlSimple changed = data.networkHydraulicDistribution().controls_simple.first();
    changed.id = QStringLiteral("C-modified");
    test_harness.expectTrue(data.setPumpSimpleControl(pump, changed) && events.size() == 2,
                            "HC02 control modification records a transaction");
    if (events.size() != 2) return;
    const std::optional<aowis::model::ModelEditTransaction> changed_tx = decoded(events.last());
    test_harness.expectTrue(changed_tx.has_value() && changed_tx->edits.size() == 1 &&
                            changed_tx->edits.first().entityId == control_uuid &&
                            changed_tx->edits.first().before.has_value() &&
                            changed_tx->edits.first().after.has_value(),
                            "HC02 control update records typed before/after images");
    test_harness.expectTrue(data.setPumpSimpleControl(pump, changed) && events.size() == 2,
                            "HC02 unchanged control does not create a spurious event");
    test_harness.expectTrue(data.removePumpSimpleControl(pump, control_uuid) && events.size() == 3,
                            "HC02 deleting control records one event");
    if (events.size() != 3) return;
    const std::optional<aowis::model::ModelEditTransaction> removed = decoded(events.last());
    test_harness.expectTrue(removed.has_value() && removed->edits.size() == 1 &&
                            removed->edits.first().entityId == control_uuid &&
                            removed->edits.first().before.has_value() &&
                            !removed->edits.first().after.has_value(),
                            "HC02 control deletion is reversible");

    const QUuid next_control = data.addPumpSimpleControl(
        pump, HydraulicControlSimpleType::HighLevel, trigger);
    const int before_pump_delete = events.size();
    test_harness.expectTrue(!next_control.isNull() && data.deletePump(pump) &&
                            events.size() == before_pump_delete + 1 &&
                            data.networkHydraulicDistribution().controls_simple.isEmpty(),
                            "HC02 pump deletion cascades to its controls in one transaction");
    if (events.size() != before_pump_delete + 1) return;
    const std::optional<aowis::model::ModelEditTransaction> deleted_pump = decoded(events.last());
    bool pump_removed = false;
    bool control_removed = false;
    if (deleted_pump.has_value())
    {
        for (const aowis::model::ModelEntityEdit &edit : deleted_pump->edits)
        {
            if (edit.entityId == pump)
                pump_removed = edit.before.has_value() && !edit.after.has_value();
            if (edit.entityId == next_control)
                control_removed = edit.before.has_value() && !edit.after.has_value();
        }
    }
    test_harness.expectTrue(deleted_pump.has_value() && deleted_pump->edits.size() == 2 &&
                            pump_removed && control_removed,
                            "HC02 pump and dependent control share one logical transaction");

    const QUuid second_pump = data.addPump(trigger, other, coordinate(50.05, 8.05));
    const QUuid triggered_control = data.addPumpSimpleControl(
        second_pump, HydraulicControlSimpleType::LowLevel, trigger);
    const int before_node_delete = events.size();
    test_harness.expectTrue(!second_pump.isNull() && !triggered_control.isNull() &&
                            data.deleteJunction(trigger) &&
                            events.size() == before_node_delete + 1 &&
                            data.networkHydraulicDistribution().controls_simple.isEmpty() &&
                            data.networkHydraulicDistribution().links_pumps.isEmpty(),
                            "HC02 node deletion cascades pump and control together");
    if (events.size() != before_node_delete + 1) return;
    const std::optional<aowis::model::ModelEditTransaction> deleted_node = decoded(events.last());
    test_harness.expectTrue(deleted_node.has_value() && deleted_node->edits.size() == 3,
                            "HC02 node cascade contains node, pump and simple control");

    // Replay every captured operation against a separate canonical stage,
    // including membership inserts/removals and the dependent control cascades.
    bool replay_successful = true;
    QString replay_error;
    for (const QByteArray &bytes : events)
    {
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        if (!HydraulicDraftEventAdapter::prepareWithMembership(
                bytes, staged, records, membership, &replay_error))
        {
            replay_successful = false;
            break;
        }
    }
    const QByteArray replay_message =
        (QStringLiteral("HC02 replay of control edits succeeds: ") + replay_error).toUtf8();
    test_harness.expectTrue(replay_successful, replay_message.constData());
    if (replay_successful)
        test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                                aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(
                                    data.networkHydraulicDistribution()),
                                "HC02 control, pump and node cascades replay to exact MODEL bytes");
    test_harness.expectTrue(capture_error.isEmpty() && data.logicalEditCaptureEnabled(),
                            "HC02 controls never silently disable capture");
}

// A rule's premises and THEN/ELSE actions can reference different hydraulic
// entities. Deleting a referenced link or a node with connected links must
// remove the *entire* dependent rule in the same persisted MODEL event.
void testRuleControlDeletionCascades()
{
    for (int scenario = 0; scenario < 6; ++scenario)
    {
        NetworkHydraulicDistribution baseline;
        baseline.uuid = createUuidV7();
        baseline.id = QStringLiteral("HC02-rule-cascade");
        HydraulicNetworkEditor seed(baseline);
        const QUuid first = scenario == 4 ? seed.addReservoir(coordinate(50.0, 8.0))
            : scenario == 5 ? seed.addTank(coordinate(50.0, 8.0))
            : seed.addJunction(coordinate(50.0, 8.0));
        const QUuid second = seed.addJunction(coordinate(50.1, 8.1));
        const QUuid stable_a = seed.addJunction(coordinate(50.2, 8.2));
        const QUuid stable_b = seed.addJunction(coordinate(50.3, 8.3));
        const QUuid stable_link = seed.addPipe(stable_a, stable_b, {});
        const QUuid target_link = scenario == 1
            ? seed.addPump(first, second, coordinate(50.05, 8.05))
            : scenario == 2
                ? seed.addValve(first, second, coordinate(50.05, 8.05))
                : seed.addPipe(first, second, {});
        test_harness.expectTrue(!first.isNull() && !target_link.isNull() &&
                                !stable_link.isNull(),
                                "HC02 rule cascade fixture has valid nodes and links");
        if (target_link.isNull() || stable_link.isNull()) continue;

        HydraulicControlRulePremise time_premise;
        time_premise.object = HydraulicControlRuleObject::System;
        time_premise.variable = HydraulicControlRuleVariable::Time;
        time_premise.elapsed_time_s = 3600;
        HydraulicControlRulePremise link_premise;
        link_premise.object = HydraulicControlRuleObject::Link;
        link_premise.object_uuid = target_link;
        link_premise.variable = HydraulicControlRuleVariable::Flow;
        link_premise.flow_m3_per_h = 1.0;
        HydraulicControlRulePremise node_premise;
        node_premise.object = HydraulicControlRuleObject::Node;
        node_premise.object_uuid = first;
        node_premise.variable = HydraulicControlRuleVariable::Pressure;
        node_premise.pressure_head_m = 1.0;
        HydraulicControlRulePremise stable_premise = node_premise;
        stable_premise.object_uuid = stable_a;

        HydraulicControlRuleAction target_action;
        target_action.link_uuid = target_link;
        target_action.status = HydraulicControlRuleStatus::Open;
        HydraulicControlRuleAction stable_action;
        stable_action.link_uuid = stable_link;
        stable_action.status = HydraulicControlRuleStatus::Open;

        HydraulicControlRule then_rule;
        then_rule.id = QStringLiteral("then");
        then_rule.uuid = createUuidV7();
        then_rule.premises.append(time_premise);
        then_rule.actions_then.append(target_action);
        HydraulicControlRule else_rule;
        else_rule.id = QStringLiteral("else");
        else_rule.uuid = createUuidV7();
        else_rule.premises.append(time_premise);
        else_rule.actions_then.append(stable_action);
        else_rule.actions_else.append(target_action);
        HydraulicControlRule link_rule;
        link_rule.id = QStringLiteral("link-premise");
        link_rule.uuid = createUuidV7();
        link_rule.premises.append(link_premise);
        link_rule.actions_then.append(stable_action);
        HydraulicControlRule node_rule;
        node_rule.id = QStringLiteral("node-premise");
        node_rule.uuid = createUuidV7();
        node_rule.premises.append(node_premise);
        node_rule.actions_then.append(stable_action);
        HydraulicControlRule unrelated_rule;
        unrelated_rule.id = QStringLiteral("unrelated");
        unrelated_rule.uuid = createUuidV7();
        unrelated_rule.premises.append(stable_premise);
        unrelated_rule.actions_then.append(stable_action);
        baseline.controls_rules = {then_rule, else_rule, link_rule, node_rule, unrelated_rule};

        HydraulicData data;
        data.replaceNetworkHydraulicDistribution(baseline, {});
        NetworkHydraulicDistribution staged = baseline;
        QList<QByteArray> events;
        QString capture_error;
        QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                         &data, [&events](const QByteArray &bytes) { events.append(bytes); });
        QObject::connect(&data, &HydraulicData::signalLogicalEditCaptureFailed,
                         &data, [&capture_error](const QString &message) { capture_error = message; });
        data.setLogicalEditCaptureEnabled(true);
        const bool is_node = scenario >= 3;
        const bool deleted = scenario == 0 ? data.deletePipe(target_link)
            : scenario == 1 ? data.deletePump(target_link)
            : scenario == 2 ? data.deleteValve(target_link)
            : scenario == 3 ? data.deleteJunction(first)
            : scenario == 4 ? data.deleteReservoir(first)
            : data.deleteTank(first);
        const int expected_rule_count = is_node ? 1 : 2;
        test_harness.expectTrue(deleted && events.size() == 1 &&
                                data.networkHydraulicDistribution().controls_rules.size() == expected_rule_count,
                                "HC02 rule cascade deletion emits exactly one transaction");
        if (!deleted || events.size() != 1) continue;
        bool unrelated_kept = false;
        bool node_rule_kept = false;
        for (const HydraulicControlRule &rule : data.networkHydraulicDistribution().controls_rules)
        {
            unrelated_kept = unrelated_kept || rule.uuid == unrelated_rule.uuid;
            node_rule_kept = node_rule_kept || rule.uuid == node_rule.uuid;
        }
        test_harness.expectTrue(unrelated_kept && node_rule_kept == !is_node,
                                "HC02 rule cascade retains only independent rules");
        const std::optional<aowis::model::ModelEditTransaction> transaction = decoded(events.first());
        bool removed_then = false;
        bool removed_else = false;
        bool removed_premise = false;
        bool removed_node_premise = false;
        if (transaction.has_value())
        {
            for (const aowis::model::ModelEntityEdit &edit : transaction->edits)
            {
                if (edit.entityId == then_rule.uuid)
                    removed_then = edit.before.has_value() && !edit.after.has_value();
                if (edit.entityId == else_rule.uuid)
                    removed_else = edit.before.has_value() && !edit.after.has_value();
                if (edit.entityId == link_rule.uuid)
                    removed_premise = edit.before.has_value() && !edit.after.has_value();
                if (edit.entityId == node_rule.uuid)
                    removed_node_premise = edit.before.has_value() && !edit.after.has_value();
            }
        }
        test_harness.expectTrue(transaction.has_value() &&
                                transaction->edits.size() == (is_node ? 6 : 4) &&
                                removed_then && removed_else && removed_premise &&
                                removed_node_premise == is_node,
                                "HC02 rule dependencies and their owner are removed atomically");
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        QString error;
        const bool replayed = HydraulicDraftEventAdapter::prepareWithMembership(
            events.first(), staged, records, membership, &error);
        const QByteArray message = (QStringLiteral("HC02 rule cascade replays: ") + error).toUtf8();
        test_harness.expectTrue(replayed, message.constData());
        if (replayed)
            test_harness.expectTrue(
                aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()) &&
                membership.size() == (is_node ? 6 : 4) &&
                records.size() == (is_node ? 6 : 4),
                "HC02 rule cascade replays with exact membership and canonical images");
        test_harness.expectTrue(capture_error.isEmpty() && data.logicalEditCaptureEnabled(),
                                "HC02 dependent rule removal does not disable edit capture");
    }
}

// Rejoining a split pipe removes the second link UUID. The GUI must watch
// dependent controls before the mutation; otherwise the model can change
// without matching DVMDB draft events and/or retain dangling references.
void testPipeRejoinCapturesControlCascades()
{
    NetworkHydraulicDistribution baseline;
    baseline.uuid = createUuidV7();
    baseline.id = QStringLiteral("HC02 pipe rejoin dependencies");
    HydraulicNetworkEditor seed(baseline);
    const QUuid first_node = seed.addJunction(coordinate(50.00, 8.00));
    const QUuid joining_node = seed.addJunction(coordinate(50.01, 8.01));
    const QUuid last_node = seed.addJunction(coordinate(50.02, 8.02));
    QList<CoordinateWGS84> vertices;
    vertices.append(coordinate(50.01, 8.01));
    const QUuid first_pipe = seed.addPipe(first_node, last_node, vertices);
    const QUuid second_pipe = seed.splitPipeAtVertex(first_pipe, 0, joining_node);
    const QUuid demand = seed.addDemandPoint(coordinate(50.015, 8.015));
    const bool attached = seed.attachDemandPointToPipe(demand, second_pipe, 0.5);
    test_harness.expectTrue(!first_pipe.isNull() && !second_pipe.isNull() &&
                            !demand.isNull() && attached,
                            "HC02 pipe rejoin fixture includes two pipes and an attached demand point");
    if (first_pipe.isNull() || second_pipe.isNull() || !attached)
        return;

    HydraulicControlSimple target_control;
    target_control.uuid = createUuidV7();
    target_control.id = QStringLiteral("dependent-control");
    target_control.link_uuid = second_pipe;
    target_control.trigger_node_uuid = first_node;
    baseline.controls_simple.append(target_control);

    HydraulicControlRulePremise premise;
    premise.object = HydraulicControlRuleObject::System;
    premise.variable = HydraulicControlRuleVariable::Time;
    premise.elapsed_time_s = 3600;
    HydraulicControlRulePremise link_premise;
    link_premise.object = HydraulicControlRuleObject::Link;
    link_premise.object_uuid = second_pipe;
    link_premise.variable = HydraulicControlRuleVariable::Flow;
    link_premise.flow_m3_per_h = 1.0;
    HydraulicControlRuleAction affected_action;
    affected_action.link_uuid = second_pipe;
    affected_action.status = HydraulicControlRuleStatus::Open;
    HydraulicControlRuleAction independent_action;
    independent_action.link_uuid = first_pipe;
    independent_action.status = HydraulicControlRuleStatus::Open;

    HydraulicControlRule then_rule;
    then_rule.uuid = createUuidV7();
    then_rule.id = QStringLiteral("dependent-then");
    then_rule.premises.append(premise);
    then_rule.actions_then.append(affected_action);
    HydraulicControlRule else_rule;
    else_rule.uuid = createUuidV7();
    else_rule.id = QStringLiteral("dependent-else");
    else_rule.premises.append(premise);
    else_rule.actions_then.append(independent_action);
    else_rule.actions_else.append(affected_action);
    HydraulicControlRule premise_rule;
    premise_rule.uuid = createUuidV7();
    premise_rule.id = QStringLiteral("dependent-premise");
    premise_rule.premises.append(link_premise);
    premise_rule.actions_then.append(independent_action);
    HydraulicControlRule independent_rule;
    independent_rule.uuid = createUuidV7();
    independent_rule.id = QStringLiteral("independent-rule");
    independent_rule.premises.append(premise);
    independent_rule.actions_then.append(independent_action);
    baseline.controls_rules = {then_rule, else_rule, premise_rule, independent_rule};

    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(baseline, {});
    NetworkHydraulicDistribution staged = baseline;
    QList<QByteArray> events;
    QString capture_error;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    QObject::connect(&data, &HydraulicData::signalLogicalEditCaptureFailed,
                     &data, [&capture_error](const QString &error) { capture_error = error; });
    data.setLogicalEditCaptureEnabled(true);
    test_harness.expectTrue(!data.undoPipeSplit(first_pipe, createUuidV7(), joining_node) &&
                            events.isEmpty(),
                            "HC02 rejected pipe rejoin does not produce a logical transaction");
    const bool joined = data.undoPipeSplit(first_pipe, second_pipe, joining_node);
    test_harness.expectTrue(joined && events.size() == 1 &&
                            data.networkHydraulicDistribution().controls_simple.isEmpty() &&
                            data.networkHydraulicDistribution().controls_rules.size() == 1 &&
                            data.networkHydraulicDistribution().controls_rules.first().uuid == independent_rule.uuid &&
                            data.networkHydraulicDistribution().links_pipes.size() == 1 &&
                            data.networkHydraulicDistribution().demand_points.first().attachment.pipe_uuid == first_pipe,
                            "HC02 rejoin removes dependent controls and preserves independent rules and demand");
    if (!joined || events.size() != 1)
        return;
    const std::optional<aowis::model::ModelEditTransaction> tx = decoded(events.first());
    bool second_removed = false;
    bool simple_removed = false;
    bool then_removed = false;
    bool else_removed = false;
    bool premise_removed = false;
    bool first_updated = false;
    bool demand_updated = false;
    if (tx.has_value())
    {
        for (const aowis::model::ModelEntityEdit &edit : tx->edits)
        {
            const bool removed = edit.before.has_value() && !edit.after.has_value();
            const bool updated = edit.before.has_value() && edit.after.has_value() &&
                                 edit.before != edit.after;
            if (edit.entityId == second_pipe) second_removed = removed;
            if (edit.entityId == target_control.uuid) simple_removed = removed;
            if (edit.entityId == then_rule.uuid) then_removed = removed;
            if (edit.entityId == else_rule.uuid) else_removed = removed;
            if (edit.entityId == premise_rule.uuid) premise_removed = removed;
            if (edit.entityId == first_pipe) first_updated = updated;
            if (edit.entityId == demand) demand_updated = updated;
        }
    }
    test_harness.expectTrue(tx.has_value() && tx->edits.size() == 7 &&
                            second_removed && simple_removed && then_removed &&
                            else_removed && premise_removed && first_updated && demand_updated,
                            "HC02 rejoin captures five removals and two before/after updates atomically");
    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    QString error;
    const bool replayed = HydraulicDraftEventAdapter::prepareWithMembership(
        events.first(), staged, records, membership, &error);
    const QByteArray replay_message =
        (QStringLiteral("HC02 pipe rejoin replay: ") + error).toUtf8();
    test_harness.expectTrue(replayed, replay_message.constData());
    if (replayed)
    {
        int deletions = 0;
        for (const HydraulicDraftMembershipEdit &entry : membership)
        {
            if (!entry.inserted) ++deletions;
        }
        test_harness.expectTrue(records.size() == 7 && membership.size() == 5 &&
                                deletions == 5 &&
                                aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
                                aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(
                                    data.networkHydraulicDistribution()),
                                "HC02 rejoin reconstructs exact canonical network and membership removals");
    }
    test_harness.expectTrue(capture_error.isEmpty() && data.logicalEditCaptureEnabled(),
                            "HC02 pipe rejoin retains an active, error-free edit capture");
}

void testRuleControlCrud()
{
    NetworkHydraulicDistribution baseline;
    baseline.uuid = createUuidV7();
    baseline.id = QStringLiteral("HC02 rule editing");
    HydraulicNodeJunction node_from;
    node_from.uuid = createUuidV7();
    node_from.id = QStringLiteral("J1");
    node_from.coordinate_wgs84 = coordinate(50.0, 8.0);
    HydraulicNodeJunction node_to;
    node_to.uuid = createUuidV7();
    node_to.id = QStringLiteral("J2");
    node_to.coordinate_wgs84 = coordinate(50.1, 8.1);
    HydraulicLinkPipe pipe;
    pipe.uuid = createUuidV7();
    pipe.id = QStringLiteral("P1");
    pipe.node_uuid_from = node_from.uuid;
    pipe.node_uuid_to = node_to.uuid;
    baseline.nodes_junctions = {node_from, node_to};
    baseline.links_pipes = {pipe};

    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(baseline, {});
    NetworkHydraulicDistribution staged = baseline;
    QList<QByteArray> events;
    QString capture_error;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    QObject::connect(&data, &HydraulicData::signalLogicalEditCaptureFailed,
                     &data, [&capture_error](const QString &error) { capture_error = error; });
    data.setLogicalEditCaptureEnabled(true);

    HydraulicControlRulePremise premise;
    premise.object = HydraulicControlRuleObject::Node;
    premise.object_uuid = node_from.uuid;
    premise.variable = HydraulicControlRuleVariable::Pressure;
    premise.comparison = HydraulicControlRuleOperator::Below;
    premise.pressure_head_m = 12.5;
    HydraulicControlRuleAction action;
    action.link_uuid = pipe.uuid;
    action.status = HydraulicControlRuleStatus::Open;
    HydraulicControlRule rule;
    rule.id = QStringLiteral("R1");
    rule.premises.append(premise);
    rule.actions_then.append(action);

    HydraulicControlRule invalid_rule = rule;
    invalid_rule.premises[0].object_uuid = pipe.uuid;
    test_harness.expectTrue(data.addRuleControl(invalid_rule).isNull() && events.isEmpty(),
                            "HC02 rules reject a link UUID used as a node premise");
    invalid_rule = rule;
    invalid_rule.actions_then[0].link_uuid = node_from.uuid;
    test_harness.expectTrue(data.addRuleControl(invalid_rule).isNull() && events.isEmpty(),
                            "HC02 rules reject node UUID used as link action");
    invalid_rule = rule;
    invalid_rule.actions_then[0].link_uuid = createUuidV7();
    test_harness.expectTrue(data.addRuleControl(invalid_rule).isNull() && events.isEmpty(),
                            "HC02 rules reject missing action links");
    invalid_rule = rule;
    invalid_rule.premises.clear();
    test_harness.expectTrue(data.addRuleControl(invalid_rule).isNull() && events.isEmpty(),
                            "HC02 rules reject missing premises");
    invalid_rule = rule;
    invalid_rule.actions_then.clear();
    test_harness.expectTrue(data.addRuleControl(invalid_rule).isNull() && events.isEmpty(),
                            "HC02 rules reject missing THEN actions");
    const QUuid rule_uuid = data.addRuleControl(rule);
    test_harness.expectTrue(!rule_uuid.isNull() &&
                            (rule_uuid.toRfc4122().at(6) & 0xf0) == 0x70 && events.size() == 1 &&
                            data.networkHydraulicDistribution().controls_rules.size() == 1,
                            "HC02 creates a rule with a captured UUIDv7 identity");
    if (rule_uuid.isNull() || events.size() != 1)
        return;
    rule.uuid = rule_uuid;
    test_harness.expectTrue(data.updateRuleControl(rule) && events.size() == 1,
                            "HC02 unchanged rule produces no event");
    rule.priority = 2.5;
    rule.actions_else.append(action);
    test_harness.expectTrue(data.updateRuleControl(rule) && events.size() == 2,
                            "HC02 updates rule priority and branches");
    invalid_rule = rule;
    invalid_rule.premises[0].object_uuid = createUuidV7();
    test_harness.expectTrue(!data.updateRuleControl(invalid_rule) && events.size() == 2,
                            "HC02 rejected rule update does not produce an event");
    test_harness.expectTrue(!data.removeRuleControl(node_from.uuid) && events.size() == 2,
                            "HC02 refuses deleting an entity of another collection");
    test_harness.expectTrue(data.removeRuleControl(rule_uuid) && events.size() == 3 &&
                            data.networkHydraulicDistribution().controls_rules.isEmpty(),
                            "HC02 deletes a rule with one durable event");
    if (events.size() != 3)
        return;

    const bool expected_inserted[] = {true, false, false};
    for (int index = 0; index < events.size(); ++index)
    {
        QString error;
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        const bool replayed = HydraulicDraftEventAdapter::prepareWithMembership(
            events.at(index), staged, records, membership, &error);
        const std::optional<aowis::model::ModelEditTransaction> tx = decoded(events.at(index));
        const bool correct_images = tx.has_value() && tx->edits.size() == 1 &&
            tx->edits.first().entityId == rule_uuid &&
            tx->edits.first().before.has_value() == (index >= 1) &&
            tx->edits.first().after.has_value() == (index < 2);
        const bool membership_expected = index != 1;
        const bool correct_membership = membership_expected ?
            (membership.size() == 1 && membership.first().kind == 217 &&
             membership.first().inserted == expected_inserted[index]) : membership.isEmpty();
        const QByteArray message = QStringLiteral("HC02 rule replay event %1: %2")
            .arg(index).arg(error).toUtf8();
        test_harness.expectTrue(replayed && correct_images && correct_membership &&
                                records.size() == 1, message.constData());
        if (!replayed) return;
    }
    test_harness.expectTrue(
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged) ==
            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()) &&
        capture_error.isEmpty() && data.logicalEditCaptureEnabled(),
        "HC02 rule create/update/delete replays to exact canonical network");
}


// MODEL A3: EPANET [LABELS] arrive as map annotations next to the network.
// HydraulicData keeps them with that network only, and INP export frees an
// annotation whose anchor node was deleted (at its stored position) while
// every other anchor keeps following its node.
// One History item per annotation editing session: every keystroke changes
// the live annotation at once, but ONE MODEL event is recorded at the end.
void testMapAnnotationEditSessionIsOneEvent()
{
    NetworkHydraulicDistribution network;
    network.uuid = createUuidV7();
    network.id = QStringLiteral("Annotation sessions");
    HydraulicNodeJunction junction;
    junction.id = QStringLiteral("J1");
    junction.uuid = createUuidV7();
    junction.coordinate_wgs84 = coordinate(50.0, 8.0);
    network.nodes_junctions.append(junction);
    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(network, {});
    data.setLogicalEditCaptureEnabled(true);
    // Every recorded event goes through the durable stage, as in the GUI. Its
    // annotations must always equal the recorded (not the live) ones: the
    // editor guard compares them while a session is open.
    QTemporaryDir directory;
    PersonalDraftEditStage stage;
    QString stage_error;
    test_harness.expectTrue(directory.isValid() && stage.open(directory.path(), createUuidV7(),
        createUuidV7(), network, {}, &stage_error), "fixture: durable annotation stage");
    bool staged = true;
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
        &data, [&events, &stage, &stage_error, &staged](const QByteArray &event)
    {
        events.append(event);
        staged = stage.append(event, &stage_error) && staged;
    });
    const std::function<bool()> consistent = [&data, &stage, &staged]()
    {
        const QList<MapAnnotation> recorded = data.recordedMapAnnotations();
        const QList<MapAnnotation> &held = stage.visibleAnnotations();
        if (!staged || recorded.size() != held.size())
            return false;
        for (qsizetype index = 0; index < recorded.size(); ++index)
            if (aowis::model::ModelCodec<MapAnnotation>::encode(recorded.at(index)) !=
                aowis::model::ModelCodec<MapAnnotation>::encode(held.at(index)))
                return false;
        return true;
    };
    int notifications = 0;
    QObject::connect(&data, &HydraulicData::signalMapAnnotationsChanged,
        &data, [&notifications] { ++notifications; });
    const std::function<bool(const QUuid &, const QString &)> type =
        [&data](const QUuid &uuid, const QString &text)
    {
        std::optional<MapAnnotation> value = data.mapAnnotation(uuid);
        if (!value)
            return false;
        value->text = text;
        return data.updateMapAnnotation(*value);
    };
    const std::function<bool(const QByteArray &, const QString &, const std::optional<MapAnnotation> &,
                             const std::optional<MapAnnotation> &)> recorded =
        [](const QByteArray &bytes, const QString &operation,
           const std::optional<MapAnnotation> &before, const std::optional<MapAnnotation> &after)
    {
        const std::optional<aowis::model::ModelEditTransaction> event = decoded(bytes);
        if (!event || event->operation != operation || event->edits.size() != 1)
            return false;
        const aowis::model::ModelEntityEdit &edit = event->edits.first();
        const std::optional<QByteArray> want_before = before
            ? std::optional<QByteArray>(aowis::model::ModelCodec<MapAnnotation>::encode(*before))
            : std::nullopt;
        const std::optional<QByteArray> want_after = after
            ? std::optional<QByteArray>(aowis::model::ModelCodec<MapAnnotation>::encode(*after))
            : std::nullopt;
        return edit.entityType == QStringLiteral("map.annotation") && edit.ownerLayerId &&
               edit.before == want_before && edit.after == want_after;
    };

    // A creation joins the session, and so does the typing after it.
    QUuid uuid;
    data.beginMapAnnotationEdit(QUuid());
    test_harness.expectTrue(data.mapAnnotationEditOpen() &&
        data.createMapAnnotation(QStringLiteral("H"), coordinate(50.001, 8.001), &uuid) &&
        events.isEmpty() && data.mapAnnotation(uuid).has_value(),
        "a creation in an editing session is live but not yet recorded");
    const int notified = notifications;
    test_harness.expectTrue(type(uuid, QStringLiteral("He")) && type(uuid, QStringLiteral("Hel")) &&
        type(uuid, QStringLiteral("Hello")) && events.isEmpty() &&
        notifications == notified + 3 && data.mapAnnotation(uuid)->text == QStringLiteral("Hello") &&
        data.mapAnnotations().size() == 1 && data.recordedMapAnnotations().isEmpty() &&
        consistent(),
        "typing in a session updates the live annotation without recording events");
    test_harness.expectTrue(data.finishMapAnnotationEdit() && !data.mapAnnotationEditOpen() &&
        events.size() == 1 &&
        recorded(events.last(), QStringLiteral("map.annotation.create"), std::nullopt,
                 data.mapAnnotation(uuid)) && consistent(),
        "a creation and its typing are ONE create event with the final text");

    // An existing annotation: one update from the state at begin to the end.
    const MapAnnotation start = *data.mapAnnotation(uuid);
    data.beginMapAnnotationEdit(uuid);
    data.beginMapAnnotationEdit(uuid); // begin again: same session
    MapAnnotation styled = *data.mapAnnotation(uuid);
    styled.style.show_background = !styled.style.show_background;
    test_harness.expectTrue(type(uuid, QStringLiteral("Hello w")) &&
        type(uuid, QStringLiteral("Hello world")) &&
        data.updateMapAnnotation([&] { MapAnnotation next = *data.mapAnnotation(uuid);
            next.style = styled.style; return next; }()) &&
        events.size() == 1 && data.recordedMapAnnotations().first().text == start.text &&
        consistent() && data.finishMapAnnotationEdit() && events.size() == 2 && consistent() &&
        recorded(events.last(), QStringLiteral("map.annotation.update"), start,
                 data.mapAnnotation(uuid)),
        "an editing session of an existing annotation is ONE update event");
    test_harness.expectTrue(data.finishMapAnnotationEdit() && events.size() == 2,
        "finishing without an open session records nothing");

    // Typed and typed back: nothing changed, nothing recorded.
    const QString settled = data.mapAnnotation(uuid)->text;
    data.beginMapAnnotationEdit(uuid);
    test_harness.expectTrue(type(uuid, QStringLiteral("Temporary")) && type(uuid, settled) &&
        consistent() && data.finishMapAnnotationEdit() && events.size() == 2 && consistent(),
        "an editing session that ends unchanged records no event");

    // Another annotation edit records the open session first, in order.
    data.beginMapAnnotationEdit(uuid);
    const MapAnnotation before_other = *data.mapAnnotation(uuid);
    QUuid other;
    test_harness.expectTrue(type(uuid, QStringLiteral("Session text")) &&
        data.createMapAnnotation(QStringLiteral("Other"), coordinate(50.002, 8.002), &other) &&
        !data.mapAnnotationEditOpen() && events.size() == 4 &&
        recorded(events.at(2), QStringLiteral("map.annotation.update"), before_other,
                 data.mapAnnotation(uuid)) &&
        recorded(events.at(3), QStringLiteral("map.annotation.create"), std::nullopt,
                 data.mapAnnotation(other)) && consistent(),
        "another annotation edit finished the open session first");

    // So does a hydraulic edit.
    data.beginMapAnnotationEdit(uuid);
    test_harness.expectTrue(type(uuid, QStringLiteral("Before node move")) &&
        data.setNodeCoordinate(junction.uuid, coordinate(50.0003, 8.0003)) &&
        !data.mapAnnotationEditOpen() && events.size() == 6 &&
        decoded(events.at(4)) && decoded(events.at(4))->edits.first().entityId == uuid &&
        decoded(events.at(5)) && decoded(events.at(5))->edits.first().entityId == junction.uuid &&
        consistent(),
        "a hydraulic edit finished the open session first");

    // Deleting in the session records only the deletion, from the state the
    // session began with.
    const MapAnnotation recorded_state = *data.mapAnnotation(uuid);
    data.beginMapAnnotationEdit(uuid);
    test_harness.expectTrue(type(uuid, QStringLiteral("Doomed")) &&
        data.deleteMapAnnotation(uuid) && !data.mapAnnotation(uuid) &&
        !data.mapAnnotationEditOpen() && events.size() == 7 &&
        recorded(events.last(), QStringLiteral("map.annotation.delete"), recorded_state,
                 std::nullopt) && consistent(),
        "a deletion in a session is ONE delete event from the recorded state");

    // Created and deleted in one session: nothing recorded.
    QUuid transient;
    data.beginMapAnnotationEdit(QUuid());
    test_harness.expectTrue(
        data.createMapAnnotation(QStringLiteral("Gone"), coordinate(50.003, 8.003), &transient) &&
        type(transient, QStringLiteral("Gone soon")) && data.deleteMapAnnotation(transient) &&
        !data.mapAnnotation(transient) && !data.mapAnnotationEditOpen() && events.size() == 7 &&
        consistent(),
        "an annotation created and deleted in one session records nothing");
    // A session begun for a creation that never happens records nothing.
    data.beginMapAnnotationEdit(QUuid());
    test_harness.expectTrue(data.finishMapAnnotationEdit() && events.size() == 7,
        "an empty creation session records nothing");

    // Ending edit capture records the open session first.
    data.beginMapAnnotationEdit(other);
    test_harness.expectTrue(type(other, QStringLiteral("Closing")) && events.size() == 7,
        "fixture: the session is open");
    data.setLogicalEditCaptureEnabled(false);
    test_harness.expectTrue(!data.logicalEditCaptureEnabled() && !data.mapAnnotationEditOpen() &&
        events.size() == 8 && decoded(events.last()) &&
        decoded(events.last())->edits.first().entityId == other && consistent(),
        "ending edit capture recorded the open session");
    data.beginMapAnnotationEdit(other);
    test_harness.expectTrue(!data.mapAnnotationEditOpen(),
        "a session cannot begin without edit capture");

    // A hydraulic deletion that detaches the annotation being edited: the
    // session is recorded first, and the detachment starts from its result.
    data.setLogicalEditCaptureEnabled(true);
    MapAnnotation anchored;
    anchored.anchor = MapAnnotationAnchor{junction.uuid, QStringLiteral("HydraulicNodeJunction")};
    test_harness.expectTrue(MapAnnotationPosition::place(data.networkHydraulicDistribution(),
        anchored, coordinate(50.0006, 8.0006)), "fixture: anchored placement");
    QUuid attached;
    test_harness.expectTrue(data.createMapAnnotation(QStringLiteral("Attached"),
        coordinate(50.0006, 8.0006), &attached, MapAnnotationStyle(), anchored.anchor) &&
        events.size() == 9, "fixture: anchored annotation created");
    data.beginMapAnnotationEdit(attached);
    test_harness.expectTrue(type(attached, QStringLiteral("Attached, renamed")) &&
        data.deleteJunction(junction.uuid) && !data.mapAnnotationEditOpen() &&
        events.size() == 11, "a detaching deletion did not record the session first");
    const std::optional<aowis::model::ModelEditTransaction> session = decoded(events.at(9));
    const std::optional<aowis::model::ModelEditTransaction> detaching = decoded(events.at(10));
    std::optional<QByteArray> session_after;
    std::optional<QByteArray> detach_before;
    if (session && session->edits.size() == 1 && session->edits.first().entityId == attached)
        session_after = session->edits.first().after;
    if (detaching)
        for (const aowis::model::ModelEntityEdit &edit : detaching->edits)
            if (edit.entityId == attached)
                detach_before = edit.before;
    test_harness.expectTrue(session_after && detach_before && *session_after == *detach_before &&
        consistent(),
        "the detachment does not start from the recorded editing session");
}

void testMapAnnotationAnchorGeodesyAndEvents()
{
    NetworkHydraulicDistribution network;
    network.uuid = createUuidV7();
    network.id = QStringLiteral("Attached annotations");
    HydraulicNodeJunction junction;
    junction.id = QStringLiteral("J1");
    junction.uuid = createUuidV7();
    junction.coordinate_wgs84 = coordinate(50.0, 8.0);
    network.nodes_junctions.append(junction);
    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(network, {});
    data.setLogicalEditCaptureEnabled(true);
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
        &data, [&events](const QByteArray &event) { events.append(event); });

    const CoordinateWGS84 placed = coordinate(50.00006, 8.00014);
    MapAnnotation annotation;
    annotation.anchor = MapAnnotationAnchor{junction.uuid,
        QStringLiteral("HydraulicNodeJunction")};
    test_harness.expectTrue(MapAnnotationPosition::place(network, annotation, placed),
        "placing anchored annotation computes geodesic offsets");
    const std::optional<CoordinateWGS84> positioned =
        MapAnnotationPosition::resolve(network, annotation);
    test_harness.expectTrue(positioned &&
        std::abs(positioned->latitude_deg - placed.latitude_deg) < 1e-9 &&
        std::abs(positioned->longitude_deg - placed.longitude_deg) < 1e-9,
        "stored east/north offsets reproduce requested WGS84 coordinate");

    // The presentation solver is domain-neutral: Drainage can supply its own
    // typed point targets without importing HydraulicNetworkDistribution.
    const QList<MapAnnotationPosition::Target> distribution_targets =
        MapAnnotationPosition::targets(network);
    const std::optional<CoordinateWGS84> generic_position =
        MapAnnotationPosition::resolve(distribution_targets, annotation);
    test_harness.expectTrue(generic_position &&
        std::abs(generic_position->latitude_deg - placed.latitude_deg) < 1e-9 &&
        std::abs(generic_position->longitude_deg - placed.longitude_deg) < 1e-9,
        "generic annotation resolver matches the Distribution adapter");
    MapAnnotation generic_placed = annotation;
    const CoordinateWGS84 generic_move = coordinate(50.00011, 8.00019);
    const bool generic_move_recorded = MapAnnotationPosition::place(
        distribution_targets, generic_placed, generic_move);
    const std::optional<CoordinateWGS84> generic_moved_position =
        MapAnnotationPosition::resolve(distribution_targets, generic_placed);
    test_harness.expectTrue(generic_move_recorded && generic_moved_position &&
        std::abs(generic_moved_position->latitude_deg - generic_move.latitude_deg) < 1e-9 &&
        std::abs(generic_moved_position->longitude_deg - generic_move.longitude_deg) < 1e-9,
        "generic annotation placement uses the same WGS84 offset semantics");
    MapAnnotation detached;
    const CoordinateWGS84 drainage_position = coordinate(49.3, 8.2);
    test_harness.expectTrue(MapAnnotationPosition::place(
            QList<MapAnnotationPosition::Target>{}, detached, drainage_position) &&
        MapAnnotationPosition::drawable(
            QList<MapAnnotationPosition::Target>{}, {detached}).size() == 1 &&
        !MapAnnotationPosition::resolve(
            QList<MapAnnotationPosition::Target>{}, annotation),
        "domain-neutral free annotations work without targets, while foreign anchors fail closed");
    const QList<MapAnnotationPosition::Target> ambiguous_targets{
        distribution_targets.first(), distribution_targets.first()
    };
    test_harness.expectTrue(!MapAnnotationPosition::resolve(ambiguous_targets, annotation) &&
        MapAnnotationPosition::drawable(ambiguous_targets, {annotation}).isEmpty(),
        "duplicate target UUIDs cannot resolve ambiguous annotations");
    MapAnnotation foreign = annotation;
    foreign.anchor->entity_type = QStringLiteral("DrainageNode");
    test_harness.expectTrue(!MapAnnotationPosition::resolve(distribution_targets, foreign) &&
        MapAnnotationPosition::drawable(distribution_targets, {foreign}).isEmpty(),
        "typed anchors cannot attach to a different engineering domain");

    QUuid uuid;
    test_harness.expectTrue(data.createMapAnnotation(QStringLiteral("Follow junction"),
        placed, &uuid, MapAnnotationStyle(), annotation.anchor) && events.size() == 1,
        "anchored creation is one canonical MODEL event");
    const std::optional<aowis::model::ModelEditTransaction> event = decoded(events.last());
    test_harness.expectTrue(event && event->edits.size() == 1 &&
        event->edits.first().entityType == QStringLiteral("map.annotation"),
        "anchored creation has the expected event type");
    MapAnnotation invalid = *data.mapAnnotation(uuid);
    invalid.anchor->entity_uuid = createUuidV7();
    test_harness.expectTrue(!data.updateMapAnnotation(invalid) && events.size() == 1,
        "unresolvable anchor cannot be stored in a working copy");
    QUuid rejected;
    test_harness.expectTrue(!data.createMapAnnotation(QStringLiteral("Invalid anchor"),
        placed, &rejected, MapAnnotationStyle(), invalid.anchor) && rejected.isNull(),
        "creation rejects nonexistent anchors without emitting a transaction");
    const NetworkHydraulicDistribution &before_movement = data.networkHydraulicDistribution();
    MapAnnotation unresolvable = invalid;
    const QList<MapAnnotation> skipped = MapAnnotationPosition::drawable(
        before_movement, {unresolvable});
    test_harness.expectTrue(skipped.isEmpty(),
        "unresolved attachments are omitted instead of drawn at stale locations");

    const MapAnnotation before_move = *data.mapAnnotation(uuid);
    const CoordinateWGS84 moved = coordinate(50.002, 8.003);
    test_harness.expectTrue(data.setNodeCoordinate(junction.uuid, moved),
        "node anchor can move through a captured hydraulic edit");
    const NetworkHydraulicDistribution &now = data.networkHydraulicDistribution();
    const std::optional<CoordinateWGS84> new_position =
        MapAnnotationPosition::resolve(now, before_move);
    test_harness.expectTrue(new_position &&
        std::abs(new_position->latitude_deg - placed.latitude_deg) > 0.001 &&
        data.mapAnnotation(uuid)->anchor->offset_east_m ==
            before_move.anchor->offset_east_m,
        "annotation follows moved target without mutating its stored offsets");
    const QList<MapAnnotation> drawn = MapAnnotationPosition::drawable(
        now, data.mapAnnotations());
    test_harness.expectTrue(drawn.size() == 1 && !drawn.first().anchor &&
        std::abs(drawn.first().position_wgs84.latitude_deg - new_position->latitude_deg) < 1e-9,
        "renderable annotation copy resolves anchored coordinate");

    MapAnnotation dragged = *data.mapAnnotation(uuid);
    const CoordinateWGS84 dragged_position = coordinate(50.0024, 8.0033);
    test_harness.expectTrue(MapAnnotationPosition::place(now, dragged, dragged_position) &&
        data.updateMapAnnotation(dragged),
        "dragging anchored annotation updates the revisioned offset");
    const std::optional<CoordinateWGS84> last_position =
        MapAnnotationPosition::resolve(data.networkHydraulicDistribution(), dragged);
    const qsizetype before_deletion_events = events.size();
    test_harness.expectTrue(data.deleteJunction(junction.uuid) &&
        events.size() == before_deletion_events + 1 &&
        data.mapAnnotation(uuid).has_value() && !data.mapAnnotation(uuid)->anchor &&
        last_position &&
        std::abs(data.mapAnnotation(uuid)->position_wgs84.latitude_deg -
                 last_position->latitude_deg) < 1e-9 &&
        std::abs(data.mapAnnotation(uuid)->position_wgs84.longitude_deg -
                 last_position->longitude_deg) < 1e-9,
        "one mixed deletion detaches the annotation at its current resolved WGS84 position");
    const std::optional<aowis::model::ModelEditTransaction> deleted = decoded(events.last());
    bool hydraulic_deleted = false;
    bool annotation_detached = false;
    if (deleted)
        for (const aowis::model::ModelEntityEdit &edit : deleted->edits)
        {
            if (edit.entityType == QStringLiteral("HydraulicNodeJunction") &&
                edit.entityId == junction.uuid && edit.before && !edit.after)
                hydraulic_deleted = true;
            if (edit.entityType == QStringLiteral("map.annotation") &&
                edit.entityId == uuid && edit.ownerLayerId && edit.before && edit.after)
                annotation_detached = true;
        }
    test_harness.expectTrue(hydraulic_deleted && annotation_detached,
        "target deletion and anchor detachment share one canonical MODEL transaction");
}

void testMapAnnotationsTravelWithTheNetwork()
{
    NetworkHydraulicDistribution baseline;
    baseline.uuid = createUuidV7();
    baseline.id = QStringLiteral("A3 annotations");
    HydraulicNodeJunction kept;
    kept.uuid = createUuidV7();
    kept.id = QStringLiteral("J1");
    kept.coordinate_wgs84 = coordinate(50.0, 8.0);
    HydraulicNodeJunction removed;
    removed.uuid = createUuidV7();
    removed.id = QStringLiteral("J2");
    removed.coordinate_wgs84 = coordinate(50.1, 8.1);
    baseline.nodes_junctions = {kept, removed};

    const std::function<MapAnnotation(const QString &, const std::optional<QUuid> &)> annotation =
        [](const QString &text, const std::optional<QUuid> &anchor_uuid)
    {
        MapAnnotation value;
        value.uuid = createUuidV7();
        value.text = text;
        value.position_wgs84 = coordinate(50.05, 8.05);
        if (anchor_uuid)
        {
            MapAnnotationAnchor anchor;
            anchor.entity_uuid = *anchor_uuid;
            anchor.entity_type = QStringLiteral("HydraulicNodeJunction");
            anchor.offset_east_m = 15.0;
            anchor.offset_north_m = -5.0;
            value.anchor = anchor;
        }
        return value;
    };
    const MapAnnotation on_kept = annotation(QStringLiteral("on J1"), kept.uuid);
    const MapAnnotation on_removed = annotation(QStringLiteral("on J2"), removed.uuid);
    const MapAnnotation free_standing = annotation(QStringLiteral("free"), std::nullopt);

    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(baseline, {}, {on_kept, on_removed, free_standing});
    test_harness.expectTrue(data.mapAnnotations().size() == 3,
                            "A3 imported annotations are kept with the network");

    QList<MapAnnotation> exported = exportableMapAnnotations(data.networkHydraulicDistribution(), data.mapAnnotations());
    test_harness.expectTrue(exported.size() == 3 && exported.at(0).anchor && exported.at(1).anchor &&
                            !exported.at(2).anchor,
                            "A3 export keeps every resolvable anchor");

    NetworkHydraulicDistribution orphaned = data.networkHydraulicDistribution();
    orphaned.nodes_junctions.removeAt(1); // simulate an inconsistent external import
    exported = exportableMapAnnotations(orphaned, data.mapAnnotations());
    test_harness.expectTrue(exported.size() == 3 &&
                            exported.at(0).anchor && exported.at(0).anchor->entity_uuid == kept.uuid &&
                            exported.at(0).anchor->offset_east_m == 15.0 &&
                            !exported.at(1).anchor &&
                            exported.at(1).position_wgs84.latitude_deg == 50.05 &&
                            exported.at(1).text == QStringLiteral("on J2") &&
                            !exported.at(2).anchor,
                            "A3 export frees only the annotation whose anchor node was deleted");
    test_harness.expectTrue(data.mapAnnotations().at(1).anchor.has_value(),
                            "A3 export does not change the stored annotations");
    // A read-only network cannot automatically detach annotations, but a
    // verified editable HEAD combines the detachment with the node removal.
    test_harness.expectTrue(!data.deleteJunction(removed.uuid) &&
        data.mapAnnotations().at(1).anchor.has_value(),
        "read-only target deletion fails closed without mutating annotations");
    data.setLogicalEditCaptureEnabled(true);
    const std::optional<CoordinateWGS84> last_position =
        MapAnnotationPosition::resolve(data.networkHydraulicDistribution(), on_removed);
    test_harness.expectTrue(data.deleteJunction(removed.uuid) &&
        data.mapAnnotations().size() == 3 && !data.mapAnnotations().at(1).anchor &&
        last_position &&
        std::abs(data.mapAnnotations().at(1).position_wgs84.latitude_deg -
                 last_position->latitude_deg) < 1e-9 &&
        data.mapAnnotations().at(0).anchor.has_value(),
        "deleting a target detaches only its annotations at their resolved positions");

    NetworkHydraulicDistribution other = baseline;
    other.uuid = createUuidV7();
    data.replaceNetworkHydraulicDistribution(other, {});
    test_harness.expectTrue(data.mapAnnotations().isEmpty(),
                            "A3 annotations never carry over to another network");
}

// INT-04: A disconnected, unsupplied (non-simulatable) engineering network is
// still a legitimate private working-copy candidate. No hydraulic solver
// validation may become a precondition for event capture, durable queueing or
// canonical replay. Referential identity/canonical bytes remain strict.
void testUnsolvableNetworkDraftSurvivesRestart()
{
    NetworkHydraulicDistribution baseline;
    baseline.uuid = createUuidV7();
    baseline.id = QStringLiteral("INT-04 unsupplied draft");
    HydraulicNetworkEditor seed(baseline);
    const QUuid first = seed.addJunction(coordinate(50.0, 8.0));
    const QUuid second = seed.addJunction(coordinate(50.1, 8.1));
    const QUuid isolated = seed.addJunction(coordinate(50.2, 8.2));
    const QUuid link = seed.addPipe(first, second, {});
    test_harness.expectTrue(!first.isNull() && !second.isNull() &&
                            !isolated.isNull() && !link.isNull() &&
                            baseline.nodes_reservoirs.isEmpty() &&
                            baseline.nodes_tanks.isEmpty() &&
                            baseline.nodes_junctions.size() == 3 &&
                            baseline.links_pipes.size() == 1,
                            "INT-04 baseline has an isolated node and no supply source");
    if (first.isNull() || second.isNull() || isolated.isNull() || link.isNull())
        return;

    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(baseline, {});
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);
    const bool renamed = data.setNodeId(isolated, QStringLiteral("Disconnected J"));
    const bool resized = data.setPipeDiameterMm(link, 235.0);
    NetworkHydraulicDistribution metadata =
        aowis::model::hydraulicDistributionRootMetadata(data.networkHydraulicDistribution());
    metadata.title_line_1 = QStringLiteral("Unsupplied network metadata edit");
    const bool changed_root = data.setNetworkRootMetadata(metadata);
    test_harness.expectTrue(renamed && resized && changed_root && events.size() == 3 &&
                            data.logicalEditCaptureEnabled(),
                            "INT-04 unsupplied network captures entity and root metadata edits");
    if (!renamed || !resized || !changed_root || events.size() != 3)
        return;

    QTemporaryDir directory;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    PersonalDraftEditStage stage;
    QString error;
    bool queued = directory.isValid() &&
        stage.open(directory.path(), repository, draft, baseline, {}, &error);
    for (const QByteArray &event : events)
    {
        if (!queued)
            break;
        queued = stage.append(event, &error);
    }
    const QByteArray queue_message =
        (QStringLiteral("INT-04 unsupplied candidate queues successfully: ") + error).toUtf8();
    test_harness.expectTrue(queued && stage.pendingCount() == 3,
                            queue_message.constData());
    if (!queued)
        return;
    stage.close();

    PersonalDraftEditStage resumed;
    const bool resumed_ok = resumed.open(directory.path(), repository, draft,
                                         baseline, {}, &error);
    const QByteArray resume_message =
        (QStringLiteral("INT-04 unsupplied draft reopens: ") + error).toUtf8();
    test_harness.expectTrue(resumed_ok && resumed.pendingCount() == 3 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(resumed.visibleNetwork()) ==
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
        resume_message.constData());
    if (!resumed_ok)
        return;

    bool acknowledged = true;
    for (int index = 0; index < events.size(); ++index)
    {
        NetworkHydraulicDistribution next;
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        if (!resumed.prepareOldest(next, records, membership, &error) ||
            !membership.isEmpty() || records.size() != (index == 2 ? 0 : 1) ||
            !resumed.acknowledgeOldest(events.at(index), &error))
        {
            acknowledged = false;
            break;
        }
    }
    const QByteArray ack_message =
        (QStringLiteral("INT-04 canonical unsupplied edits replay and acknowledge: ") + error).toUtf8();
    test_harness.expectTrue(acknowledged && resumed.pendingCount() == 0 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(resumed.persistedNetwork()) ==
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()),
        ack_message.constData());
    if (!acknowledged)
        return;
    const NetworkHydraulicDistribution persisted = resumed.persistedNetwork();
    resumed.close();

    PersonalDraftEditStage final_restart;
    const bool final_open = final_restart.open(directory.path(), repository, draft,
                                               persisted, {}, &error);
    test_harness.expectTrue(final_open && final_restart.pendingCount() == 0 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(final_restart.visibleNetwork()) ==
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(data.networkHydraulicDistribution()) &&
        final_restart.visibleNetwork().nodes_reservoirs.isEmpty() &&
        final_restart.visibleNetwork().nodes_tanks.isEmpty() &&
        final_restart.visibleNetwork().nodes_junctions.size() == 3 &&
        final_restart.visibleNetwork().links_pipes.size() == 1,
        "INT-04 unsupplied/disconnected model survives a second canonical restart");
}

void testDraftStageRejectsOutOfOrderReplay()
{
    QTemporaryDir root;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("Replay Guard");
    NetworkHydraulicDistribution live = base;
    HydraulicNetworkEditor editor(live);
    HydraulicEditTransactionCapture capture(QStringLiteral("hydraulic.junction.create"));
    const QUuid junction = editor.addJunction(coordinate(50.1, 8.4));
    capture.watchCreated(junction);
    const std::optional<QByteArray> event = capture.finish(live);
    if (!event.has_value())
    {
        test_harness.expectTrue(false, "prepare test event for replay mismatch");
        return;
    }
    QString error;
    PersonalDraftEditStage stage;
    test_harness.expectTrue(stage.open(root.path(), repository, draft, base, {}, &error) &&
                            stage.append(*event, &error),
                            "valid pending event is recorded");
    stage.close();

    // A candidate in which the junction exists with *different* content is
    // neither the event's before state nor its result: keep the event.
    NetworkHydraulicDistribution diverged = live;
    HydraulicNetworkEditor diverged_editor(diverged);
    test_harness.expectTrue(diverged_editor.setNodeId(junction, QStringLiteral("J-elsewhere")),
                            "prepare a diverged candidate");
    PersonalDraftEditStage reopened;
    test_harness.expectTrue(!reopened.open(root.path(), repository, draft, diverged, {}, &error) &&
                            error.contains(QStringLiteral("replay"), Qt::CaseInsensitive),
                            "stale server journal cannot silently replay event against an already changed model");
    PersonalEditQueue raw;
    test_harness.expectTrue(raw.open(root.path(), repository, draft, &error) &&
                            raw.pending().size() == 1,
                            "rejected replay never removes the locally durable transaction");
    raw.close();

    // A candidate that already *is* the event's result (the Save reached
    // DVMDB, its acknowledgement was lost and a Commit then cleared the
    // journal): the oldest event is retired locally, not replayed twice.
    PersonalDraftEditStage recovered;
    test_harness.expectTrue(recovered.open(root.path(), repository, draft, live, {}, &error) &&
                            recovered.pendingCount() == 0,
                            "an already applied oldest event is acknowledged on reopen");
    test_harness.expectTrue(aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(recovered.visibleNetwork()) ==
                            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(live),
                            "the recovered candidate is used unchanged");
}


// INT-05: capture all 17 collections in one actual network, not only as
// isolated single-entity fixtures. The event queue must preserve exactly the
// same canonical MODEL bytes across both pending and acknowledged restarts.
template<typename Entity>
bool captureInt05Insertion(NetworkHydraulicDistribution &network,
                           QList<Entity> NetworkHydraulicDistribution::*collection,
                           const QString &name, QList<QByteArray> &events)
{
    Entity entity;
    entity.uuid = createUuidV7();
    entity.id = name;
    HydraulicEditTransactionCapture capture(QStringLiteral("int05.entity.create"));
    if (!capture.watchCreated(entity.uuid))
        return false;
    (network.*collection).append(entity);
    QString error;
    const std::optional<QByteArray> bytes = capture.finish(network, &error);
    if (!bytes || !error.isEmpty())
        return false;
    events.append(*bytes);
    return true;
}

void testInt05CompleteNetworkQueueRoundTrip()
{
    NetworkHydraulicDistribution baseline;
    baseline.uuid = createUuidV7();
    baseline.id = QStringLiteral("INT-05 complete network");
    NetworkHydraulicDistribution network = baseline;
    QList<QByteArray> events;
    bool captured = true;
#define CAPTURE_INT05_COLLECTION(name, type, kind, ordinal) \
    if (captured) \
        captured = captureInt05Insertion<type>(network, &NetworkHydraulicDistribution::name, \
                      QStringLiteral("INT05-%1").arg(ordinal), events);
    AOWIS_HYDRAULIC_DRAFT_ENTITY_TYPES(CAPTURE_INT05_COLLECTION)
#undef CAPTURE_INT05_COLLECTION
    test_harness.expectTrue(captured && events.size() == 17,
        "INT-05 all 17 collections capture into one complete network");
    if (!captured || events.size() != 17) return;

    // Use the real HydraulicData metadata setter, which is how GUI settings
    // must reach the same canonical event/queue transport as entity edits.
    HydraulicData editor;
    editor.replaceNetworkHydraulicDistribution(network, {});
    QList<QByteArray> root_events;
    QObject::connect(&editor, &HydraulicData::signalLogicalEditRecorded,
                     &editor, [&root_events](const QByteArray &bytes)
                     { root_events.append(bytes); });
    editor.setLogicalEditCaptureEnabled(true);
    NetworkHydraulicDistribution metadata = aowis::model::hydraulicDistributionRootMetadata(network);
    metadata.id = QStringLiteral("INT-05 renamed network");
    metadata.title_line_1 = QStringLiteral("All 17 collections");
    metadata.title_line_2 = QStringLiteral("Saved and reopened");
    metadata.title_line_3 = QStringLiteral("Canonical model equality");
    metadata.duration_s = 86400;
    metadata.timestep_hydraulic_s = 900;
    metadata.timestep_quality_s = 300;
    metadata.timestep_pattern_s = 1800;
    metadata.timestep_report_s = 1800;
    metadata.timestep_rule_s = 300;
    metadata.start_time_of_day_s = 3600;
    metadata.report_statistic = HydraulicSimulationReportStatistic::Average;
    metadata.options_hydraulic.headloss_formula = HydraulicHeadlossFormula::DarcyWeisbach;
    metadata.options_energy.currency_iso4217 = QStringLiteral("EUR");
    metadata.options_report.summary = false;
    metadata.map_backdrop.file = QStringLiteral("int05-backdrop.png");
    MultiSpeciesSpecies species;
    species.uuid = createUuidV7();
    species.id = QStringLiteral("INT05 tracer");
    species.note = QStringLiteral("Persisted MSX root settings");
    metadata.multi_species.species.append(species);
    const bool root_captured = editor.setNetworkRootMetadata(metadata) &&
        editor.logicalEditCaptureEnabled() && root_events.size() == 1;
    test_harness.expectTrue(root_captured,
        "INT-05 persistent root options/times/report/backdrop create one GUI edit");
    if (!root_captured) return;
    events.append(root_events.first());
    const QByteArray expected =
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(editor.networkHydraulicDistribution());
    test_harness.expectTrue(!expected.isEmpty(), "INT-05 complete canonical network encodes");
    if (expected.isEmpty()) return;

    QTemporaryDir directory;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    QString error;
    PersonalDraftEditStage staged;
    bool queued = directory.isValid() &&
        staged.open(directory.path(), repository, draft, baseline, {}, &error);
    for (const QByteArray &bytes : events)
    {
        if (!queued) break;
        queued = staged.append(bytes, &error);
    }
    test_harness.expectTrue(queued && staged.pendingCount() == 18 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(staged.visibleNetwork()) == expected,
        "INT-05 all collections and root enter the durable queue without data loss");
    if (!queued) return;
    staged.close();

    PersonalDraftEditStage recovered;
    const bool opened = recovered.open(directory.path(), repository, draft,
                                       baseline, {}, &error);
    test_harness.expectTrue(opened && recovered.pendingCount() == 18 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(recovered.visibleNetwork()) == expected,
        "INT-05 queued mixed network survives a fresh editing session");
    if (!opened) return;
    bool acknowledged = true;
    for (int index = 0; index < events.size(); ++index)
    {
        NetworkHydraulicDistribution next;
        QList<PersonalWorkingCopyChange> records;
        QList<HydraulicDraftMembershipEdit> membership;
        if (!recovered.prepareOldest(next, records, membership, &error) ||
            (index < 17
                ? records.size() != 1 || membership.size() != 1 ||
                  !membership.first().inserted ||
                  membership.first().collection_index != static_cast<quint16>(index)
                : !records.isEmpty() || !membership.isEmpty()) ||
            !recovered.acknowledgeOldest(events.at(index), &error))
        {
            acknowledged = false;
            break;
        }
    }
    test_harness.expectTrue(acknowledged && recovered.pendingCount() == 0 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(recovered.persistedNetwork()) == expected,
        "INT-05 18 canonical saves preserve every collection and root field");
    if (!acknowledged) return;
    const NetworkHydraulicDistribution persisted = recovered.persistedNetwork();
    recovered.close();

    PersonalDraftEditStage reopened;
    test_harness.expectTrue(reopened.open(directory.path(), repository, draft,
                                          persisted, {}, &error) &&
        reopened.pendingCount() == 0 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(reopened.visibleNetwork()) == expected,
        "INT-05 final reopen has exact full-network canonical equality");
}

void testMixedNetworkRootAndEntityQueueRoundTrip()
{
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("Mixed-Network");
    base.title_line_1 = QStringLiteral("Before");
    NetworkHydraulicDistribution updated = base;
    updated.title_line_1 = QStringLiteral("After");
    updated.duration_s = 7200;

    HydraulicNodeJunction junction;
    junction.uuid = createUuidV7();
    junction.id = QStringLiteral("NewJunction");
    junction.elevation_m = 17;
    aowis::model::ModelEditTransaction transaction;
    transaction.transactionId = createUuidV7();
    transaction.operation = QStringLiteral("hydraulic.network.mixed");
    transaction.edits.append(aowis::model::ModelEntityEdit{
        base.uuid, QString::fromLatin1(aowis::model::hydraulicDistributionRootEditType),
        aowis::model::hydraulicDistributionRootImage(base),
        aowis::model::hydraulicDistributionRootImage(updated)});
    transaction.edits.append(aowis::model::ModelEntityEdit{
        junction.uuid, QStringLiteral("HydraulicNodeJunction"), std::nullopt,
        aowis::model::ModelCodec<HydraulicNodeJunction>::encode(junction)});
    QString error;
    const QByteArray frame = aowis::model::ModelEditTransactionCodec::encode(transaction, &error);
    test_harness.expectTrue(!frame.isEmpty() && error.isEmpty(),
        "INT-05 mixed root/entity operation encodes as one MODEL event");
    if (frame.isEmpty()) return;
    NetworkHydraulicDistribution expected = updated;
    expected.nodes_junctions.append(junction);
    NetworkHydraulicDistribution next = base;
    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    test_harness.expectTrue(HydraulicDraftEventAdapter::prepareWithMembership(
        frame, next, records, membership, &error) &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(next) ==
            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(expected) &&
        records.size() == 1 && membership.size() == 1 &&
        membership.first().network_id == base.uuid &&
        membership.first().entity_id == junction.uuid &&
        membership.first().inserted,
        "INT-05 mixed event stages one typed record and one membership intent");
    if (records.size() != 1 || membership.size() != 1) return;
    // The event is durable as a single queue entry, not two separately
    // acknowledged edits that might be split by a crash or Commit.
    QTemporaryDir directory;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    PersonalDraftEditStage stage;
    const bool queued = directory.isValid() &&
        stage.open(directory.path(), repository, draft, base, {}, &error) &&
        stage.append(frame, &error) && stage.pendingCount() == 1;
    test_harness.expectTrue(queued, "INT-05 mixed event entered one durable queue entry");
    if (!queued) return;
    stage.close();

    PersonalDraftEditStage reopened;
    const bool replayed = reopened.open(directory.path(), repository, draft, base, {}, &error);
    test_harness.expectTrue(replayed && reopened.pendingCount() == 1 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(reopened.visibleNetwork()) ==
            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(expected),
        "INT-05 mixed event is exactly replayed after queue restart");
    if (!replayed) return;
    NetworkHydraulicDistribution prepared;
    QList<PersonalWorkingCopyChange> queuedRecords;
    QList<HydraulicDraftMembershipEdit> queuedMembership;
    test_harness.expectTrue(reopened.prepareOldest(prepared, queuedRecords,
        queuedMembership, &error) && queuedRecords.size() == 1 &&
        queuedMembership.size() == 1 && reopened.acknowledgeOldest(frame, &error) &&
        reopened.pendingCount() == 0 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(reopened.persistedNetwork()) ==
            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(expected),
        "INT-05 mixed root/entity queue acknowledgement is atomic");
    reopened.close();
    PersonalDraftEditStage finalOpen;
    test_harness.expectTrue(finalOpen.open(directory.path(), repository, draft,
        expected, {}, &error) && finalOpen.pendingCount() == 0 &&
        aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(finalOpen.visibleNetwork()) ==
            aowis::model::ModelCodec<NetworkHydraulicDistribution>::encode(expected),
        "INT-05 mixed root/entity event survives final reopen");
}

void testNetworkRootMetadataCaptureAndReplay()
{
    NetworkHydraulicDistribution base;
    base.uuid = createUuidV7();
    base.id = QStringLiteral("Root-Network");
    base.title_line_1 = QStringLiteral("Original");
    const QUuid junction = createUuidV7();
    HydraulicNodeJunction node;
    node.uuid = junction;
    node.id = QStringLiteral("J1");
    base.nodes_junctions.append(node);
    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(base, {});
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
                     &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    data.setLogicalEditCaptureEnabled(true);
    data.setSimulationHeadlossFormula(HydraulicHeadlossFormula::DarcyWeisbach);
    test_harness.expectTrue(events.size() == 1,
        "headloss formula change emits one canonical network-root transaction");
    if (events.size() != 1) return;
    const std::optional<aowis::model::ModelEditTransaction> event = decoded(events.first());
    test_harness.expectTrue(event && event->edits.size() == 1 &&
        event->edits.first().entityId == base.uuid &&
        event->edits.first().entityType ==
            QString::fromLatin1(aowis::model::hydraulicDistributionRootEditType),
        "headloss event identifies only the network root");
    QList<PersonalWorkingCopyChange> records;
    QList<HydraulicDraftMembershipEdit> membership;
    QString error;
    NetworkHydraulicDistribution replayed = base;
    test_harness.expectTrue(HydraulicDraftEventAdapter::prepareWithMembership(
        events.first(), replayed, records, membership, &error) &&
        records.isEmpty() && membership.isEmpty() &&
        replayed.options_hydraulic.headloss_formula == HydraulicHeadlossFormula::DarcyWeisbach &&
        replayed.nodes_junctions.size() == 1,
        "replay updates metadata without creating client-owned manifest records");
    NetworkHydraulicDistribution stale = base;
    stale.title_line_1 = QStringLiteral("Other");
    test_harness.expectTrue(!HydraulicDraftEventAdapter::prepareWithMembership(
        events.first(), stale, records, membership, &error),
        "root replay rejects stale before-image");
    data.setSimulationHeadlossFormula(HydraulicHeadlossFormula::DarcyWeisbach);
    test_harness.expectTrue(events.size() == 1,
        "setting same network option does not create another logical edit");

    // Source changes must pass through the same durable offline queue; a
    // process restart may not drop or reinterpret a metadata-only event.
    QTemporaryDir directory;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    PersonalDraftEditStage stage;
    test_harness.expectTrue(directory.isValid() &&
        stage.open(directory.path(), repository, draft, base, {}, &error) &&
        stage.append(events.first(), &error) && stage.pendingCount() == 1,
        "root event entered a durable private queue");
    stage.close();
    PersonalDraftEditStage reopened;
    test_harness.expectTrue(reopened.open(directory.path(), repository, draft, base, {}, &error) &&
        reopened.pendingCount() == 1 &&
        reopened.visibleNetwork().options_hydraulic.headloss_formula ==
            HydraulicHeadlossFormula::DarcyWeisbach,
        "root metadata event replays across private draft restart");
    QList<PersonalWorkingCopyChange> stagedRecords;
    QList<HydraulicDraftMembershipEdit> stagedMembership;
    NetworkHydraulicDistribution stagedCandidate;
    test_harness.expectTrue(reopened.prepareOldest(stagedCandidate, stagedRecords,
        stagedMembership, &error) && stagedRecords.isEmpty() && stagedMembership.isEmpty() &&
        reopened.acknowledgeOldest(events.first(), &error) && reopened.pendingCount() == 0,
        "root event can be authoritatively acknowledged without a client manifest record");
    reopened.close();

    NetworkHydraulicDistribution metadata =
        aowis::model::hydraulicDistributionRootMetadata(data.networkHydraulicDistribution());
    metadata.title_line_2 = QStringLiteral("Updated network-wide metadata");
    metadata.duration_s = 7200;
    test_harness.expectTrue(data.setNetworkRootMetadata(metadata) && events.size() == 2 &&
        data.networkHydraulicDistribution().title_line_2 == metadata.title_line_2 &&
        data.networkHydraulicDistribution().duration_s == 7200,
        "generic metadata edit captures title and simulation duration together");
}

}


void testRevisionedMapAnnotationDraftEditing()
{
    QTemporaryDir directory;
    test_harness.expectTrue(directory.isValid(), "annotation draft queue directory exists");
    if (!directory.isValid())
        return;
    NetworkHydraulicDistribution network;
    network.uuid = createUuidV7();
    network.id = QStringLiteral("Annotations");
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    HydraulicData live;
    live.replaceNetworkHydraulicDistribution(network, {});
    QList<QByteArray> events;
    QObject::connect(&live, &HydraulicData::signalLogicalEditRecorded,
        &live, [&events](const QByteArray &event) { events.append(event); });
    QUuid created;
    test_harness.expectTrue(!live.createMapAnnotation(QStringLiteral("Read-only"),
        coordinate(50.0, 8.0), &created) && created.isNull(),
        "read-only working copy rejects annotation creation");
    live.setLogicalEditCaptureEnabled(true);
    const QString original_text = QStringLiteral("Pump station\nInlet valve");
    test_harness.expectTrue(live.createMapAnnotation(original_text,
        coordinate(50.0, 8.0), &created) && !created.isNull() && events.size() == 1,
        "annotation creation produces exactly one canonical MODEL transaction");
    if (events.size() != 1)
        return;
    const std::optional<aowis::model::ModelEditTransaction> event = decoded(events.first());
    test_harness.expectTrue(event && event->edits.size() == 1 &&
        event->edits.first().entityType == QStringLiteral("map.annotation") &&
        event->edits.first().ownerLayerId.has_value() &&
        !event->edits.first().before && event->edits.first().after.has_value(),
        "annotation event uses a distinct native layer, without hydraulic changes");
    if (!event || event->edits.isEmpty() || !event->edits.first().after)
        return;

    PersonalDraftEditStage stage;
    QString error;
    test_harness.expectTrue(stage.open(directory.path(), repository, draft,
        network, {}, &error), "annotation stage opens against a verified network");
    test_harness.expectTrue(stage.append(events.first(), &error) &&
        stage.pendingCount() == 1 && stage.visibleAnnotations().size() == 1 &&
        stage.persistedAnnotations().isEmpty(),
        "annotation is durable in the local queue before server acknowledgement");
    NetworkHydraulicDistribution proposed;
    QList<PersonalWorkingCopyChange> changes;
    QList<HydraulicDraftMembershipEdit> membership;
    QUuid layer_id;
    test_harness.expectTrue(stage.prepareOldest(proposed, changes, membership,
        &error, &layer_id) && !layer_id.isNull() && changes.isEmpty()
        && membership.isEmpty(),
        "DVMDB materializes annotation records itself, not through hydraulic membership");
    test_harness.expectTrue(stage.acknowledgeOldest(events.first(), &error) &&
        stage.persistedAnnotations().size() == 1 && stage.pendingCount() == 0,
        "authoritative DVMDB confirmation advances the annotation candidate");

    MapAnnotation changed = *live.mapAnnotation(created);
    changed.text = QStringLiteral("Pump station\n\nPhase two");
    changed.position_wgs84 = coordinate(50.2, 8.3);
    changed.style.show_background = true;
    changed.style.height_above_ground_m = 18.25;
    test_harness.expectTrue(live.updateMapAnnotation(changed) && events.size() == 2 &&
        stage.append(events.last(), &error),
        "annotation text, position and style use one reversible update");
    stage.close();
    PersonalDraftEditStage resumed;
    // The pending update was queued locally, but not yet confirmed by DVMDB.
    // Reopen against the actually persisted image, not the live GUI image.
    const std::optional<MapAnnotation> before =
        aowis::model::ModelCodec<MapAnnotation>::decode(*event->edits.first().after);
    test_harness.expectTrue(before && resumed.open(directory.path(), repository, draft,
        network, {}, &error, {*before}, layer_id) &&
        resumed.pendingCount() == 1 && resumed.visibleAnnotations().size() == 1 &&
        resumed.visibleAnnotations().first().text == changed.text &&
        resumed.visibleAnnotations().first().style.height_above_ground_m == 18.25 &&
        resumed.persistedAnnotations().first().style.height_above_ground_m == 0.0 &&
        resumed.persistedAnnotations().first().text == original_text,
        "restart replays an unacknowledged annotation update against the server snapshot");
    if (!resumed.isOpen())
        return;
    test_harness.expectTrue(resumed.prepareOldest(proposed, changes, membership,
        &error, &layer_id) && changes.isEmpty() && membership.isEmpty() &&
        resumed.acknowledgeOldest(events.last(), &error),
        "replayed update is confirmed once without hydraulic entity records");
    const QList<MapAnnotation> confirmed = resumed.persistedAnnotations();
    test_harness.expectTrue(confirmed.size() == 1 && confirmed.first().text == changed.text &&
        confirmed.first().style.height_above_ground_m == 18.25,
        "multiline annotation text and flag height survive durable queue restart and acknowledgement");
    resumed.close();
    test_harness.expectTrue(live.deleteMapAnnotation(created) && events.size() == 3,
        "deleting an annotation creates a separate reversible event");
    PersonalDraftEditStage deletion;
    test_harness.expectTrue(deletion.open(directory.path(), repository, draft,
        network, {}, &error, confirmed, layer_id) &&
        deletion.append(events.last(), &error) &&
        deletion.visibleAnnotations().isEmpty() &&
        deletion.acknowledgeOldest(events.last(), &error) &&
        deletion.persistedAnnotations().isEmpty(),
        "annotation deletion is staged, replayed and acknowledged independently");
}

void testAnnotationMultiSelectionBatchIsAtomic()
{
    QTemporaryDir directory;
    test_harness.expectTrue(directory.isValid(), "multi-selection draft directory exists");
    if (!directory.isValid())
        return;
    NetworkHydraulicDistribution network;
    network.uuid = createUuidV7();
    network.id = QStringLiteral("Annotation group test");
    HydraulicData data;
    data.replaceNetworkHydraulicDistribution(network, {});
    data.setLogicalEditCaptureEnabled(true);
    QList<QByteArray> events;
    QObject::connect(&data, &HydraulicData::signalLogicalEditRecorded,
        &data, [&events](const QByteArray &bytes) { events.append(bytes); });
    QUuid first;
    QUuid second;
    test_harness.expectTrue(data.createMapAnnotation(QStringLiteral("A"),
        coordinate(50.0, 8.0), &first) &&
        data.createMapAnnotation(QStringLiteral("B"), coordinate(50.1, 8.1), &second),
        "two annotations are created for group editing");
    if (!data.mapAnnotation(first) || !data.mapAnnotation(second))
        return;
    const QList<MapAnnotation> baseline = data.mapAnnotations();
    events.clear();
    MapAnnotation a = *data.mapAnnotation(first);
    MapAnnotation b = *data.mapAnnotation(second);
    a.position_wgs84 = coordinate(50.2, 8.2);
    b.position_wgs84 = coordinate(50.3, 8.3);
    test_harness.expectTrue(data.updateMapAnnotations({a, b}) && events.size() == 1 &&
        data.mapAnnotations().size() == 2,
        "multi-selection movement emits one canonical event");
    if (events.size() != 1)
        return;
    const std::optional<aowis::model::ModelEditTransaction> update =
        decoded(events.last());
    test_harness.expectTrue(update && update->edits.size() == 2 &&
        update->edits.at(0).before && update->edits.at(0).after &&
        update->edits.at(1).before && update->edits.at(1).after,
        "both updated records are reversible within one event");
    MapAnnotation invalid = b;
    invalid.uuid = createUuidV7();
    test_harness.expectTrue(!data.updateMapAnnotations({a, invalid}) && events.size() == 1 &&
        data.mapAnnotations().at(1).uuid == second,
        "failed group edit leaves the entire network candidate untouched");
    if (!update)
        return;
    PersonalDraftEditStage stage;
    const QUuid repository = createUuidV7();
    const QUuid draft = createUuidV7();
    QString error;
    test_harness.expectTrue(stage.open(directory.path(), repository, draft, network,
        {}, &error, baseline) && stage.append(events.first(), &error) &&
        stage.pendingCount() == 1 && stage.visibleAnnotations().size() == 2,
        "group move stages atomically in the durable edit queue");
    NetworkHydraulicDistribution candidate;
    QList<PersonalWorkingCopyChange> changes;
    QList<HydraulicDraftMembershipEdit> membership;
    QUuid layer_id;
    test_harness.expectTrue(stage.prepareOldest(candidate, changes, membership,
        &error, &layer_id) && changes.isEmpty() && membership.isEmpty() &&
        stage.acknowledgeOldest(events.first(), &error),
        "group move is replayed and acknowledged as one annotation-only event");
    stage.close();
    events.clear();
    test_harness.expectTrue(data.deleteMapAnnotations(QSet<QUuid>{first, second}) &&
        data.mapAnnotations().isEmpty() && events.size() == 1,
        "multi-selection Delete Selected emits one reversible event");
    if (events.size() != 1)
        return;
    const std::optional<aowis::model::ModelEditTransaction> deletion =
        decoded(events.last());
    test_harness.expectTrue(deletion && deletion->edits.size() == 2 &&
        !deletion->edits.at(0).after && !deletion->edits.at(1).after,
        "both deletions share the same history entry");
    PersonalDraftEditStage deletion_stage;
    test_harness.expectTrue(deletion_stage.open(directory.path(), repository,
        createUuidV7(), network, {}, &error, {a, b}) &&
        deletion_stage.append(events.last(), &error) &&
        deletion_stage.visibleAnnotations().isEmpty(),
        "group deletion is replayed atomically without orphaned records");
}

// All four anchorable network entity types use the same atomic path. The
// direct delete functions must not leave an annotation pointing at a removed
// target, or generate one transaction per changed domain.
void testAnnotationDetachmentForAllTargetTypes()
{
    for (int kind = 0; kind < 4; ++kind)
    {
        NetworkHydraulicDistribution network;
        network.uuid = createUuidV7();
        network.id = QStringLiteral("All annotation anchor types");
        const QUuid target_id = createUuidV7();
        const CoordinateWGS84 position = coordinate(50.01, 8.02);
        QString type;
        if (kind == 0)
        {
            HydraulicNodeJunction entity;
            entity.uuid = target_id;
            entity.id = QStringLiteral("J1");
            entity.coordinate_wgs84 = position;
            network.nodes_junctions.append(entity);
            type = QStringLiteral("HydraulicNodeJunction");
        }
        else if (kind == 1)
        {
            HydraulicNodeReservoir entity;
            entity.uuid = target_id;
            entity.id = QStringLiteral("R1");
            entity.coordinate_wgs84 = position;
            network.nodes_reservoirs.append(entity);
            type = QStringLiteral("HydraulicNodeReservoir");
        }
        else if (kind == 2)
        {
            HydraulicNodeTank entity;
            entity.uuid = target_id;
            entity.id = QStringLiteral("T1");
            entity.coordinate_wgs84 = position;
            network.nodes_tanks.append(entity);
            type = QStringLiteral("HydraulicNodeTank");
        }
        else
        {
            HydraulicDemandPoint entity;
            entity.uuid = target_id;
            entity.id = QStringLiteral("DP1");
            entity.coordinate_wgs84 = position;
            network.demand_points.append(entity);
            type = QStringLiteral("HydraulicDemandPoint");
        }
        MapAnnotation annotation;
        annotation.uuid = createUuidV7();
        annotation.text = type;
        annotation.position_wgs84 = position;
        MapAnnotationAnchor anchor;
        anchor.entity_uuid = target_id;
        anchor.entity_type = type;
        anchor.offset_east_m = 10.0;
        annotation.anchor = anchor;
        HydraulicData live;
        live.replaceNetworkHydraulicDistribution(network, {}, {annotation});
        live.setLogicalEditCaptureEnabled(true);
        QList<QByteArray> events;
        QObject::connect(&live, &HydraulicData::signalLogicalEditRecorded, &live,
            [&events](const QByteArray &event) { events.append(event); });
        const bool deleted = kind == 0 ? live.deleteJunction(target_id)
            : kind == 1 ? live.deleteReservoir(target_id)
            : kind == 2 ? live.deleteTank(target_id)
            : live.deleteDemandPoint(target_id);
        const std::optional<aowis::model::ModelEditTransaction> transaction =
            events.size() == 1 ? decoded(events.first()) : std::nullopt;
        test_harness.expectTrue(deleted && events.size() == 1 && transaction &&
            transaction->edits.size() == 2 && live.mapAnnotations().size() == 1 &&
            !live.mapAnnotations().first().anchor,
            "each node/demand target deletion is paired with one annotation detachment");
    }
}

void testLinkAnnotationGeometryAndReplay()
{
    NetworkHydraulicDistribution root;
    root.uuid = createUuidV7();
    root.id = QStringLiteral("Link annotation fixture");
    HydraulicData seed;
    seed.replaceNetworkHydraulicDistribution(root, {});
    const CoordinateWGS84 from = coordinate(50.0, 8.0);
    const CoordinateWGS84 bend = coordinate(50.0, 8.002);
    const CoordinateWGS84 to = coordinate(50.003, 8.002);
    const QUuid a = seed.addJunction(from);
    const QUuid b = seed.addJunction(to);
    const QUuid pipe = seed.addPipe(a, b, {bend});
    const QUuid pump = seed.addPump(a, b, bend);
    const QUuid valve = seed.addValve(a, b, bend);
    test_harness.expectTrue(!pipe.isNull() && !pump.isNull() && !valve.isNull(),
        "fixture: all three annotatable links exist");
    if (pipe.isNull() || pump.isNull() || valve.isNull())
        return;
    const auto baseline = seed.networkHydraulicDistribution();
    const double first_length = MapAnnotationPosition::segmentLength(from, bend);
    const double second_length = MapAnnotationPosition::segmentLength(bend, to);
    const double bend_fraction = first_length / (first_length + second_length);
    const auto close = [](const CoordinateWGS84 &a, const CoordinateWGS84 &b) {
        return MapAnnotationPosition::segmentLength(a, b) < 0.001;
    };
    QList<MapAnnotation> attached;
    for (const QUuid &id : {pipe, pump, valve})
    {
        auto draft = MapAnnotationPosition::newAttachedDraft(baseline, id, bend_fraction);
        test_harness.expectTrue(draft && draft->anchor && draft->anchor->link_fraction,
            "new link draft has a valid persisted attachment fraction");
        if (!draft || !draft->anchor || !draft->anchor->link_fraction)
            return;
        draft->uuid = createUuidV7();
        draft->text = QStringLiteral("Link note");
        const auto anchor_position = MapAnnotationPosition::targetPosition(baseline, *draft->anchor);
        test_harness.expectTrue(anchor_position && close(*anchor_position, bend),
            "fraction is measured along vertices, not straight endpoint distance");
        const CoordinateWGS84 placed = coordinate(50.001, 8.001);
        test_harness.expectTrue(MapAnnotationPosition::place(baseline, *draft, placed),
            "moving attached note computes a geographic offset");
        const auto placed_position = MapAnnotationPosition::resolve(baseline, *draft);
        test_harness.expectTrue(placed_position && close(*placed_position, placed)
            && draft->anchor->link_fraction == bend_fraction,
            "note movement preserves the link attachment fraction");
        QHash<QUuid, CoordinateWGS84> leaders;
        const auto rendered = MapAnnotationPosition::drawable(baseline, {*draft}, &leaders);
        test_harness.expectTrue(rendered.size() == 1 && !rendered.first().anchor
            && leaders.contains(draft->uuid) && close(leaders.value(draft->uuid), bend),
            "draw copy includes separately resolved leader endpoint");
        MapAnnotation invalid = *draft;
        invalid.anchor->link_fraction.reset();
        test_harness.expectTrue(!MapAnnotationPosition::resolve(baseline, invalid),
            "link without required fraction cannot resolve");
        // A map pick at a bend and at an endpoint must snap to the same
        // geographic fraction used by the canonical resolver.
        const auto picked_bend = MapAnnotationPosition::nearestAttachmentFraction(
            baseline, *draft->anchor, bend);
        const auto picked_end = MapAnnotationPosition::nearestAttachmentFraction(
            baseline, *draft->anchor, to);
        const auto picked_mid = MapAnnotationPosition::nearestAttachmentFraction(
            baseline, *draft->anchor, coordinate(50.0015, 8.002));
        const double expected_mid = bend_fraction + (1.0 - bend_fraction) * 0.5;
        test_harness.expectTrue(picked_bend && picked_end && picked_mid
            && std::abs(*picked_bend - bend_fraction) < 1e-8
            && std::abs(*picked_end - 1.0) < 1e-8
            && std::abs(*picked_mid - expected_mid) < 1e-5,
            "map attachment placement snaps along the actual link polyline");
        MapAnnotation moved_attachment = *draft;
        test_harness.expectTrue(picked_end && MapAnnotationPosition::moveAttachment(
            baseline, moved_attachment, *picked_end),
            "attachment move succeeds without moving the note");
        const auto moved_note = MapAnnotationPosition::resolve(baseline, moved_attachment);
        const auto moved_leader = MapAnnotationPosition::targetPosition(baseline, *moved_attachment.anchor);
        test_harness.expectTrue(moved_note && moved_leader && close(*moved_note, placed)
            && close(*moved_leader, to), "only the leader endpoint has moved");
        test_harness.expectTrue(!MapAnnotationPosition::moveAttachment(
            baseline, moved_attachment, -1.0), "invalid attachment fraction is rejected");
        attached.append(*draft);
    }

    {
        HydraulicData live;
        live.replaceNetworkHydraulicDistribution(baseline, {}, attached);
        live.setLogicalEditCaptureEnabled(true);
        QList<QByteArray> events;
        QObject::connect(&live, &HydraulicData::signalLogicalEditRecorded, &live,
            [&events](const QByteArray &event) { events.append(event); });
        MapAnnotation changed = attached.first();
        const auto note_position = MapAnnotationPosition::resolve(baseline, changed);
        test_harness.expectTrue(MapAnnotationPosition::moveAttachment(baseline, changed, 0.75)
            && live.updateMapAnnotations({changed}) && events.size() == 1,
            "attachment placement records exactly one canonical edit");
        const auto saved = live.mapAnnotation(changed.uuid);
        const auto resolved = saved ? MapAnnotationPosition::resolve(baseline, *saved)
            : std::nullopt;
        test_harness.expectTrue(saved && saved->anchor && saved->anchor->link_fraction == 0.75
            && resolved && note_position && close(*resolved, *note_position),
            "saved anchor fraction preserves the note's geographic position");
        if (events.size() == 1)
        {
            QTemporaryDir directory;
            PersonalDraftEditStage stage;
            QString error;
            test_harness.expectTrue(directory.isValid() && stage.open(directory.path(),
                createUuidV7(), createUuidV7(), baseline, {}, &error, attached)
                && stage.append(events.first(), &error) && stage.pendingCount() == 1,
                "attachment move is accepted by the durable draft replay");
        }
    }

    // Test direct deletions and cascade deletion; all use one mixed event
    // and may be staged/replayed with the same local closure validator.
    for (int kind = 0; kind < 4; ++kind)
    {
        HydraulicData live;
        live.replaceNetworkHydraulicDistribution(baseline, {}, attached);
        live.setLogicalEditCaptureEnabled(true);
        QList<QByteArray> events;
        QObject::connect(&live, &HydraulicData::signalLogicalEditRecorded, &live,
            [&events](const QByteArray &event) { events.append(event); });
        const bool ok = kind == 0 ? live.deletePipe(pipe)
            : kind == 1 ? live.deletePump(pump)
            : kind == 2 ? live.deleteValve(valve) : live.deleteJunction(a);
        test_harness.expectTrue(ok && events.size() == 1,
            "link or cascading node deletion records exactly one event");
        if (!ok || events.size() != 1)
            continue;
        for (int i = 0; i < attached.size(); ++i)
        {
            const auto stored = live.mapAnnotation(attached.at(i).uuid);
            const auto expected = MapAnnotationPosition::resolve(baseline, attached.at(i));
            test_harness.expectTrue(stored && expected
                && (kind == 3 || kind == i ? !stored->anchor
                    && close(stored->position_wgs84, *expected) : stored->anchor.has_value()),
                "affected notes detach at their last resolved position; unrelated notes stay anchored");
        }
        QTemporaryDir directory;
        PersonalDraftEditStage stage;
        QString error;
        test_harness.expectTrue(directory.isValid() && stage.open(directory.path(),
            createUuidV7(), createUuidV7(), baseline, {}, &error, attached)
            && stage.append(events.first(), &error) && stage.pendingCount() == 1,
            "link-anchor mixed event accepted by local draft replay");
    }
    // A changed target geometry follows the same fraction without changing
    // note offsets or rewriting its canonical record.
    HydraulicData moved;
    moved.replaceNetworkHydraulicDistribution(baseline, {}, attached);
    const auto before = MapAnnotationPosition::resolve(baseline, attached.first());
    test_harness.expectTrue(moved.setNodeCoordinate(b, coordinate(50.004, 8.003)),
        "move fixture endpoint");
    const auto after = MapAnnotationPosition::resolve(
        moved.networkHydraulicDistribution(), attached.first());
    test_harness.expectTrue(before && after && !close(*before, *after),
        "link note follows its changed polyline geometry");
}

// A single event may delete a hydraulic member AND update multiple annotations.
// The local queue, restart recovery, and fenced save request must keep those
// changes inseparable; a missing detachment is invalid even if hydraulic edits
// alone would have a valid network candidate.
void testAtomicAnnotationDetachmentDraftReplay()
{
    NetworkHydraulicDistribution baseline;
    baseline.uuid = createUuidV7();
    baseline.id = QStringLiteral("Mixed deletion network");
    HydraulicNodeJunction junction;
    junction.uuid = createUuidV7();
    junction.id = QStringLiteral("J1");
    junction.coordinate_wgs84 = coordinate(50.0, 8.0);
    baseline.nodes_junctions.append(junction);

    QList<MapAnnotation> attached;
    for (int index = 0; index < 2; ++index)
    {
        MapAnnotation annotation;
        annotation.uuid = createUuidV7();
        annotation.text = QStringLiteral("Annotation %1").arg(index);
        annotation.position_wgs84 = coordinate(50.0001, 8.0001);
        MapAnnotationAnchor anchor;
        anchor.entity_uuid = junction.uuid;
        anchor.entity_type = QStringLiteral("HydraulicNodeJunction");
        anchor.offset_east_m = 12.0 + index * 15.0;
        anchor.offset_north_m = -8.0;
        annotation.anchor = anchor;
        attached.append(annotation);
    }
    MapAnnotation free_standing;
    free_standing.uuid = createUuidV7();
    free_standing.text = QStringLiteral("Unattached");
    free_standing.position_wgs84 = coordinate(49.9, 8.1);
    attached.append(free_standing);

    HydraulicData live;
    live.replaceNetworkHydraulicDistribution(baseline, {}, attached);
    QList<QByteArray> events;
    QObject::connect(&live, &HydraulicData::signalLogicalEditRecorded, &live,
        [&events](const QByteArray &event) { events.append(event); });
    test_harness.expectTrue(!live.deleteJunction(junction.uuid) && events.isEmpty(),
        "read-only network cannot perform an implicit annotation detachment");
    live.setLogicalEditCaptureEnabled(true);
    test_harness.expectTrue(live.deleteJunction(junction.uuid) && events.size() == 1 &&
        live.mapAnnotations().size() == 3 &&
        live.networkHydraulicDistribution().nodes_junctions.isEmpty(),
        "one captured deletion detaches two labels and removes one junction");
    if (events.size() != 1)
        return;
    const QByteArray event_bytes = events.first();
    const std::optional<aowis::model::ModelEditTransaction> transaction = decoded(event_bytes);
    int detach_edits = 0;
    int member_deletions = 0;
    if (transaction)
        for (const aowis::model::ModelEntityEdit &edit : transaction->edits)
        {
            if (edit.entityType == QStringLiteral("map.annotation") &&
                edit.before && edit.after && edit.ownerLayerId)
                ++detach_edits;
            if (edit.entityType == QStringLiteral("HydraulicNodeJunction") &&
                edit.before && !edit.after)
                ++member_deletions;
        }
    test_harness.expectTrue(transaction && detach_edits == 2 && member_deletions == 1,
        "one MODEL event contains the hydraulic delete and both annotation updates");
    for (int index = 0; index < 2; ++index)
    {
        const std::optional<CoordinateWGS84> expected =
            MapAnnotationPosition::resolve(baseline, attached.at(index));
        const MapAnnotation &stored = live.mapAnnotations().at(index);
        test_harness.expectTrue(expected && !stored.anchor &&
            std::abs(stored.position_wgs84.latitude_deg - expected->latitude_deg) < 1e-9 &&
            std::abs(stored.position_wgs84.longitude_deg - expected->longitude_deg) < 1e-9,
            "detached annotation retains its last resolved geographic position");
    }
    test_harness.expectTrue(live.mapAnnotations().at(2).uuid == free_standing.uuid &&
        !live.mapAnnotations().at(2).anchor,
        "unrelated annotations remain unchanged");

    QTemporaryDir directory;
    const QUuid repository_id = createUuidV7();
    const QUuid draft_id = createUuidV7();
    PersonalDraftEditStage stage;
    QString error;
    test_harness.expectTrue(directory.isValid() &&
        stage.open(directory.path(), repository_id, draft_id, baseline, {}, &error, attached) &&
        stage.append(event_bytes, &error) && stage.pendingCount() == 1 &&
        stage.visibleNetwork().nodes_junctions.isEmpty() &&
        !stage.visibleAnnotations().at(0).anchor &&
        stage.persistedNetwork().nodes_junctions.size() == 1 &&
        stage.persistedAnnotations().at(0).anchor.has_value(),
        "mixed delete stages both domains in exactly one durable queue record");
    if (!stage.isOpen())
        return;
    NetworkHydraulicDistribution proposed;
    QList<PersonalWorkingCopyChange> changes;
    QList<HydraulicDraftMembershipEdit> membership;
    QUuid layer;
    test_harness.expectTrue(stage.prepareOldest(proposed, changes, membership, &error, &layer) &&
        !layer.isNull() && proposed.nodes_junctions.isEmpty() &&
        changes.size() == 1 && changes.first().deleted &&
        membership.size() == 1 && !membership.first().inserted,
        "one fenced DVMDB Save carries both the layer and hydraulic membership intent");
    stage.close();

    PersonalDraftEditStage resumed;
    test_harness.expectTrue(resumed.open(directory.path(), repository_id, draft_id,
        baseline, {}, &error, attached, layer) && resumed.pendingCount() == 1 &&
        resumed.visibleNetwork().nodes_junctions.isEmpty() &&
        resumed.visibleAnnotations().size() == attached.size() &&
        !resumed.visibleAnnotations().first().anchor &&
        resumed.persistedAnnotations().first().anchor.has_value(),
        "mixed event replays both domains after crash before acknowledgement");
    test_harness.expectTrue(resumed.acknowledgeOldest(event_bytes, &error) &&
        resumed.pendingCount() == 0 &&
        resumed.persistedNetwork().nodes_junctions.isEmpty() &&
        !resumed.persistedAnnotations().at(0).anchor &&
        !resumed.persistedAnnotations().at(1).anchor,
        "acknowledgement advances both persisted candidates together");
    resumed.close();

    // Removing only the first annotation update must not allow a dangling
    // anchor to be queued, including when the hydraulic deletion is otherwise
    // a valid standalone operation.
    if (transaction)
    {
        aowis::model::ModelEditTransaction incomplete = *transaction;
        for (qsizetype index = 0; index < incomplete.edits.size(); ++index)
            if (incomplete.edits.at(index).entityType == QStringLiteral("map.annotation"))
            {
                incomplete.edits.removeAt(index);
                break;
            }
        const QByteArray invalid = aowis::model::ModelEditTransactionCodec::encode(incomplete);
        PersonalDraftEditStage rejected;
        const QUuid other_draft = createUuidV7();
        test_harness.expectTrue(!invalid.isEmpty() &&
            rejected.open(directory.path(), repository_id, other_draft,
                          baseline, {}, &error, attached) &&
            !rejected.append(invalid, &error) && rejected.pendingCount() == 0 &&
            rejected.visibleNetwork().nodes_junctions.size() == 1 &&
            rejected.visibleAnnotations().at(0).anchor.has_value(),
            "a partial detach transaction is rejected without changing the local draft");
    }
}

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    test_harness.runCase("INT-04 unsupplied network draft survives restart",
                         testUnsolvableNetworkDraftSurvivesRestart);
    test_harness.runCase("INT-05 complete network queue round-trip",
                         testInt05CompleteNetworkQueueRoundTrip);
    test_harness.runCase("INT-05 mixed root and member event", testMixedNetworkRootAndEntityQueueRoundTrip);
    test_harness.runCase("Network-root metadata capture and replay", testNetworkRootMetadataCaptureAndReplay);
    test_harness.runCase("Terrain-relative 3D node creation", testTerrainRelativeNodeCreationIsAtomic);
    test_harness.runCase("Atomic 3D node movement", testTerrainAwareNodeMovementIsAtomic);
    test_harness.runCase("Atomic selected-group 3D movement",
                         test3dSelectedGroupGeometryIsAtomic);
    test_harness.runCase("3D link creation preserves hydraulic heights",
                         test3dSharedLinkCreationKeepsHydraulicElevations);
    test_harness.runCase("Only watched entities", testCaptureOnlyTouchedEntities);
    test_harness.runCase("All 17 hydraulic collections", testAllHydraulicEntityCollectionCapture);
    test_harness.runCase("Hydraulic collection UUID ambiguity", testAmbiguousAndNullHydraulicCapture);
    test_harness.runCase("HydraulicData logical operations", testHydraulicDataLogicalOperations);
    test_harness.runCase("Pipe split keeps canonical collection order",
                         testPipeSplitKeepsCanonicalCollectionOrder);
    test_harness.runCase("Hydraulic property capture and no-op", testPropertyCaptureAndNoop);
    test_harness.runCase("Pump simple control capture and cascades", testPumpSimpleControlCaptureAndCascades);
    test_harness.runCase("Rule control reference cascades", testRuleControlDeletionCascades);
    test_harness.runCase("Pipe rejoin control cascades", testPipeRejoinCapturesControlCascades);
    test_harness.runCase("Rule control CRUD", testRuleControlCrud);
    test_harness.runCase("Anchored annotation geodesy and durable event guards",
                         testMapAnnotationAnchorGeodesyAndEvents);
    test_harness.runCase("Annotation editing session is one History item",
                         testMapAnnotationEditSessionIsOneEvent);
    test_harness.runCase("Map annotations travel with the network", testMapAnnotationsTravelWithTheNetwork);
    test_harness.runCase("Revisioned map annotations: stage, acknowledgement and restart",
                         testRevisionedMapAnnotationDraftEditing);
    test_harness.runCase("Atomic annotation group move and delete", testAnnotationMultiSelectionBatchIsAtomic);
    test_harness.runCase("Atomic annotation detach: mixed queue, restart and fail-closed replay",
                         testAtomicAnnotationDetachmentDraftReplay);
    test_harness.runCase("Link annotation geometry, atomic deletion and replay",
                         testLinkAnnotationGeometryAndReplay);
    test_harness.runCase("Point annotation detachment across four entity types",
                         testAnnotationDetachmentForAllTargetTypes);
    test_harness.runCase("Hydraulic library reference guards", testHydraulicLibraryReferenceValidation);
    test_harness.runCase("Hydraulic library CRUD and draft replay", testHydraulicLibraryCrud);
    test_harness.runCase("Atomic library create and assign", testHydraulicLibraryCreateAndAssign);
    test_harness.runCase("Pump and valve library assignment replay", testPumpValveLibraryAssignmentReplay);
    test_harness.runCase("Atomic contextual pattern assignments", testHydraulicPatternCreateAndAssign);
    test_harness.runCase("Hydraulic library deletion dependency guards", testHydraulicLibraryDeleteReferences);
    test_harness.runCase("Cascading node deletion", testCascadingNodeDeletionIsOneTransaction);
    test_harness.runCase("Hydraulic event to canonical DVMDB records", testOrderedHydraulicDraftRecordMapping);
    test_harness.runCase("Hydraulic membership intent mapping", testHydraulicDraftMembershipIntents);
    test_harness.runCase("Capture to durable offline queue", testCapturedOperationsEnterDurableQueue);
    test_harness.runCase("Verified draft staging and recovery", testVerifiedDraftStageReplayAndAck);
    test_harness.runCase("Structural editing across draft restarts", testStructuralDraftRecoveryAcrossRestart);
    test_harness.runCase("Reject unverified draft replay", testDraftStageRejectsOutOfOrderReplay);
    test_harness.runCase("Refuse unsaveable draft event", testDraftStageRefusesUnsaveableEvent);
    return test_harness.finish();
}
