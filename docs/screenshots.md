# Screenshots and recordings of the designer

Pull requests that change the designer show what changed: a screenshot, or a short GIF when
something moves. This page explains how to make them from a script, on Linux or WSL2, without
touching the mouse. The scripts are in [`tools/screenshots/`](../tools/screenshots/).

## Why a virtual display

On WSL2 the designer's window appears on the Windows desktop through WSLg. Scripting it there
does not work well: WSLg hands the keyboard focus back to Windows after every simulated key
press, SDL then gets no text input, and a real mouse moving over the window shows up in the
recording. So the designer runs on **Xvfb**, an X server that draws into memory:

- no window manager: the designer's window sits at (0, 0) and fills the 1280x800 display, so
  window coordinates and screen coordinates are the same;
- the keyboard focus follows the pointer;
- OpenGL runs on the CPU (Mesa's llvmpipe), which is fast enough for the designer.

## The pieces

| File | What it does |
|---|---|
| `xvfb.sh` | Starts Xvfb on display `:7`, 1280x800. Keep it running in the background. |
| `launch.sh` | Runs the designer on `:7`, with zenity for the file dialogs. Log in `/tmp/designer.log`. |
| `xt.c` | A small program that moves the pointer, clicks and types through the XTest extension. |
| `lib.sh` | Shell functions for step scripts: `c` (click), `t` (type), `key`, `ctrl`, `shot`, `record`, `to_gif`, `zpick` (file dialogs). |
| `example.sh` | A step script to copy: two hosts and a cable, a screenshot and a GIF. |

Screenshots and videos come from `ffmpeg -f x11grab` on `:7`.

## Setup

```sh
sudo apt-get install -y xvfb ffmpeg zenity libx11-dev libxtst-dev
gcc -O2 -o ~/xt tools/screenshots/xt.c -lX11 -lXtst
```

Without sudo, download the packages with `apt-get download` and unpack each one with
`dpkg-deb -x <package>.deb <folder>`. Then point the scripts at that folder: `XVFB_ROOT` for
Xvfb (with `xvfb`, `libxfont2`, `x11-xkb-utils` and `xkb-data`) and `ZENITY_ROOT` for zenity
(with its GTK 4 libraries; compile its GSettings schemas with `glib-compile-schemas`). Xvfb
runs `xkbcomp` from the fixed path `/usr/bin`: in the unpacked binary, replace that string by
one of the same length (the scripts use `/tmp/xbn`) and save it as `Xvfb2` next to the folder.
`xvfb.sh` copies `xkbcomp` there on every start, because `/tmp` is emptied when WSL restarts.

## Making a recording

Build the designer (the examples use the `ci` preset in `~/build-netsim/ci`), then, in three
terminals or as background jobs:

```sh
bash tools/screenshots/xvfb.sh
bash tools/screenshots/launch.sh
OUT=~/shots bash tools/screenshots/example.sh
```

Write the steps of a new recording as a script like `example.sh`: one line per action, with a
short pause after each. To find coordinates, take a `shot` and read the pixel position in an
image viewer. Stop the designer with `pkill -KILL -x netsim-designer` when the design has
unsaved changes: `SIGTERM` asks it to quit, and it then waits for an answer to "Save changes?".

## Things that go wrong

- **A click is lost.** Move the pointer to a point next to the target first, then to the target
  (`c` and `mv` do this), and leave about 0.35 s between clicks.
- **Typed text disappears after a file dialog.** With no window manager, SDL thinks it lost the
  focus when zenity closes and ignores keys. `focus` (`xt "netsim designer" fo`) gives it back
  without raising the window; `zpick` already calls it.
- **A file dialog opens on the Windows desktop.** GTK found WSLg's Wayland display:
  `launch.sh` unsets `WAYLAND_DISPLAY` and sets `GDK_BACKEND=x11`.
- **Text goes to an old window.** Two designers are running; `xt` picks the first window whose
  title contains the name. Stop the old one.
- **Long waits.** Record in parts (`record` twice) and join them with ffmpeg's concat demuxer,
  instead of recording minutes of nothing.

## Publishing

Pull requests link images from the orphan branch `screenshots`, which holds only images:
`https://raw.githubusercontent.com/joaovitorwitt/network-simulation/screenshots/<file>`.
Add files to that branch without checking it out, keeping the files already there:

```sh
git fetch origin screenshots
blob=$(git hash-object -w ~/shots/example.gif)
tree=$( (git ls-tree origin/screenshots; printf '100644 blob %s\texample.gif\n' "$blob") | git mktree)
commit=$(git commit-tree "$tree" -p origin/screenshots -m "Add example.gif")
git push origin "$commit:refs/heads/screenshots"
```

Name the files after the issue (`73-queues.gif`), so they never replace older ones.
