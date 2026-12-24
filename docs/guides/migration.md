# Migration From Legacy Keywords

Legacy `hyprexpo_workspace_method` and `hyprexpo_gesture` lines are no longer registered on Hyprland 0.55+. Use the migration tool when updating older configs.

## Dry Run

```bash
python3 scripts/hyprexpo-migrate-config.py ~/.config/hypr/hyprland.conf
```

Dry-run behavior:

- Does not modify config files.
- Prints the unified diff to stdout.
- Prints generated Lua gesture snippets and warnings to stderr.
- Ignores `--lua-out` unless `--write` is also set, so dry runs do not create files.

## Write Changes

```bash
python3 scripts/hyprexpo-migrate-config.py \
    --write \
    --lua-out ~/.config/hypr/hyprexpo.lua \
    ~/.config/hypr/hyprland.conf
```

Write behavior:

- Rewrites each listed config file in place.
- Creates `*.bak` files before overwriting unless `--no-backup` is set.
- Writes generated Lua gesture snippets to `--lua-out` when provided.
- Backs up an existing `--lua-out` file before overwriting unless `--no-backup` is set.
- Only processes files named on the command line; it does not follow Hyprland `source = ...` includes.

## Example

Input:

```ini
hyprexpo_workspace_method = DP-1 first 1
hyprexpo_workspace_method = HDMI-A-1 center 5
hyprexpo_gesture = swipe:4:up, hyprexpo:expo, toggle
```

Migrated Hyprland config:

```ini
plugin {
    hyprexpo {
        workspace_method = DP-1 first 1, HDMI-A-1 center 5
    }
}
```

Generated Lua:

```lua
hl.plugin.hyprexpo.gesture({ fingers = 4, direction = "up", action = "expo" })
```

Gesture lines that cannot be parsed are commented with a manual-migration TODO instead of being deleted.

## Fullscreen Games

No binding changes are required. The overview temporarily suspends pointer
constraints until the last overview closes. Selecting a different workspace
from fullscreen clears the game's cached cursor. The default arrow is used
until the destination supplies a cursor. Cancelling keeps the game's cursor.

If you use a native scrolling layout and want workspace tiles, set
`overview_mode = grid`. The default `show_cursor = 1` shows the pointer.
Setting it to `0` disables forced cursor visibility without changing input handling.

## Dynamic Grids and Empty Workspaces

Dynamic grids (`dynamic_grid = 1`) now honor `skip_empty`. They previously hid empty workspaces regardless of that setting. Because `skip_empty` defaults to `0`, existing empty workspaces on the current monitor appear after upgrading. To keep the previous behavior, set:

```ini
plugin {
    hyprexpo {
        dynamic_grid = 1
        skip_empty = 1
    }
}
```
