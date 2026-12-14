# Real Linux captures

Traffic from a real Linux network stack, which `tests/core/linux_capture_test.cpp` compares
with ours (ADR-0008). Every file comes from two network namespaces joined by a virtual cable,
never from a real interface, so none holds personal traffic.

## ping-linux.pcap

Host A (`00:00:5e:00:53:01`, `192.0.2.1/24`) runs `ping -c 4 192.0.2.2` to host B
(`00:00:5e:00:53:02`, `192.0.2.2/24`), captured on A's side of the cable. 12 frames:

| Frames | What                                                                  |
|--------|-----------------------------------------------------------------------|
| 1-2    | A asks for B's MAC address (broadcast ARP request), B replies         |
| 3-10   | 4 echo requests (DF set) and their 4 replies (DF not set)             |
| 11-12  | B checks A is still there: a unicast ARP request and A's reply (ADR-0012) |

Made with `tools/capture/ping.sh` by the "Linux capture" workflow
(`.github/workflows/capture.yml`):

- Date: 2026-12-14
- Ubuntu 24.04.5 LTS (GitHub Actions runner `ubuntu-24.04`), kernel `7.0.0-1020-azure`
- `ping` from iputils 20240117, tcpdump 4.99.4

## Making them again

Start the workflow by hand and commit the file it uploads:

```sh
gh workflow run capture.yml --ref <branch>
gh run download <run id> -n linux-captures -D tests/data/captures
```

Or run the script on any Linux machine with root, WSL2 included:

```sh
sudo tools/capture/ping.sh tests/data/captures/ping-linux.pcap
```

The identification, identifier, timestamps and checksums change on every run; the tests
compare those by rule, not by value. Update this file with the new date and versions.
