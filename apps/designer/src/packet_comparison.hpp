#pragma once

// The pure parts of following a packet (#95): two frames compared field by
// field, and which two hops to compare first. No ImGui here, so designer_tests
// can check them.

#include <netsim/dissect.hpp>
#include <netsim/simulation.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace netsim::designer {

// One field, as each of the two frames has it.
struct ComparedRow {
    std::uint32_t depth = 0;
    std::string label;
    std::optional<std::string> first; // empty: the first frame has no such field
    std::optional<std::string> second;
    // Set only for fields without parts: a layer or a flags byte that differs
    // does so because of one of its fields, which is the one to point at.
    bool differs = false;
};

// The fields of two frames side by side. Fields are matched by their place in
// the tree (their label and their parents' labels), so nothing here knows about
// protocols. A field only one frame has gets a row of its own.
[[nodiscard]] std::vector<ComparedRow> compare_dissections(const Dissection& first,
                                                           const Dissection& second);

// Whether byte `at` of `frame` is different in `other`, or missing there.
[[nodiscard]] bool byte_differs(std::span<const std::uint8_t> frame,
                                std::span<const std::uint8_t> other, std::size_t at);

// Which two hops to compare when the user has not chosen: the one that reached
// the first router to send the packet on, and the one that router sent. Without
// one, the first two. `hops` are indices in the record; the result, positions
// in `hops` (both 0 when there is a single hop).
[[nodiscard]] std::pair<std::size_t, std::size_t> default_hops(const Simulation& simulation,
                                                               std::span<const std::size_t> hops);

} // namespace netsim::designer
