#include "map/host/map_bgfx_surface.h"
#include "map/monitor/map_hud_length_units.h"

#include "config/asset_packs.h"
#include "config/figure_pictures.h"
#include "config/controller_bindings.h"
#include "config/gui_configuration.h"
#include "map/core/map_model.h"
#include "config/gui_preferences.h"
#include "config/shortcut_registry.h"
#include "config/unit_aware_view.h"
#include "config/unit_profile_manager.h"
#include "map/host/map_bgfx_globe_hud_controller.h"
#include "map/host/map_bgfx_globe_model_images.h"
#include "map/core/map_scale_distance.h"
#include "map/core/map_scale_renderer.h"
#include "map/core/map_walking_keys.h"

#include <QDebug>
#include <QDesktopServices>
#include <QEvent>
#include <QFocusEvent>
#include <QGuiApplication>
#include <QHideEvent>
#include <QImage>
#include <QJsonObject>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

MapBgfxSurface::MapBgfxSurface(MapModel *model, QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("aowis-bgfx-monitor-surface"));
    MapBgfxMapViewHost *host = this;
    this->view = std::make_unique<MapBgfxMapView>(model, host);
    connect(this->view.get(), &MapBgfxMapView::signalRendererReady,
            this, &MapBgfxSurface::signalRendererReady);
    connect(this->view.get(), &MapBgfxMapView::signalRendererFailed,
            this, &MapBgfxSurface::signalRendererFailed);
    connect(this->view.get(), &MapBgfxMapView::localizedPresentationRefreshRequested,
            this, &MapBgfxSurface::localizedPresentationRefreshRequested);

    // The user's terrain detail setting, read live.
    this->view->setTerrainDetailReductionSource([]()
    {
        return guiConfiguration().map_performance.terrain_detail_reduction;
    });
    // The user's antialiasing setting, read live (a change resets the back
    // buffer on the next frame).
    this->view->setAntialiasingSamplesSource([]()
    {
        return guiConfiguration().map_performance.antialiasing_samples;
    });
    // Tank and reservoir model textures are GUI resources.
    this->view->setGlobeModelImages(mapGlobeTankAlbedoImage(), mapGlobeReservoirAlbedoImage());
    // The QWidget HUD's images.
    this->view->setHudImages(QImage(QStringLiteral(":/icon/crosshair.png")),
                             QImage(QStringLiteral(":/icon/fullscreen.png")),
                             QImage(QStringLiteral(":/icon/fullscreen_undo.png")),
                             QImage(QStringLiteral(":/icon/zoom_in.png")),
                             QImage(QStringLiteral(":/icon/zoom_out.png")));
    this->view->setVehicleMenuImages(QImage(QStringLiteral(":/vehicles/sherp-preview.png")),
                                     QImage(QStringLiteral(":/vehicles/motorbike-preview.png")),
                                     QImage(QStringLiteral(":/vehicles/buggy-preview.png")),
                                     QImage(QStringLiteral(":/vehicles/desert-buggy-preview.png")));
    this->view->setHudInteractionImage(QImage(QStringLiteral(":/icon/mouse_left.png")));
    this->view->setWalkingKeyResolver([this](const QKeyEvent &event)
    {
        using WalkingKey = MapBgfxMapView::WalkingKey;
        const std::optional<GuiShortcutId> action = this->walking_view_action ? this->walking_view_action : mapWalkingAction(event);
        return action == GuiShortcutId::WalkCamera ? WalkingKey::Camera
            : action == GuiShortcutId::WalkSmallMap ? WalkingKey::Map : WalkingKey::None;
    });
    this->view->setPaniniProjection(guiConfiguration().walking.panini_projection);
    this->view->setSmoothWalkingTerrain(guiConfiguration().walking.smooth_terrain);
    this->view->setFrameRateShown(guiConfiguration().walking.frame_rate);
    this->view->setEyeHeightM(guiConfiguration().walking.eye_height_m);
    this->view->setHudLengthFormatter([](double metres)
    {
        return MapHudLengthUnits::bodyHeight(metres, UnitProfileManager::instance().presentation());
    });
    // Another walking figure from the user's asset packs, if there is one,
    // and all of them for other people. Both run in threads of the view's.
    const QString player = guiConfiguration().walking.player_figure;
    const QString variant = guiConfiguration().walking.player_variant;
    const QString explorer = QStringLiteral("explorer");
    this->view->setPlayerFigureSource([directory = assetPackDirectory(), player, variant, explorer]()
    {
        const AssetPackFigureFile file = player == explorer ? AssetPackFigureFile() : characterFromAssetPacks(directory, player);
        MapBgfxMapView::FigureFile result(file.glb, file.config);
        result.variant = variant;
        return result;
    });
    this->view->setPlayerFigureChosenHandler([](const QString &id, const QString &variant)
    {
        GuiWalkingConfiguration walking = guiConfiguration().walking;
        walking.player_figure = id;
        walking.player_variant = variant;
        if (!saveGuiWalkingConfiguration(walking))
            qWarning() << "The player character cannot be saved";
    });
    this->view->setFigureModelSource([directory = assetPackDirectory(), player, variant, explorer]()
    {
        std::vector<MapBgfxMapView::FigureModel> models;
        for (const AssetPackFigure &figure : figuresInAssetPacks(directory))
            models.push_back({figure.id, figure.name, figure.id == player,
                              [figure]()
                              {
                                  const AssetPackFigureFile file = figure.load();
                                  return MapBgfxMapView::FigureFile(file.glb, file.config);
                              },
                              [figure, directory](const QString &look) { return cachedFigurePicture(figure, look, directory); },
                              [figure, directory](const QString &look, const QImage &picture) { cacheFigurePicture(figure, picture, look, directory); },
                              figure.config, {}});
        // Without a choice, or if that one is gone, the first.
        if (!models.empty() && player != explorer
            && std::none_of(models.begin(), models.end(), [](const MapBgfxMapView::FigureModel &one) { return one.player; }))
            models.front().player = true;
        for (MapBgfxMapView::FigureModel &one : models)
            if (one.player)
                one.variant = variant;
        return models;
    });
    // A scale bar in the user's distance unit from the continuous camera.
    this->view->setHudScaleProvider([](double lon0, double lat0, double lon1, double lat1,
                                       double bar_px)
    {
        MapBgfxHud::ScaleBar result;
        CoordinateWGS84 start;
        start.longitude_deg = lon0;
        start.latitude_deg = lat0;
        CoordinateWGS84 end;
        end.longitude_deg = lon1;
        end.latitude_deg = lat1;
        const double maximum_distance_m = MapScaleRenderer::Detail::distanceMeters(start, end);
        const MapScaleDistance::Scale scale = MapScaleDistance::forMaximumDistance(
            maximum_distance_m, UnitProfileManager::instance().presentation());
        if (!(maximum_distance_m > 0.0) || !(scale.distance_m > 0.0)
            || !std::isfinite(maximum_distance_m))
            return result;
        result.valid = true;
        result.width_px = bar_px * scale.distance_m / maximum_distance_m;
        result.label = scale.label;
        return result;
    });
    // Globe sliders and compass in the user's units.
    this->view->setGlobeHudStateProvider([](const MapModel &map_model, const QSize &viewport,
                                            MapBgfxHud::Globe *globe)
    {
        MapBgfxGlobeHudController::fillHudState(map_model, viewport, globe);
    });
    // A unit profile switch changes the scale bar label (HUD).
    new UnitAwareView(this, UnitProfileManager::instance().presentation(),
                      [this]() { this->view->requestRedraw(); });
    // The navigation keys in the joystick's / zoom buttons' tooltips follow
    // the shortcut settings.
    updateHudNavigationKeys();
    connect(&guiShortcutRegistry(), &GuiShortcutRegistry::shortcutChanged, this,
            [this](GuiShortcutId) { updateHudNavigationKeys(); });
    connect(&guiShortcutRegistry(), &GuiShortcutRegistry::holdModifierChanged, this,
            [this](GuiHoldModifierId) { updateHudNavigationKeys(); });
    connect(&guiControllerBindings(), &GuiControllerBindings::bindingsChanged, this, &MapBgfxSurface::updateHudNavigationKeys);
    connect(&gameController(), &GameController::usedLastChanged, this, &MapBgfxSurface::updateHudNavigationKeys);
    connect(&gameController(), &GameController::connectionChanged, this, &MapBgfxSurface::updateHudNavigationKeys);
    // First-run tip: the globe controls card when the globe first shows.
    this->map_model = model;
    if (model != nullptr)
    {
        connect(model, &MapModel::viewModeChanged, this,
                [this](MapViewMode) { maybeShowGlobeHelpOnce(); });
    }

