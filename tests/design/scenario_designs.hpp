#pragma once

// The networks of the version 1 scenario (docs/roadmap.md) and of the routing
// loop, built with the design operations. scenario_test.cpp runs them on every
// platform; scenario_files_test.cpp checks that the design files in
// tests/data/designs/ are exactly these documents.

#include <netsim/design/document.hpp>
#include <netsim/ipv4_address.hpp>
#include <netsim/network_config.hpp>
#include <netsim/result.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>

namespace netsim::test {

// The ids are the order in which the devices are added.
inline constexpr DeviceId PcA{1};
inline constexpr DeviceId Router1{3};
inline constexpr DeviceId PcB{5};
inline constexpr DeviceId LoopPcA{1};
inline constexpr DeviceId LoopRouter2{3};

inline constexpr Ipv4Address PcAAddress = make_ipv4_address(192, 0, 2, 10);
inline constexpr Ipv4Address PcBAddress = make_ipv4_address(198, 51, 100, 10);
inline constexpr Ipv4Address Router1Eth0 = make_ipv4_address(192, 0, 2, 1);
inline constexpr Ipv4Address Router1Eth1 = make_ipv4_address(198, 51, 100, 1);

inline void address(design::Document& doc, DeviceId device, std::uint32_t interface_index,
                    Ipv4Address ip) {
    REQUIRE(design::set_interface_ipv4(doc, device, interface_index, Ipv4Prefix{ip, 24}));
}

inline void cable(design::Document& doc, DeviceId a, DeviceId b) {
    REQUIRE(design::connect(doc, a, b));
}

inline void rename(design::Document& doc, DeviceId device, const std::string& name) {
    REQUIRE(design::rename_device(doc, device, name));
}

// PC-A - SW-1 - R-1 - SW-2 - PC-B, two subnets. PC-B has no default gateway:
// the student forgot it.
inline design::Document forgotten_gateway() {
    design::Document doc;
    design::add_host(doc, {0.0f, 0.0f});
    design::add_switch(doc, {200.0f, 0.0f});
    design::add_router(doc, {400.0f, 0.0f});
    design::add_switch(doc, {600.0f, 0.0f});
    design::add_host(doc, {800.0f, 0.0f});
    rename(doc, PcA, "PC-A");
    rename(doc, PcB, "PC-B");
    address(doc, PcA, 0, PcAAddress);
    address(doc, Router1, 0, Router1Eth0);
    address(doc, Router1, 1, Router1Eth1);
    address(doc, PcB, 0, PcBAddress);
    REQUIRE(design::set_default_gateway(doc, PcA, Router1Eth0));
    cable(doc, PcA, DeviceId{2});
    cable(doc, DeviceId{2}, Router1);
    cable(doc, Router1, DeviceId{4});
    cable(doc, DeviceId{4}, PcB);
    return doc;
}

// PC-A - R-1 - R-2 - PC-B, each router's default route pointing at the other:
// a packet for a network neither has goes back and forth until its TTL ends.
inline design::Document routing_loop() {
    design::Document doc;
    const DeviceId router1{2};
    const DeviceId pc_b{4};
    design::add_host(doc, {0.0f, 0.0f});
    design::add_router(doc, {200.0f, 0.0f});
    design::add_router(doc, {400.0f, 0.0f});
    design::add_host(doc, {600.0f, 0.0f});
    rename(doc, LoopPcA, "PC-A");
    rename(doc, pc_b, "PC-B");
    address(doc, LoopPcA, 0, PcAAddress);
    address(doc, router1, 0, Router1Eth0);
    address(doc, router1, 1, make_ipv4_address(10, 0, 0, 1));
    address(doc, LoopRouter2, 0, make_ipv4_address(10, 0, 0, 2));
    address(doc, LoopRouter2, 1, Router1Eth1);
    address(doc, pc_b, 0, PcBAddress);
    REQUIRE(design::set_default_gateway(doc, LoopPcA, Router1Eth0));
    REQUIRE(design::set_default_gateway(doc, pc_b, Router1Eth1));
    REQUIRE(design::add_route(doc, router1, "0.0.0.0/0", "10.0.0.2"));
    REQUIRE(design::add_route(doc, LoopRouter2, "0.0.0.0/0", "10.0.0.1"));
    cable(doc, LoopPcA, router1);
    cable(doc, router1, LoopRouter2);
    cable(doc, LoopRouter2, pc_b);
    return doc;
}

} // namespace netsim::test
