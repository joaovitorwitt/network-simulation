#pragma once

// The geometry of the diagram canvas, with no ImGui calls, so it can be tested
// without a window (designer_tests).
//
// Two kinds of coordinates meet here:
//
//   world   where things are in the design (Position in the document). Fixed:
//           panning and zooming do not change them.
//   view    where things are inside the canvas, in screen pixels, with (0, 0)
//           at the canvas's top-left corner. Camera2D converts between the
//           two; the panel adds the canvas's place on the screen.
//
// A host is a rectangle centered on its position; a link is the segment
// between the centers of the two devices it joins.

#include <engine/math/vec2.hpp>
#include <engine/render/camera_2d.hpp>
#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <cstdint>

namespace netsim::designer {

// Size of a host's rectangle, in world units.
constexpr float HostWidth = 96.0f;
constexpr float HostHeight = 56.0f;

// The zoom range: from a quarter of the normal size to four times it.
constexpr float MinZoom = 0.25f;
constexpr float MaxZoom = 4.0f;

// What the mouse can point at: nothing, a device or a link.
enum class ItemKind : std::uint8_t {
    None,
    Device,
    Link,
};

struct Item {
    ItemKind kind = ItemKind::None;
    DeviceId device{}; // meaningful when kind is Device
    LinkId link{};     // meaningful when kind is Link
    friend constexpr bool operator==(const Item&, const Item&) = default;
};

[[nodiscard]] constexpr Item device_item(DeviceId device) {
    return Item{.kind = ItemKind::Device, .device = device};
}

[[nodiscard]] constexpr Item link_item(LinkId link) {
    return Item{.kind = ItemKind::Link, .link = link};
}

// The world point a Position names.
[[nodiscard]] constexpr engine::math::Vec2 to_vec2(design::Position position) {
    return engine::math::Vec2{position.x, position.y};
}

[[nodiscard]] constexpr design::Position to_position(engine::math::Vec2 point) {
    return design::Position{.x = point.x, .y = point.y};
}

// True when point is inside the rectangle of a host centered on center, or on
// its edge.
[[nodiscard]] bool host_contains(engine::math::Vec2 center, engine::math::Vec2 point);

// The shortest distance from point to the segment from a to b. When a and b
// are the same point, the distance to that point.
[[nodiscard]] float distance_to_segment(engine::math::Vec2 point, engine::math::Vec2 a,
                                        engine::math::Vec2 b);

// The device or link under a world point. Devices are drawn over links, and
// later devices over earlier ones, so the answer is what the user sees on top:
// the last device in doc.network.devices that contains the point; failing
// that, the first link within link_tolerance world units of the point.
[[nodiscard]] Item hit_test(const design::Document& doc, engine::math::Vec2 world,
                            float link_tolerance);

// The camera after changing the zoom to new_zoom (clamped to MinZoom..MaxZoom)
// so that the world point under view_point stays under it: zooming follows the
// mouse instead of the canvas's corner.
[[nodiscard]] engine::render::Camera2D zoom_at(const engine::render::Camera2D& camera,
                                               engine::math::Vec2 view_point, float new_zoom);

// The camera, at zoom 1, that shows the middle of the design's devices at the
// middle of a view of view_size: used when a design is opened. An empty
// design gets the default camera, like a new one.
[[nodiscard]] engine::render::Camera2D camera_centered(const design::Document& doc,
                                                       engine::math::Vec2 view_size);

// Where a frame is drawn on the cable from the host centered on `from` to the
// host centered on `to`, at `progress` (0 to 1) of its way. The frame travels
// the visible part of the cable, from the edge of one rectangle to the edge of
// the other, so it is never hidden under a host. When the hosts overlap there
// is no visible part, and the frame stays halfway.
[[nodiscard]] engine::math::Vec2 frame_position(engine::math::Vec2 from, engine::math::Vec2 to,
                                                float progress);

// The grid point nearest to point, for a grid with lines every spacing world
// units through the origin.
[[nodiscard]] engine::math::Vec2 snap_to_grid(engine::math::Vec2 point, float spacing);

} // namespace netsim::designer
