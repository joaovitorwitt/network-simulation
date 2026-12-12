# 0008. Packets are real bytes, checked against real captures

- Status: Accepted
- Date: 2026-12-12

## Context

0004 promises that a simulated wire matches what Wireshark would show. Packets could travel
between devices as structs (simple, but the byte layout would be produced only for display, and
could be wrong without anything failing) or as the bytes themselves.

## Decision

- **What travels on a link is a byte buffer**, starting at the Ethernet destination address.
  Each protocol has a struct for its header plus functions to write it to bytes and to parse it.
  A receiving device parses the bytes; it never sees the sender's structs.
- Multi-byte fields are in network byte order and are read and written byte by byte. Structs
  are never copied over packet memory: padding, alignment and byte order would make that
  differ between platforms.
- **Parsers treat every input as possibly malformed** and return an error value
  ([0006](0006-cpp20-c-like-subset-without-exceptions.md)).
- **Preamble, start delimiter, frame check sequence (FCS) and interframe gap are not in the
  buffer**, because captures normally do not show them. They do count for transmission time:
  24 extra bytes per frame (7 + 1 + 4 + 12).
- **Padding is in the buffer.** A payload shorter than 46 bytes is padded with zeros (RFC 894),
  so the shortest captured frame has 60 bytes. A capture taken on a real *sender* often shows
  42-byte ARP frames, because the network card pads after the capture point; our capture point
  is the wire.
- **Captures are written as classic pcap** with nanosecond timestamps (magic `0xA1B23C4D`),
  LINKTYPE_ETHERNET.

Three checks keep this honest, from milestone M2:

1. Examples and rules from the RFCs, as unit tests.
2. Captures made with Linux network namespaces by a script in the repository, committed as test
   data: parsing and rewriting each frame must give back the same bytes, and the sequence of
   messages must match ours. Fields that legitimately vary (IP identification, ICMP identifier,
   timestamps in ping data, checksums that depend on them) are compared by rule, not by value.
3. `tshark` in CI reads the files we export and must report no malformed packet or bad checksum.

## Consequences

- The inspector and the pcap export show exactly what devices exchanged.
- Serializing and parsing at every hop costs time; at version 1's scale this does not matter.
- Captures come from isolated namespaces, never from someone's real network, so no personal
  data enters the repository.
