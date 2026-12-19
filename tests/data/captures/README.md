# Real Linux captures

Traffic from a real Linux network stack, which the tests compare with ours (ADR-0008). Every
file comes from network namespaces joined by virtual cables, never from a real interface, so
none holds personal traffic.

| File                  | Made by                     | Read by                                 |
|-----------------------|-----------------------------|-----------------------------------------|
| `ping-linux.pcap`     | `tools/capture/ping.sh`     | `tests/core/linux_capture_test.cpp`     |
| `bridge-linux-*.pcap` | `tools/capture/bridge.sh`   | `tests/core/linux_bridge_test.cpp`      |
| `bridge-linux.txt`    | `tools/capture/bridge.sh`   | `tests/core/linux_bridge_test.cpp`      |
| `router-linux-*.pcap` | `tools/capture/router.sh`   | `tests/core/linux_router_test.cpp`      |
| `router-linux.txt`    | `tools/capture/router.sh`   | (for readers)                           |

## ping-linux.pcap

Host A (`00:00:5e:00:53:01`, `192.0.2.1/24`) runs `ping -c 4 192.0.2.2` to host B
(`00:00:5e:00:53:02`, `192.0.2.2/24`), captured on A's side of the cable. 12 frames:

| Frames | What                                                                  |
|--------|-----------------------------------------------------------------------|
| 1-2    | A asks for B's MAC address (broadcast ARP request), B replies         |
| 3-10   | 4 echo requests (DF set) and their 4 replies (DF not set)             |
| 11-12  | B checks A is still there: a unicast ARP request and A's reply (ADR-0012) |

Made on 2026-12-14: Ubuntu 24.04.5 LTS (GitHub Actions runner `ubuntu-24.04`), kernel
`7.0.0-1020-azure`, `ping` from iputils 20240117, tcpdump 4.99.4.

## bridge-linux-a.pcap, -b, -c and bridge-linux.txt

Three hosts on a Linux bridge `br0` (a software switch, `00:00:5e:00:53:10`), one cable each:

| Host | MAC                 | IPv4           | Bridge port (its MAC)        |
|------|---------------------|----------------|------------------------------|
| A    | `00:00:5e:00:53:01` | `192.0.2.1/24` | `sw-a` (`00:00:5e:00:53:11`) |
| B    | `00:00:5e:00:53:02` | `192.0.2.2/24` | `sw-b` (`00:00:5e:00:53:12`) |
| C    | `00:00:5e:00:53:03` | `192.0.2.3/24` | `sw-c` (`00:00:5e:00:53:13`) |

A runs `ping -c 4 192.0.2.2`, captured on each host's side of its cable at the same time:

| File                  | Frames | What                                                   |
|-----------------------|--------|--------------------------------------------------------|
| `bridge-linux-a.pcap` | 12     | the same 12 frames as `ping-linux.pcap`                |
| `bridge-linux-b.pcap` | 12     | the same 12 frames, seen from B's side                  |
| `bridge-linux-c.pcap` | 1      | only the broadcast ARP request: once the bridge has learned where A and B are, it sends their frames to their ports alone |

The bridge runs without STP (the default) and without multicast snooping (on by default: it
makes the bridge send IGMP reports of its own, which a plain switch, and ours, never does;
ADR-0012). `bridge-linux.txt` holds the bridge's settings and its table 10 seconds after the
ping. From `ip -d link show br0`: `ageing_time 30000`, in hundredths of a second, so 300
seconds, as ours. From `bridge fdb show br br0`, the two addresses it learned (the other
lines are its own addresses, marked `permanent`):

```
00:00:5e:00:53:01 dev sw-a master br0
00:00:5e:00:53:02 dev sw-b master br0
```

C never sent a frame, so the bridge never learned where it is.

Made on 2026-12-16: Ubuntu 24.04.5 LTS (GitHub Actions runner `ubuntu-24.04`), kernel
`7.0.0-1020-azure`, `ping` from iputils 20240117, tcpdump 4.99.4, iproute2 6.1.0.

## router-linux-*.pcap and router-linux.txt

A Linux router `r1` between two subnets, captured on both of its sides at the same time:

| Device | Interface | MAC                 | IPv4                |
|--------|-----------|---------------------|---------------------|
| PC-A   | `veth-a`  | `00:00:5e:00:53:01` | `192.0.2.1/24`      |
| r1     | `r1-a`    | `00:00:5e:00:53:f0` | `192.0.2.254/24`    |
| r1     | `r1-b`    | `00:00:5e:00:53:f1` | `198.51.100.254/24` |
| PC-B   | `veth-b`  | `00:00:5e:00:53:02` | `198.51.100.1/24`   |

In the loop, `r1-b` is `203.0.113.1/24` instead, joined to a second router `r2`
(`00:00:5e:00:53:f2`, `203.0.113.2/24`), and each router sends `198.51.100.0/24` to the other.

Each file is `router-linux-<scenario>-<side>.pcap`; side `a` is PC-A's end of its cable, `b`
PC-B's, `m` r1's end of the cable to r2. PC-A runs one ping per scenario:

| Scenario    | `ping` from PC-A            | What Linux does                                        |
|-------------|-----------------------------|--------------------------------------------------------|
| `ping`      | `-c 4 198.51.100.1`         | forwards both ways: TTL 63, new MAC addresses          |
| `ttl`       | `-c 4 -t 1 198.51.100.1`    | time exceeded from `192.0.2.254`, one per request      |
| `ttl-big`   | `-c 1 -t 1 -s 1000 ...`     | the same, quoting only 548 bytes: 576 in all           |
| `noroute`   | `-c 4 203.0.113.9`          | network unreachable, one per request                   |
| `absent`    | `-c 3 198.51.100.99`        | ARP asks 3 times, 1 s apart; then 3 host unreachables  |
| `own`       | `-c 4 198.51.100.254`       | r1 answers for its far address itself, TTL 64          |
| `nogateway` | `-c 4 -W 2 198.51.100.1`    | requests reach PC-B, which has no route back           |
| `loop`      | `-c 1 -W 2 198.51.100.1`    | 63 forwards, then time exceeded from `203.0.113.2`     |

The errors leave with TTL 64, type of service `0xc0` and DF clear. Linux's rate limit does not
show: the errors come one a second, or three at once, within its burst, and every request gets
one. The routers send no ICMP redirects (`send_redirects=0`), since version 1 has none
(ADR-0012). `router-linux.txt` holds each scenario's commands, routes and ping output, and the
router's settings.

Made on 2026-12-19: Ubuntu 24.04.5 LTS (GitHub Actions runner `ubuntu-24.04`), kernel
`7.0.0-1020-azure`, `ping` from iputils 20240117, tcpdump 4.99.4, iproute2 6.1.0.

## Making them again

Start the workflow by hand and commit the files it uploads (it runs every script):

```sh
gh workflow run capture.yml --ref <branch>
gh run download <run id> -n linux-captures -D <folder>
```

Or run the scripts on any Linux machine with root, WSL2 included:

```sh
sudo tools/capture/ping.sh tests/data/captures/ping-linux.pcap
sudo tools/capture/bridge.sh tests/data/captures
sudo tools/capture/router.sh tests/data/captures
```

The identification, identifier, timestamps and checksums change on every run; the tests
compare those by rule, not by value. Update this file with the new date and versions.
