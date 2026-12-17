#ifndef MAP_BGFX_EDITOR_OVERLAY_H
#define MAP_BGFX_EDITOR_OVERLAY_H

#include "map/bgfx/map_bgfx_2d_projection.h"
#include "map/bgfx/map_bgfx_hud_canvas.h"
#include "map/bgfx/map_bgfx_globe_icon_index.h"
#include "map/bgfx/map_bgfx_hud_text_cache.h"
#include "map/bgfx/map_bgfx_overlay_glyphs.h"
#include "map/editor/map_editor_visual_state.h"
#include "network/network_render_snapshot.h"
#include <aowis/model/map/map_annotation.h>

#include <QHash>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QSizeF>
#include <QString>
#include <QUuid>
#include <QVector>

#include <functional>
#include <limits>
#include <optional>

class MapCanvasProjection;

// Map editor on bgfx (roadmap Phase 2): everything the former QPainter editor
// (MapEditorRenderer, removed) drew on top of the GPU network in its
// render-surface mode, rebuilt per frame into a
// MapBgfxHudCanvas from the editor's visual state and drawn with the HUD
// program between the network and the HUD:
//
// - tile-cache selection (map tiles: green tiles with glow and grid; terrain
//   tiles: the same in brown) and the rectangle selection (steel frame with
//   blue glow and dashed inner frame);
// - the full-colour entity icons (nodes bottom-anchored, device links
//   centred) with the selected / error / stale glows, pipe vertex dots and
//   demand-point attachment lines with their handles;
// - selection (blue pipes, device-link lines, glowing icons), the connection
//   target, simulation errors (red / grey, blue outline when selected);
// - placement feedback: pipe and device-link rubber bands, the floating
//   marker; the move preview of dragged entities (hidden in the GPU network
//   meanwhile) and the full-network move (the GPU network is shifted by the
//   camera, the icons here by the same translation).
//
// The network lines and node dots themselves stay in the retained GPU scene
// (editor symbology: black pipes, brown device links, black dots).
// Positions use the continuous camera, exactly like the GPU network, so the
// overlay never drifts against it while zooming.
//
// Pure Qt Gui + math (no bgfx, no widgets); icons come from an
// IconProvider (map_bgfx_editor_icons.h composites the glows like
// MapEntityPixmapRenderer), so the builder is unit-tested without a GPU.
class MapBgfxEditorOverlay
{
public:
    // MapEntityPixmapRenderer::Highlight.
    enum class Highlight
    {
        None,
        Selected,
        Error,
        SelectedError,
        Stale,
        SelectedStale
    };

    // An icon in the overlay atlas. width/height: the pixmap's logical size
    // (MapEntityPixmapRenderer::pixmap(path, width)); the sprite carries
    // `padding` logical pixels of glow room on every side.
    struct Icon
    {
        MapBgfxHudSprite sprite;
        double width = 0.0;
        double height = 0.0;
        double padding = 0.0;
    };
    // pixmap_path empty: the entity type's icon.
    using IconProvider = std::function<Icon(MapBgfxHudTextCache *cache,
                                            InfrastructureEntity entity,
                                            const QString &pixmap_path, int width,
                                            Highlight highlight)>;

