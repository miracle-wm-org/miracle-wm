# Blur
Blurs the area behind windows that can be seen through.

A window is blurred behind when either:

- **Its content is transparent.** For example, a terminal with a translucent
  background. Only the parts of the window that its client has not declared
  opaque (through the Wayland opaque region) are blurred, so opaque windows cost
  nothing, and a window with transparent rounded corners only has its corners
  blurred.
- **It is drawn with an alpha below 1.** This is the alpha set on the window by
  a plugin or command, combined with the alpha of any animation and of its
  workspace. The whole window is then blurred, including while it fades in and
  out, and the blur fades along with it.

In both cases, nothing is blurred where the window's content is fully
transparent (an alpha of exactly 0), such as client-side shadows or gaps the
client leaves empty, or where the window has no content at all.

Panels, launchers, notifications and other shell surfaces are blurred behind
in the same way as windows. Desktop backgrounds (surfaces beneath the windows
that cover the whole output) and the cursor are not.

A window deformed by a plugin geometry shader (such as wobbly windows) has its
blur deformed with it. While it is deformed, the blur covers the whole output
behind the window, which costs more to draw.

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
```

## Properties

### `enabled`

:   **type:** Boolean  
    **Default:** `true`

    Whether or not windows drawn with an alpha below 1 are blurred.

### `passes`

:   **type:** Integer, between 1 and 6  
    **Default:** `3`

    The number of times the area behind the window is halved in size and blurred
    before it is scaled back up. Each pass roughly doubles the strength of the
    blur, and costs more to draw.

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

## Default
```yaml
blur:
  enabled: true
  passes: 3
  offset: 2.5
  noise: 0.02
  brightness: 1.0
  saturation: 1.1
```
