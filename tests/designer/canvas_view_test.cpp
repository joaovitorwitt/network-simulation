#include <engine/math/vec2.hpp>
#include <engine/render/camera_2d.hpp>
#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cstddef>
#include <optional>

#include "canvas_view.hpp"

using Catch::Matchers::WithinAbs;
using engine::math::Vec2;
using engine::render::Camera2D;
using netsim::DeviceId;
using netsim::LinkId;
using netsim::designer::Item;
using netsim::designer::ItemKind;
namespace design = netsim::design;
namespace designer = netsim::designer;

// Most values below are exact in floating point (small integers, halves), so
// == is safe; computed ones use WithinAbs.

namespace {

// The link tolerance the tests use: 6 world units, like the panel at zoom 1.
constexpr float Tolerance = 6.0f;

} // namespace

TEST_CASE("a host contains the points inside it and on its edge", "[designer][canvas]") {
    const Vec2 center{100.0f, 50.0f};
    const float half_width = designer::HostWidth / 2.0f;
    const float half_height = designer::HostHeight / 2.0f;

    CHECK(designer::host_contains(center, center));
    CHECK(designer::host_contains(center, {100.0f + half_width, 50.0f}));
    CHECK(designer::host_contains(center, {100.0f - half_width, 50.0f - half_height}));
    CHECK_FALSE(designer::host_contains(center, {100.0f + half_width + 1.0f, 50.0f}));
    CHECK_FALSE(designer::host_contains(center, {100.0f, 50.0f + half_height + 1.0f}));
}

TEST_CASE("hit testing finds a device: inside, on the edge, not outside", "[designer][canvas]") {
    design::Document doc;
    const DeviceId pc = design::add_host(doc, {0.0f, 0.0f});

    CHECK(designer::hit_test(doc, {0.0f, 0.0f}, Tolerance) == designer::device_item(pc));
    CHECK(designer::hit_test(doc, {designer::HostWidth / 2.0f, 0.0f}, Tolerance) ==
          designer::device_item(pc));
    CHECK(designer::hit_test(doc, {designer::HostWidth, 0.0f}, Tolerance) == Item{});
    CHECK(designer::hit_test(doc, {0.0f, -designer::HostHeight}, Tolerance) == Item{});
}

TEST_CASE("overlapping devices: the one drawn last is hit", "[designer][canvas]") {
    design::Document doc;
    const DeviceId below = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId above = design::add_host(doc, {20.0f, 0.0f});

    // Both contain x = 10; devices are drawn in order, so `above` is on top.
    CHECK(designer::hit_test(doc, {10.0f, 0.0f}, Tolerance) == designer::device_item(above));
    // Only `below` contains x = -40.
    CHECK(designer::hit_test(doc, {-40.0f, 0.0f}, Tolerance) == designer::device_item(below));
}

TEST_CASE("hit testing finds a link near the line, not far from it", "[designer][canvas]") {
    design::Document doc;
    const DeviceId pc1 = design::add_host(doc, {0.0f, 0.0f});
    const DeviceId pc2 = design::add_host(doc, {400.0f, 0.0f});
    const netsim::Result<LinkId> link = design::connect(doc, pc1, pc2);
    REQUIRE(link);

    CHECK(designer::hit_test(doc, {200.0f, 3.0f}, Tolerance) == designer::link_item(link.value()));
    CHECK(designer::hit_test(doc, {200.0f, 30.0f}, Tolerance) == Item{});
    // Past the end of the line, beyond the device, nothing.
    CHECK(designer::hit_test(doc, {500.0f, 0.0f}, Tolerance) == Item{});
    // A device is on top of the link's end.
    CHECK(designer::hit_test(doc, {10.0f, 0.0f}, Tolerance) == designer::device_item(pc1));
}

TEST_CASE("distance from a point to a segment", "[designer][canvas]") {
    const Vec2 a{0.0f, 0.0f};
    const Vec2 b{10.0f, 0.0f};

    // Beside the segment: the perpendicular distance.
    CHECK_THAT(designer::distance_to_segment({5.0f, 3.0f}, a, b), WithinAbs(3.0, 1e-5));
    // Beyond an end: the distance to that end (a 3-4-5 triangle).
    CHECK_THAT(designer::distance_to_segment({-3.0f, 4.0f}, a, b), WithinAbs(5.0, 1e-5));
    CHECK_THAT(designer::distance_to_segment({13.0f, -4.0f}, a, b), WithinAbs(5.0, 1e-5));
    // On the segment.
    CHECK_THAT(designer::distance_to_segment({7.0f, 0.0f}, a, b), WithinAbs(0.0, 1e-5));
}

