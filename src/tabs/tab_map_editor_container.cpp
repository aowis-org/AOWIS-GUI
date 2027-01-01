#include "map/core/map_annotation_distribution_targets.h"
#include "map/core/map_annotation_display_scale.h"
#include "config/live_ui_text.h"
#include "tabs/tab_map_editor_container.h"
#include "tabs/map_mode_tool_panel.h"
#include "config/gui_configuration.h"
#include "config/shortcut_registry.h"
#include "config/controller_bindings.h"

#include "network/network_symbology_rendering.h"
#include "map/bgfx/map_bgfx_2d_imagery_layout.h"
#include "map/host/map_bgfx_editor_icons.h"
#include "map/host/map_bgfx_editor_overlay.h"
#include "map/host/map_bgfx_globe_hud_controller.h"
#include "map/bgfx/map_bgfx_pan_reuse.h"
#include "map/host/map_bgfx_surface.h"
#include "map/editor/map_canvas_projection.h"
#include "map/editor/map_canvas_entities.h"
#include "map/editor/map_annotation_input_policy.h"
#include "map/editor/map_annotation_height_interaction.h"
#include "map/editor/map_annotation_hit_area.h"
#include "map/editor/map_annotation_selection.h"
#include "tabs/tab_map_monitor_container.h"
#include "tabs/map_workspace_mode.h"
#include "map/render/map_entity_pixmap_renderer.h"

#include <QCoreApplication>
#ifndef Q_OS_WASM
#include <QGeoCoordinate>
#include <QGeoPositionInfo>
#endif
#include <QDebug>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMenu>
#include <QPushButton>
#ifdef Q_OS_WASM
#include "widgets/wasm_popup_menu.h"
#endif
#include <QHideEvent>
#include <functional>
#include <QMouseEvent>
#include <QShortcut>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

namespace
{
void bindEditorShortcut(QAbstractButton *button, GuiShortcutId id,
                        const char *label, QObject *context)
{
    if (button == nullptr || context == nullptr)
        return;

    const std::function<void()> refresh = [button, id, label] {
        button->setText(QStringLiteral("[%1] %2").arg(guiShortcutPresentation(id), LiveUiText::translate(label)));
        button->setShortcut(guiShortcutRegistry().keySequence(id));
    };
    LiveUiText::bind(button, refresh);
    installShortcutEditContextMenu(button, id);
    guiControllerClicks(button, id);
    QObject::connect(&guiShortcutRegistry(), &GuiShortcutRegistry::shortcutChanged, button,
                     [refresh, id](GuiShortcutId changed_id) {
        if (changed_id == id)
            refresh();
    });
}

// Label symbol boxes of the editor's icons (MapEntityPixmapRenderer rects at
// the editor's entity width): nodes bottom-anchored on their position,
// pumps and valves centred on the link's middle, pipes none. Memoized per
// entity type and width (the labels ask once per on-screen entity).
class EditorLabelSymbols
{
public:
    MapBgfxHudRect node(InfrastructureEntity entity_type, int width)
    {
        return rect(entity_type, width, false);
    }
    MapBgfxHudRect link(InfrastructureEntity entity_type, int width)
    {
        if (entity_type == InfrastructureEntity::Pipe)
            return MapBgfxHudRect();
        return rect(entity_type, width, true);
    }

private:
    MapBgfxHudRect rect(InfrastructureEntity entity_type, int width, bool centered)
    {
        const quint64 key = (quint64(quint8(entity_type)) << 33) | (quint64(centered) << 32)
            | quint64(quint32(width));
        const QHash<quint64, MapBgfxHudRect>::const_iterator found = this->rects.constFind(key);
        if (found != this->rects.cend())
            return found.value();
        const QString path = MapEntityPixmapRenderer::pixmapPathForEntity(entity_type);
        const QRectF bounds = centered
            ? this->metrics.centeredRect(QPointF(0.0, 0.0), path, width)
            : this->metrics.bottomAnchoredRect(QPointF(0.0, 0.0), path, width);
        const MapBgfxHudRect result{bounds.x(), bounds.y(), bounds.width(), bounds.height()};
        this->rects.insert(key, result);
        return result;
    }

    MapEntityPixmapRenderer metrics;
    QHash<quint64, MapBgfxHudRect> rects;
};
}


MapEditorContainer::MapEditorContainer(MapModel *map_model, MapTileRepository *tile_repository,
                                       MapTerrainRepository *terrain_repository,
                                       HydraulicData *hydraulic_data, GpsProvider *gps,
                                       EntityInspectorDock *map_inspector, MapMonitorContainer *monitor, QWidget *parent)
    : QWidget{parent},
    hydraulic_data( hydraulic_data ),
    gps( gps ),
    map_inspector( map_inspector ),
    monitor( monitor ),
    map_model( map_model ),
    tile_repository( tile_repository ),
    terrain_repository( terrain_repository ),
    map_stack( new QWidget(this) ),
    map_stack_layout( new QStackedLayout(this->map_stack) ),
    map( monitor->getMap() ),
    map_canvas( new MapCanvasWidget(this->map_model, this->map, this->hydraulic_data, this->map_stack) ),
    renderer_status( new QLabel(this->map_stack) ),
    editor_controller( new MapEditorController(this->map_model, this->map_canvas->mapCanvasEntities(), this) ),
    map_menu( new MapEditorMenuWidget(this->map, this->map_canvas, this->editor_controller,
                                      this->terrain_repository, CanvasMode::Edit, this) ),
    layout( new QHBoxLayout(this) )
{
    this->map_canvas->setEditorController(this->editor_controller);
    connect(this->map_canvas->mapCanvasEntities(), &MapCanvasEntities::attachedAnnotationRequested,
            this->map_inspector, &EntityInspectorDock::beginAttachedMapAnnotation);

    setContentsMargins(0, 0, 0, 0);
    this->layout->setContentsMargins(0, 0, 0, 0);
    this->layout->setSpacing(0);
    
    this->tool_panel = new MapModeToolPanel(
        this->map_menu, Sizes::SidebarMapEditLeftWidth,
        MapModeToolPanel::ScrollbarWidthPolicy::Fixed, true, this);

    // Legacy offscreen stack: editor input and state only. The visible map,
    // navigation and bgfx surface are owned by the shared Maps viewport.
    this->map_stack_layout->setContentsMargins(0, 0, 0, 0);
    this->map_stack_layout->setSpacing(0);
    this->map_stack_layout->setStackingMode(QStackedLayout::StackAll);
    
    // The editor canvas is an offscreen event target. The live map is always
    // in the workspace-owned monitor viewport.
    this->map_stack_layout->addWidget(this->map_canvas);
    this->map_stack_layout->setCurrentWidget(this->map_canvas);
    // Renderer status stays here for compatibility with the existing menu;
    // the monitor controller owns the only actual renderer status.
    this->renderer_status->setAlignment(Qt::AlignCenter);
    this->renderer_status->setWordWrap(true);
    this->renderer_status->setAutoFillBackground(false);
    this->renderer_status->setAttribute(Qt::WA_TranslucentBackground);
    this->renderer_status->setAttribute(Qt::WA_TransparentForMouseEvents);
    this->map_stack_layout->addWidget(this->renderer_status);
    // HUD routing and the map fullscreen window's close button.
    this->map_canvas->installEventFilter(this);
    this->map_stack->installEventFilter(this);
    setupBgfxEditor();
    
    this->layout->addWidget(this->tool_panel);
    this->layout->addWidget(this->map_stack);

    connect(this->map_menu, &MapEditorMenuWidget::signalSlideOpacityChanged,
            this->map_canvas, &MapCanvasWidget::setBackgroundOpacity);
    connect(this->map_menu->mapNavigationWidget(), &MapNavigationWidget::signalIconSizeChanged,
            this->map_canvas, &MapCanvasWidget::setIconSizePercent);
    // The opacity slider follows whether there is a network to show:
    // leftmost without one, NetworkOpacityPercent once one is loaded, left
    // again when it is deleted (MapNavigationWidget::setNetworkPresent()).
    const std::function<void()> sync_network_present = [this]()
    {
        const NetworkRenderSnapshot &snapshot = this->hydraulic_data->networkRenderSnapshot();
        this->map_menu->mapNavigationWidget()->setNetworkPresent(
            !snapshot.nodes.isEmpty() || !snapshot.links.isEmpty());
    };
    connect(this->hydraulic_data, &HydraulicData::signalNetworkLoaded, this, sync_network_present);
    connect(this->hydraulic_data, &HydraulicData::signalNetworkLoaded, this, [this] {
        if (!this->annotation_context_move_uuid.isNull())
            cancelAnnotationContextMove();
    });
    connect(this->hydraulic_data, &HydraulicData::signalNetworkGeometryChanged, this,
            [sync_network_present](quint64) { sync_network_present(); });
    sync_network_present();
    connect(this->hydraulic_data, &HydraulicData::signalMapAnnotationsChanged,
            this, &MapEditorContainer::refreshAnnotationOverlay);
    // Drafts belong to the editor session, not the currently visible
    // Inspector widget. Every right-click adds a stable, independently
    // selectable local placeholder until valid text can be persisted.
    connect(this->map_inspector, &EntityInspectorDock::mapAnnotationDraftsChanged,
            this, &MapEditorContainer::refreshAnnotationOverlay);
    const auto refresh_annotation_browser = [this] {
        this->map_menu->setAnnotationBrowserAvailable(
            !this->hydraulic_data->mapAnnotations().isEmpty()
            || !this->map_inspector->pendingMapAnnotations().isEmpty());
    };
    connect(this->hydraulic_data, &HydraulicData::signalMapAnnotationsChanged,
            this, refresh_annotation_browser);
    connect(this->map_inspector, &EntityInspectorDock::mapAnnotationDraftsChanged,
            this, refresh_annotation_browser);
    connect(this->map_menu, &MapEditorMenuWidget::signalBrowseAnnotationsRequested,
            this, [this] {
        if (!this->hydraulic_data->mapAnnotations().isEmpty())
            this->map_inspector->showMapAnnotation(
                this->hydraulic_data->mapAnnotations().first().uuid);
        else if (!this->map_inspector->pendingMapAnnotations().isEmpty())
            this->map_inspector->showMapAnnotation(
                this->map_inspector->pendingMapAnnotations().first().uuid);
    });
    refresh_annotation_browser();
    connect(this->map_inspector, &EntityInspectorDock::mapAnnotationSelected,
            this, [this](const QUuid &uuid)
    {
        // A rectangle can select hydraulic entities and one annotation in the
        // same gesture. Showing that Inspector must not replace that selection.
        if (this->applying_annotation_rectangle_selection)
            return;
        // Choosing one annotation is an ordinary replace-selection operation.
        // An old network selection must not be deleted by the same Delete click.
        this->map_canvas->mapCanvasEntities()->clearSelectedEntities();
        this->selected_annotation_uuid = uuid;
        this->selected_annotation_uuids = {uuid};
        updateAnnotationDeleteAvailability();
        refreshAnnotationOverlay();
    });
    connect(this->editor_controller, &MapEditorController::signalEntitySelectionChanged,
            this, [this](bool selected)
    {
        if (!selected || this->selected_annotation_uuids.isEmpty()
            || this->editor_controller->rectangleDragging())
            return;
        this->selected_annotation_uuids.clear();
        this->selected_annotation_uuid = QUuid();
        refreshAnnotationOverlay();
    });
    connect(this->editor_controller, &MapEditorController::signalEntityRectangleScreenSelected,
            this, &MapEditorContainer::selectAnnotationsInRectangle);
    connect(this->editor_controller,
            &MapEditorController::signalEntityRectangleScreenSelectionUpdated,
            this, &MapEditorContainer::selectAnnotationsInRectangle);
    connect(this->map_menu, &MapEditorMenuWidget::signalDeleteSelectionRequested,
            this, [this]()
    {
        if (deleteSelectedAnnotations())
            this->editor_controller->deleteSelectedEntities();
    });
    connect(this->map_menu, &MapEditorMenuWidget::signalMapEditorGuideVisibilityChanged, this, &MapEditorContainer::signalMapEditorGuideVisibilityChanged);
    connect(this->map_menu, &MapEditorMenuWidget::signalEditNetworkSectionActive, this, &MapEditorContainer::signalEditNetworkSectionActive);
    // The Inspector owns the independent local drafts. Mirror them to the
    // Monitor controller so switching modes cannot make them disappear.
    const std::function<void()> mirror_drafts = [this]()
    {
        if (this->monitor != nullptr)
            this->monitor->setPendingMapAnnotations(this->map_inspector->pendingMapAnnotations());
    };
    connect(this->map_inspector, &EntityInspectorDock::mapAnnotationDraftsChanged,
            this, mirror_drafts);
    mirror_drafts();
    
    this->map_canvas->setFocusPolicy(Qt::StrongFocus);
    QTimer::singleShot(0, this->map_canvas, [this]()
    {
        this->map_canvas->setFocus(Qt::OtherFocusReason);
    });
}

MapEditorContainer::~MapEditorContainer()
{
    // The shortcut is hosted by the visible viewport, not this hidden controller.
    delete this->bgfx_fullscreen_shortcut;
    this->bgfx_fullscreen_shortcut = nullptr;
    // The resolvers capture the bgfx surface (the monitor's destructor).
    // The shared MapWidget resolvers belong to the workspace monitor.
    this->editor_controller->setGlobeCoordinateResolver(MapEditorController::ScreenCoordinateResolver());
    this->map_canvas->mapCanvasEntities()->setTerrainElevationResolver(
        MapCanvasEntities::TerrainElevationResolver());
}

void MapEditorContainer::hideEvent(QHideEvent *event)
{
    // The main navigation switched to another page (not a minimized
    // window: spontaneous): the cache sections' selections are left behind
    // with the tool.
    if (!event->spontaneous())
        this->map_menu->clearCacheSelections();
    QWidget::hideEvent(event);
}

void MapEditorContainer::showRendererStatus(const QString &text)
{
    this->renderer_status->setText(text);
    this->renderer_status->show();
    this->map_stack_layout->setCurrentWidget(this->renderer_status);
    this->renderer_status->raise();
}

void MapEditorContainer::connectRenderSurfaceSync()
{
    connect(this->hydraulic_data, &HydraulicData::signalNetworkLoaded,
            this, &MapEditorContainer::syncRenderSurfaceNetworkSnapshot);
    connect(this->hydraulic_data, &HydraulicData::signalNetworkGeometryChanged,
            this, [this](quint64)
    {
        syncRenderSurfaceNetworkSnapshot();
    });
    // Renames (no geometry change): the labels' IDs follow the snapshot.
    connect(this->hydraulic_data, &HydraulicData::signalNodeChanged,
            this, [this](InfrastructureEntity, const QUuid &)
    {
        if (this->shared_editor_mode && this->bgfx_surface != nullptr)
            this->bgfx_surface->setNetworkSnapshot(this->hydraulic_data->networkRenderSnapshot());
    });
    connect(this->hydraulic_data, &HydraulicData::signalLinkChanged,
            this, [this](InfrastructureEntity, const QUuid &)
    {
        if (this->shared_editor_mode && this->bgfx_surface != nullptr)
            this->bgfx_surface->setNetworkSnapshot(this->hydraulic_data->networkRenderSnapshot());
    });
    connect(this->hydraulic_data, &HydraulicData::signalDemandPointChanged,
            this, [this](const QUuid &)
    {
        if (this->shared_editor_mode && this->bgfx_surface != nullptr)
            this->bgfx_surface->setNetworkSnapshot(this->hydraulic_data->networkRenderSnapshot());
    });
    connect(this->map_canvas->mapCanvasEntities(),
            &MapCanvasEntities::signalVisualStateChanged,
            this, [this](quint64)
    {
        syncRenderSurfaceEditorState();
    });
    connect(this->editor_controller, &MapEditorController::signalStateChanged,
            this, [this]
    {
        syncRenderSurfaceEditorState();
        this->map_canvas->requestRenderUpdate();
    });
    // No symbology work on zoom changes: the editor's GPU network has fixed
    // pixel sizes and no GPU icons (the overlay draws them), so the colour
    // stream never depends on the zoom.
}

