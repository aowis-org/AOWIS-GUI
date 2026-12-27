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
    int previews = 0;
    Selection area([&] { ++notifications; }, [&] { ++previews; });
    const Ring expected = {{8, 50}, {9, 50}, {9, 51}, {8, 51}};
    area.start(Mode::Rectangle);
    area.beginRectangle({9, 51});
    area.updateDrag({8, 50});
    if (!check(area.dragging() && area.draft() == expected && !area.ready(), "reversed drag preview")) return 1;
    area.finishDrag({8, 50});
    if (!check(area.mode() == Mode::Rectangle && area.completed() == expected && area.ready(),
               "rectangle commits and the tool stays active")) return 1;
    if (!check(area.closedRing().size() == 5 && area.closedRing().front() == area.closedRing().back(),
               "closed GeoJSON ring")) return 1;
    area.beginRectangle({8, 50});
    area.finishDrag({8, 50});
    if (!check(area.error() == Error::InvalidShape && area.completed() == expected && !area.dragging(),
               "degenerate rectangle preserves complete area")) return 1;
    area.beginRectangle({179, 50});
    area.finishDrag({-179, 51});
    if (!check(area.error() == Error::Antimeridian && area.completed() == expected, "antimeridian rejected")) return 1;
    area.beginRectangle({8, 50});
    area.abandonDrag();
    if (!check(!area.dragging() && area.mode() == Mode::Rectangle && area.completed() == expected,
               "focus loss abandons only gesture")) return 1;

    // The rectangle tool moves two sides with a corner, also past the opposite one.
    area.setHover({Hover::Kind::Node, 2, {9, 51}, Error::None});
    if (!check(area.hover().kind == Hover::Kind::Node && previews == 1, "corner hover")) return 1;
    area.beginMove(2);
    if (!check(area.movingNode() && area.ring() == expected, "grabbing changes nothing")) return 1;
    area.updateDrag({10, 52});
    if (!check(area.ring() == rectangle({8, 50}, {10, 52}) && area.completed() == expected,
               "rectangle follows its corner")) return 1;
    area.finishDrag({7, 49});
    if (!check(area.completed() == rectangle({7, 49}, {8, 50}) && !area.movingNode(),
               "rectangle corner crosses the fixed corner")) return 1;
    area.undo();
    if (!check(area.completed() == expected, "undo rectangle resize")) return 1;

    // The free area tool continues with the rectangle, one corner at a time.
    area.start(Mode::Polygon);
    area.beginMove(2);
    area.finishDrag({9.5, 51.5});
    const Ring moved = {{8, 50}, {9, 50}, {9.5, 51.5}, {8, 51}};
    if (!check(area.completed() == moved, "free area moves one corner")) return 1;
    area.beginMove(2);
    area.updateDrag({8.5, 49});
    if (!check(area.error() == Error::InvalidShape && area.completed() == moved, "crossing corner refused")) return 1;
    area.finishDrag({8.5, 49});
    if (!check(area.ring() == moved && area.error() == Error::InvalidShape && area.ready(),
               "refused corner snaps back")) return 1;
    area.setHover({Hover::Kind::Edge, 3, {7.5, 50.5}, Error::None});
    if (!check(area.hover().error == Error::None && area.error() == Error::None, "valid stretch")) return 1;
    area.addVertex({7.5, 50.5}, 3);
    if (!check(area.completed() == Ring{{8, 50}, {9, 50}, {9.5, 51.5}, {8, 51}, {7.5, 50.5}} &&
               area.hover() == Hover{}, "stretch the closing edge")) return 1;
    area.addVertex({8.5, 49.5}, 0);
    if (!check(area.completed()[1] == Point{8.5, 49.5} && area.completed().size() == 6, "stretch another edge")) return 1;
    area.setHover({Hover::Kind::Edge, 0, {8.5, 55}, Error::None});
    if (!check(area.hover().error == Error::InvalidShape, "crossing stretch is marked")) return 1;
    area.addVertex({8.5, 55}, 0);
    if (!check(area.error() == Error::InvalidShape && area.completed().size() == 6, "crossing stretch refused")) return 1;
    area.undo();
    area.undo();
    if (!check(area.completed() == moved, "undo stretches")) return 1;
    area.stop();
    if (!check(area.completed() == moved && area.mode() == Mode::Idle, "stopping keeps the area")) return 1;
    // Without a tool corners still move, but nothing can be added.
    area.setHover({Hover::Kind::Edge, 0, {8.5, 49.5}, Error::None});
    area.addVertex({8.5, 49.5}, 0);
    area.beginRectangle({8, 50});
    if (!check(area.ring() == moved && !area.dragging() && area.hover() == Hover{} && !area.canUndo(),
               "nothing is added without a tool")) return 1;
    area.setHover({Hover::Kind::Node, 0, {8, 50}, Error::None});
    if (!check(area.hover().kind == Hover::Kind::Node, "corner hover without a tool")) return 1;
    area.beginMove(0);
    area.finishDrag({7.5, 49.5});
    if (!check(area.completed()[0] == Point{7.5, 49.5} && area.completed()[1] == moved[1] &&
               area.mode() == Mode::Idle, "corner moves without a tool")) return 1;
    area.undo();
    if (!check(area.completed() == moved, "undo without a tool")) return 1;
    {
        Selection box;
        box.start(Mode::Rectangle);
        box.beginRectangle({8, 50});
        box.finishDrag({9, 51});
        box.stop();
        box.beginMove(0);
        box.finishDrag({7, 49});
        if (!check(box.completed() == rectangle({7, 49}, {9, 51}), "a rectangle stays one without a tool")) return 1;
    }

    // The third corner closes the area.
    area.start(Mode::Polygon);
    area.clear();
    if (!check(area.ring().empty() && area.mode() == Mode::Polygon, "clear keeps the tool")) return 1;
    area.undo();
    if (!check(area.completed() == moved, "undo clear")) return 1;
    area.clear();
    area.addVertex({8, 50});
    area.addVertex({8, 50});
    if (!check(area.draft().size() == 1, "duplicate click ignored")) return 1;
    area.addVertex({9, 50});
    area.addVertex({10, 50});
    if (!check(area.error() == Error::InvalidShape && area.draft().size() == 2 && !area.ready(),
               "flat triangle refused")) return 1;
    area.beginMove(1);
    area.finishDrag({9, 50.5});
    if (!check(area.draft() == Ring{{8, 50}, {9, 50.5}}, "move one of two corners")) return 1;
    area.addVertex({8, 51});
    if (!check(area.ready() && area.completed() == Ring{{8, 50}, {9, 50.5}, {8, 51}}, "third corner closes")) return 1;
    area.undo();
    if (!check(area.completed().empty() && area.draft().size() == 2, "undo reopens the draft")) return 1;
    area.stop();
    if (!check(area.ring().empty(), "stopping drops an unfinished draft")) return 1;

    if (!check(validate({{8,50},{9,50},{8.5,50},{8,51}}) == Error::InvalidShape,
               "adjacent overlapping edges rejected")) return 1;
    if (!check(validate({{8,50},{8.5,50},{9,50},{9,51},{8,51}}) == Error::None,
               "ordinary collinear vertex accepted")) return 1;
    if (!check(validate({{8,50},{9,50},{8,50},{8,51}}) == Error::InvalidShape,
               "repeated nonadjacent vertex rejected")) return 1;
    if (!check(!validPoint({std::numeric_limits<double>::quiet_NaN(),50}) &&
               !validPoint({8,86}), "invalid geographic coordinates")) return 1;
    area.start(Mode::Rectangle);
    area.beginRectangle({8, 50});
    area.clear();
    if (!check(area.completed().empty() && area.draft().empty() && !area.dragging() &&
               notifications > 10, "clear and update notifications")) return 1;
    std::puts("Rainfall area selection passed.");
}