TEST_CASE("a zero-length segment does not divide by zero", "[designer][canvas]") {
    const Vec2 a{2.0f, 2.0f};

    CHECK_THAT(designer::distance_to_segment({5.0f, 6.0f}, a, a), WithinAbs(5.0, 1e-5));
    CHECK_THAT(designer::distance_to_segment(a, a, a), WithinAbs(0.0, 1e-5));
}

TEST_CASE("zooming at a point keeps that world point under it", "[designer][canvas]") {
    const Camera2D start{.position = {-120.0f, 35.0f}, .zoom = 1.0f};
    const std::array<Vec2, 3> points{{{0.0f, 0.0f}, {317.0f, 211.0f}, {800.0f, 600.0f}}};
    const std::array<float, 6> zooms{0.25f, 0.5f, 1.0f, 1.15f, 2.0f, 4.0f};

    for (const Vec2 point : points) {
        for (const float zoom : zooms) {
            INFO("view point (" << point.x << ", " << point.y << "), zoom " << zoom);
            // From the start camera, then once more from an already zoomed one.
            const Camera2D once = designer::zoom_at(start, point, zoom);
            const Camera2D twice = designer::zoom_at(once, point, zoom * 0.5f);
            const Vec2 before = engine::render::screen_to_world(start, point);
            const Vec2 after_once = engine::render::screen_to_world(once, point);
            const Vec2 after_twice = engine::render::screen_to_world(twice, point);

            CHECK(once.zoom == zoom);
            CHECK_THAT(after_once.x, WithinAbs(static_cast<double>(before.x), 1e-3));
            CHECK_THAT(after_once.y, WithinAbs(static_cast<double>(before.y), 1e-3));
            CHECK_THAT(after_twice.x, WithinAbs(static_cast<double>(before.x), 1e-3));
            CHECK_THAT(after_twice.y, WithinAbs(static_cast<double>(before.y), 1e-3));
        }
    }
}

TEST_CASE("the zoom stays between a quarter and four times", "[designer][canvas]") {
    const Camera2D camera{};

    CHECK(designer::zoom_at(camera, {10.0f, 10.0f}, 10.0f).zoom == designer::MaxZoom);
    CHECK(designer::zoom_at(camera, {10.0f, 10.0f}, 0.01f).zoom == designer::MinZoom);
}

TEST_CASE("points snap to the nearest grid point", "[designer][canvas]") {
    CHECK(designer::snap_to_grid({29.0f, -11.0f}, 20.0f) == Vec2{20.0f, -20.0f});
    CHECK(designer::snap_to_grid({31.0f, 9.0f}, 20.0f) == Vec2{40.0f, 0.0f});
    CHECK(designer::snap_to_grid({40.0f, -60.0f}, 20.0f) == Vec2{40.0f, -60.0f});
}

TEST_CASE("an empty document hits nothing", "[designer][canvas]") {
    const design::Document doc;

    CHECK(designer::hit_test(doc, {0.0f, 0.0f}, Tolerance).kind == ItemKind::None);
}

TEST_CASE("a frame travels the cable between the hosts' edges", "[designer][canvas]") {
    const Vec2 from{0.0f, 0.0f};
    const Vec2 to{200.0f, 0.0f};
    const designer::Shape host = designer::device_shape(netsim::DeviceKind::Host);
    const float half_width = designer::HostWidth / 2.0f;

    CHECK(designer::frame_position(from, host, to, host, 0.0f) == Vec2{half_width, 0.0f});
    CHECK(designer::frame_position(from, host, to, host, 0.5f) == Vec2{100.0f, 0.0f});
    CHECK(designer::frame_position(from, host, to, host, 1.0f) == Vec2{200.0f - half_width, 0.0f});
    // Going the other way, it starts at the other host.
    CHECK(designer::frame_position(to, host, from, host, 0.0f) == Vec2{200.0f - half_width, 0.0f});

    // Vertical: the rectangle's height counts.
    const float half_height = designer::HostHeight / 2.0f;
    CHECK(designer::frame_position(from, host, {0.0f, 200.0f}, host, 0.0f) ==
          Vec2{0.0f, half_height});
}