void MapEditorContainer::syncRenderSurfaceNetworkSnapshot()
{
    if (!this->shared_editor_mode || this->bgfx_surface == nullptr
        || this->hydraulic_data == nullptr)
        return;

    this->bgfx_surface->setNetworkSnapshot(this->hydraulic_data->networkRenderSnapshot());
    applyRenderSurfaceEditorSymbology();
    syncRenderSurfaceEditorState();
}

void MapEditorContainer::syncRenderSurfaceEditorState()
{
    if (!this->shared_editor_mode || this->bgfx_surface == nullptr
        || this->hydraulic_data == nullptr)
        return;

    // Called on every editor state change (pointer moves included) and on
    // every visual state change, also while the editor is hidden (synced map
    // movement): build the full visual state only when a move is involved.
    if (!this->map_canvas->mapCanvasEntities()->isMoveActive()
        && this->render_move_session_id == 0 && !this->render_full_network_move)
        return;

    const MapEditorVisualState state = this->map_canvas->visualState();
    const NetworkRenderSnapshot &snapshot = this->hydraulic_data->networkRenderSnapshot();

    if (!state.move.active)
    {
        if (this->render_move_session_id != 0 || this->render_full_network_move)
        {
            this->render_move_session_id = 0;
            this->render_full_network_move = false;
            this->render_move_start_mouse_position = QPointF();
            this->render_move_translation = QPointF();
            this->bgfx_surface->setNetworkScreenTranslation(QPointF());
            this->bgfx_surface->setHiddenEntityUuids(QSet<QUuid>());
        }
        return;
    }

    // A move session hides the dragged entities in the GPU network (the
    // overlay draws them moving) - or, when the whole network moves, shifts
    // the GPU network instead (camera offset, no upload).
    if (this->render_move_session_id != state.move.session_id)
    {
        this->render_move_session_id = state.move.session_id;
        this->render_move_start_mouse_position = state.placement.mouse_position;

        QSet<QUuid> hidden_entity_uuids;
        hidden_entity_uuids.reserve(state.move.markers.size() + state.move.links.size());
        for (const MapEditorDynamicMarkerVisualState &marker : state.move.markers)
            hidden_entity_uuids.insert(marker.uuid);
        for (const MapEditorDynamicLinkVisualState &link : state.move.links)
            hidden_entity_uuids.insert(link.uuid);

        this->render_full_network_move = !hidden_entity_uuids.isEmpty();
        if (this->render_full_network_move)
        {
            for (const NetworkRenderNode &node : snapshot.nodes)
            {
                if (!hidden_entity_uuids.contains(node.uuid))
                {
                    this->render_full_network_move = false;
                    break;
                }
            }
        }
        if (this->render_full_network_move)
        {
            for (const NetworkRenderLink &link : snapshot.links)
            {
                if (!hidden_entity_uuids.contains(link.uuid))
                {
                    this->render_full_network_move = false;
                    break;
                }
            }
        }

        if (this->render_full_network_move)
            this->bgfx_surface->setHiddenEntityUuids(QSet<QUuid>());
        else
            this->bgfx_surface->setHiddenEntityUuids(hidden_entity_uuids);
    }

    if (this->render_full_network_move)
    {
        const QPointF translation_pixels =
            state.placement.mouse_position - this->render_move_start_mouse_position;
        this->render_move_translation = translation_pixels;
        this->bgfx_surface->setNetworkScreenTranslation(translation_pixels);
        return;
    }

    this->render_move_translation = QPointF();
    this->bgfx_surface->setNetworkScreenTranslation(QPointF());
}

void MapEditorContainer::applyRenderSurfaceEditorSymbology()
{
    if (!this->shared_editor_mode || this->bgfx_surface == nullptr
        || this->hydraulic_data == nullptr)
        return;

    // The editor look: black pipes and node dots, brown device links, no
    // GPU icons in either projection: the editor overlay draws the same
    // full-colour pixmaps in 2D and projected onto the 3D globe. No flow.
    MapNetworkRenderSymbology symbology;
    symbology.node_size_unit = NetworkSymbologySizeUnit::Pixels;
    symbology.node_size_px = 10;
    symbology.node_size_m = NetworkSymbologyDefaultNodeSizeM;
    // No generic GPU icons: the editor overlay owns the icon presentation.
    symbology.icon_size_unit = NetworkSymbologySizeUnit::Pixels;
    symbology.icon_size_px = NetworkSymbologyDefaultIconSizePx;
    symbology.icon_size_m = NetworkSymbologyDefaultIconSizeM;
    symbology.show_icons = false;
    symbology.link_thickness_unit = NetworkSymbologySizeUnit::Pixels;
    symbology.link_thickness_px = NetworkSymbologyDefaultLinkThicknessPx;
    symbology.link_thickness_m = NetworkSymbologyDefaultLinkThicknessM;
    symbology.show_flow_direction = false;
    symbology.visual_heatmap = VisualHeatmap::None;

    // Visual None everywhere: the base colours are the editor look (the
    // GPU colours every entity from its class, no per-entity data).
    symbology.node_base_color = qRgb(0, 0, 0);
    symbology.pipe_base_color = qRgb(0, 0, 0);
    symbology.device_link_base_color = qRgb(139, 90, 43);

    this->bgfx_surface->setSymbology(symbology);
}

