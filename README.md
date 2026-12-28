<div align="center">

# HyprExpo

**An Exposé-style workspace and window overview for Hyprland.**

[![Release](https://img.shields.io/github/v/release/sandwichfarm/hyprexpo?style=for-the-badge)](https://github.com/sandwichfarm/hyprexpo/releases)
[![Compatibility checks](https://img.shields.io/github/actions/workflow/status/sandwichfarm/hyprexpo/compatibility.yml?branch=master&style=for-the-badge&label=compatibility)](https://github.com/sandwichfarm/hyprexpo/actions/workflows/compatibility.yml)
[![BSD 3-Clause license](https://img.shields.io/github/license/sandwichfarm/hyprexpo?style=for-the-badge)](LICENSE)

[Quick start](#quick-start) · [Documentation](https://hyprexpo.lol/docs/) · [Configuration](#quick-config) · [Troubleshooting](docs/troubleshooting.md)

</div>

https://github.com/user-attachments/assets/861baa26-46b6-4fa8-8d37-65cbb9ecbed4

## What is this?

HyprExpo is a maintained Hyprland plugin that lets you inspect workspaces, select
one with the pointer or keyboard, and move windows by dragging their previews.
It continues the original HyprExpo plugin with configurable grids, labels,
borders, multi-monitor placement, and Lua gestures.

- **Workspace grids:** square, rectangular, or dynamic layouts, with workspace
  names, configurable gaps, rounded tiles, and borders.
- **Keyboard and gestures:** focus navigation, workspace or visible-position
  selection, cancellation, and Lua-configured touchpad gestures.
- **Multi-monitor placement:** choose which workspaces appear on each monitor.
- **Native scrolling overview:** inspect individual windows, including offscreen
  windows, pan through the layout, and move windows within or between workspaces.
  Mixed-layout rows reuse workspace previews.

The [scrolling overview](docs/guides/scrolling-overview.md) supports pointer,
touch, and keyboard input. Its scope excludes hot corners, dwell activation,
layer-shell/wallpaper composition, and arbitrary workspace insertion.

## Quick Start

### 1. Check compatibility

`master` supports tagged Hyprland **v0.57.0, v0.57.1 and v0.57.2**. The plugin must be
built against the **exact revision and dependency ABI** of your running
compositor; a binary built for one release is not interchangeable with another.

```bash
hyprctl version
```

This checkout pins Hyprland v0.57.2, commit
`11cbc6c577b84ffb1edf4df3fc5b6128c3ae6947`. For Hyprland-git, use the separate [development installation guide](docs/guides/development-installation.md).
For Nix-managed Hyprland, use the [Nix installation path](#nix).

<a id="install"></a>
<a id="hyprpm"></a>

### 2. Install with hyprpm

On Arch Linux, install the separate manager package with `sudo pacman -S hyprpm`
first. After a Hyprland upgrade, follow the [rebuild and reload steps](docs/getting-started/installation.md#after-upgrading-hyprland).
If existing plugin settings become unknown, see [missing-plugin recovery](docs/troubleshooting.md#unknown-hyprexpo-config-keys-after-an-upgrade).

```bash
hyprpm add https://github.com/sandwichfarm/hyprexpo
hyprpm enable hyprexpo
hyprpm reload
```

The repository and plugin are both named `hyprexpo`; the build output is
`hyprexpo.so`. On supported releases, hyprpm uses the compatible commits listed
in [`hyprpm.toml`](hyprpm.toml). Changes on `master` do not automatically move
those pins.

### 3. Bind and open the overview

Add the binding for your active config format. In `hyprland.conf`:

```ini
bind = SUPER, g, hyprexpo:expo, toggle
```

Or in `hyprland.lua`:

```lua
hl.bind("SUPER + G", function()
    hl.plugin.hyprexpo.expo("toggle")
end)
```

Reload your configuration, then press **Super + G** to open the overview. Click a
workspace preview to select it; press **Escape** to cancel. For arrow-key or
Vim-style navigation, add the [keyboard submap bindings](docs/configuration/keyboard.md)
for your config format.

To confirm the plugin loaded and check for configuration errors:

```bash
hyprctl plugin list
hyprctl configerrors
```

See [troubleshooting](docs/troubleshooting.md) if loading or configuration fails.

**Fullscreen games.** Use the same overview binding during play. With
`show_cursor = 1` (the default), the grid shows a pointer even when the game
locks it. Escape returns to the game. Selecting another workspace lets the
destination set its own cursor. See [fullscreen input](docs/guides/migration.md#fullscreen-games).

## Quick Config

The defaults work without a plugin block. To customize the workspace grid, add
this to `hyprland.conf`:

```ini
plugin {
    hyprexpo {
        columns = 3
        rows = 0 # Follow columns for a square grid.
        gaps_in = 5
        gaps_out = 0
        bg_col = rgb(111111)
        workspace_method = center current
    }
}
```

For `hyprland.lua`, use `hl.config()` instead:

```lua
hl.config({
    plugin = {
        hyprexpo = {
            columns = 3,
            rows = 0, -- Follow columns for a square grid.
            gaps_in = 5,
            gaps_out = 0,
            bg_col = "rgb(111111)",
            workspace_method = "center current",
        },
    },
})
```

- **Ten fixed slots:** set `columns = 5`, `rows = 2`, `dynamic_grid = 0`, and
  `skip_empty = 0`. Empty workspaces remain selectable and accept dragged windows.
  Positive `rows` values are clamped to `1..7`; dynamic grids and native scrolling
  overviews ignore this option.
- To [scroll a fixed grid](docs/configuration/options.md#scrolling-a-fixed-grid),
  set `workspace_method = first 1` and `grid_scroll = 1`. Each vertical wheel
  notch advances one row. Set `grid_scroll_rows` to the grid height for pages.
  Moving keyboard focus past the top or bottom reveals one more row.
- **Click without moving windows:** set `drag_drop_enable = 0` to disable dragging
  workspace previews. Drag and drop is enabled by default.
- **Pinned/PiP previews:** `show_pinned_windows = 0` hides them from thumbnails
  by default, while leaving their normal Hyprland behavior unchanged.
- **Foreign preview updates:** monitor damage refreshes the source's active,
  visible, and transitioning workspace tiles. Inactive tiles keep their snapshot
  until activation or an explicit window move. The previously active tile gets
  one final refresh to remove any captured special-workspace overlay. When visible
  pinned windows are included, every source-owned tile must refresh because the
  damage notification does not identify the changed window. This also applies
  to unrelated video damage while a pinned window is present. Removing the pinned
  content triggers one final refresh of tiles that captured it.
- **Number keys:** `number_key_mode = workspace` selects global workspace IDs;
  `index` selects visible positions; `passthrough` leaves digits to your own binds.

### Active workspace grid

For a dynamic grid with workspace labels and a wallpaper background:

```ini
plugin {
    hyprexpo {
        dynamic_grid = 1
        skip_empty = 1 # 0 (default) also shows empty workspaces
        fill_gaps = 0
        mru_sort = 0
        show_workspace_names = 1
        label_pos = top_right
        label_size = 48
        wallpaper_bg = 1
    }
}
```

In Lua, put these options inside the `plugin.hyprexpo` table passed to
`hl.config()` above. See [all configuration options](docs/configuration/options.md),
[labels and borders](docs/configuration/labels-borders.md), and
[Lua gestures](docs/guides/lua-gestures.md) for complete examples.

### Custom overview background

Set an image behind the overview in your normal plugin configuration. This
works with both grid and scrolling overviews:

```ini
plugin {
    hyprexpo {
        bg_image = ~/Pictures/wallpaper.jpg
        bg_image_fit = cover
        bg_image_blur = 8
    }
}
```

`bg_image_fit` accepts `cover` (fill and crop), `contain` (show the whole image),
or `stretch`. `bg_image_blur` is a radius from `0` to `64` output pixels; `0`
disables blur. Reload the Hyprland configuration after changing the path or
settings. Remove `bg_image` or leave it empty to restore the existing background.
See the [background options](docs/configuration/options.md#background-image)
for Lua configuration and fallback behavior.

## Other Installation Methods

### Build From Source

Install a C++23 compiler, `pkg-config`, Hyprland development headers matching your
compositor, and these pkg-config packages:

```text
hyprland hyprgraphics pixman-1 libdrm pangocairo libinput libudev wayland-server xkbcommon lua
```

Hyprland 0.57 requires Lua 5.5. All build systems select a compatible generic
or versioned pkg-config module and reject Lua 5.4 or 5.6; see the
[installation guide](docs/getting-started/installation.md#build-from-source)
for module names and explicit overrides.

```bash
git clone https://github.com/sandwichfarm/hyprexpo
cd hyprexpo
make all
```

Test local builds in a disposable nested session with `./scripts/run-nested.sh`.
Use `make dev-load` and `make dev-reload` from an existing disposable session.
See the [installation guide](docs/getting-started/installation.md) for Meson,
CMake, and managed installation commands, and follow the
[local installation contract](CONTRIBUTING.md#local-installation-contract).

Do not overwrite a loaded `.so` with `cp`: replacing its contents in place can
corrupt Hyprland's live memory mapping. Keep PR commits and temporary branches
out of a desktop's saved hyprpm revision; use the development load commands for
PR testing.

### Nix

Use the repository's [`flake.nix`](flake.nix) or [`default.nix`](default.nix)
through the Nix Hyprland plugin path. Keep the plugin and compositor on the same
Hyprland input; do not mix a hyprpm artifact into a Nix-managed session.

This checkout's flake pins Hyprland v0.57.2 at the upstream commit above, the
same commit as its compatibility target. Input overrides must select a revision supported by
the plugin source; a release input cannot make development APIs compatible. See [Nix installation](docs/getting-started/installation.md#nix)
and the [aligned-input examples](docs/guides/development-installation.md#nix-consumer).

### Omarchy

[Omarchy](https://omarchy.org) runs Hyprland, so hyprexpo installs there the
same way as on any Arch-based Hyprland setup: with [hyprpm](#hyprpm).

hyprexpo is a Hyprland (compositor) plugin, not an Omarchy shell plugin. It is
not installed with `omarchy plugin add` and is not listed on
[plugins.omarchy.org](https://plugins.omarchy.org), which only carries QML
plugins for `omarchy-shell`.

1. Check that Omarchy's Hyprland is a [supported release](#1-check-compatibility)
   with `hyprctl version`.
2. Install the tools hyprpm needs to build plugins:

   ```bash
   sudo pacman -S --needed cmake meson cpio pkgconf git gcc
   ```

3. Install and enable hyprexpo as shown in [Install with hyprpm](#hyprpm).
4. Load the plugin at login by adding this line to your Hyprland config in
   `~/.config/hypr/`:

   ```ini
   exec-once = hyprpm reload -n
   ```

5. Add the [overview binding](#3-bind-and-open-the-overview) alongside your
   other binds (Omarchy keeps them in `~/.config/hypr/bindings.conf`). If
   **Super + G** is already taken in your setup, pick another key.

When an Omarchy update upgrades Hyprland, run `hyprpm update` so hyprexpo is
rebuilt against the new compositor. A build for the previous release will not
load.

## Branches and Releases

| Track | Compatibility contract |
| --- | --- |
| `master` | Supported tagged Hyprland releases: v0.57.0, v0.57.1 and v0.57.2. Hyprland v0.56.1 and v0.56.2 keep their existing hyprpm pins and receive no further fixes unless a maintenance branch is created. |
| `hyprland-git` | Explicitly tested upstream development commits; check its current pin before installing. |

Shared fixes flow from `master` into `hyprland-git`. Support for a new Hyprland
release returns through a validated promotion PR. See the
[branch and release policy](docs/reference/branch-policy.md) and
[compatibility and release provenance](docs/reference/compatibility.md).

<a id="next-steps"></a>

## Documentation

Browse the [documentation website](https://hyprexpo.lol/docs/) or the
[Markdown index](docs/index.md).

| Guide | Use it to… |
| --- | --- |
| [Installation](docs/getting-started/installation.md) | Install with hyprpm, build from source, or use Nix. |
| [Quick start](docs/getting-started/quick-start.md) | Configure an overview and its keyboard bindings. |
| [Configuration options](docs/configuration/options.md) | Look up defaults and layout settings. |
| [Keyboard navigation](docs/configuration/keyboard.md) | Set up submaps, number keys, and cancellation. |
| [Dispatchers](docs/reference/dispatchers.md) | Control the overview from binds and Lua. |
| [Multi-monitor placement](docs/guides/multi-monitor.md) | Choose workspace placement per monitor. |
| [Scrolling overview](docs/guides/scrolling-overview.md) | Use window previews, panning, and positional moves. |
| [Migration](docs/guides/migration.md) | Replace old keyword configuration. |
| [Troubleshooting](docs/troubleshooting.md) | Diagnose loading, configuration, and saved-revision errors. |
| [Chasing Hyprland](docs/guides/chasing-hyprland.md) | Prepare a bounded development compatibility candidate. |
| [Runtime smoke checklist](docs/guides/runtime-smoke.md) | Check loading, interaction, and teardown. |

## Project Structure

```text
hyprexpo/
├── .github/workflows/  # Compatibility, release, and site CI
├── docs/              # User guides and reference documentation
├── scripts/           # Build, development, validation, and release helpers
├── site/              # Website sources
├── src/               # Plugin implementation and private headers
├── tests/             # C++ regression suites and Python tooling tests
├── Makefile           # Primary build; produces hyprexpo.so
├── flake.nix          # Nix plugin and matching compositor packages
└── hyprpm.toml        # Plugin metadata and release compatibility pins
```

See [repository layout](docs/reference/repository-layout.md) for the full build
and directory conventions.

## Contributing

Read [CONTRIBUTING.md](CONTRIBUTING.md) before changing compatibility or a managed
installation. Include the Hyprland revision you tested and the relevant
[smoke-check results](docs/guides/runtime-smoke.md) with your change.

For bug reports, [open an issue](https://github.com/sandwichfarm/hyprexpo/issues/new)
with steps to reproduce, `hyprctl version`, your installation method, relevant
plugin configuration, and any errors.

[![HyprExpo contributors](https://contrib.rocks/image?repo=sandwichfarm/hyprexpo)](https://github.com/sandwichfarm/hyprexpo/graphs/contributors)

## History

This fork began with [additions to the original HyprExpo](https://github.com/hyprwm/hyprland-plugins/pull/507)
and was previously known as **HyprExpo+** (`hyprexpo-plus`). It continues
maintenance after [the upstream plugin was retired](https://github.com/hyprwm/hyprland-plugins/pull/663).
See the [original announcement](https://www.reddit.com/r/hyprland/comments/1o30dsg/hyprexpoplus_outer_gaps_keyboard_navigation_and/)
for the early feature set.

<img width="2089" height="1113" alt="screenshot_2026-11-02_18-01-40" src="https://github.com/user-attachments/assets/b670ed8e-26d7-4e78-9130-404dc20b5a4f" />

### Related

[colonelpanic8/hyprexpo](https://github.com/colonelpanic8/hyprexpo) is another
HyprExpo fork.

## License

[BSD 3-Clause](LICENSE), with the original Hypr Development copyright retained.

<details>
<summary>Star history</summary>

[![Star history](https://api.star-history.com/svg?repos=sandwichfarm/hyprexpo&type=Date)](https://star-history.com/#sandwichfarm/hyprexpo&Date)

</details>