TEST_CASE("a frame leaves a switch at the switch's own edge", "[designer][canvas]") {
    const Vec2 sw{0.0f, 0.0f};
    const Vec2 pc{400.0f, 0.0f};
    const designer::Shape host = designer::device_shape(netsim::DeviceKind::Host);
    const designer::Shape wide = designer::device_shape(netsim::DeviceKind::Switch);

    CHECK(designer::frame_position(sw, wide, pc, host, 0.0f) ==
          Vec2{designer::SwitchWidth / 2.0f, 0.0f});
    CHECK(designer::frame_position(sw, wide, pc, host, 1.0f) ==
          Vec2{400.0f - (designer::HostWidth / 2.0f), 0.0f});
    CHECK(designer::frame_position(pc, host, sw, wide, 1.0f) ==
          Vec2{designer::SwitchWidth / 2.0f, 0.0f});
}

TEST_CASE("a frame between overlapping hosts stays halfway", "[designer][canvas]") {
    const Vec2 from{0.0f, 0.0f};
    const Vec2 to{10.0f, 0.0f};
    const designer::Shape host = designer::device_shape(netsim::DeviceKind::Host);
    CHECK(designer::frame_position(from, host, to, host, 0.0f) == Vec2{5.0f, 0.0f});
    CHECK(designer::frame_position(from, host, to, host, 1.0f) == Vec2{5.0f, 0.0f});
    CHECK(designer::frame_position(from, host, from, host, 0.3f) == from);
}

TEST_CASE("a switch is wider than a host and hit as a whole", "[designer][canvas]") {
    design::Document doc;
    const DeviceId sw = design::add_switch(doc, {0.0f, 0.0f});
    const Vec2 size = designer::device_shape(netsim::DeviceKind::Switch).size;
    CHECK(size.x > designer::HostWidth);
    CHECK(size.y < designer::HostHeight);

    // Inside the switch but outside where a host's box would be.
    const float beyond_host = (designer::HostWidth / 2.0f) + 20.0f;
    CHECK(designer::hit_test(doc, {beyond_host, 0.0f}, Tolerance) == designer::device_item(sw));
    CHECK(designer::hit_test(doc, {size.x / 2.0f, size.y / 2.0f}, Tolerance) ==
          designer::device_item(sw));
    CHECK(designer::hit_test(doc, {(size.x / 2.0f) + 1.0f, 0.0f}, Tolerance) == Item{});
    // Flat: a point a host would contain is outside.
    CHECK(designer::hit_test(doc, {0.0f, (designer::HostHeight / 2.0f) - 1.0f}, Tolerance) ==
          Item{});
}

TEST_CASE("a cable leaves a box where the segment crosses its edge", "[designer][canvas]") {
    const Vec2 center{100.0f, 100.0f};
    const designer::Shape size{.size = {176.0f, 48.0f}};

    // Straight right, straight down, and diagonally (the top edge comes first).
    CHECK(designer::cable_exit(center, size, {500.0f, 100.0f}) == Vec2{188.0f, 100.0f});
    CHECK(designer::cable_exit(center, size, {100.0f, 400.0f}) == Vec2{100.0f, 124.0f});
    CHECK(designer::cable_exit(center, size, {0.0f, 0.0f}) == Vec2{76.0f, 76.0f});
    // No direction, or a point inside: the center.
    CHECK(designer::cable_exit(center, size, center) == center);
    CHECK(designer::cable_exit(center, size, {110.0f, 105.0f}) == center);
}

TEST_CASE("a port's name sits beside its cable, just outside the switch", "[designer][canvas]") {
    const Vec2 center{0.0f, 0.0f};
    const designer::Shape size{.size = {176.0f, 48.0f}};
    const Vec2 text{40.0f, 12.0f};

    // Cable going right: the name is past the edge (88) by a gap and half its
    // width, and below the cable (y grows downward) by a gap and half its height.
    CHECK(designer::port_label_position(center, size, {500.0f, 0.0f}, text, 2.0f) ==
          Vec2{110.0f, 8.0f});
    // Cable going down: the name is to the left on screen (right of "down").
    CHECK(designer::port_label_position(center, size, {0.0f, 300.0f}, text, 2.0f) ==
          Vec2{-22.0f, 32.0f});
    CHECK(designer::port_label_position(center, size, center, text, 2.0f) == center);
}

TEST_CASE("the two names of a short cable do not cover each other", "[designer][canvas]") {
    // A switch and a router 40 units apart: the cable is shorter than one name.
    const designer::Shape box{.size = {176.0f, 48.0f}};
    const designer::Shape circle = designer::device_shape(netsim::DeviceKind::Router);
    const Vec2 a_center{0.0f, 0.0f};
    const Vec2 b_center{(box.size.x / 2.0f) + 40.0f + 30.0f, 0.0f};
    const Vec2 text{40.0f, 12.0f};

    const Vec2 at_a = designer::port_label_position(a_center, box, b_center, text, 2.0f);
    const Vec2 at_b = designer::port_label_position(b_center, circle, a_center, text, 2.0f);

    // Opposite sides of the cable (y = 0), each clear of it.
    CHECK(at_a.y > (text.y / 2.0f));
    CHECK(at_b.y < -(text.y / 2.0f));
    // So the rectangles cannot intersect, whatever their x.
    CHECK((at_a.y - at_b.y) > text.y);
}

