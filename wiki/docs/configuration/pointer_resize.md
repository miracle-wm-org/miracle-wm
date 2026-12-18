# Pointer Resize
"Pointer resize" refers to functionality that enables users to resize a
container from anywhere inside of it, without having to grab its decorations.
If enabled, the user may hold down the modifier keys and the secondary mouse
button over a container to begin resizing. The corner of the container that is
nearest to the pointer follows the pointer until the button is released. Moving
the pointer only horizontally or only vertically resizes the container in that
direction alone.

This works for both floating and tiled containers. For a tiled container, each
edge of the dragged corner is resized against the neighbor on that side. An edge
without a neighbor, such as one at the edge of the output, does not move.

The secondary mouse button is the button opposite to the primary button, which
is the right mouse button by default.

## Example
```yaml
# ~/.config/miracle-wm/config.yaml

pointer_resize:
  enabled: true
  modifiers:
    - primary
    - alt
```

## Schema

```yaml
pointer_resize:
  enabled: <boolean>
  modifiers: <Modifier[]>
```

## Properties

### `enabled`

:   <small>required</small> **type:** Boolean  
    **Default:** `true`

    When `false`, pointer resize is disabled entirely. When `true`, pointer resize is enabled.
    Containers may still be resized from their decorations when this is `false`.

### `modifiers`

:   <small>required</small> **type:** List of modifier keys  
    **Default:** `[primary]`

    List of modifiers that must be held when pressing the secondary mouse button to initiate a resize.
    
    For a list of valid modifiers, see [Action Key](action_key.md).

## Default
```yaml
pointer_resize:
  enabled: true
  modifiers:
    - primary
```
