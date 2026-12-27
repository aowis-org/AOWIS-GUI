#include "drainage/rainfall_area_selection.h"
#include <cstdio>
#include <limits>

using namespace RainfallArea;
bool check(bool good, const char *description)
{
    if (!good) std::fprintf(stderr, "FAILED: %s\n", description);
    return good;
}

int main()
{
    int notifications = 0;
    Selection area([&] { ++notifications; });
    const Ring expected = {{8, 50}, {9, 50}, {9, 51}, {8, 51}};
    area.start(Mode::Rectangle);
    area.beginRectangle({9, 51});
    area.updateRectangle({8, 50});
    if (!check(area.dragging() && area.draft() == expected, "reversed drag preview")) return 1;
    area.finishRectangle({8, 50});
    if (!check(area.mode() == Mode::Idle && area.completed() == expected, "rectangle commit")) return 1;
    if (!check(area.closedRing().size() == 5 && area.closedRing().front() == area.closedRing().back(),
               "closed GeoJSON ring")) return 1;
    area.start(Mode::Rectangle);
    area.beginRectangle({8, 50});
    area.finishRectangle({8, 50});
    if (!check(area.error() == Error::InvalidShape && area.completed() == expected && !area.dragging(),
               "degenerate rectangle preserves complete area")) return 1;
    area.beginRectangle({179, 50});
    area.finishRectangle({-179, 51});
    if (!check(area.error() == Error::Antimeridian && area.completed() == expected, "antimeridian rejected")) return 1;
    area.beginRectangle({8, 50});
    area.abandonDrag();
    if (!check(!area.dragging() && area.mode() == Mode::Rectangle && area.completed() == expected,
               "focus loss abandons only gesture")) return 1;

    area.start(Mode::Polygon);
    area.addVertex({8, 50});
    area.addVertex({8, 50});
    if (!check(area.draft().size() == 1, "duplicate click ignored")) return 1;
    area.finishPolygon();
    if (!check(area.error() == Error::TooFewVertices && area.completed() == expected, "incomplete polygon")) return 1;
    area.cancel();
    if (!check(area.completed() == expected && area.draft().empty(), "cancel restores existing area")) return 1;

    area.start(Mode::Polygon);
    const Ring concave = {{8, 50}, {9, 50}, {9, 51}, {8.5, 50.5}, {8, 51}};
    for (auto p : concave) area.addVertex(p);
    area.addVertex({7.9, 51});
    area.undoVertex();
    area.finishPolygon();
    if (!check(area.completed() == concave && area.mode() == Mode::Idle, "concave polygon and undo")) return 1;

    area.start(Mode::Polygon);
    for (auto p : Ring{{8,50},{9,51},{8,51},{9,50}}) area.addVertex(p);
    area.finishPolygon();
    if (!check(area.error() == Error::InvalidShape && area.completed() == concave, "self intersection rejected")) return 1;
    if (!check(validate({{8,50},{9,50},{8.5,50},{8,51}}) == Error::InvalidShape,
               "adjacent overlapping edges rejected")) return 1;
    if (!check(validate({{8,50},{8.5,50},{9,50},{9,51},{8,51}}) == Error::None,
               "ordinary collinear vertex accepted")) return 1;
    if (!check(validate({{8,50},{9,50},{8,50},{8,51}}) == Error::InvalidShape,
               "repeated nonadjacent vertex rejected")) return 1;
    if (!check(!validPoint({std::numeric_limits<double>::quiet_NaN(),50}) &&
               !validPoint({8,86}), "invalid geographic coordinates")) return 1;
    area.clear();
    if (!check(area.completed().empty() && area.draft().empty() && area.mode() == Mode::Idle &&
               notifications > 10, "clear and update notifications")) return 1;
    std::puts("Rainfall area selection passed.");
}
