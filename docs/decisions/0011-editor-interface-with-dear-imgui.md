# 0011. Editor interface and diagram drawn with Dear ImGui

- Status: Accepted
- Date: 2026-12-12

## Context

0004 asks for docking panels, property editors, undo and redo, and precise diagrams. The ImGui
release copied with the engine has no docking. For the diagram there were two options:

- **The engine's `Renderer2D`.** Teaches more OpenGL, but it lacks circles, smooth lines,
  clipping to a panel, and text that stays sharp when zoomed.
- **ImGui's draw lists (chosen).** They have all of that, and draw inside a docked panel without
  extra work. Less graphics programming is learned from this project.

## Decision

- Use ImGui's **docking** branch, pinned to the tag with the same version number
  (`v1.93.1-docking`). Separate operating system windows (multi-viewport) stay off.
- `engine::debug_ui` is the base of the tool's interface, not only of developer panels. Its name
  stays for now.
- The diagram is drawn with `ImDrawList` inside an ImGui window. World-to-screen conversion uses
  the engine's `Camera2D`, which is already tested.
- **Every edit is an operation on the document** in `netsim::design`. Undo and redo store whole
  copies of the document: designs are small, and copies cannot get out of step with the data.
- Interface text is in English.
- Each frame of the program is one function called by the loop, because a browser must own the
  loop ([0013](0013-web-editor-after-version-1.md)).

## Consequences

- `Renderer2D` and `Font` stay in the engine, tested but unused by the editor for now.
- Drawing code contains no decisions worth testing; hit testing, editing and formatting live in
  testable functions.
