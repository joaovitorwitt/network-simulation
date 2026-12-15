# Design file format

A design is the network a user draws in the editor: its devices, their addresses, the links
between them and where each device sits on the diagram (ADR-0010). It is saved as a JSON file
(usually `*.json`), which the editor opens and the CLI runs. The code is
`design/include/netsim/design/document_json.hpp` (`document_to_json`, `document_from_json`).

This page describes **format version 1**.

## Example

Two hosts on the subnet 192.168.1.0/24, joined by a 100 Mb/s cable; the laptop also knows a
default gateway. A test loads this exact text, so the example cannot fall out of date.

```json
{
  "format_version": 1,
  "next_device_id": 3,
  "next_link_id": 2,
  "devices": [
    {
      "id": 1,
      "kind": "host",
      "name": "laptop",
      "position": {
        "x": 40.0,
        "y": 120.0
      },
      "default_gateway": "192.168.1.1",
      "interfaces": [
        {
          "name": "eth0",
          "mac": "02:00:00:00:01:00",
          "ipv4": "192.168.1.10/24"
        }
      ]
    },
    {
      "id": 2,
      "kind": "host",
      "name": "server",
      "position": {
        "x": 300.0,
        "y": 120.0
      },
      "interfaces": [
        {
          "name": "eth0",
          "mac": "02:00:00:00:02:00",
          "ipv4": "192.168.1.20/24"
        }
      ]
    }
  ],
  "links": [
    {
      "id": 1,
      "a": {
        "device": 1,
        "interface": "eth0"
      },
      "b": {
        "device": 2,
        "interface": "eth0"
      },
      "speed_mbps": 100,
      "propagation_delay_ns": 500,
      "queue_capacity": 100
    }
  ]
}
```

## Fields

Ids are integers from 1 to 4294967295. Every field is required unless marked *optional*; an
optional field that is empty is left out of the file rather than written as `null`.

### The file

| Field | Type | Meaning |
|---|---|---|
| `format_version` | integer | Always `1`. Any other version is refused with a message naming it. |
| `next_device_id` | id | The id the next new device gets. Larger than every device id in the file. |
| `next_link_id` | id | The id the next new link gets. Larger than every link id in the file. |
| `devices` | array | The devices, in the order they were created. |
| `links` | array | The links, in the order they were created. |

The next ids exist because ids are never reused (ADR-0010): after device 2 is deleted, the
next device is still 3, so an old reference to device 2 can never point at a different device.

### A device

| Field | Type | Meaning |
|---|---|---|
| `id` | id | Unique among the devices. |
| `kind` | string | `"host"`. Switches (M3) and routers (M4) will add kinds. |
| `name` | string | Shown to people. Any UTF-8 text. |
| `position` | object | `x` and `y`: where the device is drawn, in diagram units, y growing down. |
| `default_gateway` | string | *Optional.* An IPv4 address, such as `"192.168.1.1"`. |
| `interfaces` | array | The device's network interfaces, in order (the first is index 0). |

### An interface

| Field | Type | Meaning |
|---|---|---|
| `name` | string | Such as `"eth0"`. Unique within its device, because links name interfaces by name. |
| `mac` | string | The MAC address: six pairs of hexadecimal digits, such as `"02:00:00:00:01:00"`. |
| `ipv4` | string | *Optional.* The address and its prefix length, such as `"192.168.1.10/24"`. |

### A link

| Field | Type | Meaning |
|---|---|---|
| `id` | id | Unique among the links. |
| `a`, `b` | object | The two ends. `device`: a device id; `interface`: the name of one of its interfaces. |
| `speed_mbps` | integer | `10`, `100` or `1000` (megabits per second). |
| `propagation_delay_ns` | integer | How long a bit takes to cross the cable, in nanoseconds (0 to 1000000000, one second). |
| `queue_capacity` | integer | How many frames may wait to be sent at each end (0 to 4294967295). |

## Reading a file

A design file is **untrusted input**: it may have been edited by hand, cut short, or come from
someone else. The reader checks everything and stops at the first problem, with the file name
and the place of the value:

```text
lab.json: line 7, column 12: unexpected character
lab.json: format_version: version 2 is not supported (this program reads version 1)
lab.json: links[0].b.device: no device has id 99
lab.json: devices[0].interfaces[0].ipv4: invalid IPv4 prefix "10.0.0.300/24": ...
```

It refuses what a design cannot hold: text that is not JSON, another version, missing, unknown
or repeated fields, values of the wrong type or out of range, an id used twice, next ids that
are not larger than every id, and a link end naming a device or interface that does not exist.

It **accepts** a network with mistakes in it, such as two interfaces with the same MAC address
or a link with both ends on one device. Those are problems of the network, not of the file: the
editor opens it and shows each problem (`validate` in `core/include/netsim/network_config.hpp`),
so the user can fix it.

The reader also accepts `//` and `/* */` comments and a comma after the last element, which
help when editing by hand; the writer never produces them, so saving a file drops its comments.

## Writing a file

The same design always gives the same text, byte for byte: fields in the order above, devices
and links in the order of their lists, two-space indentation, a newline at the end, and
positions with the fewest digits that read back as the same value. A design kept in git then
shows only what really changed between two commits.

Before a file is written, the text is read back and must give the same design, so every file
the program writes can be opened again.