    struct Inputs
    {
        QSizeF viewport;
        // Continuous 2D camera of the frame (the GPU network's camera
        // without the full-move translation).
        MapBgfx2d::Camera camera;
        const NetworkRenderSnapshot *snapshot = nullptr;
        const MapEditorVisualState *visual_state = nullptr;
        const MapEditorViewportRenderState *viewport_state = nullptr;
        const QList<MapAnnotation> *annotations = nullptr;
        const QHash<QUuid, CoordinateWGS84> *annotation_attachments = nullptr;
        int annotation_scale_percent = 100;
        QUuid selected_annotation_uuid;
        const QSet<QUuid> *selected_annotation_uuids = nullptr;
        const QHash<QUuid, CoordinateWGS84> *dragged_annotation_positions = nullptr;
        QUuid dragged_annotation_uuid;
        std::optional<CoordinateWGS84> dragged_annotation_position;
        // The whole network is being moved: the GPU network is drawn
        // shifted by this many logical pixels, and so are the icons here.
        // Map Management keeps the cache selection overlays without network
        // entities or editing previews, including on a persistent GPU surface.
        bool tile_only = false;
        bool full_network_move = false;
        QPointF full_network_move_translation;
        // Annotation text: signed-distance glyph quads (cleared by build()).
        // nullptr: callouts without text.
        MapBgfxOverlayGlyphs *glyphs = nullptr;
    };

    void setIconProvider(IconProvider provider) { this->icon_provider = std::move(provider); }

    // Builds the overlay into canvas and inputs.glyphs->canvas (both cleared
    // first); rebuilds once when the atlas had to be cleared during the build.
    void build(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache, const Inputs &inputs);

    // Distribution Monitor's 2D presentation uses exactly the editor's
    // annotation callouts, without constructing an editable hydraulic scene.
    // No selection/edit handles or network geometry are drawn by this method.
    void buildAnnotations2d(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                            const MapBgfx2d::Camera &camera, const QSizeF &viewport,
                            const QList<MapAnnotation> *annotations,
                            int annotation_scale_percent = 100,
                            MapBgfxOverlayGlyphs *glyphs = nullptr,
                            const QHash<QUuid, CoordinateWGS84> *annotation_attachments = nullptr);

    // Globe mode: use the same full-colour editor entity icons as 2D,
    // projected onto the terrain-aware globe, plus the tile-cache selection.
    // Icons are drawn far-to-near using the projector camera distance, not
    // insertion order. The optional shared editor state supplies exactly the
    // same placement/selection previews as 2D, using the globe projection;
    // hydraulic editing itself is not enabled by this rendering hook.
    using GlobeProjector = std::function<bool(double longitude_deg, double latitude_deg,
                                              QPointF *screen_position, double *distance_m)>;
    using GlobeElevatedProjector = std::function<bool(double longitude_deg, double latitude_deg,
                                                      double elevation_m,
                                                      QPointF *screen_position,
                                                      double *distance_m)>;
    using GlobeHeightAboveGroundProjector =
        std::function<bool(const CoordinateWGS84 &, double height_m, QPointF *)>;
    void buildGlobe(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                    const MapEditorViewportRenderState &viewport_state,
                    const GlobeProjector &projector,
                    const NetworkRenderSnapshot *snapshot = nullptr,
                    int icon_width = 0, const QSizeF &viewport_size = QSizeF(),
                    const MapBgfxGlobeIconIndex::Frustum &frustum = {},
                    const MapEditorVisualState *editor_state = nullptr,
                    const MapCanvasProjection *editor_projection = nullptr,
                    const GlobeElevatedProjector &elevated_projector = {},
                    const QList<MapAnnotation> *annotations = nullptr,
                    const QUuid &selected_annotation_uuid = QUuid(),
                    const QUuid &dragged_annotation_uuid = QUuid(),
                    const std::optional<CoordinateWGS84> &dragged_annotation_position = std::nullopt,
                    int annotation_scale_percent = 100,
                    const QSet<QUuid> *selected_annotation_uuids = nullptr,
                    const QHash<QUuid, CoordinateWGS84> *dragged_annotation_positions = nullptr,
                    MapBgfxOverlayGlyphs *glyphs = nullptr,
                    const QHash<QUuid, CoordinateWGS84> *annotation_attachments = nullptr,
                    const GlobeHeightAboveGroundProjector &height_projector = {},
                    const QUuid &height_preview_uuid = {});
    // The rectangles are recorded while painting the actual 3D Editor sprites.
    // Query them before the globe network geometry hit-test so clicking an
    // icon (including through terrain) selects the entity the user sees.
    // Returns no hit when the last globe frame contained no drawable icons.
    std::optional<InfrastructureEntityReference> hitTestGlobeIcon(
        const QPointF &position) const;
    // Mouse selection uses the exact screen rectangles painted by the last
    // Editor overlay frame in either projection, rather than a separately
    // projected estimate that can miss the on-screen callout.
    std::optional<QUuid> hitTestAnnotation(const QPointF &position) const;
    // Local vertical projection scale from the last globe frame.
    std::optional<double> annotationHeightPixelsPerMetre(const QUuid &uuid) const;
    QSet<QUuid> annotationsInRectangle(const QRectF &rectangle) const;
    // The 2D draw list can be panned without rebuilding. Its rendered screen
    // rectangles move by the SAME GPU draw offset (including margin), not
    // by an independent geographic projection.
    void setAnnotationHitOffset(const QPointF &offset) { this->annotation_hit_offset = offset; }
    // Globe tile selection lattice: at most this many cells per axis (each
    // lattice point is one projection, relief lookup included), at most
    // this many cells per tile (relief detail along the frame and grid).
    static constexpr int GlobeSelectionMaximumCells = 48;
    static constexpr int GlobeSelectionMaximumCellsPerTile = 16;