#ifndef Q_OS_WASM
    setFocusPolicy(Qt::StrongFocus);
    // createWindowContainer embeds the view's native QWindow (and owns it
    // from now on). Its key events are not delivered to MapWidget once
    // keyboard focus moves to bgfx; the view routes them.
    QWidget *container = QWidget::createWindowContainer(this->view->nativeInputWindow(), this);
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(container);
#endif
}

double MapBgfxSurface::changeEyeHeight(const MapBgfxHud::Command &command)
{
    const bool reset = command.action == MapBgfxHud::Action::EyeHeightReset;
    const double metres = reset ? MapGlobeWalking::EyeHeightM : MapBgfxMapView::eyeHeightAtM(command.number);
    this->view->setEyeHeightM(metres);
    if (reset || command.phase == MapBgfxHud::Phase::End)
    {
        GuiWalkingConfiguration walking = guiConfiguration().walking;
        walking.eye_height_m = metres;
        if (!saveGuiWalkingConfiguration(walking))
            qWarning() << "The eye height cannot be saved";
    }
    return metres;
}

void MapBgfxSurface::togglePaniniProjection()
{
    GuiWalkingConfiguration walking = guiConfiguration().walking;
    walking.panini_projection = !this->view->paniniProjection();
    this->view->setPaniniProjection(walking.panini_projection);
    if (!saveGuiWalkingConfiguration(walking))
        qWarning() << "The projection cannot be saved";
}

