#pragma once

// The designs of File > Examples (docs/roadmap.md, issue #111). They are files in the
// repository's examples/ folder, which the build copies next to the editor and the release
// archives ship (tools/package-release.cmake). Each opens as a new, unsaved design.

#include <array>
#include <string_view>

namespace netsim::designer {

struct ExampleDesign {
    // The file in examples/.
    std::string_view file;
    // The menu item.
    std::string_view title;
    // What to try with it, shown when the pointer rests on the menu item.
    std::string_view hint;
};

inline constexpr std::array ExampleDesigns{
    ExampleDesign{
        .file = "two-hosts.json",
        .title = "Two hosts",
        .hint = "Two computers on one cable. Run it and ping PC-2 from PC-1 to see ARP, then ICMP.",
    },
    ExampleDesign{
        .file = "three-hosts-switch.json",
        .title = "Three hosts on a switch",
        .hint = "A switch learns where each host is. Ping from PC-A to PC-B and watch what PC-C "
                "sees.",
    },
    ExampleDesign{
        .file = "two-subnets.json",
        .title = "Two subnets",
        .hint = "Two networks joined by a router. Ping PC-B from PC-A and follow the packet "
                "across R-1.",
    },
    ExampleDesign{
        .file = "forgotten-gateway.json",
        .title = "The forgotten gateway",
        .hint = "Two subnets, but PC-B has no default gateway: the ping gets no reply. Find "
                "out why, then fix it.",
    },
    ExampleDesign{
        .file = "routing-loop.json",
        .title = "A routing loop",
        .hint = "Two routers whose default routes point at each other. Ping 203.0.113.9 from "
                "PC-A and watch the TTL run out.",
    },
    ExampleDesign{
        .file = "switching-loop.json",
        .title = "A switching loop",
        .hint = "Three switches in a ring, with no spanning tree. One ping floods the network "
                "with copies of the same broadcast.",
    },
    ExampleDesign{
        .file = "campus.json",
        .title = "A campus of 50 devices",
        .hint = "One router, three switches and 46 hosts on three subnets. Ping 10.0.3.20 from "
                "PC-1 and follow the packet across R-1.",
    },
};

} // namespace netsim::designer