    // The former QPainter editor's sizes (logical px) and colours (0xAARRGGBB).
    static constexpr double MarkerDotRadiusPx = 5.0;
    static constexpr double ConnectionTargetRadiusPx = 9.0;
    static constexpr double PipeVertexRadiusPx = 4.0;
    static constexpr double LineWidthPx = 3.0;
    static constexpr double SelectedOutlineWidthPx = 7.0;
    static constexpr quint32 BlackColor = 0xff000000u;
    static constexpr quint32 SelectedColor = 0xff00beffu;
    static constexpr quint32 PreviewColor = 0xff008cffu;
    static constexpr quint32 DeviceLinkColor = 0xff8b5a2bu;
    static constexpr quint32 ErrorColor = 0xffff0000u;
    static constexpr quint32 StaleColor = 0xff808080u;
    // Annotation callouts: text (glyph tint), background fill and frame.
    static constexpr quint32 AnnotationTextColor = 0xff0c1620u;
    static constexpr quint32 AnnotationBackgroundColor = 0xe6f5f8fcu;
    static constexpr quint32 AnnotationFrameColor = 0xaf2d3741u;
    static constexpr quint32 AnnotationSelectedFrameColor = 0xff009bebu;
    // Demand-point attachment handles are drawn only where the attachment
    // line is at least this long on screen (or it is selected / being
    // edited): zoomed out, thousands of handles would only cover the dots.
    static constexpr double MinimumAttachmentHandleLinePx = 12.0;
    // Logical length of a dash pattern strip in the atlas (rounded down to
    // whole periods).
    static constexpr double DashStripLengthPx = 512.0;

private:
    // Snapshot geometry in normalized Web Mercator, built once per geometry
    // revision (the per-frame work is then a linear transform).
    struct Geometry
    {
        bool valid = false;
        quint64 geometry_revision = 0;
        const NetworkRenderSnapshot *snapshot = nullptr;
        QVector<MapBgfx2d::WorldPoint> node_world;
        QVector<QVector<MapBgfx2d::WorldPoint>> link_world;
        // Per link: x range continuous from its first point (unwrapped like
        // screenPolyline()), y range; culls off-screen pipes before they are
        // projected.
        struct Bounds
        {
            double min_x = 0.0;
            double max_x = 0.0;
            double min_y = 0.0;
            double max_y = 0.0;
        };
        QVector<Bounds> link_bounds;
        QVector<MapBgfx2d::WorldPoint> device_center_world;
        QHash<QUuid, int> node_index;
        QHash<QUuid, int> link_index;
    };