void MapBgfxSurface::toggleSmoothTerrain()
{
    GuiWalkingConfiguration walking = guiConfiguration().walking;
    walking.smooth_terrain = !this->view->smoothWalkingTerrain();
    this->view->setSmoothWalkingTerrain(walking.smooth_terrain);
    if (!saveGuiWalkingConfiguration(walking))
        qWarning() << "The terrain setting cannot be saved";
}

void MapBgfxSurface::toggleFrameRate()
{
    GuiWalkingConfiguration walking = guiConfiguration().walking;
    walking.frame_rate = !this->view->frameRateShown();
    this->view->setFrameRateShown(walking.frame_rate);
    if (!saveGuiWalkingConfiguration(walking))
        qWarning() << "The frame rate setting cannot be saved";
}

MapBgfxSurface::~MapBgfxSurface()
{
    // bgfx lets go of the native window before the container destroys it.
    this->view.reset();
}

void MapBgfxSurface::updateHudNavigationKeys()
{
    const GuiShortcutRegistry &registry = guiShortcutRegistry();
    MapBgfxHud::NavigationKeys keys;
    keys.pan_up = registry.shortcut(GuiShortcutId::MapPanUp);
    keys.pan_down = registry.shortcut(GuiShortcutId::MapPanDown);
    keys.pan_left = registry.shortcut(GuiShortcutId::MapPanLeft);
    keys.pan_right = registry.shortcut(GuiShortcutId::MapPanRight);
    keys.zoom_in = registry.shortcut(GuiShortcutId::MapZoomIn);
    keys.zoom_out = registry.shortcut(GuiShortcutId::MapZoomOut);
    keys.orbit_modifier = guiHoldModifierText(registry.holdModifier(GuiHoldModifierId::GlobeOrbit));
    keys.look_modifier = guiHoldModifierText(registry.holdModifier(GuiHoldModifierId::GlobeLook));
    this->view->setHudNavigationKeys(keys);
    MapBgfxHud::WalkingKeys walking;
    walking.forward = registry.shortcut(GuiShortcutId::WalkForward);
    walking.backward = registry.shortcut(GuiShortcutId::WalkBackward);
    walking.left = registry.shortcut(GuiShortcutId::WalkLeft);
    walking.right = registry.shortcut(GuiShortcutId::WalkRight);
    walking.run = guiHoldModifierText(registry.holdModifier(GuiHoldModifierId::WalkRun));
    walking.crouch = guiHoldModifierText(registry.holdModifier(GuiHoldModifierId::WalkCrouch));
    walking.jump = registry.shortcut(GuiShortcutId::WalkJump);
    walking.all_fours = registry.shortcut(GuiShortcutId::WalkAllFours);
    walking.prone = registry.shortcut(GuiShortcutId::WalkProne);
    walking.camera = registry.shortcut(GuiShortcutId::WalkCamera);
    walking.map = registry.shortcut(GuiShortcutId::WalkSmallMap);
    walking.menu = registry.shortcut(GuiShortcutId::WalkMenu);
    walking.entrance = registry.shortcut(GuiShortcutId::WalkEntrance);
    walking.leave = registry.shortcut(GuiShortcutId::WalkLeave);
    if (walking.leave.isEmpty())
        walking.leave = QStringLiteral("Esc");
    // The hints name what was used last. Without a button the key stays.
    if (gameController().usedLast())
    {
        const GuiControllerBindings &controller = guiControllerBindings();
        const std::function<void(QString &, const GuiControllerAction &)> show = [&controller](QString &text, const GuiControllerAction &action)
        {
            const QString name = controller.displayText(action);
            if (!name.isEmpty())
                text = name;
        };
        const QVector<GameControllerInput> forward = controller.inputs(GuiShortcutId::WalkForward);
        const QVector<GameControllerInput> left = controller.inputs(GuiShortcutId::WalkLeft);
        const std::function<bool(GameControllerInput, GameControllerInput)> stick = [&forward, &left](GameControllerInput up, GameControllerInput side)
        { return forward.contains(up) && left.contains(side); };
        if (stick(GameControllerInput::LeftStickUp, GameControllerInput::LeftStickLeft)
            || stick(GameControllerInput::RightStickUp, GameControllerInput::RightStickLeft))
        {
            // One stick for all directions.
            walking.forward = forward.contains(GameControllerInput::LeftStickUp) ? tr("Left stick") : tr("Right stick");
            walking.backward.clear();
            walking.left.clear();
            walking.right.clear();
        }
        else
        {
            show(walking.forward, GuiShortcutId::WalkForward);
            show(walking.backward, GuiShortcutId::WalkBackward);
            show(walking.left, GuiShortcutId::WalkLeft);
            show(walking.right, GuiShortcutId::WalkRight);
        }
        show(walking.run, GuiHoldModifierId::WalkRun);
        show(walking.crouch, GuiHoldModifierId::WalkCrouch);
        show(walking.jump, GuiShortcutId::WalkJump);
        show(walking.all_fours, GuiShortcutId::WalkAllFours);
        show(walking.prone, GuiShortcutId::WalkProne);
        show(walking.camera, GuiShortcutId::WalkCamera);
        show(walking.map, GuiShortcutId::WalkSmallMap);
        show(walking.menu, GuiShortcutId::WalkMenu);
        show(walking.entrance, GuiShortcutId::WalkEntrance);
        show(walking.leave, GuiShortcutId::WalkLeave);
    }
    this->view->setHudWalkingKeys(walking);
}

