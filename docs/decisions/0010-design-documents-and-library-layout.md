# 0010. Design documents and library layout

- Status: Accepted
- Date: 2026-12-12

## Context

The editor and the CLI both need to open a design file, but the core may not depend on the
engine ([0001](0001-separate-core-from-presentation.md)), where the JSON code lives. The core also
needs error values ([0006](0006-cpp20-c-like-subset-without-exceptions.md)), and the engine's
`Result` is equally out of reach.

## Decision

| Target | Folder | Contents | May depend on |
|---|---|---|---|
| `netsim::core` | `core/` | Protocols, devices, simulation, capture, pcap bytes, and the plain structs that describe a network (`NetworkConfig`) | standard library only |
| `netsim::design` | `design/` | The document: a `NetworkConfig` plus what only a diagram needs (positions); edit operations | `netsim::core` |
| `netsim::design_json` | `design/` | JSON reading and writing of the document (design files, docs/design-format.md) | `netsim::design`, `engine::core`, `engine::data` |
| `netsim_cli` | `apps/cli/` | Terminal front end | `netsim::core`, `netsim::design` |
| `netsim_designer` | `apps/designer/` | The editor | everything above and the engine |

- The core gets its own small `netsim::Result<T>` and `netsim::Error`, with the same shape as the
  engine's. Its assertion macro is `NETSIM_CORE_ASSERT`, because `NETSIM_ASSERT` belongs to the
  engine and both may be included in one file.
- Devices and links have **stable integer ids** that are never reused within a document. Nothing
  refers to a device by pointer or by position in a list.
- Design files are JSON with a `format_version` number. A file with an unknown version is
  rejected with a clear message.
- The core never touches files: it produces and consumes bytes, and the callers read and write.

## Consequences

- About a hundred lines of error handling exist twice. This is the price of a core with no
  dependencies.
- `netsim::design` is testable without a window, so editor logic belongs there.
- The CLI now needs `engine::data` (yyjson). A build without it still has the core, the document and their tests: the JSON code is a library of its own, `netsim::design_json`, left out when `NETSIM_BUILD_DATA` is off (#28).