    void synchronizeGeometry(const NetworkRenderSnapshot &snapshot);
    void buildOnce();
    void drawAnnotation(const MapAnnotation &annotation, const MapBgfxHudPoint &position,
                        bool selected,
                        const std::optional<MapBgfxHudPoint> &attachment = std::nullopt,
                        const std::optional<MapBgfxHudPoint> &ground = std::nullopt,
                        double height_pixels_per_metre = 0.0,
                        bool height_preview = false);
    void drawAnnotations2d();
    struct AnnotationHitArea
    {
        QUuid uuid;
        QRectF bounds; // Full callout: direct click/context-menu hit testing.
        QPointF anchor; // Geographic ground dot: rectangle selection.
        QPointF tip;    // Raised callout pin (equals anchor in 2D/at zero height).
        double height_pixels_per_metre = 0.0;
    };
    QList<AnnotationHitArea> annotation_hit_areas;
    QPointF annotation_hit_offset;
    int annotation_scale_percent = 100;

    // Projection with the current translation offset.
    MapBgfxHudPoint screen(const MapBgfx2d::WorldPoint &world) const;
    MapBgfxHudPoint screen(const CoordinateWGS84 &coordinate) const;
    // A polyline unwrapped continuously, then placed at its copy nearest to
    // the camera (screenSegment() rule for whole links).
    QVector<MapBgfxHudPoint> screenPolyline(const QVector<MapBgfx2d::WorldPoint> &world) const;
    QVector<MapBgfxHudPoint> screenPolyline(const QList<CoordinateWGS84> &coordinates) const;

    // QPainter pens: round caps and joins.
    void polyline(const QVector<MapBgfxHudPoint> &points, double width, quint32 argb);
    // Qt::DashLine (4 on, 2 off) / Qt::DotLine (1 on, 2 off) in pen widths.
    // Drawn as textured quads with a dash pattern strip from the atlas (one
    // quad per DashStripLengthPx, not one per dash: thousands of attachment
    // lines per frame).
    void dashedPolyline(const QVector<MapBgfxHudPoint> &points, double width, double dash,
                        double gap, double offset, quint32 argb);
    void dashedSegment(const MapBgfxHudPoint &a, const MapBgfxHudPoint &b, double width,
                       double dash, double gap, double phase, quint32 argb);
    // A filled disc with a ring (pen centred on radius), as one sprite.
    void disc(double x, double y, double radius, double pen, quint32 fill_argb,
              quint32 ring_argb);

    // Pattern strips and discs in the overlay atlas, memoized per atlas
    // generation (no string keys per draw).
    struct DashStrip
    {
        double width = 0.0;
        double dash = 0.0;
        double gap = 0.0;
        // Logical length: a whole number of periods.
        double length = 0.0;
        MapBgfxHudSprite sprite;
    };
    struct Disc
    {
        double radius = 0.0;
        double pen = 0.0;
        quint32 fill = 0;
        quint32 ring = 0;
        // Logical edge length of the square sprite.
        double extent = 0.0;
        MapBgfxHudSprite sprite;
    };
    DashStrip dashStrip(double width, double dash, double gap);
    Disc discSprite(double radius, double pen, quint32 fill_argb, quint32 ring_argb);
    void synchronizeSpriteMemo();
    QVector<DashStrip> dash_strips;
    QVector<Disc> discs;
    quint64 sprite_memo_generation = 0;
    bool sprite_memo_valid = false;
    void dashedCircle(double x, double y, double radius, double width, double dash, double gap,
                      quint32 argb);
    // QPen stroke centred on the path of a rect (sharp corners or radius).
    void strokeRectCentered(const MapBgfxHudRect &rect, double radius, double width, quint32 argb);
    bool onScreen(double x, double y, double width, double height) const;
    // A link's world bounds intersect the viewport grown by margin_px.
    bool boundsOnScreen(const Geometry::Bounds &bounds, double margin_px) const;