void MapEditorContainer::setupBgfxEditor()
{
    // Map editor on bgfx (roadmap Phase 2). bgfx draws imagery, the static
    // network in the editor look, every editor overlay, map labels and the
    // HUD; MapCanvasWidget stays the input owner (editor controller first,
    // then MapWidget navigation) and paints nothing.
    MapBgfxSurface *surface = this->monitor->sharedBgfxSurface();
    Q_ASSERT(surface != nullptr);
    // The globe is offered (MapBgfxSurface's default): 3D shows the terrain
    // and the network. Shared editing previews and terrain-aware node
    // creation are enabled; links and movement remain guarded.
    // Never rename, reparent, hide or restart the workspace-owned surface.
    this->bgfx_surface = surface;
    // Editor HUD: crosshair, scale bar, the fullscreen button with the
    // 2D/3D switch (3D is offered once the bgfx globe initialized), the pan
    // joystick and the zoom buttons; in 3D the globe HUD (compass, camera
    // sliders, terrain toggles) as in the monitor.
    // HUD mode settings are activated in activateSharedSurface().
    this->bgfx_globe_hud = new MapBgfxGlobeHudController(this->map_model, this);
    this->editor_hud_action_handler = [this](const MapBgfxHud::Command &command)
    {
        switch (command.action)
        {
            case MapBgfxHud::Action::GlobeSlider:
            case MapBgfxHud::Action::GlobeSliderReset:
            case MapBgfxHud::Action::CompassDrag:
            case MapBgfxHud::Action::CompassWheel:
                this->bgfx_globe_hud->handleCommand(command);
                break;
            case MapBgfxHud::Action::JoystickDrag:
                this->map->beginJoystickPan(command.position);
                break;
            default:
                handleBgfxHudAction(static_cast<int>(command.action), command.value);
                break;
        }
    };
    // The joystick's knob follows MapWidget's captured drag, its arrows also
    // the held keyboard pan keys.
    connect(this->map, &MapWidget::joystickChanged, surface,
            [surface](QPointF deflection, bool active) { surface->setHudJoystick(deflection, active); });
    connect(this->map, &MapWidget::navigationGestureChanged, surface,
            [surface](int gesture) { surface->setHudNavigationGesture(gesture); });
    connect(this->map, &MapWidget::keyboardPanChanged, surface,
            [surface](QPointF direction) { surface->setHudKeyboardPan(direction); });
    // Keys stay on the canvas (editor keys, window shortcuts of the tools).
    // The native window remains focusable; key handlers forward editor keys.
    // Node dots at their true positions, exactly under the overlay icons and
    // the editor's hit testing (the monitor spreads coincident nodes).
    // Exact-position geometry is selected when editor mode becomes active.

    // Desktop events are forwarded to the editor canvas by the shared bgfx
    // surface. WASM events arrive through the monitor MapWidget event filter.
    // Shared input handlers are installed on entering editor mode.

    surface->setTileRepository(this->tile_repository);
    // DEM tiles for the globe's relief, and terrain-aware navigation and
    // picking as in the monitor: pointer coordinates with DEM altitude,
    // globe pans on the drawn terrain, the tile selection's corners on it.
    surface->setTerrainRepository(this->terrain_repository);
    this->map_canvas->mapCanvasEntities()->setTerrainElevationResolver(
        [this](const CoordinateWGS84 &coordinate) -> std::optional<double>
    {
        if (this->bgfx_surface == nullptr)
            return std::nullopt;
        double elevation_m = 0.0;
        if (!this->bgfx_surface->cachedTerrainElevationAtCoordinate(coordinate, &elevation_m)
            || !std::isfinite(elevation_m))
            return std::nullopt;
        return elevation_m;
    });
    this->editor_controller->setGlobeCoordinateResolver(
        [surface](const QPointF &screen_position, CoordinateWGS84 *coordinate)
    {
        return surface->terrainCoordinateAtScreen(screen_position, coordinate, true);
    });
    // The editor overlay draws its pixmaps in both 2D and globe modes.
    // The 2D and the globe overlay share the surface's overlay canvas: the
    // 2D builder must not reuse (pan) a canvas the globe frames rebuilt.
    // The same overlay instance paints the globe sprites and records their
    // hit rectangles. Its hit data is read only while Editor mode is active.
    const std::shared_ptr<MapBgfxEditorOverlay> overlay = std::make_shared<MapBgfxEditorOverlay>();
    this->editor_annotation_hit_overlay = overlay;
    const std::function<void(MapViewMode)> update_editor_projection = [this, overlay](MapViewMode mode)
    {
        MapCanvasEntities *entities = this->map_canvas->mapCanvasEntities();
        if (mode != MapViewMode::Globe)
        {
            entities->setProjection(std::make_unique<MapCanvasFlatProjection>(this->map_model));
            return;
        }
        // One editor state machine: only the camera/terrain ray and renderer
        // hit candidate differ. No edit operation is implemented here.
        entities->setProjection(std::make_unique<MapCanvasGlobeProjection>(
            [this](const QPointF &point, const QSize &)
                -> std::optional<CoordinateWGS84>
            {
                CoordinateWGS84 coordinate;
                if (this->bgfx_surface == nullptr
                    || !this->bgfx_surface->terrainCoordinateAtScreen(
                        point, &coordinate, true))
                    return std::nullopt;
                return coordinate;
            },
            [this](const CoordinateWGS84 &coordinate, const QSize &)
                -> std::optional<QPointF>
            {
                QPointF projected;
                if (this->bgfx_surface == nullptr
                    || !this->bgfx_surface->globeCoordinateToScreen(coordinate, &projected))
                    return std::nullopt;
                return projected;
            },
            [this, overlay](const QPointF &point, const QSize &)
                -> std::optional<InfrastructureEntityReference>
            {
                if (!this->shared_editor_mode || this->bgfx_surface == nullptr)
                    return std::nullopt;
                // A sprite is a larger, visible target than the underlying
                // geometry. Use exactly the icon rectangles drawn by bgfx;
                // the common entity editor still owns the selection.
                const std::optional<InfrastructureEntityReference> icon_hit =
                    overlay->hitTestGlobeIcon(point);
                if (icon_hit.has_value())
                    return icon_hit;
                const MapRenderHit hit = this->bgfx_surface->hitTest(point);
                if (!hit.isValid() || hit.uuid.isNull())
                    return std::nullopt;
                InfrastructureEntityReference reference;
                reference.type = hit.entity_type;
                reference.uuid = hit.uuid;
                return reference;
            }));
    };
    connect(this->map_model, &MapModel::viewModeChanged, this,
            [this, update_editor_projection](MapViewMode mode)
    {
        cancelAnnotationContextMove();
        update_editor_projection(mode);
        applyRenderSurfaceEditorSymbology();
        this->bgfx_visual_state_dirty = true;
    });
    update_editor_projection(this->map_model->viewMode());
    // Set editor opacity only while editor is active.
    connect(this->map_menu, &MapEditorMenuWidget::signalSlideOpacityChanged,
            surface, [this, surface](int opacity) { if (this->shared_editor_mode) surface->setBackgroundOpacity(opacity); });

#ifndef Q_OS_WASM
    // GPS position dot on the HUD (formerly painted by MapWidget's CPU map;
    // the monitor's wiring).
    if (this->gps != nullptr)
    {
        connect(this->gps, &GpsProvider::positionChanged, surface,
                [surface](const QGeoPositionInfo &info)
        {
            const QGeoCoordinate coordinate = info.coordinate();
            surface->setHudGpsPosition(info.isValid() && coordinate.isValid(),
                                       coordinate.longitude(), coordinate.latitude());
        });
        connect(this->gps, &GpsProvider::gpsDisconnected, surface, [surface]()
        {
            surface->setHudGpsPosition(false, 0.0, 0.0);
        });
    }
#endif

    // Map labels: IDs from the left menu's switches, placed around the
    // editor's icons (the GPU network only has dots here).
    MapNavigationWidget *navigation = this->map_menu->mapNavigationWidget();
    // Editor label settings are installed on mode activation.
    connect(navigation, &MapNavigationWidget::signalLabelSettingsChanged,
            surface, [this, surface](const MapLabelSettings &settings)
    {
        if (this->shared_editor_mode)
            surface->setLabelSettings(settings);
    });
    const std::shared_ptr<EditorLabelSymbols> label_symbols = std::make_shared<EditorLabelSymbols>();
    this->editor_node_label_rect = [this, label_symbols](InfrastructureEntity entity_type)
        {
            return label_symbols->node(entity_type, qMax(1, this->bgfx_visual_state.entity_width));
        };
    this->editor_link_label_rect = [this, label_symbols](InfrastructureEntity entity_type)
        {
            return label_symbols->link(entity_type, qMax(1, this->bgfx_visual_state.entity_width));
        };

    // Editor overlay: built per frame from the cached visual state.
    const std::shared_ptr<MapBgfxEditorIcons> icons = std::make_shared<MapBgfxEditorIcons>();
    overlay->setIconProvider(
        [icons](MapBgfxHudTextCache *cache, InfrastructureEntity entity, const QString &path,
                int width, MapBgfxEditorOverlay::Highlight highlight)
        {
            return icons->icon(cache, entity, path, width, highlight);
        });
    // The last built overlay frame. While the editor's content is unchanged
    // it is drawn again as is (an idle map) or translated (a pure pan: built
    // with a margin around the viewport, rebuilt only when the pan leaves
    // it; map_bgfx_pan_reuse.h). Content with screen-anchored parts (pointer
    // rubber bands, the floating marker, the selection rectangle) and
    // interactive moves get no margin and are rebuilt on every camera change
    // as before.
    struct OverlayFrame
    {
        MapBgfxPanReuse pan;
        // The last build had no screen-anchored parts.
        bool pannable = false;
        quint64 atlas_generation = 0;
        // Annotation glyph atlas generation of the last build, and whether
        // that build still lacked glyphs: a kept draw list is valid only
        // while its glyph quads are complete and point at live entries.
        quint64 glyph_generation = 0;
        bool glyphs_deferred = false;
        // A build with margin exceeded the draw-list budget at this zoom
        // (huge networks): no margin until the zoom changes.
        double margin_overflow_world_pixels = 0.0;
        // The tile selection the last build drew (it is not part of the
        // visual state): a changed selection is never reused.
        quint64 tile_selection_revision = 0;
    };
    const std::shared_ptr<OverlayFrame> overlay_frame = std::make_shared<OverlayFrame>();
    this->editor_overlay_builder = [this, overlay, overlay_frame](MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                                       MapBgfxOverlayGlyphs *glyphs,
                                       const MapBgfx2d::Camera &camera, const QSizeF &viewport)
        {
            const double ratio = cache->devicePixelRatio();
            // The camera-dirty work below only refreshes the pointer's map
            // coordinate, which pannable content does not show.
            const bool content_unchanged = !this->bgfx_visual_state_dirty
                && (overlay_frame->pannable || !this->bgfx_visual_camera_dirty)
                && overlay_frame->atlas_generation == cache->generation()
                && overlay_frame->glyph_generation == glyphs->generation()
                && !overlay_frame->glyphs_deferred
                && overlay_frame->tile_selection_revision
                       == this->editor_controller->tileSelectionRevision();
            QPointF offset;
            if (content_unchanged && overlay_frame->pan.reuse(camera, viewport, ratio, &offset))
            {
                // The GPU repositions a cached draw list. Move its recorded
                // annotation hit rectangles by that exact same offset.
                overlay->setAnnotationHitOffset(offset);
                return offset;
            }
            // Full rebuild only when the editor's content changed; camera
            // motion only moves the pointer's map coordinate (the visual
            // state is O(demand points) and must not run every frame).
            if (this->bgfx_visual_state_dirty)
            {
                this->bgfx_visual_state = this->map_canvas->visualState();
                this->bgfx_visual_state_dirty = false;
                this->bgfx_visual_camera_dirty = false;
            }
            else if (this->bgfx_visual_camera_dirty)
            {
                this->bgfx_visual_camera_dirty = false;
                if (this->bgfx_visual_state.placement.mouse_coordinate_wgs84_valid)
                {
                    this->bgfx_visual_state.placement.mouse_coordinate_wgs84 =
                        this->map_model->wgs84FromScreen(
                            this->bgfx_visual_state.placement.mouse_position.toPoint(),
                            this->map_canvas->size());
                }
            }
            const MapEditorViewportRenderState viewport_state =
                this->map_canvas->viewportRenderState();
            // Screen-anchored or changing with every pointer move: no margin
            // (it would only make each of those rebuilds larger).
            const bool pannable = !this->bgfx_visual_state.placement.creating
                && !this->bgfx_visual_state.placement.floating_marker_visible
                && !this->bgfx_visual_state.move.active
                && !viewport_state.rectangle_selection_visible
                && !this->render_full_network_move
                && overlay_frame->margin_overflow_world_pixels != camera.world_pixels;
            MapBgfxEditorOverlay::Inputs inputs;
            inputs.snapshot = &this->hydraulic_data->networkRenderSnapshot();
            inputs.tile_only = !this->map_menu->isEditNetworkSectionActive();
            inputs.visual_state = &this->bgfx_visual_state;
            inputs.viewport_state = &viewport_state;
            inputs.full_network_move = this->render_full_network_move;
            inputs.full_network_move_translation = this->render_move_translation;
            MapBgfxPanReuse::Build build = overlay_frame->pan.begin(camera, viewport, ratio, pannable);
            inputs.viewport = build.viewport;
            inputs.camera = build.camera;
            QHash<QUuid, CoordinateWGS84> attachment_positions;
            QList<MapAnnotation> annotations = editorAnnotations(&attachment_positions);
            inputs.annotations = &annotations;
            inputs.annotation_attachments = &attachment_positions;
            inputs.annotation_scale_percent = MapAnnotationDisplayScale::DefaultPercent;
            inputs.selected_annotation_uuid = this->selected_annotation_uuid;
            inputs.selected_annotation_uuids = &this->selected_annotation_uuids;
            inputs.dragged_annotation_positions = &this->annotation_drag_previews;
            inputs.dragged_annotation_uuid = this->pressed_annotation_uuid;
            inputs.dragged_annotation_position = this->annotation_drag_preview;
            inputs.glyphs = glyphs;
            overlay->build(canvas, cache, inputs);
            if (canvas->overflowed() && build.margin > 0.0)
            {
                // The margin pushed a huge network over the draw-list budget:
                // this frame exactly, and per pan frame as before at this zoom.
                overlay_frame->margin_overflow_world_pixels = camera.world_pixels;
                build = overlay_frame->pan.begin(camera, viewport, ratio, false);
                inputs.viewport = build.viewport;
                inputs.camera = build.camera;
                overlay->build(canvas, cache, inputs);
            }
            // A margin-expanded build draws at a (-margin,-margin) offset.
            // Apply it to picking as well, without disabling pan reuse.
            overlay->setAnnotationHitOffset(build.offset);
            overlay_frame->pannable = pannable;
            overlay_frame->atlas_generation = cache->generation();
            overlay_frame->glyph_generation = glyphs->generation();
            overlay_frame->glyphs_deferred = glyphs->deferred;
            overlay_frame->tile_selection_revision = this->editor_controller->tileSelectionRevision();
            return build.offset;
        };
    // In 3D the editor needs its same full-colour entity pixmaps as in 2D,
    // not the monitor's generic globe star sprites. Project the icons using
    // the drawn terrain's globe projector, retaining the GPU network mesh.
    this->editor_globe_overlay_builder = [this, overlay](MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                        MapBgfxOverlayGlyphs *glyphs,
                        const MapBgfxSurface::GlobeProjector &projector,
                        const MapBgfxSurface::GlobeElevatedProjector &elevated_projector,
                        const QSizeF &viewport,
                        const MapBgfxGlobeIconIndex::Frustum &frustum)
        {
            const MapEditorViewportRenderState viewport_state =
                this->map_canvas->viewportRenderState();
            const double zoom = this->map_model->view2dContinuousZoom();
            const double base_width = std::clamp(10.0 + (zoom - 16.0) * 10.0, 10.0, 40.0);
            const int width = qMax(1, qRound(base_width
                * this->map_canvas->mapCanvasEntities()->iconSizePercent() / 100.0));
            const NetworkRenderSnapshot *snapshot = this->map_menu->isEditNetworkSectionActive()
                ? &this->hydraulic_data->networkRenderSnapshot() : nullptr;
            if (snapshot != nullptr && this->bgfx_visual_state_dirty)
            {
                this->bgfx_visual_state = this->map_canvas->visualState();
                this->bgfx_visual_state_dirty = false;
            }
            // Frame-local adapter around the SAME drawn-surface projector
            // used for static globe icons. No parallel 3D placement state.
            // Its callbacks cannot escape this render invocation.
            const MapCanvasGlobeProjection globe_projection(
                [this](const QPointF &screen_position, const QSize &)
                    -> std::optional<CoordinateWGS84>
                {
                    CoordinateWGS84 coordinate;
                    if (this->bgfx_surface == nullptr
                        || !this->bgfx_surface->terrainCoordinateAtScreen(
                            screen_position, &coordinate, true))
                        return std::nullopt;
                    return coordinate;
                },
                [&projector](const CoordinateWGS84 &coordinate, const QSize &)
                    -> std::optional<QPointF>
                {
                    QPointF projected;
                    if (!projector(coordinate.longitude_deg, coordinate.latitude_deg,
                                   &projected, nullptr))
                        return std::nullopt;
                    return projected;
                });
            QHash<QUuid, CoordinateWGS84> attachment_positions;
            QList<MapAnnotation> annotations = editorAnnotations(&attachment_positions);
            overlay->buildGlobe(canvas, cache, viewport_state, projector,
                                snapshot, width, viewport, frustum,
                                snapshot != nullptr ? &this->bgfx_visual_state : nullptr,
                                &globe_projection, elevated_projector,
                                &annotations,
                                this->selected_annotation_uuid,
                                this->pressed_annotation_uuid,
                                this->annotation_drag_preview,
                                MapAnnotationDisplayScale::DefaultPercent,
                                &this->selected_annotation_uuids,
                                &this->annotation_drag_previews,
                                glyphs, &attachment_positions,
                                [this](const CoordinateWGS84 &coordinate, double height_m, QPointF *screen)
                                {
                                    return this->bgfx_surface
                                        && this->bgfx_surface->globeCoordinateAboveGroundToScreen(
                                            coordinate, height_m, screen);
                                },
                                this->annotation_height_preview
                                    ? this->annotation_context_move_uuid : QUuid());
        };
    connect(this->map_canvas, &MapCanvasWidget::signalRenderUpdateRequested, this, [this]()
    {
        this->bgfx_visual_state_dirty = true;
        // The surface renders on demand; the overlay's content is not one of
        // its own inputs.
        if (this->shared_editor_mode && this->bgfx_surface != nullptr)
            this->bgfx_surface->requestRedraw();
    });
    connect(this->map_canvas, &MapCanvasWidget::signalCameraChanged, this, [this]()
    {
        this->bgfx_visual_camera_dirty = true;
    });
    // The native window shows its own cursor (desktop); the tool's cursor
    // unless a HUD button is under the pointer.
    connect(this->editor_controller, &MapEditorController::signalStateChanged, this, [this]()
    {
        applyEditorCursor();
    });

    // Map fullscreen shortcut (the monitor's "Toggle map fullscreen"),
    // enabled while bgfx presents frames and no shortcut is being captured.
    // Its parent is the map stack, so only the visible map's shortcut fires.
    this->bgfx_fullscreen_shortcut = new QShortcut(
        guiShortcutRegistry().keySequence(GuiShortcutId::MapMonitorFullscreen), this->monitor->mapViewport());
    this->bgfx_fullscreen_shortcut->setContext(Qt::ApplicationShortcut);
    this->bgfx_fullscreen_shortcut->setAutoRepeat(false);
    guiControllerActivates(this->bgfx_fullscreen_shortcut, GuiShortcutId::MapMonitorFullscreen);
    this->bgfx_fullscreen_shortcut->setEnabled(false);
    connect(this->bgfx_fullscreen_shortcut, &QShortcut::activated, this, [this]()
    {
        if (!this->bgfx_editor_active)
            return;
        if (!this->bgfx_fullscreen_active && !this->shared_editor_mode)
            return;
        setBgfxFullscreen(!this->bgfx_fullscreen_active);
    });
    connect(&guiShortcutRegistry(), &GuiShortcutRegistry::shortcutChanged, this,
            [this](GuiShortcutId id)
    {
        if (id != GuiShortcutId::MapMonitorFullscreen || this->bgfx_fullscreen_shortcut == nullptr)
            return;
        this->bgfx_fullscreen_shortcut->setKey(
            guiShortcutRegistry().keySequence(GuiShortcutId::MapMonitorFullscreen));
    });
    connect(&guiShortcutRegistry(), &GuiShortcutRegistry::shortcutCaptureActiveChanged,
            this, [this](bool active)
    {
        if (this->bgfx_fullscreen_shortcut != nullptr)
            this->bgfx_fullscreen_shortcut->setEnabled(this->shared_editor_mode && !active);
    });

    syncRenderSurfaceNetworkSnapshot();
    connectRenderSurfaceSync();

    // Surface lifecycle belongs exclusively to MapMonitorContainer. The
    // editor only installs mode-dependent callbacks; no second init, window
    // or startup watchdog is permitted.
    connect(surface, &MapBgfxSurface::signalRendererReady, this, [this]()
    {
        if (this->shared_editor_mode)
            this->map_canvas->requestRenderUpdate();
    });

}

QWidget *MapEditorContainer::inputCanvas() const
{
    return this->map_canvas;
}

void MapEditorContainer::activateSharedSurface(bool active)
{
    if (this->shared_editor_mode == active)
        return;
    this->shared_editor_mode = active;
    this->bgfx_editor_active = active;
    this->map_canvas->resize(this->map->size());
    this->map_canvas->setSharedEditorActive(active);
    if (this->bgfx_fullscreen_shortcut != nullptr)
        this->bgfx_fullscreen_shortcut->setEnabled(
            active && !guiShortcutRegistry().shortcutCaptureActive());
    if (!active)
    {
        this->map->cancelNavigationInput();
        this->map_canvas->mapCanvasEntities()->cancelActiveMove();
        this->editor_controller->cancelRectangleSelection();
        this->annotation_mouse_pressed = false;
        this->annotation_press_button = Qt::NoButton;
        this->annotation_drag_started = false;
        this->pressed_annotation_uuid = QUuid();
        this->annotation_drag_preview.reset();
        this->annotation_press_preview.reset();
        cancelAnnotationContextMove();
        this->render_move_session_id = 0;
        this->render_full_network_move = false;
        this->render_move_translation = QPointF();
        this->bgfx_hud_cursor = Qt::ArrowCursor;
        this->map_menu->clearCacheSelections();
        return;
    }
    MapBgfxSurface *surface = this->bgfx_surface;
    if (surface == nullptr)
        return;
    surface->closeHudPopup();
    surface->setKeyboardFocusWidget(nullptr);
    surface->setNavigationHandlers(
        [this](QKeyEvent *event)
        {
            QCoreApplication::sendEvent(this->map_canvas, event);
            return event->isAccepted();
        },
        [this](QKeyEvent *event)
        {
            QCoreApplication::sendEvent(this->map_canvas, event);
            return event->isAccepted();
        },
        [this]() { this->map_canvas->cancelActiveInput(); });
    surface->setNavigationMouseHandlers(
        [this](QMouseEvent *event) { return QCoreApplication::sendEvent(this->map_canvas, event); },
        [this](QMouseEvent *event) { return QCoreApplication::sendEvent(this->map_canvas, event); },
        [this](QMouseEvent *event) { return QCoreApplication::sendEvent(this->map_canvas, event); });
    surface->setNavigationWheelHandler([this](QWheelEvent *event)
    {
        QCoreApplication::sendEvent(this->map_canvas, event);
    });
    surface->setNavigationFrameHandler(
        [this](double elapsed_seconds) { this->map->advanceNavigationFrame(elapsed_seconds); });
    surface->setHudActionHandler(this->editor_hud_action_handler);
    // The editor's former independent globe used flat entity billboards.
    // The shared surface may still hold the monitor's 3D icon-model setting;
    // restore the editor presentation on every mode activation.
    surface->setGlobe3dIconsEnabled(
        MapWorkspace::useGlobe3dIconModels(MapWorkspace::DistributionEditor));
    surface->setGlobeFlatEntityIconsEnabled(true);
    surface->setNodeDeclutteringEnabled(false);
    surface->setLabelSettings(this->map_menu->mapNavigationWidget()->labelSettings());
    surface->setLabelSymbolRects(this->editor_node_label_rect, this->editor_link_label_rect);
    surface->setBackgroundOpacity(this->map_canvas->backgroundOpacity());
    surface->setOverlayBuilder(this->editor_overlay_builder);
    surface->setGlobeOverlayBuilder(this->editor_globe_overlay_builder);
    surface->setSelectedEntity(InfrastructureEntity::Unknown, QUuid());
    surface->setSimulationErrorEntities({}, {});
    surface->setHudLegend(MapBgfxHud::Legend());
    surface->setLabelValueFormats(MapBgfxLabelValueFormat(), MapBgfxLabelValueFormat());
    surface->setHudFullscreen(this->bgfx_fullscreen_active);
    applyRenderSurfaceEditorSymbology();
    syncRenderSurfaceEditorState();
    this->bgfx_visual_state_dirty = true;
    surface->requestRedraw();
    applyEditorCursor();
}

