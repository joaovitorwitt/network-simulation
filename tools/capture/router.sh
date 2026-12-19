#!/usr/bin/env bash
# Captures a real Linux router at work, for the tests that compare our router
# with it (tests/core/linux_router_test.cpp, ADR-0008):
#
#     sudo tools/capture/router.sh <output folder>
#
# Most scenarios use one router between two subnets:
#
#     netsim-a   veth-a 00:00:5e:00:53:01  192.0.2.1/24, gateway 192.0.2.254
#        |
#     netsim-r1  r1-a   00:00:5e:00:53:f0  192.0.2.254/24
#                r1-b   00:00:5e:00:53:f1  198.51.100.254/24
#        |
#     netsim-b   veth-b 00:00:5e:00:53:02  198.51.100.1/24, gateway 198.51.100.254
#
# The "loop" scenario replaces the subnet of B with a second router, and each
# router sends 198.51.100.0/24 to the other:
#
#     netsim-r1  r1-b   00:00:5e:00:53:f1  203.0.113.1/24
#        |
#     netsim-r2  r2-a   00:00:5e:00:53:f2  203.0.113.2/24
#
# Every scenario starts from new namespaces, so every ARP cache is empty, and
# is captured with tcpdump on the two sides of r1 at the same time: "a" is A's
# side of its cable, "b" is B's, "m" is r1's side of the cable to r2. Nothing
# here touches a real interface, so the captures never hold personal traffic.
# Writes to the folder:
#
#     router-linux-<scenario>-<side>.pcap   what each cable carried
#     router-linux.txt                      each scenario's commands, routes and
#                                           ping output, and the router settings
#
# Needs root (namespaces), iproute2, tcpdump and iputils ping. Runs in the
# "Linux capture" workflow (.github/workflows/capture.yml) and in WSL2.

set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "usage: sudo $0 <output folder>" >&2
    exit 2
fi
output=$1
if [[ $(id -u) -ne 0 ]]; then
    echo "$0: needs root, to create network namespaces" >&2
    exit 1
fi
mkdir -p "$output"
report=$output/router-linux.txt
: >"$report"

namespaces=(netsim-a netsim-r1 netsim-r2 netsim-b)
tcpdump_pids=()
tcpdump_files=()

stop_captures() {
    for pid in "${tcpdump_pids[@]}"; do
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    done
    tcpdump_pids=()
}

# Deleting a namespace deletes its interfaces, and with them the veth pairs.
delete_namespaces() {
    for ns in "${namespaces[@]}"; do
        ip netns delete "$ns" 2>/dev/null || true
    done
}

# Runs on every exit, failures included.
cleanup() {
    stop_captures
    delete_namespaces
}
trap cleanup EXIT

# A namespace with no IPv6: it would add router and neighbor solicitations that
# have nothing to do with the test. "default" covers the interfaces made later.
add_namespace() {
    ip netns add "$1"
    ip netns exec "$1" sysctl -q -w net.ipv6.conf.all.disable_ipv6=1
    ip netns exec "$1" sysctl -q -w net.ipv6.conf.default.disable_ipv6=1
    ip -n "$1" link set lo up
}

# A router forwards. It also sends no ICMP redirects: version 1 has none
# (ADR-0012), and in the loop scenario Linux would send one for each packet it
# sends back where it came from.
add_router() {
    add_namespace "$1"
    ip netns exec "$1" sysctl -q -w net.ipv4.ip_forward=1
    ip netns exec "$1" sysctl -q -w net.ipv4.conf.all.send_redirects=0
    ip netns exec "$1" sysctl -q -w net.ipv4.conf.default.send_redirects=0
}

# cable <ns> <interface> <mac> <prefix> <ns> <interface> <mac> <prefix>
# A veth pair with both ends configured and still down.
cable() {
    ip link add "$2" netns "$1" type veth peer name "$6" netns "$5"
    ip -n "$1" link set "$2" address "$3"
    ip -n "$1" address add "$4" dev "$2"
    ip -n "$5" link set "$6" address "$7"
    ip -n "$5" address add "$8" dev "$6"
}

up() {
    ip -n "$1" link set "$2" up
}

router_topology() {
    add_namespace netsim-a
    add_router netsim-r1
    add_namespace netsim-b
    cable netsim-a veth-a 00:00:5e:00:53:01 192.0.2.1/24 \
        netsim-r1 r1-a 00:00:5e:00:53:f0 192.0.2.254/24
    cable netsim-b veth-b 00:00:5e:00:53:02 198.51.100.1/24 \
        netsim-r1 r1-b 00:00:5e:00:53:f1 198.51.100.254/24
}

