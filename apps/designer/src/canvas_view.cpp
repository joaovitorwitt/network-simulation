#include "canvas_view.hpp"

#include <engine/math/vec2.hpp>
#include <engine/render/camera_2d.hpp>
#include <netsim/design/document.hpp>
#include <netsim/network_config.hpp>

#include <algorithm>
#include <cmath>
#include <ranges>

namespace netsim::designer {

bool host_contains(engine::math::Vec2 center, engine::math::Vec2 point) {
    const float half_width = HostWidth / 2.0f;
    const float half_height = HostHeight / 2.0f;
    return (std::abs(point.x - center.x) <= half_width) &&
           (std::abs(point.y - center.y) <= half_height);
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
        if ((position != doc.positions.end()) && host_contains(to_vec2(position->second), world)) {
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

engine::math::Vec2 frame_position(engine::math::Vec2 from, engine::math::Vec2 to, float progress) {
    // The cable is from + t * (to - from), t from 0 to 1. It leaves the first
    // rectangle where |t * dx| reaches half the width or |t * dy| half the
    // height, whichever comes first; by symmetry it enters the second one at
    // 1 - t.
    const engine::math::Vec2 delta = to - from;
    float edge = 0.5f;
    if (delta.x != 0.0f) {
        edge = std::min(edge, (HostWidth / 2.0f) / std::abs(delta.x));
    }
    if (delta.y != 0.0f) {
        edge = std::min(edge, (HostHeight / 2.0f) / std::abs(delta.y));
    }
    const float t = edge + ((1.0f - (2.0f * edge)) * std::clamp(progress, 0.0f, 1.0f));
    return from + (delta * t);
}

} // namespace netsim::designer
