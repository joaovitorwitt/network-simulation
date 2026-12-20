# Roadmap: version 1

Scope and order of work for version 1, approved on 2026-12-12. The reasons behind the
technical choices are in [decisions/](decisions/README.md), records 0007 to 0014. Work is
tracked in GitHub: one milestone per stage below.

## Version 1 in one sentence

An editor, in the browser or on the desktop, where a student builds a small IPv4 network out of hosts, switches and
routers, sends a ping, and inspects every frame byte by byte, as in Wireshark.

## The scenario it must support

1. The student builds `PC-A — switch — router — switch — PC-B` with two subnets, and forgets
   to set PC-B's default gateway.
2. The ping from PC-A fails. The capture shows the echo request reaching PC-B and no reply
   leaving it.
3. The student sets the gateway and the ping works.
4. They compare the same packet before and after the router: the MAC addresses change, the IP
   addresses do not, the TTL goes from 64 to 63 and the header checksum changes with it.
5. They save the design and open the exported capture in Wireshark.

## What is in

| Area | Version 1 |
|---|---|
| Protocols | Ethernet II, ARP, IPv4, ICMP (echo, time exceeded, destination unreachable) |
| Devices | Host, learning switch, router with static routes |
| Links | Full-duplex point-to-point cable with bandwidth (10, 100 or 1000 Mb/s), propagation delay and a finite output queue |
| Editor | Create, move, connect and delete; properties; pan and zoom; undo and redo; configuration warnings; separate Edit and Run modes |
| Inspection | Frame list, fields by layer, bytes, ARP/MAC/routing tables, pcap export |
| Files | Save and open designs as versioned JSON |
| Command line | Run a design, ping, and write a pcap without the editor |
| Platforms | Web (how version 1 is published), Linux download, desktop builds for development |
| Language | English interface |

## What is out, and why

| Left out | Reason |
|---|---|
| TCP, UDP, DNS, HTTP | They need everything above to work first; TCP alone is close to a version of its own |
| DHCP | Configuring addresses by hand teaches more at this stage, and DHCP needs UDP |
| IPv6, VLAN, STP, NAT, OSPF, BGP, Wi-Fi | They widen the tool without changing the scenario |
| IP fragmentation | Every link has an MTU of 1500 and ping payloads are limited to fit |
| Hubs, firewalls, access points | Not needed by the scenario |
| Windows zip | An unsigned program is likely to be blocked; the web editor replaces it ([0014](decisions/0014-version-1-ships-as-a-web-editor.md)) |
| Editing while the simulation runs | Every edit would become a special case ([0009](decisions/0009-discrete-event-simulation-model.md)) |
| Advanced capture filters | Wireshark already does this with the exported pcap |
| Importing Packet Tracer or GNS3 files | Much work for little use now |
| Guided exercises, subprojects, printing | Only worth it once the base exists |

## Milestones

Each one ends in something to run and see.

| | Milestone | What you run and see |
|---|---|---|
| **M1** | A frame crosses a cable | In the editor: create two hosts, connect them, run, and watch an Ethernet frame travel |
| **M2** | Ping between two hosts | ARP and ping on one cable; inspect every byte; save and open; export a pcap from the editor and the terminal |
| **M3** | Local network | A switch learning MAC addresses; queues and losses; live tables; undo and redo |
| **M4** | Two subnets | The full scenario above, and a routing loop that ends when the TTL expires |
| **M5** | Version 1 ready | The editor at a public address, with example designs, clear warnings and a short guide |

M4 is done in code (2026-12-19): the scenario and the routing loop run in CI
(`tests/design/scenario_test.cpp`); what must be seen in the editor is checked by the owner
(#47).

M1 to M5 have detailed issues (M4 in the order given in #34, M5 in the order given in #35).

## Risks

| Risk | How the plan reduces it |
|---|---|
| Realism that only looks right | From M2, CI compares our bytes with captures made on Linux and reads our pcap files with `tshark` |
| Editor and core do not fit together | M1 connects them end to end, with one frame |
| Scope grows | New ideas go to the "out" table first |
| A switching loop freezes the program | Without STP a broadcast storm is the realistic result; finite queues and an event budget pause the run with a warning |
| Windows blocks freshly built programs (Smart App Control) | Development runs on WSL2; version 1 is published as a web page |
| The graphics do not port to the browser | It is the first issue of M5, so a problem shows early |
| Nothing on screen is tested automatically | Logic stays out of drawing code and has tests; what must be seen is checked by the owner |
