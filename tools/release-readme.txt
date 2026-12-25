network-simulation @VERSION@
============================

A tool for designing computer networks and learning how they work. Build a network
(hosts, switches, routers, cables, addresses, routes), run it and inspect every frame and
packet on every layer. This is an early version: expect rough edges.

What is in this folder
  netsim-designer   the graphical design tool (start here)
  netsim            the command-line runner, no window (see "The command-line runner" below)
  examples/         six example designs: open them with File > Examples in the editor
  docs/guide.md     the user guide: build, run, ping and inspect a network (also under Help)
  assets/           fonts the editor needs; keep this folder next to the program
  THIRD_PARTY_NOTICES.txt   licenses of the third-party code and fonts included

The command-line runner
  netsim has no window. Double-clicking it only flashes a terminal and closes it, because it
  needs arguments. Open a terminal in this folder instead, for example:
    netsim run examples/two-hosts.json --ping PC-1 192.168.1.20
  Run "netsim" with no arguments inside a terminal to see all options.

@PLATFORM_NOTES@
Feedback: Help > Send feedback in the editor, or https://github.com/joaovitorwitt/network-simulation/issues/new/choose
Project: https://github.com/joaovitorwitt/network-simulation