TEST_CASE("a queue's bar sits beside its cable, near the sending end", "[designer][canvas]") {
    const Vec2 pc1{0.0f, 0.0f};
    const Vec2 pc2{300.0f, 0.0f};
    const designer::Shape size = designer::device_shape(netsim::DeviceKind::Host);
    const auto along =
        static_cast<double>((designer::HostWidth / 2.0f) + designer::QueueBarDistance);
    const auto side = static_cast<double>(designer::QueueBarSide);

    // PC-1 sends to the right: its queue's bar is above the cable (to the
    // left of the frames' way, on a screen with y down) ...
    const Vec2 right = designer::queue_bar_center(pc1, size, pc2);
    CHECK_THAT(right.x, WithinAbs(along, 1e-4));
    CHECK_THAT(right.y, WithinAbs(-side, 1e-4));
    // ... and PC-2's, sending to the left, is below it, near PC-2.
    const Vec2 left = designer::queue_bar_center(pc2, size, pc1);
    CHECK_THAT(left.x, WithinAbs(300.0 - along, 1e-4));
    CHECK_THAT(left.y, WithinAbs(side, 1e-4));
    // Going down the screen, the left of the way is the screen's right (+x).
    const Vec2 down = designer::queue_bar_center(pc1, size, {0.0f, 300.0f});
    CHECK_THAT(down.x, WithinAbs(side, 1e-4));
    CHECK_THAT(down.y, WithinAbs(static_cast<double>((designer::HostHeight / 2.0f) +
                                                     designer::QueueBarDistance),
                                 1e-4));
    // No direction: where the cable leaves the box, here the center.
    CHECK(designer::queue_bar_center(pc1, size, pc1) == pc1);
}

TEST_CASE("a switch's ports are a row of slots along its bottom", "[designer][canvas]") {
    const Vec2 center{0.0f, 0.0f};
    const float row = designer::SwitchWidth - (2.0f * designer::SwitchPortMargin);
    const float left = -row / 2.0f;
    const float slot_y = (designer::SwitchHeight / 2.0f) - designer::SwitchPortMargin -
                         (designer::SwitchPortRowHeight / 2.0f);

    // Eight ports: cells of 20 units, port1 on the left, port8 on the right.
    const designer::PortSlot first = designer::switch_port_slot(center, 8, 0);
    const designer::PortSlot last = designer::switch_port_slot(center, 8, 7);
    CHECK(first.center == Vec2{left + 10.0f, slot_y});
    CHECK(last.center == Vec2{-left - 10.0f, slot_y});
    CHECK(first.size == Vec2{18.0f, designer::SwitchPortRowHeight});

    // 48 ports still fit inside the box, each with a gap.
    for (std::size_t port = 0; port < 48; ++port) {
        const designer::PortSlot slot = designer::switch_port_slot(center, 48, port);
        INFO("port " << port);
        CHECK(slot.size.x > 0.0f);
        CHECK(slot.center.x - (slot.size.x / 2.0f) >= left);
        CHECK(slot.center.x + (slot.size.x / 2.0f) <= -left);
    }
}

TEST_CASE("the frame under the mouse is the one drawn last", "[designer][canvas]") {
    const std::array<Vec2, 3> centers{
        Vec2{0.0f, 0.0f},
        Vec2{10.0f, 0.0f},
        Vec2{100.0f, 0.0f},
    };
    CHECK(designer::frame_at(centers, {5.0f, 0.0f}) == std::optional<std::size_t>{1});
    CHECK(designer::frame_at(centers, {-8.0f, 0.0f}) == std::optional<std::size_t>{0});
    CHECK(designer::frame_at(centers, {100.0f, designer::FrameHeight / 2.0f}) ==
          std::optional<std::size_t>{2});
    CHECK(designer::frame_at(centers, {50.0f, 0.0f}) == std::nullopt);
}