void MapBgfxSurface::maybeShowGlobeHelpOnce()
{
    // How long the first-run card stays (seconds of shown globe).
    constexpr double FirstRunGlobeHelpSeconds = 10.0;
    const QString group = QStringLiteral("map_hints");
    const QString key = QStringLiteral("globe_controls_help_shown");
    if (this->map_model == nullptr || this->map_model->viewMode() != MapViewMode::Globe
        || !isVisible())
        return;
    if (GuiPreferences::value(group, key).toBool(false))
        return;
    // Saved first: a failing store must not show it on every globe switch.
    GuiPreferences::update(group, QJsonObject{{key, true}});
    this->view->showHudGlobeHelpFor(FirstRunGlobeHelpSeconds);
}

void MapBgfxSurface::focusNavigationInput(Qt::FocusReason reason)
{
    // The map's window first (another window, e.g. a dialog or the
    // fullscreen map, may be active), then the key receiver in it.
    if (this->keyboard_focus_widget)
    {
        // Editor: keys go to its canvas widget (ordinary QWidget focus).
        this->keyboard_focus_widget->window()->activateWindow();
        this->keyboard_focus_widget->setFocus(reason);
        return;
    }
#ifndef Q_OS_WASM
    // The native window already holds keyboard focus: nothing to route.
    // Re-activating the top-level here would pull Win32 focus off the
    // embedded child HWND on every click (Windows), only to hand it back.
    QWindow *focused_native_window = this->view->nativeInputWindow();
    if (focused_native_window != nullptr
        && QGuiApplication::focusWindow() == focused_native_window)
        return;
    // Monitor: QWidget focus on this surface delivers the keys (keyPressEvent)
    // wherever an embedded window cannot be activated by itself (Wayland: a
    // subsurface never gets keyboard focus of its own, so requestActivate()
    // alone left the keys with whatever widget had them); where it can
    // (X11, Windows, macOS) the native window then takes them.
    window()->activateWindow();
    setFocus(reason);
    QWindow *native_window = this->view->nativeInputWindow();
    if (native_window != nullptr)
        native_window->requestActivate();
#else
    Q_UNUSED(reason)
#endif
}

