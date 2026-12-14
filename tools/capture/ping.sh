#!/usr/bin/env bash
# Captures a real Linux ping between two hosts, for the tests that compare our
# bytes with reality (tests/core/linux_capture_test.cpp, ADR-0008):
#
#     sudo tools/capture/ping.sh <output.pcap>
#
#     netsim-a  veth-a 00:00:5e:00:53:01  192.0.2.1/24
#        |      (one virtual cable: a veth pair)
#     netsim-b  veth-b 00:00:5e:00:53:02  192.0.2.2/24
#
# The two hosts are network namespaces: each has its own interfaces, addresses,
# ARP cache and routes, but they share this machine's kernel. Nothing here
# touches a real interface, so the capture never holds personal traffic.
# tcpdump listens on host A's side of the cable; A pings B 4 times.
#
# Needs root (namespaces), iproute2, tcpdump and iputils ping. Runs in the
# "Linux capture" workflow (.github/workflows/capture.yml) and in WSL2.

set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "usage: sudo $0 <output.pcap>" >&2
    exit 2
fi
output=$1
if [[ $(id -u) -ne 0 ]]; then
    echo "$0: needs root, to create network namespaces" >&2
    exit 1
fi

ns_a=netsim-a
ns_b=netsim-b
tcpdump_pid=

# Runs on every exit, failures included: stops the capture and deletes the
# namespaces (which deletes the veth pair with them).
cleanup() {
    if [[ -n $tcpdump_pid ]]; then
        kill "$tcpdump_pid" 2>/dev/null || true
        wait "$tcpdump_pid" 2>/dev/null || true
    fi
    ip netns delete "$ns_a" 2>/dev/null || true
    ip netns delete "$ns_b" 2>/dev/null || true
}
trap cleanup EXIT

ip netns add "$ns_a"
ip netns add "$ns_b"
# One cable: veth-a in A, veth-b in B. Created already inside the namespaces.
ip link add veth-a netns "$ns_a" type veth peer name veth-b netns "$ns_b"

# Configures one host: no IPv6 (it would add router and neighbor
# solicitations that have nothing to do with the test), fixed documentation
# addresses (RFC 9542 MACs, RFC 5737 IPv4).
setup_host() {
    local ns=$1 interface=$2 mac=$3 prefix=$4
    ip netns exec "$ns" sysctl -q -w net.ipv6.conf.all.disable_ipv6=1
    ip netns exec "$ns" sysctl -q -w net.ipv6.conf.default.disable_ipv6=1
    ip -n "$ns" link set "$interface" address "$mac"
    ip -n "$ns" address add "$prefix" dev "$interface"
    ip -n "$ns" link set lo up
}
setup_host "$ns_a" veth-a 00:00:5e:00:53:01 192.0.2.1/24
setup_host "$ns_b" veth-b 00:00:5e:00:53:02 192.0.2.2/24

# tcpdump needs its interface up. With the other end still down, the cable
# has no carrier and nothing crosses it yet.
ip -n "$ns_a" link set veth-a up

# -U writes each packet at once, -s 0 keeps whole frames, nanosecond times
# like ours. tcpdump runs as root here, so it does not drop privileges.
ip netns exec "$ns_a" tcpdump -i veth-a -U -s 0 --time-stamp-precision=nano \
    -w "$output" 2>"$output.log" &
tcpdump_pid=$!
# tcpdump says "listening on" once it captures; before that, frames are lost.
for _ in $(seq 50); do
    grep -q "listening on" "$output.log" 2>/dev/null && break
    sleep 0.1
done
grep -q "listening on" "$output.log" || { cat "$output.log" >&2; exit 1; }

# The cable gets its carrier only now, so the capture starts from silence.
ip -n "$ns_b" link set veth-b up
sleep 1

ip netns exec "$ns_a" ping -c 4 192.0.2.2
# Linux re-checks the neighbors it learned a few seconds later, with unicast
# ARP requests (ADR-0012): wait long enough to capture them too.
sleep 10

kill "$tcpdump_pid"
wait "$tcpdump_pid" || true
tcpdump_pid=
cat "$output.log" >&2
rm -f "$output.log"
echo "wrote $output"