TEST_CASE("an opened design is centered in the view", "[designer][canvas]") {
    design::Document doc;
    static_cast<void>(design::add_host(doc, {0.0f, 0.0f}));
    static_cast<void>(design::add_host(doc, {240.0f, -40.0f}));

    const Camera2D camera = designer::camera_centered(doc, {800.0f, 400.0f});
    // The middle of the two hosts, (120, -20), is at the middle of the view.
    CHECK(camera.zoom == 1.0f);
    CHECK(camera.position == Vec2{-280.0f, -220.0f});
    CHECK(engine::render::world_to_screen(camera, {120.0f, -20.0f}) == Vec2{400.0f, 200.0f});
}

TEST_CASE("an empty design keeps the default camera", "[designer][canvas]") {
    const design::Document doc;
    const Camera2D camera = designer::camera_centered(doc, {800.0f, 400.0f});
    CHECK(camera.position == Vec2{0.0f, 0.0f});
    CHECK(camera.zoom == 1.0f);
}

TEST_CASE("a router is a circle: its corners are not part of it", "[designer][canvas]") {
    design::Document doc;
    const DeviceId router = design::add_router(doc, {0.0f, 0.0f});
    const float radius = designer::RouterDiameter / 2.0f;

    CHECK(designer::hit_test(doc, {radius, 0.0f}, Tolerance) == designer::device_item(router));
    CHECK(designer::hit_test(doc, {0.0f, -radius}, Tolerance) == designer::device_item(router));
    CHECK(designer::hit_test(doc, {radius + 1.0f, 0.0f}, Tolerance) == Item{});
    // Inside the square around the circle, outside the circle.
    CHECK(designer::hit_test(doc, {radius - 2.0f, radius - 2.0f}, Tolerance) == Item{});
}

TEST_CASE("a cable leaves a router at the circle's edge", "[designer][canvas]") {
    const designer::Shape router = designer::device_shape(netsim::DeviceKind::Router);
    const Vec2 center{0.0f, 0.0f};
    const float radius = designer::RouterDiameter / 2.0f;

    CHECK(designer::cable_exit(center, router, {500.0f, 0.0f}) == Vec2{radius, 0.0f});
    // A 3-4-5 direction: the exit is at the radius, not on a square's side.
    const Vec2 exit = designer::cable_exit(center, router, {300.0f, 400.0f});
    CHECK_THAT(exit.x, WithinAbs(static_cast<double>(radius * 0.6f), 1e-4));
    CHECK_THAT(exit.y, WithinAbs(static_cast<double>(radius * 0.8f), 1e-4));
    CHECK(designer::cable_exit(center, router, center) == center);
    CHECK(designer::cable_exit(center, router, {10.0f, 10.0f}) == center);
}

TEST_CASE("each kind of device has its own figure", "[designer][canvas]") {
    CHECK(designer::figure_for(netsim::DeviceKind::Host) == designer::Figure::Computer);
    CHECK(designer::figure_for(netsim::DeviceKind::Switch) == designer::Figure::Switch);
    CHECK(designer::figure_for(netsim::DeviceKind::Router) == designer::Figure::Router);
}

TEST_CASE("the figure fits in the box and clears the name and the ports", "[designer][canvas]") {
    const Vec2 center{200.0f, -50.0f};
    for (const netsim::DeviceKind kind :
         {netsim::DeviceKind::Host, netsim::DeviceKind::Switch, netsim::DeviceKind::Router}) {
        const designer::Shape shape = designer::device_shape(kind);
        const designer::DeviceLayout layout = designer::device_layout(kind, center);
        const Vec2 half = layout.figure_size * 0.5f;
        // Every corner of the figure is inside the outline.
        const std::array<Vec2, 4> corners{
            Vec2{half.x, half.y},
            Vec2{-half.x, half.y},
            Vec2{half.x, -half.y},
            Vec2{-half.x, -half.y},
        };
        for (const Vec2 corner : corners) {
            CHECK(designer::shape_contains(center, shape, layout.figure_center + corner));
        }
        // The figure and the name do not overlap: the name is a line of text
        // 16 units tall (NameFontSize), at least 20 wide.
        const float figure_bottom = layout.figure_center.y + half.y;
        const float figure_right = layout.figure_center.x + half.x;
        const float name_top = layout.name_center.y - 8.0f;
        const float name_left = layout.name_center.x - 10.0f;
        CHECK((figure_bottom <= name_top || figure_right <= name_left));
        if (kind == netsim::DeviceKind::Switch) {
            // And it stays above the row of ports.
            const designer::PortSlot slot = designer::switch_port_slot(center, 8, 0);
            CHECK(figure_bottom <= slot.center.y - (slot.size.y / 2.0f));
        }
    }
}