loop_topology() {
    add_namespace netsim-a
    add_router netsim-r1
    add_router netsim-r2
    cable netsim-a veth-a 00:00:5e:00:53:01 192.0.2.1/24 \
        netsim-r1 r1-a 00:00:5e:00:53:f0 192.0.2.254/24
    cable netsim-r1 r1-b 00:00:5e:00:53:f1 203.0.113.1/24 \
        netsim-r2 r2-a 00:00:5e:00:53:f2 203.0.113.2/24
}

# capture <scenario> <side> <ns> <interface>: starts tcpdump on an interface
# that is up. -U writes each packet at once, -s 0 keeps whole frames,
# nanosecond times like ours. tcpdump runs as root here, so it does not drop
# privileges.
capture() {
    local file=$output/router-linux-$1-$2.pcap
    ip netns exec "$3" tcpdump -i "$4" -U -s 0 --time-stamp-precision=nano \
        -w "$file" 2>"$file.log" &
    tcpdump_pids+=($!)
    tcpdump_files+=("$file")
    # tcpdump says "listening on" once it captures; before that, frames are lost.
    for _ in $(seq 50); do
        grep -q "listening on" "$file.log" 2>/dev/null && break
        sleep 0.1
    done
    grep -q "listening on" "$file.log" || { cat "$file.log" >&2; exit 1; }
}

finish_captures() {
    stop_captures
    for file in "${tcpdump_files[@]}"; do
        cat "$file.log" >&2
        rm -f "$file.log"
        echo "wrote $file"
    done
    tcpdump_files=()
}

# Runs ping from A, with its command and output in the report. ping fails when
# no reply comes, which is what most scenarios are about.
ping_from_a() {
    {
        echo "netsim-a\$ ping -n $*"
        ip netns exec netsim-a ping -n "$@" || true
    } >>"$report"
}

# scenario <name> <ping arguments>...: the captures on the two sides of one
# router. SCENARIO_B_GATEWAY=no leaves B without its default route.
scenario() {
    local name=$1
    shift
    router_topology
    # The capturing ends first, then the router's ends give the cables their
    # carrier, so the captures start from silence.
    up netsim-a veth-a
    up netsim-b veth-b
    capture "$name" a netsim-a veth-a
    capture "$name" b netsim-b veth-b
    up netsim-r1 r1-a
    up netsim-r1 r1-b
    ip -n netsim-a route add default via 192.0.2.254
    if [[ ${SCENARIO_B_GATEWAY:-yes} == yes ]]; then
        ip -n netsim-b route add default via 198.51.100.254
    fi
    sleep 1

    {
        echo
        echo "== $name"
        echo "netsim-r1\$ ip route"
        ip -n netsim-r1 route
        echo "netsim-b\$ ip route"
        ip -n netsim-b route
    } >>"$report"
    ping_from_a "$@"
    sleep 1

    finish_captures
    delete_namespaces
}

scenario ping -c 4 198.51.100.1
scenario ttl -c 4 -t 1 198.51.100.1
# A request too big to be quoted whole.
scenario ttl-big -c 1 -t 1 -s 1000 198.51.100.1
scenario noroute -c 4 203.0.113.9
# Three requests, all waiting when ARP gives up 3 seconds after the first: a
# fourth would be sent at that very moment, and which came first would differ
# from run to run.
scenario absent -c 3 198.51.100.99
scenario own -c 4 198.51.100.254
SCENARIO_B_GATEWAY=no scenario nogateway -c 4 -W 2 198.51.100.1

loop_topology
up netsim-a veth-a
up netsim-r1 r1-b
capture loop a netsim-a veth-a
capture loop m netsim-r1 r1-b
up netsim-r1 r1-a
up netsim-r2 r2-a
ip -n netsim-a route add default via 192.0.2.254
ip -n netsim-r1 route add 198.51.100.0/24 via 203.0.113.2
ip -n netsim-r2 route add 198.51.100.0/24 via 203.0.113.1
ip -n netsim-r2 route add 192.0.2.0/24 via 203.0.113.1
sleep 1
{
    echo
    echo "== loop"
    echo "netsim-r1\$ ip route"
    ip -n netsim-r1 route
    echo "netsim-r2\$ ip route"
    ip -n netsim-r2 route
} >>"$report"
ping_from_a -c 1 -W 2 198.51.100.1
sleep 1
finish_captures

# The settings that decide what the captures show.
{
    echo
    echo "== router settings (netsim-r1)"
    for name in ip_forward ip_default_ttl icmp_ratelimit icmp_ratemask icmp_msgs_per_sec \
        icmp_msgs_burst icmp_errors_use_inbound_ifaddr conf.all.send_redirects \
        conf.all.rp_filter conf.all.arp_ignore neigh.r1-b.retrans_time_ms \
        neigh.r1-b.mcast_solicit; do
        ip netns exec netsim-r1 sysctl "net.ipv4.$name"
    done
} >>"$report"
delete_namespaces

cat "$report"
