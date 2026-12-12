# 0007. Build protocols from the link layer up

- Status: Accepted
- Date: 2026-12-12
- Settles: the implementation order left open by [0004](0004-network-design-and-learning-tool.md)

## Context

Kurose and Ross teach top-down, from applications to links. 0004 left open whether the
simulator should be *built* in that order or from the link layer, whichever makes it testable
sooner.

- **Top-down:** follows the book, but a DNS or TCP exchange needs something underneath to
  carry it. Those lower layers would be fakes, thrown away later.
- **Link layer first (chosen):** every layer runs on the real one below it, and from the first
  milestone the output is a frame that can be compared with a real capture. The order is the
  reverse of the book's.

## Decision

Implement Ethernet, then ARP, IPv4 and ICMP, then switching, then routing. Version 1 stops
there ([roadmap](../roadmap.md)). Transport and application protocols come after version 1.

## Consequences

- No fake layers are written.
- Version 1 covers material from chapters 4 to 6 of the book, not its first chapters.
- Teaching material may still be presented top-down; this record is only about code order.