void MapEditorContainer::applyEditorCursor()
{
    // A HUD button under the pointer wins; otherwise the tool's cursor.
    Qt::CursorShape shape = Qt::ArrowCursor;
    if (this->bgfx_hud_cursor != Qt::ArrowCursor)
    {
        shape = this->bgfx_hud_cursor;
    }
    else if (!this->annotation_context_move_uuid.isNull())
    {
        shape = this->annotation_height_preview ? Qt::SizeVerCursor : Qt::CrossCursor;
    }
    else
    {
        const std::optional<Qt::CursorShape> tool_shape = this->editor_controller->cursorShape();
        if (tool_shape.has_value())
            shape = tool_shape.value();
    }
    // WASM: the canvas widget is under the pointer; desktop: the native
    // window (the canvas lies below it).
    if (shape != Qt::ArrowCursor)
        this->map_canvas->setCursor(shape);
    else
        this->map_canvas->unsetCursor();
    if (this->shared_editor_mode)
    {
        if (shape != Qt::ArrowCursor)
            this->map->setCursor(shape);
        else
            this->map->unsetCursor();
        if (this->bgfx_surface != nullptr)
            this->bgfx_surface->setMapCursor(shape);
    }
}

bool MapEditorContainer::routeBgfxHudEvent(QEvent *event)
{
    if (this->bgfx_surface == nullptr || !this->bgfx_editor_active
        || !this->bgfx_surface->isVisible())
    {
        return false;
    }
    switch (event->type())
    {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseMove:
        {
            QMouseEvent *mouse_event = static_cast<QMouseEvent *>(event);
            const MapBgfxSurface::HudPointer pointer =
                this->bgfx_surface->handleHudMouseEvent(mouse_event);
            if (event->type() == QEvent::MouseMove && pointer.cursor != this->bgfx_hud_cursor)
            {
                this->bgfx_hud_cursor = pointer.cursor;
                applyEditorCursor();
            }
            return pointer.consumed;
        }
        case QEvent::Wheel:
            // WASM (desktop routes the native window's wheel internally).
            return this->bgfx_surface->handleHudWheelEvent(static_cast<QWheelEvent *>(event));
        case QEvent::KeyPress:
            return this->bgfx_surface->handleHudKeyPress(static_cast<QKeyEvent *>(event));
        case QEvent::FocusOut:
            // Losing focus closes a HUD popup like a Qt popup.
            this->bgfx_surface->closeHudPopup();
            return false;
        default:
            return false;
    }
}

void MapEditorContainer::handleBgfxHudAction(int action, int value)
{
    switch (static_cast<MapBgfxHud::Action>(action))
    {
        case MapBgfxHud::Action::ViewMode2d:
            if (this->map_model->viewMode() != MapViewMode::TwoD)
                this->map_model->setViewMode(MapViewMode::TwoD, this->map->size());
            break;
        case MapBgfxHud::Action::ViewMode3d:
            // Offered (enabled) only when the globe surface initialized
            // (MapBgfxSurface::globeAvailable()).
            if (this->bgfx_surface != nullptr && this->bgfx_surface->globeAvailable()
                && this->map_model->viewMode() != MapViewMode::Globe)
                this->map_model->setViewMode(MapViewMode::Globe, this->map->size());
            break;
        // The globe HUD's toggles and underground combo (the monitor's).
        case MapBgfxHud::Action::ToggleWireframe:
            if (this->bgfx_surface != nullptr)
                this->bgfx_surface->setTerrainWireframeVisible(!this->bgfx_surface->terrainWireframeVisible());
            break;
        case MapBgfxHud::Action::ToggleMapTiles:
            if (this->bgfx_surface != nullptr)
                this->bgfx_surface->setMapTilesVisible(!this->bgfx_surface->mapTilesVisible());
            break;
        case MapBgfxHud::Action::ToggleHillshade:
            if (this->bgfx_surface != nullptr)
                this->bgfx_surface->setTerrainHillshadeVisible(!this->bgfx_surface->terrainHillshadeVisible());
            break;
        case MapBgfxHud::Action::UndergroundMode:
            if (this->bgfx_surface != nullptr)
                this->bgfx_surface->setUndergroundMode(static_cast<MapUndergroundMode>(value));
            break;
        case MapBgfxHud::Action::ToggleFullscreen:
            setBgfxFullscreen(!this->bgfx_fullscreen_active);
            break;
        case MapBgfxHud::Action::ZoomIn:
            this->map->zoomIn();
            break;
        case MapBgfxHud::Action::ZoomOut:
            this->map->zoomOut();
            break;
        default:
            // Downloads and the legend are monitor-only HUD parts.
            break;
    }
}

void MapEditorContainer::setBgfxFullscreen(bool fullscreen)
{
    if (fullscreen == this->bgfx_fullscreen_active)
        return;
    if (fullscreen && (!this->bgfx_editor_active || this->bgfx_surface == nullptr))
        return;

    // In place, as MapMonitorContainer::setBgfxFullscreen(): the main window
    // hides everything but this map; no reparenting, so bgfx keeps running.
    applyMapFullscreen(fullscreen);
    emit signalMapFullscreenRequested(fullscreen);
}

void MapEditorContainer::applyMapFullscreen(bool fullscreen)
{
    if (fullscreen == this->bgfx_fullscreen_active)
        return;

    this->bgfx_fullscreen_active = fullscreen;
    // Sidebar visibility belongs to MapWorkspaceViewportPage: hiding only
    // this child leaves the QStackedWidget's width allocated in fullscreen.
    if (this->bgfx_surface != nullptr)
        this->bgfx_surface->setHudFullscreen(fullscreen);
    // Keys belong to the canvas (editor keys; in fullscreen also the left
    // menu's button shortcuts, see eventFilter()).
    this->map_canvas->setFocus(Qt::OtherFocusReason);
}

std::optional<CoordinateWGS84> MapEditorContainer::annotationCoordinateAt(
    const QPointF &screen) const
{
    if (this->map_model->viewMode() == MapViewMode::Globe)
    {
        CoordinateWGS84 coordinate;
        if (this->bgfx_surface == nullptr || !this->bgfx_surface->terrainCoordinateAtScreen(
                screen, &coordinate, true))
            return std::nullopt;
        return coordinate;
    }
    const QSize viewport_size = this->map->size().isEmpty()
        ? this->map_canvas->size() : this->map->size();
    return this->map_model->wgs84FromScreen(screen.toPoint(), viewport_size);
}

QList<MapAnnotation> MapEditorContainer::editorAnnotations(
    QHash<QUuid, CoordinateWGS84> *attachment_positions) const
{
    QList<MapAnnotation> annotations = this->hydraulic_data->mapAnnotations();
    annotations.append(this->map_inspector->pendingMapAnnotations());
    annotations = MapAnnotationPosition::drawable(
        this->hydraulic_data->networkHydraulicDistribution(), annotations, attachment_positions);
    if (attachment_positions && this->annotation_attachment_preview
        && attachment_positions->contains(this->annotation_context_move_uuid))
        attachment_positions->insert(this->annotation_context_move_uuid,
                                     *this->annotation_attachment_preview);
    if (this->annotation_height_preview)
        for (MapAnnotation &annotation : annotations)
            if (annotation.uuid == this->annotation_context_move_uuid)
                annotation.style.height_above_ground_m = *this->annotation_height_preview;
    if (this->annotation_press_preview)
        annotations.append(*this->annotation_press_preview);
    return MapAnnotationSelection::editorVisible(annotations);
}

void MapEditorContainer::updateAnnotationDeleteAvailability()
{
    bool deletable = false;
    for (const QUuid &uuid : this->selected_annotation_uuids)
    {
        if (this->map_inspector->pendingMapAnnotation(uuid)
            || (this->hydraulic_data->logicalEditCaptureEnabled()
                && this->hydraulic_data->mapAnnotation(uuid)))
        {
            deletable = true;
            break;
        }
    }
    this->map_menu->setAnnotationSelectionAvailable(deletable);
}

void MapEditorContainer::selectAnnotationsInRectangle(const QRect &rectangle)
{
    if (!this->map_menu->isSelectToolActive())
        return;
    const QSize viewport_size = this->map->size().isEmpty()
        ? this->map_canvas->size() : this->map->size();
    const std::function<bool(const MapAnnotation &, QPointF *)> project =
        [this, viewport_size](const MapAnnotation &annotation, QPointF *position)
    {
        if (this->map_model->viewMode() == MapViewMode::Globe)
            return this->bgfx_surface != nullptr
                && this->bgfx_surface->globeCoordinateToScreen(annotation.position_wgs84,
                                                               position);
        *position = this->map_model->screenFromWgs84(annotation.position_wgs84,
            viewport_size, this->map_canvas->visualState().wrap_reference_longitude);
        return true;
    };
    const std::function<QSet<QUuid>()> find_annotations = [this, &rectangle, &project]()
    {
        if (this->editor_annotation_hit_overlay)
        {
            QSet<QUuid> rendered = this->editor_annotation_hit_overlay->annotationsInRectangle(
                QRectF(rectangle));
            if (!rendered.isEmpty())
            {
                QSet<QUuid> visible;
                for (const MapAnnotation &annotation : editorAnnotations())
                    visible.insert(annotation.uuid);
                rendered.intersect(visible);
                if (!rendered.isEmpty())
                    return rendered;
            }
        }
        return MapAnnotationSelection::inRectangle(
            editorAnnotations(), QRectF(rectangle), MapAnnotationDisplayScale::DefaultPercent,
            project);
    };
    QSet<QUuid> selected = find_annotations();
    if (!this->editor_controller->rectangleDragging() && selected.size() != 1
        && qobject_cast<EntityInspectorAnnotation *>(this->map_inspector->widget()))
    {
        // Finish any debounced Inspector edit BEFORE replacing the selection.
        // The flush can create an annotation with a new UUID, so re-select
        // from the resulting authoritative visible set.
        this->map_inspector->clearEntity();
        this->map_inspector->setVisible(false);
        selected = find_annotations();
    }
    this->selected_annotation_uuids = selected;
    this->selected_annotation_uuid = selected.size() == 1
        ? *selected.cbegin() : QUuid();
    if (!this->selected_annotation_uuid.isNull()
        && !this->editor_controller->rectangleDragging())
    {
        this->applying_annotation_rectangle_selection = true;
        this->map_inspector->showMapAnnotation(this->selected_annotation_uuid);
        this->applying_annotation_rectangle_selection = false;
    }
    updateAnnotationDeleteAvailability();
    refreshAnnotationOverlay();
}

bool MapEditorContainer::applyAnnotationPositions(
    const QHash<QUuid, CoordinateWGS84> &positions)
{
    if (positions.isEmpty())
        return false;
    QList<MapAnnotation> persisted_updates;
    for (QHash<QUuid, CoordinateWGS84>::const_iterator it = positions.cbegin();
         it != positions.cend(); ++it)
    {
        if (this->map_inspector->pendingMapAnnotation(it.key()))
            continue;
        const std::optional<MapAnnotation> existing = this->hydraulic_data->mapAnnotation(it.key());
        if (!existing || !this->hydraulic_data->logicalEditCaptureEnabled())
            return false;
        MapAnnotation updated = *existing;
        if (!MapAnnotationPosition::place(
                this->hydraulic_data->networkHydraulicDistribution(), updated, it.value()))
            return false;
        persisted_updates.append(updated);
    }
    // Do not move local previews if the server-bound edit could not be staged.
    if (!persisted_updates.isEmpty()
        && !this->hydraulic_data->updateMapAnnotations(persisted_updates))
        return false;
    for (QHash<QUuid, CoordinateWGS84>::const_iterator it = positions.cbegin();
         it != positions.cend(); ++it)
        if (this->map_inspector->pendingMapAnnotation(it.key()))
            this->map_inspector->movePendingMapAnnotation(it.key(), it.value());
    refreshAnnotationOverlay();
    return true;
}

std::optional<MapAnnotation> MapEditorContainer::annotationRecord(const QUuid &uuid) const
{
    const auto draft = this->map_inspector->pendingMapAnnotation(uuid);
    return draft ? draft : this->hydraulic_data->mapAnnotation(uuid);
}

std::optional<MapAnnotation> MapEditorContainer::annotationAttachmentUpdateAt(
    const QPointF &screen) const
{
    auto annotation = annotationRecord(this->annotation_context_move_uuid);
    const auto pick = annotationCoordinateAt(screen);
    if (!annotation || !annotation->anchor || !pick)
        return std::nullopt;
    const auto &network = this->hydraulic_data->networkHydraulicDistribution();
    const auto fraction = MapAnnotationPosition::nearestAttachmentFraction(
        network, *annotation->anchor, *pick);
    if (!fraction || !MapAnnotationPosition::moveAttachment(network, *annotation, *fraction))
        return std::nullopt;
    return annotation;
}

void MapEditorContainer::cancelAnnotationContextMove()
{
    this->annotation_context_move_uuid = QUuid();
    this->annotation_context_move_uuids.clear();
    this->annotation_context_move_attachment = false;
    this->annotation_attachment_preview.reset();
    this->annotation_height_preview.reset();
    this->annotation_height_mouse_origin.reset();
    this->annotation_drag_previews.clear();
    this->annotation_drag_preview.reset();
    applyEditorCursor();
    refreshAnnotationOverlay();
}

void MapEditorContainer::startAnnotationContextMove(const QUuid &uuid, bool move_selected,
                                                    bool move_attachment)
{
    const bool pending = this->map_inspector->pendingMapAnnotation(uuid).has_value();
    if (!pending && (!this->hydraulic_data->logicalEditCaptureEnabled()
                     || !this->hydraulic_data->mapAnnotation(uuid)))
        return;
    if (move_attachment)
    {
        const auto annotation = annotationRecord(uuid);
        if (!annotation || !annotation->anchor || !annotation->anchor->link_fraction)
            return;
        move_selected = false;
    }
    QUuid target = uuid;
    if (move_selected && this->selected_annotation_uuids.contains(uuid))
        this->annotation_context_move_uuids = this->selected_annotation_uuids;
    else
    {
        move_selected = false;
        this->selected_annotation_uuids = {uuid};
        this->selected_annotation_uuid = uuid;
        this->map_inspector->showMapAnnotation(uuid);
    }
    this->map_canvas->setFocus(Qt::OtherFocusReason);
    // Focusing the map can flush a newly typed draft into a canonical record.
    // Continue with the new identity selected by the Inspector in that case.
    if (pending && !annotationRecord(uuid))
        target = this->selected_annotation_uuid;
    if (target.isNull() || !annotationRecord(target))
    {
        cancelAnnotationContextMove();
        return;
    }
    this->annotation_context_move_uuid = target;
    if (!move_selected)
        this->annotation_context_move_uuids = {target};
    this->annotation_context_move_attachment = move_attachment;
    this->annotation_attachment_preview.reset();
    this->annotation_height_preview.reset();
    this->annotation_height_mouse_origin.reset();
    this->annotation_drag_previews.clear();
    applyEditorCursor();
    updateAnnotationDeleteAvailability();
    refreshAnnotationOverlay();
}

