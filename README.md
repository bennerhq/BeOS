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

Each alignment accepts `left` or `right`. The example configuration uses the BeOS-style default: close, minimize, and zoom before the title, with move after it.

The plugin must be rebuilt after a Hyprland ABI update. Do not copy the compiled `.so` between different Hyprland builds unless the ABI matches.

Use `attach = "horizontal"` for top/bottom frame edges and `attach = "vertical"` for left/right frame edges. For example, `position = { attach = "vertical", x = "right", y = "top" }` creates a vertical right-edge tab aligned to the top. Both `x` and `y` accept `top`, `bottom`, `left`, or `right`.

## Research

The implementation follows the BeOS title-tab model documented in the [BeOS User Interface Guidelines](https://aresluna.org/ui-style-guides/BeOS/BeOS%20User%20Interface%20Guidelines%20%281999%29/Windows/WindowsCreation.html) and the [BeOS User's Guide](https://beos.jp.ax/beos_files/Docs/BeOSUserGuide.pdf#page=44).

## License

The source in `src/` is a local modification of the Hyprland `hyprbars` plugin. Review and retain the upstream license and attribution before publishing or redistributing it.
