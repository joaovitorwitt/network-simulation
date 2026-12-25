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
// A device is a rectangle centered on its position: a host is nearly square, a
// switch wide and flat, like the real boxes, and a router a circle, as in most
// network diagrams, so the three are never confused. A
// link is the segment between the centers of the two devices it joins.

#include <engine/math/vec2.hpp>
#include <engine/render/camera_2d.hpp>
#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace netsim::designer {

// Size of a host's rectangle, in world units.
constexpr float HostWidth = 96.0f;
constexpr float HostHeight = 56.0f;

// Size of a switch's rectangle. Its ports are a row of small slots along the
// bottom edge (switch_port_slot), so the port count shows at a glance.
constexpr float SwitchWidth = 176.0f;
constexpr float SwitchHeight = 48.0f;
constexpr float SwitchPortMargin = 8.0f;     // from the box's sides and bottom to the row
constexpr float SwitchPortRowHeight = 10.0f; // the height of a slot

// A router is a circle with this diameter.
constexpr float RouterDiameter = 72.0f;

// A frame on a cable: a small rectangle.
constexpr float FrameWidth = 22.0f;
constexpr float FrameHeight = 14.0f;

// The bar that shows how full a queue is (#73), beside its cable near the
// sending end: QueueBarDistance along the cable from the sender's edge, and
// QueueBarSide to one side of it.
constexpr float QueueBarWidth = 30.0f;
constexpr float QueueBarHeight = 6.0f;
constexpr float QueueBarDistance = 30.0f;
constexpr float QueueBarSide = 14.0f;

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

// The outline a device is drawn with: a rectangle of `size`, or, when round, the
// circle that fits in a square of that size (size.x is its diameter).
struct Shape {
    engine::math::Vec2 size{0.0f, 0.0f};
    bool round = false;
};

// HostWidth x HostHeight, SwitchWidth x SwitchHeight, or a circle of
// RouterDiameter.
[[nodiscard]] Shape device_shape(DeviceKind kind);

// The figure drawn inside a device's box (#81): what the device is, at a glance.
enum class Figure : std::uint8_t {
    Computer, // a monitor on a stand
    Switch,   // a flat box with arrows both ways
    Router,   // a cross of four arrows
};

// Which figure a device of this kind has.
[[nodiscard]] Figure figure_for(DeviceKind kind);

// Where the figure and the name go inside a device's box.
struct DeviceLayout {
    engine::math::Vec2 figure_center{0.0f, 0.0f};
    engine::math::Vec2 figure_size{0.0f, 0.0f};
    engine::math::Vec2 name_center{0.0f, 0.0f};
};

// The layout of a device of this kind centered on `center`. The figure is
// inside the box and never over the name or, for a switch, over its row of ports
// (switch_port_slot): the geometry of the box itself does not change.
[[nodiscard]] DeviceLayout device_layout(DeviceKind kind, engine::math::Vec2 center);

// True when point is inside the outline centered on center, or on its edge.
[[nodiscard]] bool shape_contains(engine::math::Vec2 center, Shape shape, engine::math::Vec2 point);

// True when point is inside the rectangle of this size centered on center, or
// on its edge.
[[nodiscard]] bool box_contains(engine::math::Vec2 center, engine::math::Vec2 size,
                                engine::math::Vec2 point);

// True when point is inside the rectangle of a host centered on center, or on
// its edge.
[[nodiscard]] bool host_contains(engine::math::Vec2 center, engine::math::Vec2 point);

// Where the segment from the center of a device toward a point leaves its outline:
// where a cable comes out of a device. The center itself when the point is
// the center (there is no direction), or inside the outline.
[[nodiscard]] engine::math::Vec2 cable_exit(engine::math::Vec2 center, Shape shape,
                                            engine::math::Vec2 toward);

// The center of the name of the port a cable uses ("port3"), a text of
// `text_size` world units. It sits beside the cable, to the right of the way
// out of the device, and outside the device's edge, each `gap` clear of both:
// so the two names of one cable are on opposite sides of it and never cover
// each other, however short the cable is, and neither covers the cable.
// The cable_exit when there is no direction.
[[nodiscard]] engine::math::Vec2 port_label_position(engine::math::Vec2 center, Shape shape,
                                                     engine::math::Vec2 toward,
                                                     engine::math::Vec2 text_size, float gap);

// The center of the bar of the queue at the sending end of a cable: the
// sender is centered on `center` (with `shape`), the cable goes `toward`
// the other end. QueueBarDistance along the cable from where it leaves the
// box, then QueueBarSide to the left of the way the frames go (on screen, with
// y down): so the bars of the two directions of a cable sit on opposite sides
// of it, like the lanes of a road. The cable_exit when there is no direction.
[[nodiscard]] engine::math::Vec2 queue_bar_center(engine::math::Vec2 center, Shape shape,
                                                  engine::math::Vec2 toward);

// One port of a switch as drawn: a slot in the row along the box's bottom.
struct PortSlot {
    engine::math::Vec2 center{0.0f, 0.0f};
    engine::math::Vec2 size{0.0f, 0.0f};
};

// The slot of port `index` (0 is port1, on the left) of a switch with
// `port_count` ports centered on `center`. The row spans the box's width
// minus its margins and is cut into port_count equal cells; each slot fills
// its cell but for a small gap. port_count must not be 0.
[[nodiscard]] PortSlot switch_port_slot(engine::math::Vec2 center, std::size_t port_count,
                                        std::size_t index);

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

// Where a frame is drawn on the cable from the device centered on `from`
// (with from_shape) to the one centered on `to` (to_shape), at `progress`
// (0 to 1) of its way. The frame travels the visible part of the cable, from
// the edge of one outline to the edge of the other, so it is never hidden
// under a device. When the outlines overlap there is no visible part, and
// the frame stays in the middle of the overlap.
[[nodiscard]] engine::math::Vec2 frame_position(engine::math::Vec2 from, Shape from_shape,
                                                engine::math::Vec2 to, Shape to_shape,
                                                float progress);

// The frame under a world point, given where each frame is drawn (centers):
// the last one that contains it, since later frames are drawn on top.
[[nodiscard]] std::optional<std::size_t> frame_at(std::span<const engine::math::Vec2> centers,
                                                  engine::math::Vec2 point);

// The grid point nearest to point, for a grid with lines every spacing world
// units through the origin.
[[nodiscard]] engine::math::Vec2 snap_to_grid(engine::math::Vec2 point, float spacing);

} // namespace netsim::designer