void MapEditorContainer::startAnnotationHeightAdjustment(const QUuid &uuid)
{
    if (this->map_model->viewMode() != MapViewMode::Globe || !annotationRecord(uuid))
        return;
    startAnnotationContextMove(uuid, false);
    const auto annotation = annotationRecord(this->annotation_context_move_uuid);
    if (!annotation || this->annotation_context_move_uuid.isNull())
        return;

    const auto position = MapAnnotationPosition::resolve(
        this->hydraulic_data->networkHydraulicDistribution(), *annotation);
    if (!position)
    {
        cancelAnnotationContextMove();
        return;
    }
    const double pixels_per_metre = this->editor_annotation_hit_overlay
        ? this->editor_annotation_hit_overlay->annotationHeightPixelsPerMetre(annotation->uuid).value_or(0.0)
        : 0.0;
    // Ground-resolution fallback for a view looking almost straight down
    // the vertical axis (or a not-yet-drawn selection). Height remains metres
    // and is always rendered by world-space projection.
    const double ground_resolution = 40075016.68557849
        * std::max(0.01, std::cos(position->latitude_deg * 3.14159265358979323846 / 180.0))
        / (256.0 * std::exp2(this->map_model->view2dContinuousZoom()));
    this->annotation_height_initial_m = annotation->style.height_above_ground_m;
    this->annotation_height_metres_per_pixel =
        MapAnnotationHeightInteraction::metresPerPixel(pixels_per_metre, ground_resolution);
    this->annotation_height_preview = this->annotation_height_initial_m;
    this->annotation_height_mouse_origin.reset();
    applyEditorCursor();
    refreshAnnotationOverlay();
}

void MapEditorContainer::updateAnnotationHeightPreview(const QPointF &screen)
{
    if (!this->annotation_height_preview)
        return;
    // The first map event after dismissing the menu sets the pointer origin,
    // so clicking a menu item never causes a jump in the saved height.
    if (!this->annotation_height_mouse_origin)
        this->annotation_height_mouse_origin = screen;
    this->annotation_height_preview = MapAnnotationHeightInteraction::heightAtDelta(
        this->annotation_height_initial_m, this->annotation_height_mouse_origin->y() - screen.y(),
        this->annotation_height_metres_per_pixel, aowis::model::mapAnnotationMaximumHeightM);
    refreshAnnotationOverlay();
}

bool MapEditorContainer::applyAnnotationHeightPreview()
{
    auto updated = annotationRecord(this->annotation_context_move_uuid);
    if (!updated || !this->annotation_height_preview)
        return false;
    updated->style.height_above_ground_m = *this->annotation_height_preview;
    if (this->map_inspector->pendingMapAnnotation(updated->uuid))
        return this->map_inspector->setPendingMapAnnotationHeight(
            updated->uuid, updated->style.height_above_ground_m);
    if (!this->hydraulic_data->logicalEditCaptureEnabled())
        return false;
    if (!this->hydraulic_data->finishMapAnnotationEdit())
        return false;
    return this->hydraulic_data->updateMapAnnotation(*updated);
}

bool MapEditorContainer::deleteAnnotationUuids(const QSet<QUuid> &uuids)
{
    QSet<QUuid> persisted;
    for (const QUuid &uuid : uuids)
        if (!this->map_inspector->pendingMapAnnotation(uuid)
            && this->hydraulic_data->mapAnnotation(uuid))
            persisted.insert(uuid);
    if (!persisted.isEmpty() && !this->hydraulic_data->deleteMapAnnotations(persisted))
        return false;
    for (const QUuid &uuid : uuids)
        if (this->map_inspector->pendingMapAnnotation(uuid))
            this->map_inspector->removePendingMapAnnotation(uuid);
    for (const QUuid &uuid : uuids)
        this->selected_annotation_uuids.remove(uuid);
    if (uuids.contains(this->selected_annotation_uuid))
        this->selected_annotation_uuid = QUuid();
    if (uuids.contains(this->annotation_context_move_uuid))
        cancelAnnotationContextMove();
    updateAnnotationDeleteAvailability();
    refreshAnnotationOverlay();
    return true;
}

void MapEditorContainer::showAnnotationContextMenu(const QUuid &uuid,
                                                    const QPoint &global_position)
{
    // As for hydraulic objects, right-click selects the clicked object
    // unless it is already part of a multi-selection.
    const bool group = this->selected_annotation_uuids.contains(uuid)
        && this->selected_annotation_uuids.size() > 1;
    if (!group)
    {
        this->selected_annotation_uuids = {uuid};
        this->selected_annotation_uuid = uuid;
        this->map_inspector->showMapAnnotation(uuid);
    }
    const std::function<bool(const QUuid &)> is_writable = [this](const QUuid &target) {
        return this->map_inspector->pendingMapAnnotation(target)
            || (this->hydraulic_data->logicalEditCaptureEnabled()
                && this->hydraulic_data->mapAnnotation(target));
    };
    const bool writable = is_writable(uuid);
    const auto annotation = annotationRecord(uuid);
    const bool link_attachment = annotation && annotation->anchor
        && annotation->anchor->link_fraction
        && aowis::model::mapAnnotationAnchorIsLink(annotation->anchor->entity_type);
    bool group_writable = writable;
    if (group)
        for (const QUuid &target : this->selected_annotation_uuids)
            group_writable = group_writable && is_writable(target);
    updateAnnotationDeleteAvailability();
    refreshAnnotationOverlay();

    const std::function<void(const QSet<QUuid> &, bool)> request_delete =
        [this](const QSet<QUuid> &targets, bool delete_all_selected)
    {
        QMessageBox *dialog = new QMessageBox(QMessageBox::Question, QString(), QString(),
                                              QMessageBox::Yes | QMessageBox::No,
                                              this->map_canvas);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setDefaultButton(QMessageBox::No);
        LiveUiText::bind(dialog, [dialog, delete_all_selected] {
            dialog->setWindowTitle(LiveUiText::translate(QT_TRANSLATE_NOOP(
                "LiveUiText", "Delete entity")));
            dialog->setText(LiveUiText::translate(delete_all_selected
                ? QT_TRANSLATE_NOOP("LiveUiText", "Do you really want to delete all selected entities?")
                : QT_TRANSLATE_NOOP("LiveUiText", "Do you really want to delete this entity?")));
        });
        connect(dialog, &QMessageBox::finished, this,
                [this, targets, delete_all_selected](int result) {
            if (result != QMessageBox::Yes)
                return;
            if (deleteAnnotationUuids(targets) && delete_all_selected)
                this->editor_controller->deleteSelectedEntities();
        });
        dialog->open();
    };

    const std::function<void()> move_this = [this, uuid] {
        startAnnotationContextMove(uuid, false);
    };
    const std::function<void()> move_group = [this, uuid] {
        startAnnotationContextMove(uuid, true);
    };
    const std::function<void()> move_attachment = [this, uuid] {
        startAnnotationContextMove(uuid, false, true);
    };
    const std::function<void()> adjust_height = [this, uuid] {
        startAnnotationHeightAdjustment(uuid);
    };
    const bool globe = this->map_model->viewMode() == MapViewMode::Globe;
    const std::function<void()> delete_this = [request_delete, uuid] {
        request_delete(QSet<QUuid>{uuid}, false);
    };
    const std::function<void()> delete_group = [this, request_delete] {
        request_delete(this->selected_annotation_uuids, true);
    };
#ifdef Q_OS_WASM
    WasmPopupMenu *menu = new WasmPopupMenu(this->map_canvas);
    menu->setDeleteOnClose(true);
    if (group)
    {
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Move this entity")), move_this)
            ->setEnabled(writable);
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Move selected entities")), move_group)
            ->setEnabled(group_writable);
    }
    else
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Move")), move_this)
            ->setEnabled(writable);
    if (link_attachment)
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Move attachment")),
                        move_attachment)->setEnabled(writable);
    if (globe)
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Adjust height")),
                        adjust_height)->setEnabled(writable);
    menu->addSeparator();
    menu->addAction(LiveUiText::translate(group
        ? QT_TRANSLATE_NOOP("LiveUiText", "Delete this entity")
        : QT_TRANSLATE_NOOP("LiveUiText", "Delete")), delete_this)->setEnabled(writable);
    if (group)
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Delete selected entities")), delete_group)
            ->setEnabled(group_writable);
    menu->popup(global_position);
#else
    QMenu *menu = new QMenu(this->map_canvas);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (group)
    {
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Move this entity")),
                        this, move_this)->setEnabled(writable);
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Move selected entities")),
                        this, move_group)->setEnabled(group_writable);
    }
    else
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Move")),
                        this, move_this)->setEnabled(writable);
    if (link_attachment)
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Move attachment")),
                        this, move_attachment)->setEnabled(writable);
    if (globe)
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Adjust height")),
                        this, adjust_height)->setEnabled(writable);
    menu->addSeparator();
    menu->addAction(LiveUiText::translate(group
        ? QT_TRANSLATE_NOOP("LiveUiText", "Delete this entity")
        : QT_TRANSLATE_NOOP("LiveUiText", "Delete")), this, delete_this)->setEnabled(writable);
    if (group)
        menu->addAction(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Delete selected entities")),
                        this, delete_group)->setEnabled(group_writable);
    menu->popup(global_position);
#endif
}

bool MapEditorContainer::deleteSelectedAnnotations()
{
    const QSet<QUuid> selected = this->selected_annotation_uuids;
    return deleteAnnotationUuids(selected);
}

std::optional<QUuid> MapEditorContainer::annotationAt(const QPointF &screen) const
{
    if (this->editor_annotation_hit_overlay)
    {
        const std::optional<QUuid> drawn =
            this->editor_annotation_hit_overlay->hitTestAnnotation(screen);
        if (drawn)
        {
            const QList<MapAnnotation> current = editorAnnotations();
            for (const MapAnnotation &annotation : current)
                if (annotation.uuid == *drawn)
                    return drawn;
        }
    }
    const QList<MapAnnotation> annotations = editorAnnotations();
    for (qsizetype i = annotations.size(); i > 0; --i)
    {
        const MapAnnotation &annotation = annotations.at(i - 1);
        QPointF position;
        if (this->map_model->viewMode() == MapViewMode::Globe)
        {
            // The rendered hit areas already include raised callouts and poles.
            // Never fabricate a second, ground-level text hit for a flag.
            if (this->editor_annotation_hit_overlay && annotation.style.height_above_ground_m > 0.0)
                continue;
            if (this->bgfx_surface == nullptr
                || !this->bgfx_surface->globeCoordinateToScreen(
                    annotation.position_wgs84, &position))
                continue;
        }
        else
        {
            const QSize viewport_size = this->map->size().isEmpty()
                ? this->map_canvas->size() : this->map->size();
            position = this->map_model->screenFromWgs84(annotation.position_wgs84,
                viewport_size, this->map_canvas->visualState().wrap_reference_longitude);
        }
        if (MapAnnotationHitArea::rect(annotation, position,
                                       MapAnnotationDisplayScale::DefaultPercent).contains(screen))
            return annotation.uuid;
    }
    return std::nullopt;
}

void MapEditorContainer::refreshAnnotationOverlay()
{
    for (QSet<QUuid>::iterator it = this->selected_annotation_uuids.begin();
         it != this->selected_annotation_uuids.end();)
    {
        const QUuid uuid = *it;
        if (this->map_inspector->pendingMapAnnotation(uuid)
            || this->hydraulic_data->mapAnnotation(uuid)
            || (this->annotation_press_preview && this->annotation_press_preview->uuid == uuid))
            ++it;
        else
            it = this->selected_annotation_uuids.erase(it);
    }
    if (!this->selected_annotation_uuid.isNull()
        && !(this->annotation_press_preview
             && this->selected_annotation_uuid == this->annotation_press_preview->uuid)
        && !this->map_inspector->pendingMapAnnotation(this->selected_annotation_uuid)
        && !this->hydraulic_data->mapAnnotation(this->selected_annotation_uuid))
        this->selected_annotation_uuid = QUuid();
    updateAnnotationDeleteAvailability();
    this->bgfx_visual_state_dirty = true;
    this->map_canvas->requestRenderUpdate();
    if (this->shared_editor_mode && this->bgfx_surface != nullptr)
        this->bgfx_surface->requestRedraw();
}

