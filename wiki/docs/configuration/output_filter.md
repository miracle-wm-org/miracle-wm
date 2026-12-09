# Output Filter
Apply a custom output filter to the final render via a shader.

## Example
This example applies a grayscale filter to the output:

```yaml
# ~/.config/miracle-wm/config.yaml

output_filter:
    shader_path: ~/.config/miracle-wm/shaders/filters/grayscale.frag
```

Here is the corresponding shader file:

```c
// ~/.config/miracle-wm/shaders/filters/grayscale.frag

vec4 effect(vec2 uv) {
    vec4 col = src(uv);
    float s = (col[0] + col[1] + col[2]) / 3.0;
    return vec4(s, s, s, col[3]);
}
```

## Schema

```yaml
output_filter:
  shader_path: <string>
```

## Properties

### `shader_path`

:   <small>required</small> **type:** String (filesystem path)

    Path to the fragment shader code for this filter. Tildes (`~`) are respected and will resolve to the appropriate home directory. Shaders can be placed in any directory.
    
    The shader is written in GLSL ES 3.20 and must define a function named `effect` with the following signature:
    
    ```c
    // This method takes in a texture coordinate and expects the user
    // to output a color. Note that the coordinate is relative to the
    // whole output, not an individual window.
    vec4 effect(vec2 uv) {
        vec4 originalColor = src(uv);
        /// Do some changes on the color...
        return vec4(...);  /// Return a new color
    }
    ```
    
    Miracle will call this method to resolve the color. The shader must not have a `#version` line or a `main` function.
    
    The following are available to the shader:
    
    | Name | Description |
    |------|-------------|
    | `vec4 src(vec2 uv)` | The color of the output at a texture coordinate |
    | `vec4 original(vec2 uv)` | The same as `src` for a filter loaded from this file |
    | `uniform vec2 u_size` | The size of the output in pixels |
    | `uniform float u_time` | Seconds since Miracle started |
    | `uniform float u_time_of_day` | Seconds since local midnight |
    
    The shader will automatically reload when it is changed. If the shader fails to compile for whatever reason (e.g., bad path or poor program), then the error will be logged to the console and Miracle will use the default shader instead.
    
    Miracle ships a number of default shaders that are installed in `/usr/share/miracle-wm/shaders/output_filter`.

## Default
```yaml
output_filter:
  shader_path: null
```

