#!/usr/bin/env bash
# Captures a real Linux ping across a bridge (a software switch), for the
# tests that compare our switch with a real one
# (tests/core/linux_bridge_test.cpp, ADR-0008):
#
#     sudo tools/capture/bridge.sh <output folder>
#
#     netsim-a  veth-a 00:00:5e:00:53:01  192.0.2.1/24
#     netsim-b  veth-b 00:00:5e:00:53:02  192.0.2.2/24
#     netsim-c  veth-c 00:00:5e:00:53:03  192.0.2.3/24
#        |      (three virtual cables: veth pairs)
#     netsim-sw br0 00:00:5e:00:53:10, ports sw-a sw-b sw-c (:11 :12 :13)
#
# Each host is a network namespace with one cable to the namespace netsim-sw,
# where the bridge br0 joins the three cables. Nothing here touches a real
# interface, so the captures never hold personal traffic. tcpdump listens on
# each host's side of its cable at the same time; A pings B 4 times. Writes
# to the folder:
#
#     bridge-linux-a.pcap   what A's cable carried
#     bridge-linux-b.pcap   what B's cable carried
#     bridge-linux-c.pcap   what C's cable carried
#     bridge-linux.txt      the bridge's settings and its table after the ping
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

hosts=(a b c)
ns_sw=netsim-sw
tcpdump_pids=()

# Runs on every exit, failures included: stops the captures and deletes the
# namespaces (which deletes the veth pairs and the bridge with them).
cleanup() {
    for pid in "${tcpdump_pids[@]}"; do
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    done
    for host in "${hosts[@]}"; do
        ip netns delete "netsim-$host" 2>/dev/null || true
    done
    ip netns delete "$ns_sw" 2>/dev/null || true
}
trap cleanup EXIT

# No IPv6 anywhere: it would add router and neighbor solicitations that have
# nothing to do with the test. "default" covers the interfaces made later.
disable_ipv6() {
    ip netns exec "$1" sysctl -q -w net.ipv6.conf.all.disable_ipv6=1
    ip netns exec "$1" sysctl -q -w net.ipv6.conf.default.disable_ipv6=1
}

ip netns add "$ns_sw"
disable_ipv6 "$ns_sw"
# The bridge, as a plain unmanaged switch that never sends frames of its own.
# STP is off by default ("stp_state 0"), so a port forwards as soon as its
# cable has a carrier. Multicast snooping is on by default: it makes the bridge
# send IGMP reports (it joins 224.0.0.106, RFC 4286) and decide where multicast
# goes, which our switch does not do (it floods multicast), so it is turned off.
ip -n "$ns_sw" link add br0 address 00:00:5e:00:53:10 type bridge mcast_snooping 0
ip -n "$ns_sw" link set lo up

# Configures one host and its cable to the bridge, with fixed documentation
# addresses (RFC 9542 MACs, RFC 5737 IPv4). The bridge side gets a fixed MAC
# too, so its table is the same on every run.
index=1
for host in "${hosts[@]}"; do
    ns=netsim-$host
    ip netns add "$ns"
    disable_ipv6 "$ns"
    ip link add "veth-$host" netns "$ns" type veth peer name "sw-$host" netns "$ns_sw"
    ip -n "$ns" link set "veth-$host" address "00:00:5e:00:53:0$index"
    ip -n "$ns" address add "192.0.2.$index/24" dev "veth-$host"
    ip -n "$ns" link set lo up
    ip -n "$ns_sw" link set "sw-$host" address "00:00:5e:00:53:1$index"
    ip -n "$ns_sw" link set "sw-$host" master br0
    index=$((index + 1))
done

# tcpdump needs its interface up. With the bridge side still down, the cables
# have no carrier and nothing crosses them yet.
for host in "${hosts[@]}"; do
    ip -n "netsim-$host" link set "veth-$host" up
done

# -U writes each packet at once, -s 0 keeps whole frames, nanosecond times
# like ours. tcpdump runs as root here, so it does not drop privileges.
for host in "${hosts[@]}"; do
    file=$output/bridge-linux-$host.pcap
    ip netns exec "netsim-$host" tcpdump -i "veth-$host" -U -s 0 \
        --time-stamp-precision=nano -w "$file" 2>"$file.log" &
    tcpdump_pids+=($!)
done
# tcpdump says "listening on" once it captures; before that, frames are lost.
for host in "${hosts[@]}"; do
    log=$output/bridge-linux-$host.pcap.log
    for _ in $(seq 50); do
        grep -q "listening on" "$log" 2>/dev/null && break
        sleep 0.1
    done
    grep -q "listening on" "$log" || { cat "$log" >&2; exit 1; }
done

# The cables get their carrier only now, so the captures start from silence.
ip -n "$ns_sw" link set br0 up
for host in "${hosts[@]}"; do
    ip -n "$ns_sw" link set "sw-$host" up
done
# Pings only once every port forwards: a port that is still coming up would
# drop the first frames.
forwarding=no
for _ in $(seq 50); do
    if [[ $(ip -n "$ns_sw" -br link show master br0 | wc -l) -eq 3 &&
          $(ip netns exec "$ns_sw" bridge link show | grep -c "state forwarding") -eq 3 ]]; then
        forwarding=yes
        break
    fi
    sleep 0.1
done
ip netns exec "$ns_sw" bridge link show
[[ $forwarding == yes ]] || { echo "$0: the bridge ports never forwarded" >&2; exit 1; }
sleep 1

ip netns exec netsim-a ping -c 4 192.0.2.2
# Linux re-checks the neighbors it learned a few seconds later, with unicast
# ARP requests (ADR-0012): wait long enough to capture them too.
sleep 10

# The bridge's settings and its table, for the tests (the ageing time) and the
# README. -d shows the bridge's details, ageing_time among them, in hundredths
# of a second.
{
    echo "\$ ip -d link show br0"
    ip -n "$ns_sw" -d link show br0
    echo "\$ bridge fdb show br br0"
    ip netns exec "$ns_sw" bridge fdb show br br0
} >"$output/bridge-linux.txt"
cat "$output/bridge-linux.txt"

for pid in "${tcpdump_pids[@]}"; do
    kill "$pid"
    wait "$pid" || true
done
tcpdump_pids=()
for host in "${hosts[@]}"; do
    file=$output/bridge-linux-$host.pcap
    cat "$file.log" >&2
    rm -f "$file.log"
    echo "wrote $file"
done
