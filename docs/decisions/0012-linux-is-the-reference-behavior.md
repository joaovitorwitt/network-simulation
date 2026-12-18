# 0012. Linux is the reference where RFCs leave a choice

- Status: Accepted
- Date: 2026-12-12

## Context

RFCs leave many details open: the starting TTL, how much data a ping carries, what happens to a
packet that waits for ARP. Real systems differ, and "what Wireshark would show" needs one answer.
Windows and Cisco devices were considered. Windows is familiar to many students, and Cisco suits
certification, but neither can be inspected or captured automatically in CI as Linux can.

## Decision

Hosts and routers follow the RFCs, and follow **Linux** where the RFCs leave a choice:

- Starting TTL 64.
- `ping` sends 56 data bytes, one request per second.
- Packets waiting for an address resolution are queued, not dropped. RFC 1122 section 2.3.2.2
  says hosts SHOULD keep at least the latest one.
- An address is asked for three times, one second apart, before giving up.
- Echo requests set the don't-fragment flag (ping's socket does path MTU discovery); the
  echo replies the kernel makes do not. Found by comparing captures (#26).
- A router looks the route up before it checks the TTL, as Linux does (RFC 1812 does not
  order them): a packet with TTL 1 and no route counts as having no route.

`tests/core/linux_capture_test.cpp` checks these against a real Linux capture, and
`tests/core/linux_bridge_test.cpp` checks the switch against a Linux bridge, its 300-second
ageing time included (`tests/data/captures/`).

**Deliberate simplifications** in version 1, to be shown in the user guide:

- ARP entries expire after a fixed 60 seconds. Linux instead tracks whether a neighbor is
  reachable and re-checks it with unicast requests, so a real capture shows ARP requests a few
  seconds after a ping that ours does not.
- Switches flood multicast frames out of every port, like broadcast. Linux bridges snoop IGMP
  by default to send multicast only where it is wanted, and send IGMP reports of their own to do
  it; `tools/capture/bridge.sh` turns snooping off. Found by comparing captures (#68).
- The IP identification field is a counter per device. Linux chooses it differently.
- A router forwards a packet out of the interface it came in on without sending an ICMP
  redirect. Linux sends one by default (`send_redirects=1`); redirects are out of version 1.

New differences found by comparing captures are either fixed or added to this list.

## Consequences

- Students on Windows will see small differences from their own machine (32 data bytes, TTL 128).
- The first ping to a new address is slow instead of lost, unlike on many Cisco routers.
- The behavior can later become a per-device profile; version 1 has one.