bool MapEditorContainer::handleAnnotationInput(QEvent *event)
{
    const bool annotation_tool = this->map_menu->isAnnotationToolActive();
    const bool select_tool = this->map_menu->isSelectToolActive();
    if (!annotation_tool && !select_tool)
    {
        if (!this->annotation_context_move_uuid.isNull())
            cancelAnnotationContextMove();
        return false;
    }
    if (event->type() == QEvent::ContextMenu
        && (annotation_tool || select_tool || !this->annotation_context_move_uuid.isNull()))
    {
        // The pointer press/release already handled placement or the
        // annotation context menu. Do not display a second native menu.
        return true;
    }
    if (this->annotation_height_preview && this->map_model->viewMode() != MapViewMode::Globe)
        cancelAnnotationContextMove();
    if (!this->annotation_context_move_uuid.isNull()
        && !this->map_inspector->pendingMapAnnotation(this->annotation_context_move_uuid)
        && (!this->hydraulic_data->logicalEditCaptureEnabled()
            || !this->hydraulic_data->mapAnnotation(this->annotation_context_move_uuid)))
        cancelAnnotationContextMove();
    if (!this->annotation_context_move_uuid.isNull())
    {
        if (event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape)
        {
            cancelAnnotationContextMove();
            return true;
        }
        if (event->type() == QEvent::MouseMove)
        {
            QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
            if (this->annotation_height_preview)
            {
                updateAnnotationHeightPreview(mouse->position());
                return true;
            }
            if (this->annotation_context_move_attachment)
            {
                const auto updated = annotationAttachmentUpdateAt(mouse->position());
                this->annotation_attachment_preview = updated && updated->anchor
                    ? MapAnnotationPosition::targetPosition(
                        this->hydraulic_data->networkHydraulicDistribution(), *updated->anchor)
                    : std::nullopt;
                refreshAnnotationOverlay();
                return true;
            }
            const std::optional<CoordinateWGS84> point = annotationCoordinateAt(mouse->position());
            this->annotation_drag_previews = point
                ? MapAnnotationSelection::translatedPositions(
                    editorAnnotations(), this->annotation_context_move_uuids,
                    this->annotation_context_move_uuid, *point)
                : QHash<QUuid, CoordinateWGS84>();
            refreshAnnotationOverlay();
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress
            && static_cast<QMouseEvent *>(event)->button() == Qt::RightButton)
            return true;
        if (event->type() == QEvent::MouseButtonRelease
            && static_cast<QMouseEvent *>(event)->button() == Qt::RightButton)
        {
            const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
            if (this->annotation_height_preview)
            {
                updateAnnotationHeightPreview(mouse->position());
                if (applyAnnotationHeightPreview())
                    cancelAnnotationContextMove();
                return true;
            }
            if (this->annotation_context_move_attachment)
            {
                const auto updated = annotationAttachmentUpdateAt(mouse->position());
                if (updated && updated->anchor && updated->anchor->link_fraction)
                {
                    const bool applied = this->map_inspector->pendingMapAnnotation(updated->uuid)
                        ? this->map_inspector->movePendingMapAnnotationAttachment(
                            updated->uuid, *updated->anchor->link_fraction)
                        : this->hydraulic_data->updateMapAnnotations({*updated});
                    if (applied)
                        cancelAnnotationContextMove();
                }
                return true;
            }
            const std::optional<CoordinateWGS84> point = annotationCoordinateAt(mouse->position());
            if (point)
            {
                const QHash<QUuid, CoordinateWGS84> positions =
                    MapAnnotationSelection::translatedPositions(
                        editorAnnotations(), this->annotation_context_move_uuids,
                        this->annotation_context_move_uuid, *point);
                if (applyAnnotationPositions(positions))
                    cancelAnnotationContextMove();
            }
            return true;
        }
        if ((event->type() == QEvent::MouseButtonPress
             || event->type() == QEvent::MouseButtonRelease)
            && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton)
            return true;
    }
    if (event->type() != QEvent::MouseButtonPress
        && event->type() != QEvent::MouseMove
        && event->type() != QEvent::MouseButtonRelease)
        return false;

    QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
    if (event->type() == QEvent::MouseButtonPress)
    {
        // If the platform swallowed a previous button release (e.g. focus
        // changed to the dock), retire that visual feedback before another
        // placement starts; no stale preview is ever durable.
        if (this->annotation_mouse_pressed)
        {
            this->annotation_mouse_pressed = false;
            this->annotation_press_preview.reset();
            this->annotation_drag_preview.reset();
            this->annotation_drag_previews.clear();
            this->pressed_annotation_uuid = QUuid();
        }
        const std::optional<QUuid> hit = annotationAt(mouse->position());
        const MapAnnotationInput::Button button = mouse->button() == Qt::LeftButton
            ? MapAnnotationInput::Button::Left : mouse->button() == Qt::RightButton
            ? MapAnnotationInput::Button::Right : MapAnnotationInput::Button::Other;
        const MapAnnotationInput::PressAction action = MapAnnotationInput::classifyPress(
            annotation_tool, select_tool, hit.has_value(), button);
        if (action == MapAnnotationInput::PressAction::PassThrough)
            return false; // Left-drag on empty map still pans; Select right-drag still selects.
        this->annotation_mouse_pressed = true;
        this->annotation_press_button = mouse->button();
        this->annotation_drag_started = false;
        this->annotation_drag_preview.reset();
        this->annotation_drag_previews.clear();
        this->annotation_press_point = mouse->position();
        this->pressed_annotation_uuid = hit.value_or(QUuid());
        // A right press over an annotation is a *candidate* context click.
        // Arm the normal screen-space rectangle as well: if it becomes a
        // drag, the shared Select tool owns it instead of eating the gesture.
        if (MapAnnotationInput::armRectangleOnAnnotationPress(select_tool, hit.has_value(), button))
            this->editor_controller->beginEntityRectangleDragFromScreen(
                mouse->position(), this->map_canvas->size());
        const bool preserve_group = hit && this->selected_annotation_uuids.contains(*hit)
            && this->selected_annotation_uuids.size() > 1
            && (mouse->button() == Qt::RightButton
                || (select_tool && mouse->button() == Qt::LeftButton));
        if (hit && !preserve_group)
            this->map_canvas->mapCanvasEntities()->clearSelectedEntities();
        if (!preserve_group && hit)
            this->selected_annotation_uuids = {*hit};
        if (action == MapAnnotationInput::PressAction::Place)
        {
            // Show the empty annotation at the point of right-button press,
            // without waiting for the Inspector or the button-release event.
            const std::optional<CoordinateWGS84> position =
                annotationCoordinateAt(mouse->position());
            if (position)
            {
                MapAnnotation preview;
                preview.uuid = QUuid::createUuid(); // local-only identity
                preview.position_wgs84 = *position;
                preview.style.visible = true;
                preview.style.show_background = true;
                this->annotation_press_preview = preview;
                this->selected_annotation_uuid = preview.uuid;
                this->selected_annotation_uuids = {preview.uuid};
                refreshAnnotationOverlay();
            }
        }
        return true;
    }
    if (!this->annotation_mouse_pressed)
        return false;
    if (event->type() == QEvent::MouseMove)
    {
        if ((mouse->position() - this->annotation_press_point).manhattanLength() > 5.0)
            this->annotation_drag_started = true;
        if (this->annotation_drag_started && this->annotation_press_preview)
        {
            // Right drag is not placement. Remove the temporary marker.
            this->annotation_press_preview.reset();
            refreshAnnotationOverlay();
        }
        if (select_tool && this->annotation_press_button == Qt::RightButton
            && !this->pressed_annotation_uuid.isNull()
            && this->editor_controller->rectangleDragging())
        {
            this->editor_controller->mouseMove(mouse->position(), this->map_canvas->size(), true);
            return true;
        }
        // Left drag moves an existing annotation. Right click places/opens it,
        // but right-drag must never accidentally place an annotation.
        if (this->annotation_press_button == Qt::LeftButton
            && this->annotation_drag_started && !this->pressed_annotation_uuid.isNull()
            && (this->hydraulic_data->logicalEditCaptureEnabled()
                || this->map_inspector->pendingMapAnnotation(this->pressed_annotation_uuid)))
        {
            this->annotation_drag_preview = annotationCoordinateAt(mouse->position());
            if (this->annotation_drag_preview)
                this->annotation_drag_previews = MapAnnotationSelection::translatedPositions(
                    editorAnnotations(), this->selected_annotation_uuids,
                    this->pressed_annotation_uuid, *this->annotation_drag_preview);
            refreshAnnotationOverlay();
        }
        return true;
    }
    if (event->type() != QEvent::MouseButtonRelease
        || mouse->button() != this->annotation_press_button)
        return false;

    const Qt::MouseButton completed_button = this->annotation_press_button;
    const std::optional<MapAnnotation> pressed_preview = this->annotation_press_preview;
    this->annotation_press_preview.reset();
    this->annotation_mouse_pressed = false;
    this->annotation_press_button = Qt::NoButton;
    const std::optional<CoordinateWGS84> dropped_position = this->annotation_drag_preview;
    const QHash<QUuid, CoordinateWGS84> moved_positions = this->annotation_drag_previews;
    this->annotation_drag_preview.reset();
    this->annotation_drag_previews.clear();
    if (!this->pressed_annotation_uuid.isNull())
    {
        const QUuid chosen = this->pressed_annotation_uuid;
        this->pressed_annotation_uuid = QUuid();
        if (completed_button == Qt::RightButton && select_tool
            && this->editor_controller->rectangleDragging())
        {
            if (this->annotation_drag_started)
            {
                // One screen rectangle selects BOTH annotations and the
                // hydraulic entities already owned by MapEditorController.
                this->editor_controller->mouseRelease(
                    mouse->position(), completed_button, this->map_canvas->size());
                refreshAnnotationOverlay();
                return true;
            }
            this->editor_controller->cancelRectangleSelection();
        }
        if (completed_button == Qt::RightButton && !this->annotation_drag_started)
        {
            showAnnotationContextMenu(chosen, mouse->globalPosition().toPoint());
            return true;
        }
        const bool moving = completed_button == Qt::LeftButton
            && this->annotation_drag_started && dropped_position;
        const bool group = this->selected_annotation_uuids.size() > 1
            && this->selected_annotation_uuids.contains(chosen);
        if (moving && !moved_positions.isEmpty())
            applyAnnotationPositions(moved_positions);
        if (!group)
        {
            this->selected_annotation_uuids = {chosen};
            this->selected_annotation_uuid = chosen;
            this->map_inspector->showMapAnnotation(chosen);
        }
        refreshAnnotationOverlay();
        return true;
    }
    this->pressed_annotation_uuid = QUuid();
    if (completed_button == Qt::RightButton && !this->annotation_drag_started
        && annotation_tool)
    {
        // Use the same coordinate that was already drawn on press. This
        // prevents the marker jumping if the camera moves between events.
        const std::optional<CoordinateWGS84> position = pressed_preview
            ? std::optional<CoordinateWGS84>(pressed_preview->position_wgs84)
            : annotationCoordinateAt(mouse->position());
        if (position)
        {
            // Read-only revisions still show a local marker and a clear
            // explanation, but no invalid write enters the durable queue.
            if (pressed_preview)
                this->map_inspector->beginMapAnnotation(*pressed_preview);
            else
                this->map_inspector->beginMapAnnotation(*position);
        }
    }
    refreshAnnotationOverlay();
    return true;
}

bool MapEditorContainer::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == this->map_canvas)
    {
#ifdef Q_OS_WASM
        // A press on the map or a HUD element brings the keys back to the
        // canvas (desktop: MapBgfxSurface does it for its native window),
        // also when the HUD consumes the press.
        if (event->type() == QEvent::MouseButtonPress)
            this->map_canvas->setFocus(Qt::MouseFocusReason);
#endif
        // A joystick drag's release belongs to the map only: the editor
        // tool never saw its press (the HUD took it).
        if (event->type() == QEvent::MouseButtonRelease && this->map->joystickPanActive())
        {
            this->map->handleMouseReleaseEvent(static_cast<QMouseEvent *>(event));
            event->accept();
            return true;
        }
        // A rectangle drag that began on the map owns its right-button
        // release, even when the pointer ends above a HUD panel. Otherwise
        // the HUD can swallow the release and strand the rubber band onscreen.
        if (event->type() == QEvent::MouseButtonRelease
            && static_cast<QMouseEvent *>(event)->button() == Qt::RightButton
            && this->editor_controller->rectangleDragging()
            && !this->annotation_mouse_pressed)
        {
            // We are already filtering an event delivered to the canvas:
            // don't send it a second time. Let QWidget dispatch it there.
            return QWidget::eventFilter(watched, event);
        }
        // The HUD sits on top of the map: it sees pointer, wheel and Escape
        // first, and what it consumes never reaches the editor.
        if (routeBgfxHudEvent(event))
        {
            event->accept();
            return true;
        }
        // Fullscreen: the left menu is hidden, so its buttons' shortcuts
        // cannot fire (Qt ignores hidden widgets' shortcuts); the canvas' key
        // presses try them first - exactly what the shortcut would have done
        // before the key reached the canvas.
        if (event->type() == QEvent::KeyPress && this->bgfx_fullscreen_active
            && this->map_menu->triggerButtonShortcut(static_cast<QKeyEvent *>(event)))
        {
            event->accept();
            return true;
        }
        if (this->shared_editor_mode && handleAnnotationInput(event))
        {
            event->accept();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}


MapWidget *MapEditorContainer::getMap()
{
    return this->map;
}
MapModeToolPanel *MapEditorContainer::toolPanel() const
{
    return this->tool_panel;
}

QWidget *MapEditorContainer::mapViewport() const
{
    return this->map_stack;
}

MapNavigationWidget *MapEditorContainer::mapNavigationWidget()
{
    return this->map_menu->mapNavigationWidget();
}

QWidget *MapEditorContainer::managementControls() const
{
    return this->map_menu->managementControls();
}

void MapEditorContainer::setManagementActive(bool active)
{
    const bool unchanged = this->map_menu->isEditNetworkSectionActive() == !active;
    // Re-arm a cache rectangle when returning from drainage or monitor,
    // even if the management toolbox kept the same selected page.
    this->map_menu->setManagementActive(active);
    if (unchanged)
        return;
    this->bgfx_visual_state_dirty = true;
    if (this->shared_editor_mode && this->bgfx_surface != nullptr)
    {
        this->bgfx_surface->setLabelSettings(active ? MapLabelSettings()
            : this->map_menu->mapNavigationWidget()->labelSettings());
        this->bgfx_surface->setBackgroundOpacity(active ? 0
            : this->map_canvas->backgroundOpacity());
        this->bgfx_surface->requestRedraw();
    }
}

bool MapEditorContainer::isEditNetworkSectionActive() const
{
    return this->map_menu->isEditNetworkSectionActive();
}

void MapEditorContainer::setMapEditorGuideChecked(bool checked)
{
    this->map_menu->setMapEditorGuideChecked(checked);
}

void MapEditorMenuWidget::setAnnotationBrowserAvailable(bool available)
{
    if (this->button_browse_annotations)
        this->button_browse_annotations->setEnabled(available);
}

void MapEditorMenuWidget::setAnnotationSelectionAvailable(bool available)
{
    this->annotation_delete_selection_available = available;
    if (this->button_edit_delete != nullptr)
        this->button_edit_delete->setEnabled(
            available || (this->editor_delete_selection_available
                          && this->map->model()->viewMode() != MapViewMode::Globe));
}

MapEditorMenuWidget::MapEditorMenuWidget(MapWidget *map, MapCanvasWidget *map_canvas,
                                         MapEditorController *editor_controller,
                                         MapTerrainRepository *terrain_repository, CanvasMode mode,
                                         QWidget *parent)
    : QWidget{parent},
    mode( mode ),
    layout( new QVBoxLayout(this) ),
    map( map ),
    map_nav( new MapNavigationWidget(this->map, this->mode, map_canvas, this) ),
    map_canvas( map_canvas ),
    editor_controller( editor_controller ),
    terrain_repository( terrain_repository ),
    toolbox( new QToolBox(this) )
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    
    this->toolbox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    
    this->layout->addWidget(this->map_nav);
    createEditControls();
    createToolboxCache(this->toolbox);
    createToolboxTerrain(this->toolbox);

    // The cache toolbox is deliberately NOT added to the Editor layout.
    // It is owned visually by the workspace's Map Management sidebar.
    this->layout->addStretch();
    
    connect(this->toolbox, &QToolBox::currentChanged, this, &MapEditorMenuWidget::setToolboxMode);
    connect(this->map_nav, &MapNavigationWidget::signalSlideOpacityChanged, this, &MapEditorMenuWidget::signalSlideOpacityChanged);
    connect(this->map->model(), &MapModel::viewModeChanged, this, &MapEditorMenuWidget::applyViewMode);
    if (this->terrain_repository != nullptr)
    {
        connect(this->terrain_repository, &MapTerrainRepository::signalTerrainDatasetChanged,
                this, &MapEditorMenuWidget::applyTerrainDataset);
    }
    
    this->button_radio_select->setChecked(true);
    this->editor_controller->startRectangleSelection(false, true);
    applyTerrainDataset();
    applyViewMode(this->map->model()->viewMode());
}

void MapEditorMenuWidget::applyViewMode(MapViewMode view_mode)
{
    const bool globe = view_mode == MapViewMode::Globe;
    // A tool in use ends on either view switch. Both views use the same
    // selection and creation tools; deleting in globe mode is still disabled.
    if (this->button_radio_select != nullptr)
        this->button_radio_select->setChecked(true);
    if (this->edit_tools != nullptr)
        this->edit_tools->setEnabled(true);
    if (this->button_edit_delete != nullptr)
        this->button_edit_delete->setEnabled(
            this->annotation_delete_selection_available
            || (!globe && this->editor_delete_selection_available));
} 

