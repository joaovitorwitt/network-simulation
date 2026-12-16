# Real Linux captures

Traffic from a real Linux network stack, which the tests compare with ours (ADR-0008). Every
file comes from network namespaces joined by virtual cables, never from a real interface, so
none holds personal traffic.

| File                  | Made by                     | Read by                                 |
|-----------------------|-----------------------------|-----------------------------------------|
| `ping-linux.pcap`     | `tools/capture/ping.sh`     | `tests/core/linux_capture_test.cpp`     |
| `bridge-linux-*.pcap` | `tools/capture/bridge.sh`   | `tests/core/linux_bridge_test.cpp`      |
| `bridge-linux.txt`    | `tools/capture/bridge.sh`   | `tests/core/linux_bridge_test.cpp`      |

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

## Making them again

Start the workflow by hand and commit the files it uploads (it runs both scripts):

```sh
gh workflow run capture.yml --ref <branch>
gh run download <run id> -n linux-captures -D <folder>
```

Or run the scripts on any Linux machine with root, WSL2 included:

```sh
sudo tools/capture/ping.sh tests/data/captures/ping-linux.pcap
sudo tools/capture/bridge.sh tests/data/captures
```

The identification, identifier, timestamps and checksums change on every run; the tests
compare those by rule, not by value. Update this file with the new date and versions.