void MapBgfxSurface::setKeyboardFocusWidget(QWidget *widget)
{
    this->keyboard_focus_widget = widget;
    // Clicks must not activate the embedded window, or the top-level loses
    // its focus widget (and the editor's window shortcuts with it).
    this->view->setNativeWindowAcceptsFocus(widget == nullptr);
}

// --- QWidget events -------------------------------------------------------------

void MapBgfxSurface::keyPressEvent(QKeyEvent *event)
{
    if (this->view->handleKeyPress(event))
        return;
    QWidget::keyPressEvent(event);
}

void MapBgfxSurface::keyReleaseEvent(QKeyEvent *event)
{
    if (this->view->handleKeyRelease(event))
        return;
    QWidget::keyReleaseEvent(event);
}

void MapBgfxSurface::focusOutEvent(QFocusEvent *event)
{
    this->view->handleFocusOut();
    QWidget::focusOutEvent(event);
}

void MapBgfxSurface::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    this->view->handleHostShown();
    maybeShowGlobeHelpOnce();
}

void MapBgfxSurface::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    if (this->view)
        this->view->handleHostHidden(event->spontaneous());
}

void MapBgfxSurface::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (this->view)
        this->view->handleHostResized();
}

void MapBgfxSurface::changeEvent(QEvent *event)
{
    if (this->view)
    {
        this->view->handleHostChange(event->type());
        // Language changes need an actual HUD frame even when the camera is
        // stationary. Layout direction changes can also affect text placement.
        // Neither operation rebuilds the view or modifies map state.
        if (event->type() == QEvent::LanguageChange
            || event->type() == QEvent::LayoutDirectionChange)
            this->view->requestRedraw();
    }
    QWidget::changeEvent(event);
}

// --- MapBgfxMapViewHost -----------------------------------------------------------

