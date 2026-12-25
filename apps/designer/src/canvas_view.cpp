#include "canvas_view.hpp"

#include <engine/math/vec2.hpp>
#include <engine/render/camera_2d.hpp>
#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <ranges>
#include <span>

namespace netsim::designer {

namespace {

// For the segment center + t * delta, the t at which it leaves the outline
// centered on center. A circle: where |t * delta| reaches the radius. A box:
// where |t * delta.x| reaches half the width or
// |t * delta.y| half the height, whichever comes first. The largest float when
// delta is zero (it never leaves).
float exit_parameter(Shape shape, engine::math::Vec2 delta) {
    float t = std::numeric_limits<float>::max();
    const engine::math::Vec2 size = shape.size;
    if (shape.round) {
        const float length = engine::math::length(delta);
        return (length == 0.0f) ? t : (size.x / 2.0f) / length;
    }
    if (delta.x != 0.0f) {
        t = std::min(t, (size.x / 2.0f) / std::abs(delta.x));
    }
    if (delta.y != 0.0f) {
        t = std::min(t, (size.y / 2.0f) / std::abs(delta.y));
    }
    return t;
}

} // namespace

Shape device_shape(DeviceKind kind) {
    switch (kind) {
        case DeviceKind::Host:
            break;
        case DeviceKind::Switch:
            return Shape{.size = {SwitchWidth, SwitchHeight}, .round = false};
        case DeviceKind::Router:
            return Shape{.size = {RouterDiameter, RouterDiameter}, .round = true};
    }
    return Shape{.size = {HostWidth, HostHeight}, .round = false};
}

Figure figure_for(DeviceKind kind) {
    switch (kind) {
        case DeviceKind::Host:
            break;
        case DeviceKind::Switch:
            return Figure::Switch;
        case DeviceKind::Router:
            return Figure::Router;
    }
    return Figure::Computer;
}

DeviceLayout device_layout(DeviceKind kind, engine::math::Vec2 center) {
    // Offsets from the center, in world units. A host and a router have the
    // figure above the name; a switch has it at the left of the name, since the
    // ports take the bottom of its box.
    switch (kind) {
        case DeviceKind::Host:
            break;
        case DeviceKind::Switch:
            return DeviceLayout{
                .figure_center = center + engine::math::Vec2{-66.0f, -5.0f},
                .figure_size = {30.0f, 16.0f},
                .name_center = center + engine::math::Vec2{0.0f, -(SwitchPortRowHeight / 2.0f)},
            };
        case DeviceKind::Router:
            return DeviceLayout{
                .figure_center = center + engine::math::Vec2{0.0f, -13.0f},
                .figure_size = {24.0f, 24.0f},
                .name_center = center + engine::math::Vec2{0.0f, 14.0f},
            };
    }
    return DeviceLayout{
        .figure_center = center + engine::math::Vec2{0.0f, -12.0f},
        .figure_size = {28.0f, 22.0f},
        .name_center = center + engine::math::Vec2{0.0f, 14.0f},
    };
}

bool shape_contains(engine::math::Vec2 center, Shape shape, engine::math::Vec2 point) {
    if (shape.round) {
        return engine::math::length(point - center) <= shape.size.x / 2.0f;
    }
    return box_contains(center, shape.size, point);
}

bool box_contains(engine::math::Vec2 center, engine::math::Vec2 size, engine::math::Vec2 point) {
    return (std::abs(point.x - center.x) <= size.x / 2.0f) &&
           (std::abs(point.y - center.y) <= size.y / 2.0f);
}

bool host_contains(engine::math::Vec2 center, engine::math::Vec2 point) {
    return shape_contains(center, device_shape(DeviceKind::Host), point);
}

engine::math::Vec2 cable_exit(engine::math::Vec2 center, Shape shape, engine::math::Vec2 toward) {
    const engine::math::Vec2 delta = toward - center;
    const float t = exit_parameter(shape, delta);
    if (t > 1.0f) {
        // No direction, or the point is inside the outline.
        return center;
    }
    return center + (delta * t);
}

engine::math::Vec2 port_label_position(engine::math::Vec2 center, Shape shape,
                                       engine::math::Vec2 toward, engine::math::Vec2 text_size,
                                       float gap) {
    const engine::math::Vec2 exit = cable_exit(center, shape, toward);
    const engine::math::Vec2 delta = toward - center;
    const float length = engine::math::length(delta);
    if (length == 0.0f) {
        return exit;
    }
    const engine::math::Vec2 along = delta * (1.0f / length);
    // Turned a quarter to the right on a screen whose y grows downward.
    const engine::math::Vec2 right{-along.y, along.x};
    // How far the text rectangle reaches in a direction: its half size
    // projected on it.
    const auto reach = [&text_size](engine::math::Vec2 direction) {
        return (std::abs(direction.x) * text_size.x / 2.0f) +
               (std::abs(direction.y) * text_size.y / 2.0f);
    };
    return exit + (along * (gap + reach(along))) + (right * (gap + reach(right)));
}

engine::math::Vec2 queue_bar_center(engine::math::Vec2 center, Shape shape,
                                    engine::math::Vec2 toward) {
    const engine::math::Vec2 exit = cable_exit(center, shape, toward);
    const engine::math::Vec2 delta = toward - center;
    const float length = engine::math::length(delta);
    if (length == 0.0f) {
        return exit;
    }
    const engine::math::Vec2 along = delta * (1.0f / length);
    // Turned a quarter to the left on a screen whose y grows downward:
    // (1, 0), to the right, becomes (0, -1), up.
    const engine::math::Vec2 left{along.y, -along.x};
    return exit + (along * QueueBarDistance) + (left * QueueBarSide);
}

PortSlot switch_port_slot(engine::math::Vec2 center, std::size_t port_count, std::size_t index) {
    const float row_width = SwitchWidth - (2.0f * SwitchPortMargin);
    const float cell = row_width / static_cast<float>(port_count);
    // A quarter of the cell between slots, but never more than 2 units, so
    // eight slots look like ports and 48 still have room.
    const float gap = std::min(cell / 4.0f, 2.0f);
    const float left = center.x - (row_width / 2.0f);
    const float bottom = center.y + (SwitchHeight / 2.0f) - SwitchPortMargin;
    const float x = left + (cell * (static_cast<float>(index) + 0.5f));
    const float y = bottom - (SwitchPortRowHeight / 2.0f);
    return PortSlot{
        .center = {x, y},
        .size = {cell - gap, SwitchPortRowHeight},
    };
}

float distance_to_segment(engine::math::Vec2 point, engine::math::Vec2 a, engine::math::Vec2 b) {
    // Every point of the segment is a + t * (b - a) for some t in [0, 1]. The
    // nearest one to point has t = dot(point - a, b - a) / |b - a|^2 (the
    // projection of point onto the line), clamped to the segment's ends.
    const engine::math::Vec2 ab = b - a;
    const float length_squared = engine::math::dot(ab, ab);
    if (length_squared == 0.0f) {
        // a and b coincide: no direction to project onto.
        return engine::math::length(point - a);
    }
    const float t = std::clamp(engine::math::dot(point - a, ab) / length_squared, 0.0f, 1.0f);
    const engine::math::Vec2 nearest = a + (ab * t);
    return engine::math::length(point - nearest);
}

Item hit_test(const design::Document& doc, engine::math::Vec2 world, float link_tolerance) {
    // Devices first, last to first: the last one drawn is on top.
    for (const DeviceConfig& device : std::views::reverse(doc.network.devices)) {
        const auto position = doc.positions.find(device.id);
        if ((position != doc.positions.end()) &&
            shape_contains(to_vec2(position->second), device_shape(device.kind), world)) {
            return device_item(device.id);
        }
    }
    for (const LinkConfig& link : doc.network.links) {
        const auto a = doc.positions.find(link.a.device);
        const auto b = doc.positions.find(link.b.device);
        if ((a == doc.positions.end()) || (b == doc.positions.end())) {
            continue;
        }
        if (distance_to_segment(world, to_vec2(a->second), to_vec2(b->second)) <= link_tolerance) {
            return link_item(link.id);
        }
    }
    return Item{};
}

engine::render::Camera2D zoom_at(const engine::render::Camera2D& camera,
                                 engine::math::Vec2 view_point, float new_zoom) {
    // The world point under view_point before the change...
    const engine::math::Vec2 anchor = engine::render::screen_to_world(camera, view_point);
    const float zoom = std::clamp(new_zoom, MinZoom, MaxZoom);
    // ...must be under it after: anchor = position + view_point / zoom.
    return engine::render::Camera2D{
        .position = anchor - (view_point / zoom),
        .zoom = zoom,
    };
}

engine::render::Camera2D camera_centered(const design::Document& doc,
                                         engine::math::Vec2 view_size) {
    if (doc.positions.empty()) {
        return engine::render::Camera2D{};
    }
    // The box around every device's center.
    engine::math::Vec2 low = to_vec2(doc.positions.begin()->second);
    engine::math::Vec2 high = low;
    for (const auto& [device, position] : doc.positions) {
        low.x = std::min(low.x, position.x);
        low.y = std::min(low.y, position.y);
        high.x = std::max(high.x, position.x);
        high.y = std::max(high.y, position.y);
    }
    const engine::math::Vec2 middle = (low + high) * 0.5f;
    return engine::render::Camera2D{
        .position = middle - (view_size * 0.5f),
        .zoom = 1.0f,
    };
}

engine::math::Vec2 snap_to_grid(engine::math::Vec2 point, float spacing) {
    return engine::math::Vec2{
        std::round(point.x / spacing) * spacing,
        std::round(point.y / spacing) * spacing,
    };
}

engine::math::Vec2 frame_position(engine::math::Vec2 from, Shape from_shape, engine::math::Vec2 to,
                                  Shape to_shape, float progress) {
    // The cable is from + t * (to - from), t from 0 to 1. It leaves the first
    // rectangle at t = start and enters the second at t = end (by symmetry, 1
    // minus where it would leave the second going the other way). The visible
    // part is between the two.
    const engine::math::Vec2 delta = to - from;
    if ((delta.x == 0.0f) && (delta.y == 0.0f)) {
        return from;
    }
    const float start = exit_parameter(from_shape, delta);
    const float end = 1.0f - exit_parameter(to_shape, delta);
    if (start >= end) {
        // The rectangles overlap: no visible part.
        return from + (delta * std::clamp((start + end) / 2.0f, 0.0f, 1.0f));
    }
    const float t = start + ((end - start) * std::clamp(progress, 0.0f, 1.0f));
    return from + (delta * t);
}

std::optional<std::size_t> frame_at(std::span<const engine::math::Vec2> centers,
                                    engine::math::Vec2 point) {
    const engine::math::Vec2 size{FrameWidth, FrameHeight};
    for (std::size_t i = centers.size(); i > 0; --i) {
        if (box_contains(centers[i - 1], size, point)) {
            return i - 1;
        }
    }
    return std::nullopt;
}

} // namespace netsim::designer
