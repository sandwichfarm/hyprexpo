# Keyboard Navigation

Keyboard navigation is enabled by default. The overview can activate a `hyprexpo` submap while it is open, then reset the submap when the overview closes.

## Options

| key | type | description | default |
| --- | --- | --- | --- |
| `plugin:hyprexpo:keynav_enable` | bool int | enable keyboard navigation and the overview submap | `1` |
| `plugin:hyprexpo:number_key_mode` | string | raw digit handling: `workspace`, `index`, or `passthrough` | `workspace` |
| `plugin:hyprexpo:keynav_wrap_h` | bool int | wrap horizontally at row edges | `1` |
| `plugin:hyprexpo:keynav_wrap_v` | bool int | wrap vertically at column edges | `1` |
| `plugin:hyprexpo:keynav_reading_order` | bool int | use row-major horizontal movement | `0` |

## Scrolling at the top and bottom

With [`grid_scroll = 1`](./options#scrolling-a-fixed-grid), the existing
`kb_focus up` and `kb_focus down` bindings reveal one more row when focus
reaches the edge of a fixed `first` grid. In a 3×3 grid showing 1–9, moving
down from 8 shows 4–12 and focuses 11. Moving up from 5 at the top of that
grid shows 1–9 and focuses 2.

If the last row is short, focus moves to its nearest available cell.
`grid_scroll_rows` only sets the wheel step. Vertical wrapping and
cross-monitor navigation still apply when there are no more rows in that
direction. Left and right keep their usual behavior.

## Move a single grid between monitors

Use `monitor-left` and `monitor-right` to move the overview directly to a
neighboring monitor. Replace the left and right bindings inside the
`hyprexpo` submap and keep H and L for moving between cells.

```lua
hl.bind("left",  function() hl.plugin.hyprexpo.kb_focus("monitor-left") end)
hl.bind("right", function() hl.plugin.hyprexpo.kb_focus("monitor-right") end)
hl.bind("h",     function() hl.plugin.hyprexpo.kb_focus("left") end)
hl.bind("l",     function() hl.plugin.hyprexpo.kb_focus("right") end)
```

With one monitor these actions move between cells as usual. With multiple
monitors and one open grid, a missing neighbor leaves the grid where it is.
See [multi-monitor placement](../guides/multi-monitor#moving-one-overview).

## Binds

Set `plugin:hyprexpo:number_key_mode = passthrough` when defining digit binds
manually. This leaves those key events available to the active submap. Use
`index` instead when you want the plugin to select visible tile positions
without explicit digit binds.

Use this syntax in `hyprland.conf`:

```ini
submap = hyprexpo
    bind = , left,   hyprexpo:kb_focus, left
    bind = , right,  hyprexpo:kb_focus, right
    bind = , up,     hyprexpo:kb_focus, up
    bind = , down,   hyprexpo:kb_focus, down
    bind = , return, hyprexpo:kb_confirm
    bind = , escape, hyprexpo:expo, cancel
    bind = , 1,      hyprexpo:kb_selecti, 1
    bind = , 2,      hyprexpo:kb_selecti, 2
    bind = , 3,      hyprexpo:kb_selecti, 3
    bind = , 4,      hyprexpo:kb_selecti, 4
    bind = , 5,      hyprexpo:kb_selecti, 5
    bind = , 6,      hyprexpo:kb_selecti, 6
    bind = , 7,      hyprexpo:kb_selecti, 7
    bind = , 8,      hyprexpo:kb_selecti, 8
    bind = , 9,      hyprexpo:kb_selecti, 9
    bind = , 0,      hyprexpo:kb_selecti, 10
submap = reset
```

Use this syntax in `hyprland.lua`:

```lua
hl.define_submap("hyprexpo", function()
    hl.bind("left",   function() hl.plugin.hyprexpo.kb_focus("left") end)
    hl.bind("right",  function() hl.plugin.hyprexpo.kb_focus("right") end)
    hl.bind("up",     function() hl.plugin.hyprexpo.kb_focus("up") end)
    hl.bind("down",   function() hl.plugin.hyprexpo.kb_focus("down") end)
    hl.bind("return", function() hl.plugin.hyprexpo.kb_confirm() end)
    hl.bind("escape", function() hl.plugin.hyprexpo.expo("cancel") end)
    hl.bind("1",      function() hl.plugin.hyprexpo.kb_selecti(1) end)
    hl.bind("2",      function() hl.plugin.hyprexpo.kb_selecti(2) end)
    hl.bind("3",      function() hl.plugin.hyprexpo.kb_selecti(3) end)
    hl.bind("4",      function() hl.plugin.hyprexpo.kb_selecti(4) end)
    hl.bind("5",      function() hl.plugin.hyprexpo.kb_selecti(5) end)
    hl.bind("6",      function() hl.plugin.hyprexpo.kb_selecti(6) end)
    hl.bind("7",      function() hl.plugin.hyprexpo.kb_selecti(7) end)
    hl.bind("8",      function() hl.plugin.hyprexpo.kb_selecti(8) end)
    hl.bind("9",      function() hl.plugin.hyprexpo.kb_selecti(9) end)
    hl.bind("0",      function() hl.plugin.hyprexpo.kb_selecti(10) end)
end)
```

The plugin enters the submap named `hyprexpo` when the overview opens and
resets it when the overview closes. The matching submap binds must be defined in
the active config system. On Hyprland 0.55+ Lua configs, that means
`hl.define_submap("hyprexpo", ...)`; a `submap = hyprexpo` block in
`hyprland.conf` is not loaded by a `hyprland.lua` setup.

When the overview is open on every monitor, one overview is the explicit keyboard owner.
Arrow movement first searches that overview's grid, so local wrapping takes precedence
whenever `keynav_wrap_h` or `keynav_wrap_v` provides a
valid tile. Only a direction with no local result crosses to the nearest tile on
another monitor by global logical geometry. The destination remains the
keyboard owner for later focus and selection commands even if compositor focus
has not moved yet. A successful selection switches that destination monitor and
closes every overview; invalid selection leaves them open.

For vim-style navigation, bind `h`, `j`, `k`, and `l` inside the same Lua
submap:

```lua
hl.define_submap("hyprexpo", function()
    hl.bind("h", function() hl.plugin.hyprexpo.kb_focus("left") end)
    hl.bind("l", function() hl.plugin.hyprexpo.kb_focus("right") end)
    hl.bind("k", function() hl.plugin.hyprexpo.kb_focus("up") end)
    hl.bind("j", function() hl.plugin.hyprexpo.kb_focus("down") end)
end)
```

## Cancel Behavior

`cancel_key` closes the overview without selecting a workspace. Use comma-separated key names for multiple cancel keys:

```ini
plugin {
    hyprexpo {
        cancel_key = escape, q
    }
}
```

Set `cancel_key = none` or `cancel_key = off` to disable key-based cancel matching.

## Scrolling overview arbitration

The same focus and confirm dispatchers operate on individual scrolling targets.
Keyboard input never shares pointer/touch ownership: closing, canceling,
refreshing, or confirming first clears a pending press, pan, drag proxy, and
drop intent. This prevents a later pointer release from applying a stale move.
Arrow focus is spatial across target windows and mixed workspace rows; confirm
selects the focused target or row. The existing default grid keeps its original
workspace-tile behavior.
