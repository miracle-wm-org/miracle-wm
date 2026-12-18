# Pointer Resize
"Pointer resize" refers to functionality that enables users to resize a
container from anywhere inside of it, without having to grab its decorations.
If enabled, the user may hold down the modifier keys and the secondary mouse
button over a container to begin resizing.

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

    When `false`, pointer resize is disabled. When `true`, pointer resize is enabled.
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
