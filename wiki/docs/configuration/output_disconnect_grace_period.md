# Output Disconnect Grace Period

When an output is disconnected, its workspaces need to move to an output that is still connected. `output_disconnect_grace_period_milliseconds` controls how long miracle-wm waits before moving them.

If the same output reconnects before the grace period elapses, it takes back its workspaces as though it had never left. This matters most when waking from sleep because outputs tend to come back one at a time. Without a grace period every workspace would end up on whichever output happened to turn on first.

If a different output connects instead, the workspaces wait out the rest of the grace period before moving to it. If no output is connected when the grace period elapses (e.g. while asleep), they keep waiting and the grace period starts over once an output connects.

While an output is in its grace period, its workspaces are not shown anywhere. Switching to one of them brings it over to the focused output right away.

## Example
```yaml
# ~/.config/miracle-wm/config.yaml

output_disconnect_grace_period_milliseconds: 5000  # wait 5 seconds for an output to come back
```

## Schema

```yaml
output_disconnect_grace_period_milliseconds: <integer>
```

## Properties

### `output_disconnect_grace_period_milliseconds`

:   <small>required</small> **type:** Integer

    How long, in milliseconds, the workspaces of a disconnected output wait for that output to reconnect before they move to another output. Must be non-negative. `0` moves them as soon as the output disconnects.

## Default
```yaml
output_disconnect_grace_period_milliseconds: 3000
```
