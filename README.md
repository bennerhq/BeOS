# BeOS title tabs for Omarchy / Hyprland

This repository contains the working custom Hyprbars decoration used to give floating windows a BeOS-style title tab:

- a compact tab outside the upper-left window frame;
- yellow active tabs and gray inactive tabs;
- dynamic tab width with a maximum;
- BeOS-style close and zoom controls;
- icon-only controls with a subtle glyph extrusion and no button frame;
- native Hyprland close and maximize actions.

The plugin is based on Hyprland's `hyprbars` plugin and is compiled against the installed Hyprland headers. It is intended for Omarchy systems using Hyprland's Lua configuration.

## Build

Install the Hyprland development package and the dependencies listed by `src/Makefile`, then run:

```bash
./scripts/build.sh
```

The resulting plugin is written to:

```text
~/.local/lib/hyprland-plugins/beos-hyprbars.so
```

## Omarchy configuration

Copy the snippets from `config/` into the corresponding files under `~/.config/hypr/`.

Load the plugin before Omarchy's default configuration is parsed:

```lua
hl.plugin.load(os.getenv("HOME") .. "/.local/lib/hyprland-plugins/beos-hyprbars.so")
```

Then reload Hyprland:

```bash
hyprctl reload
hyprctl configerrors
```

Each button can independently be placed before or after the title:

```lua
buttons = {
  close = { alignment = "left" },
  minimize = { alignment = "left" },
  zoom = { alignment = "left" },
  move = { alignment = "right" },
}
```

Each alignment accepts `left` or `right`. The example configuration enables close before the title and move after it; minimize and zoom are disabled by default.

Set `frame_position = "inside"` or `"outside"` to choose where the title tab is placed relative to the window frame. Set `show_text = false` to hide the title text while keeping the title tab and its controls. Title-tab corner rounding can be controlled with `rounding`, in pixels. A single value applies to all corners; a four-value table is ordered top-left, top-right, bottom-right, bottom-left:

```lua
rounding = { 6, 6, 0, 0 },
margin = { 4, 8, 4, 8 },
```

`rounding` and `margin` accept one to four values using the same shorthand: one value repeats four times; two values expand to first/second/first/second; three values expand to first/second/third/second; four values are used as written. For `rounding`, the values are top-left, top-right, bottom-right, bottom-left. For `margin`, they are top, right, bottom, left.

The plugin must be rebuilt after a Hyprland ABI update. Do not copy the compiled `.so` between different Hyprland builds unless the ABI matches.

Use a numeric `position` from `0` to `7`, moving clockwise around the frame. `0` is top-left, `1` top-right, `2` right-top, `3` right-bottom, `4` bottom-right, `5` bottom-left, `6` left-bottom, and `7` left-top. The default is `position = 0`.

Set `always_visible = false` to show the title tab only on the focused window. The default is `true`.

## Research

The implementation follows the BeOS title-tab model documented in the [BeOS User Interface Guidelines](https://aresluna.org/ui-style-guides/BeOS/BeOS%20User%20Interface%20Guidelines%20%281999%29/Windows/WindowsCreation.html) and the [BeOS User's Guide](https://beos.jp.ax/beos_files/Docs/BeOSUserGuide.pdf#page=44).

## License

The source in `src/` is a local modification of the Hyprland `hyprbars` plugin. Review and retain the upstream license and attribution before publishing or redistributing it.
