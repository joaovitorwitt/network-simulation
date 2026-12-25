# User guide

This guide takes you through `netsim-designer`, the graphical editor, from an empty window to
a network you built, ran, pinged and inspected frame by frame. It needs no knowledge of the
source code. It follows one scenario from start to end:

1. Build `PC-A -- switch -- router -- switch -- PC-B`, two subnets, and forget PC-B's gateway.
2. Ping PC-B from PC-A: it fails. Find out why by looking at the frames.
3. Set the gateway: the ping works.
4. Follow the packet through the router and compare it before and after.
5. Save the design and export a capture for Wireshark.

If you want to skip the building, **File > Examples > The forgotten gateway** opens this very
network; start at "Run it" below.

The version in the release archive is an early one: expect rough edges. Where the editor
behaves differently from a real Linux machine on purpose, that is listed at the end
([What differs from a real network](#what-differs-from-a-real-network)).

## Starting the editor

Unpack the whole release archive and start `netsim-designer` (`netsim-designer.exe` on Windows)
from the unpacked folder. `README.txt` in the archive says what Windows may warn about on the
first run, and which libraries Linux needs. Keep the `assets/` and `examples/` folders next to
the program: the editor reads its fonts and its example designs from them.

This guide is also in the archive as `docs/guide.md`, and the editor opens it from
**Help > User guide** (or from the web, with **Help > User guide on the web**).

## The window

The window has five panels, which you can drag, dock and resize. **View > Reset layout** puts
them back where they started.

| Panel | What it is for |
|---|---|
| **Diagram** (top left) | The network. The run controls are on top, then the tools, then the drawing. |
| **Properties** (right) | The settings of what is selected: a host, a switch, a router or a cable. During a run it also shows what the device knows: an ARP cache, a MAC table, a routing table. |
| **Problems** | What is wrong with the design, with a **Warning** or **Error** label. A click on a line selects the device or cable it is about. |
| **Frames** (bottom left) | During a run: every frame sent, and the inside of the selected one. |
| **Ping** | During a run: a terminal-like panel to ping from a host. |

The menus are **File** (new, open, examples, save, export), **Edit** (undo and redo),
**View** (reset layout) and **Help**. The status bar at the bottom says what the last action
did, and why it failed when it failed.

The editor has two modes. In **edit mode** you change the design. After you press **Run** it
is in **run mode**: the design is frozen, time passes in the simulation, and you can look at
everything. **Stop** goes back to editing, with the design exactly as it was. Stopping throws
the run's frames away, so export a capture first if you want to keep it.

### Moving around the drawing

- Roll the mouse wheel to zoom (the zoom shows in the toolbar).
- Drag with the middle button, or hold Space and drag with the left button, to pan.
- Devices snap to a grid when you place or drag them.

## Building the network

The tools are in the toolbar of the Diagram panel: **Select**, **Host**, **Switch**, **Router**
and **Cable**.

1. Choose **Host** and click on the canvas to place a host. It is named `PC-1` and has one
   interface, `eth0`. Place a second one far to the right (`PC-2`).
2. Choose **Switch** and click to place a switch between them (`SW-1`, 8 ports), and again for
   a second one.
3. Choose **Router** and click between the two switches (`R-1`, with two interfaces `eth0` and
   `eth1`).
4. Choose **Cable**. Click a device, then another device, to connect them. If a device has
   several free ports (a switch, a router), a small menu asks which one; a router's menu shows
   each interface with its address. Escape cancels a half-made cable. Connect
   host - switch - router - switch - host, in that order. A host takes one cable.
5. Choose **Select**. Click a device to select it, and drag it to move it. A selected device or
   cable is removed with the **Delete** key.

Every change can be undone with **Edit > Undo** (Ctrl+Z) and redone with **Redo** (Ctrl+Y).
A drag counts as one step.

### Setting names and addresses

Select a device and edit its settings in the **Properties** panel. A text field takes effect
when you press Enter or click elsewhere; Escape drops what you typed.

For the scenario, set:

| Device | Setting | Value |
|---|---|---|
| PC-A (first host) | Address | `192.0.2.10/24` |
| PC-A | Gateway | `192.0.2.1` |
| R-1 | eth0 address | `192.0.2.1/24` |
| R-1 | eth1 address | `198.51.100.1/24` |
| PC-B (second host) | Address | `198.51.100.10/24` |
| PC-B | Gateway | *leave empty: this is the mistake* |

Rename the two hosts to `PC-A` and `PC-B` (select one and edit **Name**), as in the table. Addresses are written with their
prefix length (`/24`). The router's two subnets need no routes: a router knows the subnets of
its own interfaces. For other destinations you add **Static routes** in the router's settings:
a destination (`0.0.0.0/0` is the default route) and a next hop. A switch has no address.

Other settings: select a cable to change its speed (10, 100 or 1000 Mb/s), its propagation
delay (such as `5 us`) and the size of its queue; select a router to change how many
interfaces it has (2 to 16) or a switch for its number of ports (2 to 48).

### The Problems panel

While you edit, the **Problems** panel lists what looks wrong. There are two kinds:

- An **Error** stops the run: pressing **Run** shows the list and selects the first culprit.
  Examples: a device without a name, two interfaces with the same MAC address, an address that
  is a subnet's broadcast address, an IP address on a switch.
- A **Warning** does not stop the run, because the network may be wrong on purpose (to see what
  happens). Examples: two interfaces with the same IP address, a gateway that is not on the
  host's own subnet, two devices with the same name, a router interface without an address,
  a loop of switches (which makes a broadcast storm: there is no spanning tree), two directly
  connected interfaces on different subnets, a route whose next hop nothing has.

A host without a default gateway gets **no** warning: it is a perfectly valid host that can
only talk to its own subnet. That is why forgetting PC-B's gateway is a mistake you have to
find by looking at the traffic.

## Run it

Press **Run**. The tools turn grey (the design is frozen) and the toolbar adds a legend for
the colors on the cables: each frame in transit is drawn on its cable; **flooded**
frames are those a switch copied to every other port; **queue** shows frames waiting for a
busy sender; **dropped** marks a frame lost because a queue was full.

The run controls:

- **Pause** / **Play**: stops and resumes the clock.
- **Step**: processes the next single event.
- **Next frame**: skips ahead to the moment the next frame is sent, then pauses. This is the
  easiest way to follow a ping frame by frame.
- **Speed**: how much simulated time passes per real second, on a logarithmic slider. A run
  starts at 1 microsecond per second, slow enough to watch one frame cross a cable (a frame
  takes a few microseconds to cross one). The far end of the slider is "real time". The
  simulated time is shown as `t = ... s`. A ping sends one request per simulated second, so
  raise the speed to see it finish, or use **Next frame**.
- **Send a test frame from ... to ...**: sends a bare Ethernet frame between two hosts, without
  IP. Mostly useful to watch a switch.

Nothing happens in the network until you make something happen: hosts and routers send frames
only when asked.

### Ping

In the **Ping** panel choose the host to ping **from**, type the destination address (or pick
a host from the arrow beside the field, which fills its address in) and press **Ping**. It
sends four echo requests, one second of simulated time apart, and prints what Linux's `ping`
prints, with 56 data bytes.

For the scenario, ping `198.51.100.10` from PC-A. Press **Next frame** repeatedly, or let it
play. The first frames are ARP: PC-A asks who has `192.0.2.1` (the gateway; the destination is
on another subnet, so the host sends the packet to its gateway). Then the echo request goes
out. When the four requests are done the statistics say **0 received**: the ping failed.

## Looking at the frames

Every frame sent on any cable appears in the **Frames** panel, one row each: number, time,
sender, receiver, protocol, length, a one-line summary, and the outcome (delivered, or why it
was dropped). Select a row and the panel splits into two parts:

- on the left, the frame as a tree of **fields**, layer by layer: Ethernet II, then ARP or
  IPv4, then ICMP;
- on the right, its **bytes**, in hexadecimal and ASCII.

The two are linked. Click a field and its bytes are highlighted; click a byte and the field it
belongs to is selected; hover a byte for the name of its field. The selected frame's cable is
selected in the diagram, too. A frame that was dropped is shown in another color: hover its row, or read the line above the
fields, for the reason.

Select a cable in the diagram and press **Show only the frames on ...** in the Frames panel to
filter the list to that cable. **Show all** removes the filter.

### Why did the ping fail?

Scroll the frame list to the end of the first request. You will see the echo request go
`PC-A -> SW-1`, `SW-1 -> R-1`, then `R-1 -> SW-2` and `SW-2 -> PC-B` (the router first asks
for PC-B's MAC address with ARP, which you will see just before). It reaches PC-B and
**no frame leaves PC-B in answer**. Select PC-B in the diagram: its **Gateway** is empty, so it has nowhere to send a reply
addressed to `192.0.2.10`, which is not on its subnet. A real Linux host behaves the same way:
it has no route, so the reply is never sent.

Press **Stop**, select PC-B, type `198.51.100.1` as its **Gateway**, press **Run** and ping
again. Now each request is answered, the Ping panel shows `4 packets transmitted, 4 received`,
and the diagram shows the replies coming back.

### What a device knows

During a run, selecting a device shows its state in the Properties panel, live:

- a **host**: its **ARP cache** (address, MAC address, interface, when it was confirmed, when
  it expires);
- a **switch**: its **MAC table** (which MAC address was seen on which port, and when the entry
  expires) and a list of **Decisions** (forwarded, flooded or dropped, and to which ports);
- a **router**: its **Routing table** (the connected subnets and your static routes), the ARP
  caches of its interfaces, and its **Decisions** (forwarded to which interface and next hop,
  or dropped, with the reason: no route, TTL expired).

## Following a packet

A packet changes as it crosses a router. Select an IPv4 frame in the list (an echo request,
say) and press **Follow packet** next to its heading. The Frames panel then shows only the
frames of that packet, one row per **hop**, with its cable, its sender and receiver, its TTL
and what happened to it.

The panel compares two hops, **A** and **B**. At first these are the hop that reached the
first router and the one it sent on. Change them with the radio buttons in the **A** and **B**
columns. Two tabs show the comparison:

- **Fields**: every field of both frames side by side, with the differences highlighted.
  Tick **Only differences** to hide the rest. For the scenario you will see what the router
  changed: both Ethernet addresses, the TTL going from 64 to 63, and the header checksum that
  changes with it, while the IP addresses stay the same.
- **Bytes**: both frames' bytes, with the bytes that differ marked.

Clicking a hop's number points at its cable in the diagram. If the packet caused an ICMP error
(for example "time exceeded"), a button **ICMP error about it** jumps to that frame. **All
frames** leaves the packet view.

## Saving, opening and exporting

- **File > Save** (Ctrl+S) and **Save As...** write the design as a JSON file; **File > Open**
  (Ctrl+O) reads one. Designs are plain text; the format is in
  [design-format.md](design-format.md). If you close the editor, open a different design or
  start a new one with unsaved changes, it asks first. The window title shows the file and a
  mark when there are unsaved changes. Save and Open work only in edit mode; Save works in run
  mode too.
- **File > New** (Ctrl+N) starts an empty design.
- **File > Export capture...** (during a run; the menu has three items) writes the frames of
  the run as a `.pcap` file, which Wireshark opens:
  - **all links**: every frame on every cable. A frame that crosses a switch is in it once for
    each cable it crosses.
  - **selected link**: the frames of the selected cable (select it first).
  - **one interface**: what a single interface saw, as `tcpdump -i` would show: each frame
    once. With a switch in the network, this is the one to open in Wireshark.

  The capture holds the frames of the run so far. In Wireshark you should see what the frame
  list in the editor showed, field for field.

### The command line

The archive also has `netsim`, which runs a design without the editor and prints a Linux-style
ping and one line per frame:

```
netsim run examples/two-hosts.json --ping PC-1 192.168.1.20 --pcap out.pcap
```

`netsim --help` lists the options.

## The examples

**File > Examples** opens one of seven designs as a new, unsaved design (hover an item for a
hint). They are also in the `examples/` folder.

| Example | What to try |
|---|---|
| Two hosts | Two computers on one cable. Run it and ping `PC-2` from `PC-1` to see ARP, then ICMP. |
| Three hosts on a switch | A switch learns where each host is. Ping from `PC-A` to `PC-B` and watch what `PC-C` sees: only the first frame (a broadcast) reaches it. |
| Two subnets | Two networks joined by a router. Ping `PC-B` from `PC-A` and follow the packet across `R-1`. |
| The forgotten gateway | The scenario of this guide: `PC-B` has no default gateway and the ping gets no reply. Find out why, then fix it. |
| A routing loop | Two routers whose default routes point at each other. Ping `203.0.113.9` from `PC-A` and watch the TTL run out. |
| A switching loop | Three switches in a ring, with no spanning tree. One ping floods the network with copies of the same broadcast. |
| A campus of 50 devices | One router, three switches and 46 hosts on three subnets. Ping `10.0.3.20` from `PC-1`, and follow the packet across `R-1`. |

## Keyboard and mouse

| Action | How |
|---|---|
| New, Open, Save, Save As | Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S |
| Undo, Redo | Ctrl+Z, Ctrl+Y |
| Delete the selected device or cable | Delete |
| Cancel a cable, or clear the selection | Escape |
| Zoom | Mouse wheel |
| Pan | Middle button, or Space + left button |

## What differs from a real network

The simulation follows the RFCs, and follows **Linux** wherever the RFCs leave a choice
(decision 0012, [decisions/0012-linux-is-the-reference-behavior.md](decisions/0012-linux-is-the-reference-behavior.md)).
It is checked against real Linux captures. On Windows or a Cisco device you will see small
differences: a Windows `ping` sends 32 data bytes with TTL 128, for example, and many Cisco
routers lose the first ping while ARP resolves, where this one delays it.

What the simulation does like Linux:

- The starting TTL is 64. `ping` sends 56 data bytes, one request per second.
- A packet waiting for an address resolution (ARP) is kept, not dropped. An address is asked for
  three times, one second apart, before giving up.
- Echo requests have the don't-fragment flag set.
- A router looks the route up before it checks the TTL.
- ICMP errors quote up to 576 bytes, leave with TTL 64 and type of service `0xc0`. A "host
  unreachable", sent when ARP for the next hop gives up, quotes the packet with its TTL
  already decremented.
- A packet for a protocol the device does not have gets an ICMP "protocol unreachable".
- A switch learns addresses and forgets them after 300 seconds, like a Linux bridge.

**Deliberate simplifications** in this version. A capture of a real Linux network doing the
same thing may differ in these ways:

- **ARP entries expire after a fixed 60 seconds.** Linux tracks whether a neighbor is reachable
  and re-checks it with unicast requests, so a real capture shows ARP requests a few seconds
  after a ping that you will not see here.
- **Switches flood multicast frames** out of every port, like broadcast. A Linux bridge
  snoops IGMP by default and sends multicast only where it is wanted.
- **The IP identification field** is a counter per device. Linux chooses it differently.
- **A router sends no ICMP redirect** when it forwards a packet out of the interface it came
  in on. Linux does by default.
- **ICMP errors are not rate-limited.** Linux sends about one per second to each destination;
  a capture would show the difference only when errors come faster than that, as in a fast
  `traceroute`.
- **TCP and UDP do not exist yet.** A segment or datagram sent to a host is dropped silently.
  Linux would answer a UDP datagram to a closed port with an ICMP "port unreachable", and a
  TCP segment with a reset.

Also, this version has no VLANs, spanning tree, IPv6, NAT, DHCP, DNS or dynamic routing
(RFC-style routing protocols such as OSPF). Routes are static, and every address is typed in
by hand. [roadmap.md](roadmap.md) says what is planned.

## If something goes wrong

- **The editor does not start, or shows no text**: check that `assets/` is next to the program.
  `README.txt` has the Windows and Linux notes.
- **Run is refused**: the window lists the errors; fix them and press Run again.
- **A ping prints nothing or does not answer**: that is information. Look in the Frames panel
  for where the request stopped (see "Why did the ping fail?") and at the Problems panel.
- **A file will not open**: the status bar and an error window say what is wrong in it.
- **Help > User guide does nothing**: your system has no program for `.md` files. Open
  `docs/guide.md` with any text editor, or use **Help > User guide on the web**.

Found a bug, got stuck, or have an idea? Use **Help > Send feedback** (it opens the project's
page on GitHub in your browser; a free GitHub account is needed), or open an issue at
<https://github.com/joaovitorwitt/network-simulation/issues>. The editor itself sends nothing.