    // Icon helpers: bottom-anchored at the rounded anchor (nodes) or
    // centred (device links, MapEntityPixmapRenderer rects).
    void bottomAnchoredIcon(const MapBgfxHudPoint &anchor, InfrastructureEntity entity,
                            const QString &path, int width, Highlight highlight, bool round_anchor);
    void centeredIcon(const MapBgfxHudPoint &center, InfrastructureEntity entity,
                      const QString &path, int width, Highlight highlight);
    void drawIcon(double x, double y, const Icon &icon);

    void tileSelection();
    void globeTileSelection(const MapEditorViewportRenderState &viewport_state,
                            const GlobeProjector &projector);
    struct GlobeIconAnchor
    {
        CoordinateWGS84 coordinate;
        QUuid uuid;
        InfrastructureEntity entity = InfrastructureEntity::Unknown;
        bool bottom_anchored = false;
        // NaN: use the rendered terrain surface (reservoirs/demand points).
        double elevation_m = std::numeric_limits<double>::quiet_NaN();
    };
    struct GlobeIconHitArea
    {
        InfrastructureEntityReference entity;
        QRectF bounds;
    };
    // Built on a network geometry revision only; never on camera movement.
    void synchronizeGlobeIcons(const NetworkRenderSnapshot &snapshot);
    void globeEditorVisuals(const NetworkRenderSnapshot &snapshot,
                            const MapEditorVisualState &state,
                            const MapCanvasProjection &projection,
                            const GlobeElevatedProjector &elevated_projector,
                            const QSizeF &viewport_size, int icon_width);
    void globeNetworkIcons(const NetworkRenderSnapshot &snapshot,
                           const GlobeProjector &projector, int icon_width,
                           const QSizeF &viewport_size,
                           const MapBgfxGlobeIconIndex::Frustum &frustum,
                           const MapEditorVisualState *editor_state,
                           const GlobeElevatedProjector &elevated_projector);
    MapBgfxGlobeIconIndex globe_icon_index;
    QVector<GlobeIconAnchor> globe_icon_anchors;
    // Screen-space hit rectangles follow the actual far-to-near painter order.
    // Rebuilt on every globe frame; never cache a frame-local projector.
    QVector<GlobeIconHitArea> globe_icon_hit_areas;
    quint64 globe_icons_revision = 0;
    qsizetype globe_icons_node_count = -1;
    qsizetype globe_icons_link_count = -1;
    const NetworkRenderSnapshot *globe_icons_snapshot = nullptr;
    void rectangleSelection();
    void staticDetails(bool include_moving);
    void movingNetwork();
    void selectedPipes();
    void pipePlacement();
    void deviceLinkPlacement();
    void selectedMarkersAndDeviceLinks();
    void simulationErrors();
    void floatingPlacement();
    void demandPointAttachments();
    // Start, centre and end of a device link on screen.
    bool deviceLinkScreen(int link_index, MapBgfxHudPoint *start, MapBgfxHudPoint *center,
                          MapBgfxHudPoint *end) const;
    const NetworkRenderNode *nodeByUuid(const QUuid &uuid) const;

    IconProvider icon_provider;
    Geometry geometry;

    // Per-build state.
    MapBgfxHudCanvas *canvas = nullptr;
    MapBgfxHudTextCache *cache = nullptr;
    // Annotation text of the current build (nullptr: none).
    MapBgfxOverlayGlyphs *glyphs = nullptr;
    // Empties the glyph canvas (each build and each rebuild).
    void clearGlyphs();
    const Inputs *inputs = nullptr;
    double offset_x = 0.0;
    double offset_y = 0.0;
    QSet<QUuid> selected_markers;
    QSet<QUuid> selected_pipes;
    QSet<QUuid> moving_markers;
    QSet<QUuid> moving_links;
};

#endif // MAP_BGFX_EDITOR_OVERLAY_H