bool MapBgfxSurface::mapViewVisible() const
{
    return isVisible();
}

QFont MapBgfxSurface::mapViewFont() const
{
    return font();
}

QPalette MapBgfxSurface::mapViewPalette() const
{
    return palette();
}

void MapBgfxSurface::mapViewFocusNavigationInput(Qt::FocusReason reason)
{
    focusNavigationInput(reason);
}

QSize MapBgfxSurface::mapViewLogicalSize() const
{
    return size();
}

qreal MapBgfxSurface::mapViewDevicePixelRatio() const
{
    return devicePixelRatioF();
}

QScreen *MapBgfxSurface::mapViewScreen() const
{
    return screen();
}

QPoint MapBgfxSurface::mapViewGlobalPosition() const
{
    return mapToGlobal(QPoint(0, 0));
}

void MapBgfxSurface::mapViewSetCursor(Qt::CursorShape shape)
{
    if (shape != Qt::ArrowCursor)
        setCursor(shape);
    else
        unsetCursor();
}

// --- Forwarded to the shared map view ----------------------------------------

QString MapBgfxSurface::graphicsApiName() const
{
    return this->view->graphicsApiName();
}

MapRenderHit MapBgfxSurface::hitTest(const QPointF &screen_position) const
{
    return this->view->hitTest(screen_position);
}

bool MapBgfxSurface::terrainCoordinateAtScreen(const QPointF &screen_position, CoordinateWGS84 *coordinate, bool request_missing_tile)
{
    return this->view->terrainCoordinateAtScreen(screen_position, coordinate, request_missing_tile);
}

bool MapBgfxSurface::globeCoordinateToScreen(const CoordinateWGS84 &coordinate, QPointF *screen_position) const
{
    return this->view->globeCoordinateToScreen(coordinate, screen_position);
}

bool MapBgfxSurface::globeCoordinateAboveGroundToScreen(const CoordinateWGS84 &coordinate,
                                                         double height_m, QPointF *screen_position) const
{
    return this->view->globeCoordinateAboveGroundToScreen(coordinate, height_m, screen_position);
}

bool MapBgfxSurface::walkingGroundHeightAtCoordinate(
    const CoordinateWGS84 &coordinate, double *height_m, bool request_missing_tile) const
{
    return this->view->walkingGroundHeightAtCoordinate(coordinate, height_m, request_missing_tile);
}

bool MapBgfxSurface::cachedTerrainElevationAtCoordinate(const CoordinateWGS84 &coordinate, double *elevation_m) const
{
    return this->view->cachedTerrainElevationAtCoordinate(coordinate, elevation_m);
}

bool MapBgfxSurface::globeSurfaceRayHitAtScreen(const QPointF &screen_position, MapGlobeSurfaceHit *hit) const
{
    return this->view->globeSurfaceRayHitAtScreen(screen_position, hit);
}

bool MapBgfxSurface::globeSurfacePointAtScreen(const QPointF &screen_position, GeoWgs84Ellipsoid::EcefPositionD *point)
{
    return this->view->globeSurfacePointAtScreen(screen_position, point);
}

void MapBgfxSurface::setNavigationHandlers(NavigationKeyHandler press, NavigationKeyHandler release, std::function<void()> cancel)
{
    this->view->setNavigationHandlers(std::move(press), std::move(release), std::move(cancel));
}

void MapBgfxSurface::setNavigationWheelHandler(NavigationWheelHandler wheel)
{
    this->view->setNavigationWheelHandler(std::move(wheel));
}

void MapBgfxSurface::setNavigationFrameHandler(NavigationFrameHandler advance)
{
    this->view->setNavigationFrameHandler(std::move(advance));
}

void MapBgfxSurface::setNavigationMouseHandlers(NavigationMouseHandler press, NavigationMouseHandler release, NavigationMouseHandler move)
{
    this->view->setNavigationMouseHandlers(std::move(press), std::move(release), std::move(move));
}