void MapEditorMenuWidget::applyTerrainDataset()
{
    const MapTerrainDatasetInfo *dataset =
        this->terrain_repository != nullptr ? this->terrain_repository->activeDataset() : nullptr;
    if (dataset == nullptr)
    {
        this->label_terrain_dataset->setText(LiveUiText::translate(
            QT_TRANSLATE_NOOP("LiveUiText",
                "<i>No terrain dataset yet:</i> terrain tiles can be deleted once the map "
                "server's terrain service described its dataset.")));
        this->editor_controller->setTerrainZoomRange(0, -1);
        this->spin_terrain_zoom_from->setEnabled(false);
        this->spin_terrain_zoom_to->setEnabled(false);
        this->checkbox_terrain_source->setEnabled(false);
        refreshTerrainDeleteButton();
        return;
    }

    this->spin_terrain_zoom_from->setEnabled(true);
    this->spin_terrain_zoom_to->setEnabled(true);
    this->checkbox_terrain_source->setEnabled(true);

    this->label_terrain_dataset->setText(
        QString("Dataset <b>%1</b> (%2, %3 m), terrain zoom levels %4 to %5.")
            .arg(dataset->dataset.toHtmlEscaped(), dataset->provider.toHtmlEscaped())
            .arg(dataset->nominal_resolution_m)
            .arg(dataset->minimum_zoom)
            .arg(dataset->maximum_zoom));
    this->editor_controller->setTerrainZoomRange(dataset->minimum_zoom, dataset->maximum_zoom);
    // "From" at the terrain level the map draws now, "to" at the dataset's
    // native detail (QSpinBox clamps both into the new range).
    this->spin_terrain_zoom_from->setRange(dataset->minimum_zoom, dataset->maximum_zoom);
    this->spin_terrain_zoom_from->setValue(
        this->editor_controller->imageryZoom(this->map_canvas->size()));
    this->spin_terrain_zoom_to->setRange(this->spin_terrain_zoom_from->value(), dataset->maximum_zoom);
    this->spin_terrain_zoom_to->setValue(dataset->maximum_zoom);
    refreshTerrainDeleteButton();
}

void MapEditorMenuWidget::refreshTerrainDeletionText()
{
    if (this->label_terrain_result == nullptr)
        return;
    if (this->terrain_deletion_running)
    {
        this->label_terrain_result->setText(LiveUiText::translate(
            QT_TRANSLATE_NOOP("LiveUiText", "Deleting the cached terrain…")));
        return;
    }
    if (!this->terrain_deletion_result_available)
        return;

    QString text;
    if (this->terrain_deleted_tile_count == 1)
        text = QCoreApplication::translate("MapEditorMenuWidget", "Deleted %1 terrain tile")
            .arg(this->terrain_deleted_tile_count);
    else if (this->terrain_deleted_tile_count >= 0)
        text = QCoreApplication::translate("MapEditorMenuWidget", "Deleted %n terrain tiles",
                                           nullptr, this->terrain_deleted_tile_count);
    else
        text = LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Deleted the terrain tiles"));
    if (this->terrain_deletion_with_source)
    {
        if (this->terrain_deleted_source_count == 1)
            text += QCoreApplication::translate("MapEditorMenuWidget", " and %1 source data file")
                .arg(this->terrain_deleted_source_count);
        else if (this->terrain_deleted_source_count >= 0)
            text += QCoreApplication::translate("MapEditorMenuWidget", " and %n source data files",
                                                nullptr, this->terrain_deleted_source_count);
        else
            text += LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", " and the source data"));
    }
    text += QStringLiteral(".");
    if (!this->terrain_deletion_error.isEmpty())
        text = LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText",
            "<b>Terrain deletion failed:</b> %1<br>Partially: %2"))
            .arg(this->terrain_deletion_error.toHtmlEscaped(), text);
    this->label_terrain_result->setText(text);
}

void MapEditorMenuWidget::refreshTerrainDeleteButton()
{
    if (this->button_terrain_delete == nullptr)
        return;
    const bool dataset_known =
        this->terrain_repository != nullptr && this->terrain_repository->activeDataset() != nullptr;
    this->button_terrain_delete->setEnabled(
        this->terrain_selection_valid && dataset_known && !this->terrain_deletion_running);
}

void MapEditorMenuWidget::updateToolboxHeight(int index)
{
    QTimer::singleShot(0, this, [this, index]
    {
        if (index != this->toolbox->currentIndex())
            return;

        QWidget *page = this->toolbox->widget(index);
        if (page == nullptr)
            return;

        const int page_width = qMax(1, this->toolbox->contentsRect().width());
        int page_height = page->sizeHint().height();
        if (page->layout() != nullptr)
        {
            page->layout()->invalidate();
            page->layout()->activate();
            if (page->layout()->hasHeightForWidth())
                page_height = page->layout()->totalHeightForWidth(page_width);
        }
        else if (page->hasHeightForWidth())
        {
            page_height = page->heightForWidth(page_width);
        }

        int tab_height = 0;
        const QList<QAbstractButton *> tab_buttons = this->toolbox->findChildren<QAbstractButton *>(QString(), Qt::FindDirectChildrenOnly);
        for (QAbstractButton *button : tab_buttons)
            tab_height += button->sizeHint().height();

        if (tab_height == 0)
            tab_height = qMax(0, this->toolbox->height() - page->height());

        const QMargins margins = this->toolbox->contentsMargins();
        this->toolbox->setFixedHeight(margins.top() + tab_height + page_height + margins.bottom() + 16);
        this->toolbox->updateGeometry();
        updateGeometry();
    });
}

MapNavigationWidget *MapEditorMenuWidget::mapNavigationWidget()
{
    return this->map_nav;
}

bool MapEditorMenuWidget::isAnnotationToolActive() const
{
    return this->button_group_tools != nullptr && this->button_group_tools->checkedId() == 9;
}

bool MapEditorMenuWidget::isSelectToolActive() const
{
    return this->button_group_tools != nullptr && this->button_group_tools->checkedId() == 100;
}

bool MapEditorMenuWidget::isEditNetworkSectionActive() const
{
    return !this->management_active;
}

QWidget *MapEditorMenuWidget::managementControls() const
{
    return this->toolbox;
}

void MapEditorMenuWidget::setManagementActive(bool active)
{
    if (this->management_active == active)
    {
        // The editor input controller cancels a cache drag when leaving
        // management for a monitor/drainage mode. Re-arm the active cache
        // section on return, even when the panel itself stayed selected.
        if (active)
            setToolboxMode(this->toolbox->currentIndex());
        return;
    }
    this->management_active = active;
    emit signalEditNetworkSectionActive(!active);
    if (active)
        setToolboxMode(this->toolbox->currentIndex());
    else
    {
        clearCacheSelections();
        this->editor_controller->setTileSelectionKind(MapEditorTileSelectionKind::MapTiles);
        this->button_radio_select->setChecked(true);
        this->editor_controller->stopEntityPositioning();
        this->editor_controller->startRectangleSelection(false, true);
    }
}

bool MapEditorMenuWidget::triggerButtonShortcut(const QKeyEvent *event)
{
    // Reuse the navigation helper for the map provider shortcuts as well as
    // this menu's editor tool buttons while fullscreen hides the sidebar.
    return MapNavigationWidget::triggerButtonShortcut(
        this->management_active ? static_cast<QWidget *>(this->map_nav) : this, event);
}

void MapEditorMenuWidget::clearCacheSelections()
{
    this->editor_controller->clearTileSelectionOverlay();
    this->button_tiles_delete->setChecked(false);
    this->button_tiles_delete->setEnabled(false);
    this->terrain_selection_valid = false;
    refreshTerrainDeleteButton();
}

void MapEditorMenuWidget::setMapEditorGuideChecked(bool checked)
{
    this->checkbox_map_editor_guide->setChecked(checked);
}

