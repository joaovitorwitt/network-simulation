Starting it on Linux
  1. Extract: tar xzf netsim-@VERSION@-linux-x64.tar.gz
  2. Run ./netsim-designer from the extracted folder (or from anywhere, using its path).

Built on Ubuntu 24.04 (x86-64). It needs a desktop with X11 or Wayland and OpenGL 3.3, and
these system libraries (Ubuntu package names; they are normally already installed):
  libgl1 libx11-6 libxext6 libxcursor1 libxi6 libxkbcommon0 libwayland-client0
  libdbus-1-3 libudev1
If it does not start, run `ldd ./netsim-designer | grep "not found"` to see what is missing.