QWindow *MapBgfxSurface::nativeInputWindow() const
{
    return this->view->nativeInputWindow();
}

QString MapBgfxSurface::startupDiagnostics() const
{
    return this->view->startupDiagnostics();
}

void MapBgfxSurface::setNetworkSnapshot(const NetworkRenderSnapshot &snapshot)
{
    this->view->setNetworkSnapshot(snapshot);
}

void MapBgfxSurface::setDistributionNetworkVisible(bool visible)
{
    this->view->setDistributionNetworkVisible(visible);
}

void MapBgfxSurface::setHiddenEntityUuids(const QSet<QUuid> &uuids)
{
    this->view->setHiddenEntityUuids(uuids);
}

void MapBgfxSurface::setNodeDeclutteringEnabled(bool enabled)
{
    this->view->setNodeDeclutteringEnabled(enabled);
}

void MapBgfxSurface::setNetworkScreenTranslation(const QPointF &translation)
{
    this->view->setNetworkScreenTranslation(translation);
}

void MapBgfxSurface::setSymbology(const MapNetworkRenderSymbology &symbology)
{
    this->view->setSymbology(symbology);
}

void MapBgfxSurface::setVisualControlSettings(const NetworkSymbologySettings &settings)
{
    this->view->setVisualControlSettings(settings);
}

void MapBgfxSurface::setTileRepository(MapTileRepository *tile_repository)
{
    this->view->setTileRepository(tile_repository);
}

void MapBgfxSurface::setTerrainRepository(MapTerrainRepository *terrain_repository)
{
    this->view->setTerrainRepository(terrain_repository);
}

void MapBgfxSurface::setBackgroundOpacity(int opacity)
{
    this->view->setBackgroundOpacity(opacity);
}

void MapBgfxSurface::setSelectedEntity(InfrastructureEntity entity_type, const QUuid &uuid)
{
    this->view->setSelectedEntity(entity_type, uuid);
}

void MapBgfxSurface::setSimulationErrorEntities(const QHash<QUuid, InfrastructureEntity> &error_entities, const QSet<QUuid> &stale_entity_uuids)
{
    this->view->setSimulationErrorEntities(error_entities, stale_entity_uuids);
}

void MapBgfxSurface::setGlobe3dIconsEnabled(bool enabled)
{
    this->view->setGlobe3dIconsEnabled(enabled);
}

void MapBgfxSurface::setGlobeFlatEntityIconsEnabled(bool enabled)
{
    this->view->setGlobeFlatEntityIconsEnabled(enabled);
}

void MapBgfxSurface::setUndergroundMode(MapUndergroundMode mode)
{
    this->view->setUndergroundMode(mode);
}

void MapBgfxSurface::setTerrainWireframeVisible(bool visible)
{
    this->view->setTerrainWireframeVisible(visible);
}

void MapBgfxSurface::setMapTilesVisible(bool visible)
{
    this->view->setMapTilesVisible(visible);
}

bool MapBgfxSurface::terrainWireframeVisible() const
{
    return this->view->terrainWireframeVisible();
}

void MapBgfxSurface::setTerrainHillshadeVisible(bool visible)
{
    this->view->setTerrainHillshadeVisible(visible);
}

bool MapBgfxSurface::terrainHillshadeVisible() const
{
    return this->view->terrainHillshadeVisible();
}

bool MapBgfxSurface::mapTilesVisible() const
{
    return this->view->mapTilesVisible();
}

void MapBgfxSurface::suspendForNativeWindowChange()
{
    this->view->suspendForNativeWindowChange();
}

void MapBgfxSurface::resumeAfterNativeWindowChange()
{
    this->view->resumeAfterNativeWindowChange();
}

void MapBgfxSurface::setHudActionHandler(std::function<void(const MapBgfxHud::Command &)> handler)
{
    // The credits' links are the same on every map.
    this->view->setHudActionHandler([handler = std::move(handler)](const MapBgfxHud::Command &command)
    {
        if (command.action == MapBgfxHud::Action::OpenMapCredit)
            QDesktopServices::openUrl(QUrl(command.url));
        else if (handler)
            handler(command);
    });
}