void MapEditorMenuWidget::createToolboxCache(QToolBox *tbx)
{
    QWidget *wgt = new QWidget(tbx);
    QGridLayout *grid = new QGridLayout(wgt);
    
    QLabel *label_explanation_rectangle = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "<b>Select a region first:</b> right-click and drag on the map (2D or 3D)."), this);
    label_explanation_rectangle->setWordWrap(true);
    
    QLabel *label_explanation_spinners = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "<b>Select the zoom level range</b> (from - to) for the tiles you want to delete:"), nullptr);
    label_explanation_spinners->setWordWrap(true);
    QLabel *label_explanation_actions = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Then delete the cached tiles for the selected area and zoom levels:"), this);
    label_explanation_actions->setWordWrap(true);
    
    this->spin_zoom_from = new QSpinBox();
    this->spin_zoom_from->setRange(1, 19);
    
    this->spin_zoom_to = new QSpinBox();
    this->spin_zoom_to->setRange(2, 19);
    this->spin_zoom_to->setValue(19);
    connect(this->spin_zoom_from, &QSpinBox::valueChanged, this, [this]
    {
        int zoom_from = this->spin_zoom_from->value();
        this->spin_zoom_to->setRange(zoom_from, 19);
    });
    // "From" follows the imagery level the map draws (the selection frame
    // shows the tiles of that level). In 3D the zoom level is the camera
    // distance's 2D equivalent (MapModel::viewGlobeZoomLevel()).
    connect(this->map, &MapWidget::signalZoomLevelChanged, this->spin_zoom_from, [this](double zoom)
    {
        this->spin_zoom_from->setValue(
            MapBgfx2dImagery::imageryZoomFor(zoom, MapModel::MinZoom, MapModel::MaxTileZoom));
    });
    
    this->button_tiles_delete = new QToolButton(wgt);
    LiveUiText::bind(this->button_tiles_delete, [this] { this->button_tiles_delete->setText(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Delete Tiles"))); });
    this->button_tiles_delete->setCheckable(true);
    this->button_tiles_delete->setEnabled(false);
    
    connect(this->editor_controller, &MapEditorController::signalRectangleSelectionCanceled, this, [this]
    {
        if (!this->management_active || this->toolbox->currentIndex() != this->toolbox_cache_index)
            return;

        this->button_tiles_delete->setChecked(false);
        this->button_tiles_delete->setEnabled(false);
    });
    connect(this->editor_controller, &MapEditorController::signalRectangleSelected, this, [this]
    {
        if (!this->management_active || this->toolbox->currentIndex() != this->toolbox_cache_index)
            return;

        this->button_tiles_delete->setEnabled(true);
    });
    connect(this->button_tiles_delete, &QToolButton::clicked, this, [this]
    {
        this->button_tiles_delete->setChecked(false);

        // This menu widget is hidden in the shared workspace: the cache
        // toolbox, not the hidden editor menu, is the visible dialog owner.
        QMessageBox *box = new QMessageBox(this->toolbox);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setIcon(QMessageBox::Warning);
        const int zoom_from = this->spin_zoom_from->value();
        const int zoom_to = this->spin_zoom_to->value();
        QPushButton *delete_button = box->addButton(QString(), QMessageBox::DestructiveRole);
        LiveUiText::bind(box, [box, delete_button, zoom_from, zoom_to] {
            box->setWindowTitle(LiveUiText::translate(
                QT_TRANSLATE_NOOP("LiveUiText", "Delete selected map tiles?")));
            box->setText(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText",
                "This will permanently delete all cached map tiles in the selected area for zoom levels %1 through %2."))
                .arg(zoom_from).arg(zoom_to));
            box->setInformativeText(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText",
                "Only continue when you have an internet connection. Deleted tiles may need to be downloaded again; without internet access, the affected map area can remain blank.")));
            delete_button->setText(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Delete Tiles")));
        });
        QPushButton *cancel_button = box->addButton(QMessageBox::Cancel);
        box->setDefaultButton(cancel_button);
        box->setEscapeButton(cancel_button);

        connect(delete_button, &QPushButton::clicked, this, [this, zoom_from, zoom_to]
        {
            for (int zoom = zoom_from; zoom <= zoom_to; ++zoom)
            {
                const MapEditorController::TileSelectionRange range = this->editor_controller->tileSelectionRange(zoom);
                if (!range.valid)
                    continue;

                this->map->deleteCachedTiles(
                    zoom,
                    range.tile_x_min,
                    range.tile_x_max,
                    range.tile_y_min,
                    range.tile_y_max);
            }

            this->map->repaint();
            this->editor_controller->clearTileSelectionOverlay();
            this->button_tiles_delete->setEnabled(false);
        });
        box->open();
    });
    
    grid->addWidget(label_explanation_rectangle, 0, 0, 1, 2);
    grid->addWidget(label_explanation_spinners, 1, 0, 1, 2);
    grid->addWidget(this->spin_zoom_from, 2, 0);
    grid->addWidget(this->spin_zoom_to, 2, 1);
    grid->addWidget(label_explanation_actions, 3, 0, 1, 2);
    grid->addWidget(this->button_tiles_delete, 4, 0, 1, 2);

    this->toolbox_cache_index = tbx->addItem(wgt, QString());
    LiveUiText::bind(wgt, [tbx, wgt] { tbx->setItemText(tbx->indexOf(wgt), LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Tile Cache"))); });
}

void MapEditorMenuWidget::createToolboxTerrain(QToolBox *tbx)
{
    // The Tile Cache section for the terrain (DEM) tiles of the map server's
    // terrain service: the same region selection (brown instead of green),
    // terrain zoom levels of the dataset's range, and optionally the
    // provider's downloaded source data, so the area is rebuilt from fresh
    // downloads.
    QWidget *wgt = new QWidget(tbx);
    QGridLayout *grid = new QGridLayout(wgt);

    QLabel *label_explanation_rectangle = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "<b>Select a region first:</b> right-click and drag on the map (2D or 3D)."), wgt);
    label_explanation_rectangle->setWordWrap(true);

    this->label_terrain_dataset = new QLabel(wgt);
    this->label_terrain_dataset->setWordWrap(true);
    LiveUiText::bind(this->label_terrain_dataset, [this] {
        if (this->terrain_repository != nullptr
            && this->terrain_repository->activeDataset() != nullptr)
            return;
        this->label_terrain_dataset->setText(LiveUiText::translate(
            QT_TRANSLATE_NOOP("LiveUiText",
                "<i>No terrain dataset yet:</i> terrain tiles can be deleted once the map "
                "server's terrain service described its dataset.")));
    });

    QLabel *label_explanation_spinners = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "<b>Select the terrain zoom level range</b> (from - to) for the terrain tiles you want to delete:"), wgt);
    label_explanation_spinners->setWordWrap(true);

    this->spin_terrain_zoom_from = new QSpinBox(wgt);
    this->spin_terrain_zoom_to = new QSpinBox(wgt);
    connect(this->spin_terrain_zoom_from, &QSpinBox::valueChanged, this, [this](int zoom_from)
    {
        this->spin_terrain_zoom_to->setRange(zoom_from, this->spin_terrain_zoom_from->maximum());
    });
    // "From" follows the terrain level drawn around the view (the imagery
    // level within the dataset's range; QSpinBox clamps), as the selection
    // frame shows the terrain tiles of that level.
    connect(this->map, &MapWidget::signalZoomLevelChanged, this->spin_terrain_zoom_from, [this](double zoom)
    {
        if (this->terrain_repository == nullptr || this->terrain_repository->activeDataset() == nullptr)
            return;
        this->spin_terrain_zoom_from->setValue(
            MapBgfx2dImagery::imageryZoomFor(zoom, MapModel::MinZoom, MapModel::MaxTileZoom));
    });

    this->checkbox_terrain_source = LiveUiText::caption<QCheckBox>(QT_TRANSLATE_NOOP("LiveUiText", "Also delete source elevation data"), wgt);
    LiveUiText::bind(this->checkbox_terrain_source, [this] {
        this->checkbox_terrain_source->setToolTip(LiveUiText::translate(
            QT_TRANSLATE_NOOP("LiveUiText",
                "Also delete the terrain provider's downloaded source data (for Copernicus GLO-30 the "
                "1\u00b0 \u00d7 1\u00b0 GeoTIFF cells) covering the selected area, so its terrain is "
                "rebuilt from freshly downloaded data. Source cells are large downloads and may also "
                "cover terrain outside the selection.")));
    });

    QLabel *label_explanation_actions = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Then delete the cached terrain for the selected area and zoom levels:"), wgt);
    label_explanation_actions->setWordWrap(true);

    this->button_terrain_delete = new QToolButton(wgt);
    LiveUiText::bind(this->button_terrain_delete, [this] { this->button_terrain_delete->setText(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Delete Terrain"))); });
    this->button_terrain_delete->setEnabled(false);

    this->label_terrain_result = new QLabel(wgt);
    LiveUiText::bind(this->label_terrain_result, [this] {
        refreshTerrainDeletionText();
    });
    this->label_terrain_result->setWordWrap(true);
    this->label_terrain_result->setVisible(false);

    connect(this->editor_controller, &MapEditorController::signalRectangleSelectionCanceled, this, [this]
    {
        if (!this->management_active || this->toolbox->currentIndex() != this->toolbox_terrain_index)
            return;

        this->terrain_selection_valid = false;
        refreshTerrainDeleteButton();
    });
    connect(this->editor_controller, &MapEditorController::signalRectangleSelected, this, [this]
    {
        if (!this->management_active || this->toolbox->currentIndex() != this->toolbox_terrain_index)
            return;

        this->terrain_selection_valid = true;
        refreshTerrainDeleteButton();
    });
    connect(this->button_terrain_delete, &QToolButton::clicked, this, [this]
    {
        const MapTerrainDatasetInfo *dataset = this->terrain_repository != nullptr
            ? this->terrain_repository->activeDataset() : nullptr;
        if (dataset == nullptr || this->terrain_deletion_running)
            return;

        const QString dataset_id = dataset->dataset;
        const int zoom_from = this->spin_terrain_zoom_from->value();
        const int zoom_to = this->spin_terrain_zoom_to->value();
        const bool with_source = this->checkbox_terrain_source->isChecked();

        // This menu widget is hidden in the shared workspace: the cache
        // toolbox, not the hidden editor menu, is the visible dialog owner.
        QMessageBox *box = new QMessageBox(this->toolbox);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setIcon(QMessageBox::Warning);
        QPushButton *delete_button = box->addButton(QString(), QMessageBox::DestructiveRole);
        LiveUiText::bind(box, [box, delete_button, dataset_id, zoom_from, zoom_to, with_source] {
            box->setWindowTitle(LiveUiText::translate(
                QT_TRANSLATE_NOOP("LiveUiText", "Delete selected terrain?")));
            QString description = LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText",
                "This will permanently delete all cached terrain tiles of dataset %1 in the selected area for terrain zoom levels %2 through %3."))
                .arg(dataset_id.toHtmlEscaped()).arg(zoom_from).arg(zoom_to);
            if (with_source)
                description += LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText",
                    " The downloaded source elevation data covering the area is deleted as well."));
            box->setText(description);
            box->setInformativeText(with_source
                ? LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText",
                    "Only continue when the map server has an internet connection. The source data has to be downloaded again (large files); without internet access the affected area stays without terrain relief."))
                : LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText",
                    "The terrain tiles are rebuilt from the map server's cached source data, or downloaded again where it has none.")));
            delete_button->setText(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Delete Terrain")));
        });
        QPushButton *cancel_button = box->addButton(QMessageBox::Cancel);
        box->setDefaultButton(cancel_button);
        box->setEscapeButton(cancel_button);

        connect(delete_button, &QPushButton::clicked, this,
                [this, dataset_id, zoom_from, zoom_to, with_source]
        {
            // The selection scaled to every chosen terrain level (the frame
            // shows one of them); the source data covering the finest one,
            // the tightest area.
            QVector<MapTerrainCacheDeletionRange> ranges;
            for (int zoom = zoom_from; zoom <= zoom_to; ++zoom)
            {
                const MapEditorController::TileSelectionRange range =
                    this->editor_controller->tileSelectionRange(zoom);
                if (!range.valid)
                    continue;

                MapTerrainCacheDeletionRange deletion;
                deletion.zoom = zoom;
                deletion.tile_x_min = range.tile_x_min;
                deletion.tile_x_max = range.tile_x_max;
                deletion.tile_y_min = range.tile_y_min;
                deletion.tile_y_max = range.tile_y_max;
                ranges.append(deletion);
            }
            std::optional<MapTerrainCacheDeletionRange> source_range;
            if (with_source && !ranges.isEmpty())
                source_range = ranges.last();
            if (ranges.isEmpty() || this->terrain_repository == nullptr)
                return;

            this->terrain_deletion_running = true;
            this->terrain_deletion_with_source = with_source;
            this->terrain_deletion_result_available = false;
            this->terrain_deletion_error.clear();
            refreshTerrainDeletionText();
            this->label_terrain_result->setVisible(true);
            this->editor_controller->clearTileSelectionOverlay();
            this->terrain_selection_valid = false;
            refreshTerrainDeleteButton();
            updateToolboxHeight(this->toolbox->currentIndex());
            this->terrain_repository->deleteCache(dataset_id, ranges, source_range);
        });
        box->open();
    });
    if (this->terrain_repository != nullptr)
    {
        connect(this->terrain_repository, &MapTerrainRepository::signalTerrainCacheDeletionFinished,
                this, [this](int deleted_tiles, int deleted_source_files, const QString &error)
        {
            if (!this->terrain_deletion_running)
                return;

            this->terrain_deletion_running = false;
            this->terrain_deletion_result_available = true;
            this->terrain_deleted_tile_count = deleted_tiles;
            this->terrain_deleted_source_count = deleted_source_files;
            this->terrain_deletion_error = error;
            refreshTerrainDeletionText();
            this->label_terrain_result->setVisible(true);
            refreshTerrainDeleteButton();
            updateToolboxHeight(this->toolbox->currentIndex());
        });
    }

    grid->addWidget(label_explanation_rectangle, 0, 0, 1, 2);
    grid->addWidget(this->label_terrain_dataset, 1, 0, 1, 2);
    grid->addWidget(label_explanation_spinners, 2, 0, 1, 2);
    grid->addWidget(this->spin_terrain_zoom_from, 3, 0);
    grid->addWidget(this->spin_terrain_zoom_to, 3, 1);
    grid->addWidget(this->checkbox_terrain_source, 4, 0, 1, 2);
    grid->addWidget(label_explanation_actions, 5, 0, 1, 2);
    grid->addWidget(this->button_terrain_delete, 6, 0, 1, 2);
    grid->addWidget(this->label_terrain_result, 7, 0, 1, 2);

    this->toolbox_terrain_index = tbx->addItem(wgt, QString());
    LiveUiText::bind(wgt, [tbx, wgt] { tbx->setItemText(tbx->indexOf(wgt), LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Terrain Cache"))); });
}
void MapEditorMenuWidget::createEditControls()
{
    QWidget *wgt = new QWidget(this);
    QVBoxLayout *page_layout = new QVBoxLayout(wgt);
    this->edit_tools = new QWidget(wgt);
    QVBoxLayout *lay = new QVBoxLayout(this->edit_tools);
    lay->setContentsMargins(0, 0, 0, 0);
    page_layout->addWidget(this->edit_tools);
    
    this->button_group_tools = new QButtonGroup(this);
    this->button_radio_select = new QRadioButton(wgt);
    LiveUiText::bind(this->button_radio_select, [this] { this->button_radio_select->setToolTip(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Cancel placement and return to selection mode"))); });
    bindEditorShortcut(this->button_radio_select, GuiShortcutId::MapEditorSelect,
                       QT_TRANSLATE_NOOP("LiveUiText", "Select"), this);
    lay->addWidget(this->button_radio_select);
    this->button_group_tools->addButton(this->button_radio_select, 100);
    connect(this->button_radio_select, &QRadioButton::clicked, this, [this]
    {
        if (this->management_active)
            return;

        this->editor_controller->stopEntityPositioning();
        this->editor_controller->startRectangleSelection(false, true);
    });
    
    this->button_edit_delete = new QToolButton(wgt);
    bindEditorShortcut(this->button_edit_delete, GuiShortcutId::MapEditorDelete,
                       QT_TRANSLATE_NOOP("LiveUiText", "Delete Selected"), this);
    this->button_edit_delete->setEnabled(false);
    lay->addWidget(this->button_edit_delete);
    connect(this->editor_controller, &MapEditorController::signalEntitySelectionChanged, this,
    [this](bool selected)
    {
        this->editor_delete_selection_available = selected;
        this->button_edit_delete->setEnabled(
            this->annotation_delete_selection_available
            || (selected && this->map->model()->viewMode() != MapViewMode::Globe));
    });
    connect(this->button_edit_delete, &QPushButton::clicked, this,
            &MapEditorMenuWidget::signalDeleteSelectionRequested);
    
    QLabel *label_add = LiveUiText::caption<QLabel>(QT_TRANSLATE_NOOP("LiveUiText", "Add:"), this);
    lay->addWidget(label_add);
    
    QRadioButton *button_radio_pipe = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_pipe, GuiShortcutId::MapEditorAddPipe,
                       QT_TRANSLATE_NOOP("LiveUiText", "Pipe / Cable"), this);
    lay->addWidget(button_radio_pipe);
    this->button_group_tools->addButton(button_radio_pipe, 1);
    connect(button_radio_pipe, &QRadioButton::clicked, this, [this]
    {
        this->editor_controller->startEntityPositioning(InfrastructureEntity::Pipe);
    });
    
    QRadioButton *button_radio_junction = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_junction, GuiShortcutId::MapEditorAddJunction,
                       QT_TRANSLATE_NOOP("LiveUiText", "Junction"), this);
    lay->addWidget(button_radio_junction);
    this->button_group_tools->addButton(button_radio_junction, 2);
    connect(button_radio_junction, &QRadioButton::clicked, this, [this]
    {
        this->editor_controller->startEntityPositioning(InfrastructureEntity::Junction);
    });
    
    QRadioButton *button_radio_valve = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_valve, GuiShortcutId::MapEditorAddValve,
                       QT_TRANSLATE_NOOP("LiveUiText", "Valve / Switch"), this);
    lay->addWidget(button_radio_valve);
    this->button_group_tools->addButton(button_radio_valve, 3);
    connect(button_radio_valve, &QRadioButton::clicked, this, [this] {
        this->editor_controller->startEntityPositioning(InfrastructureEntity::Valve);
    });
    
    QRadioButton *button_radio_demand_point = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_demand_point, GuiShortcutId::MapEditorAddDemandPoint,
                       QT_TRANSLATE_NOOP("LiveUiText", "Demand Point"), this);
    lay->addWidget(button_radio_demand_point);
    this->button_group_tools->addButton(button_radio_demand_point, 4);
    connect(button_radio_demand_point, &QRadioButton::clicked, this, [this]
    {
        this->editor_controller->startEntityPositioning(InfrastructureEntity::DemandPoint);
    });
    
    QRadioButton *button_radio_pump = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_pump, GuiShortcutId::MapEditorAddPump,
                       QT_TRANSLATE_NOOP("LiveUiText", "Pump"), this);
    lay->addWidget(button_radio_pump);
    this->button_group_tools->addButton(button_radio_pump, 5);
    connect(button_radio_pump, &QRadioButton::clicked, this, [this] {
        this->editor_controller->startEntityPositioning(InfrastructureEntity::Pump);
    });
    
    QRadioButton *button_radio_tank = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_tank, GuiShortcutId::MapEditorAddTank,
                       QT_TRANSLATE_NOOP("LiveUiText", "Tank"), this);
    lay->addWidget(button_radio_tank);
    this->button_group_tools->addButton(button_radio_tank, 6);
    connect(button_radio_tank, &QRadioButton::clicked, this, [this]
    {
        this->editor_controller->startEntityPositioning(InfrastructureEntity::Tank);
    });
    
    QRadioButton *button_radio_power = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_power, GuiShortcutId::MapEditorAddPowerSource,
                       QT_TRANSLATE_NOOP("LiveUiText", "Power Source"), this);
    lay->addWidget(button_radio_power);
    this->button_group_tools->addButton(button_radio_power, 7);
    button_radio_power->setEnabled(false);
    
    QRadioButton *button_radio_reservoir = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_reservoir, GuiShortcutId::MapEditorAddReservoir,
                       QT_TRANSLATE_NOOP("LiveUiText", "Reservoir"), this);
    lay->addWidget(button_radio_reservoir);
    this->button_group_tools->addButton(button_radio_reservoir, 8);
    connect(button_radio_reservoir, &QRadioButton::clicked, this, [this]
    {
        this->editor_controller->startEntityPositioning(InfrastructureEntity::Reservoir);
    });
    
    QRadioButton *button_radio_annotation = new QRadioButton(wgt);
    bindEditorShortcut(button_radio_annotation, GuiShortcutId::MapEditorAddAnnotation,
                       QT_TRANSLATE_NOOP("LiveUiText", "Annotation"), this);
    lay->addWidget(button_radio_annotation);
    this->button_group_tools->addButton(button_radio_annotation, 9);
    this->button_browse_annotations = LiveUiText::caption<QPushButton>(
        QT_TRANSLATE_NOOP("LiveUiText", "Browse annotations"), wgt);
    this->button_browse_annotations->setEnabled(false);
    lay->addWidget(this->button_browse_annotations);
    connect(this->button_browse_annotations, &QPushButton::clicked,
            this, &MapEditorMenuWidget::signalBrowseAnnotationsRequested);
    
    
    
    this->checkbox_map_editor_guide = LiveUiText::caption<QCheckBox>(QT_TRANSLATE_NOOP("LiveUiText", "Map Editor Guide"), wgt);
    this->checkbox_map_editor_guide->setChecked(true);
    LiveUiText::bind(this->checkbox_map_editor_guide, [this] { this->checkbox_map_editor_guide->setToolTip(LiveUiText::translate(QT_TRANSLATE_NOOP("LiveUiText", "Show or hide the Map Editor Guide"))); });
    page_layout->addWidget(this->checkbox_map_editor_guide);
    connect(this->checkbox_map_editor_guide, &QCheckBox::toggled, this, &MapEditorMenuWidget::signalMapEditorGuideVisibilityChanged);
    
    connect(this->button_group_tools, &QButtonGroup::idToggled, this, [this]
    {
        this->editor_controller->stopEntityPositioning();
    });
    
    this->layout->addWidget(wgt);
}

void MapEditorMenuWidget::setToolboxMode(int index)
{
    if (!this->management_active)
        return;

    this->editor_controller->stopEntityPositioning();
    this->editor_controller->clearTileSelectionOverlay();
    this->button_tiles_delete->setChecked(false);
    this->button_tiles_delete->setEnabled(false);
    this->terrain_selection_valid = false;
    refreshTerrainDeleteButton();

    if (index == this->toolbox_cache_index)
    {
        this->editor_controller->setTileSelectionKind(MapEditorTileSelectionKind::MapTiles);
        this->editor_controller->startRectangleSelection(false, false);
    }
    else if (index == this->toolbox_terrain_index)
    {
        this->editor_controller->setTileSelectionKind(MapEditorTileSelectionKind::Terrain);
        this->editor_controller->startRectangleSelection(false, false);
    }
    updateToolboxHeight(index);
}

