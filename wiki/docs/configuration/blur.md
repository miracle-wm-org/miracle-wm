# Blur
Blurs the area behind transparent windows.

A window is blurred behind when either:

- Its content is transparent (e.g. a terminal with a translucent background).
- It is drawn with an alpha below 1.0 (e.g. by an animation or something else).

## Example
```yaml
# ~/.config/miracle-wm/config.yaml

blur:
    enabled: true
    passes: 4
    offset: 3
    saturation: 1.2
```

## Schema

```yaml
blur:
  enabled?: <boolean>
  passes?: <int>
  offset?: <float>
  noise?: <float>
  brightness?: <float>
  saturation?: <float>
  ignore_alpha?: <float>
```

## Properties

### `enabled`

:   **type:** Boolean  
    **Default:** `true`

    Whether or not blur is enabled.

### `passes`

:   **type:** Integer, between 1 and 6  
    **Default:** `3`

    The number of times the area behind the window is halved in size and blurred
    before it is scaled back up. Each pass roughly doubles the strength of the
    blur and costs more to draw.

### `offset`

:   **type:** Float, at least 0  
    **Default:** `2.5`

    How far apart the samples of each pass are taken. Larger values give a
    stronger blur without the cost of another pass, but can show artifacts if
    pushed too far.

### `noise`

:   **type:** Float  
    **Default:** `0.02`

    The amount of noise added to the blur, which hides color banding. Set it to
    `0` to disable noise.

### `brightness`

:   **type:** Float  
    **Default:** `1.0`

    A multiplier applied to the color of the blur.

### `saturation`

:   **type:** Float  
    **Default:** `1.1`

    The saturation of the blur, where `1` leaves the colors unchanged, `0` makes
    them grayscale, and values above `1` make them more vivid.

### `ignore_alpha`

:   **type:** Float, between `0` and `1`  
    **Default:** `0.05`

    The content alpha up to which the blur behind a window fades in. Where the
    window's content is fainter than this, the blur is drawn only partly, in
    proportion, so barely visible content does not get a full-strength blur
    behind it.

## Default
```yaml
blur:
  enabled: true
  passes: 3
  offset: 2.5
  noise: 0.02
  brightness: 1.0
  saturation: 1.1
  ignore_alpha: 0.05
```