void MapBgfxSurface::setHudGpsPosition(bool valid, double longitude_deg, double latitude_deg)
{
    this->view->setHudGpsPosition(valid, longitude_deg, latitude_deg);
}

void MapBgfxSurface::setHudDownloadActivity(int tiles_active, int tiles_queued, int terrain_active, int terrain_queued)
{
    this->view->setHudDownloadActivity(tiles_active, tiles_queued, terrain_active, terrain_queued);
}

void MapBgfxSurface::setHudFullscreen(bool active)
{
    this->view->setHudFullscreen(active);
}

void MapBgfxSurface::setHudJoystick(const QPointF &deflection, bool active)
{
    this->view->setHudJoystick(deflection, active);
}

void MapBgfxSurface::setHudNavigationGesture(int gesture)
{
    this->view->setHudNavigationGesture(static_cast<MapBgfxHud::NavigationGesture>(gesture));
}

void MapBgfxSurface::setHudKeyboardPan(const QPointF &direction)
{
    this->view->setHudKeyboardPan(direction);
}

void MapBgfxSurface::setHudLegend(const MapBgfxHud::Legend &legend)
{
    this->view->setHudLegend(legend);
}

void MapBgfxSurface::closeHudPopup()
{
    this->view->closeHudPopup();
}

void MapBgfxSurface::setHudWalkingAvailable(bool available)
{
    this->view->setHudWalkingAvailable(available);
}

void MapBgfxSurface::setHudViewSwitchVisible(bool visible)
{
    this->view->setHudViewSwitchVisible(visible);
}

void MapBgfxSurface::setLabelSettings(const MapLabelSettings &settings)
{
    this->view->setLabelSettings(settings);
}

void MapBgfxSurface::setLabelValueFormats(const MapBgfxLabelValueFormat &node_format, const MapBgfxLabelValueFormat &link_format)
{
    this->view->setLabelValueFormats(node_format, link_format);
}

void MapBgfxSurface::setLabelSymbolRects(MapBgfxLabels::SymbolRect node_symbol, MapBgfxLabels::SymbolRect link_symbol)
{
    this->view->setLabelSymbolRects(node_symbol, link_symbol);
}

void MapBgfxSurface::requestRedraw()
{
    this->view->requestRedraw();
}

void MapBgfxSurface::setOverlayBuilder(OverlayBuilder builder)
{
    this->view->setOverlayBuilder(std::move(builder));
}

void MapBgfxSurface::setGlobeOverlayBuilder(GlobeOverlayBuilder builder)
{
    this->view->setGlobeOverlayBuilder(std::move(builder));
}

void MapBgfxSurface::setGlobeRasterOverlay(MapBgfxGlobeSurface::RasterTileProvider provider,
                                            quint64 revision, double opacity)
{
    this->view->setGlobeRasterOverlay(std::move(provider), revision, opacity);
}

MapBgfxSurface::HudPointer MapBgfxSurface::handleHudMouseEvent(QMouseEvent *event)
{
    return this->view->handleHudMouseEvent(event);
}

bool MapBgfxSurface::handleHudWheelEvent(QWheelEvent *event)
{
    return this->view->handleHudWheelEvent(event);
}

bool MapBgfxSurface::handleHudKeyPress(QKeyEvent *event)
{
    return this->view->handleHudKeyPress(event);
}

void MapBgfxSurface::performWalkingViewAction(GuiShortcutId id)
{
    // The view asks the key resolver what an event means.
    this->walking_view_action = id;
    QKeyEvent press(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier);
    this->view->handleHudKeyPress(&press);
    this->walking_view_action.reset();
}

void MapBgfxSurface::setMapCursor(Qt::CursorShape shape)
{
    this->view->setMapCursor(shape);
}
