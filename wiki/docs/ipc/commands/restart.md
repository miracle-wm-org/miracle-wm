# restart
Shuts miracle down and then starts it again. Keep in mind that all of your windows that
are opened will be closed as a result of this.

To apply changes to your configuration without closing anything, use `reload` instead.

## Syntax
```sh
restart
```

## Example
```sh
miraclemsg restart
```

## Notes
- The command is refused while the session is locked.
- Applications are not asked to save their work first.
- miracle shuts down with exit code `75`, and it is the session script (`miracle-wm-session`) that
  starts it again. If you run `miracle-wm` directly or from your own script, then `restart` only
  shuts it down, unless your script handles that exit code.
- Clients subscribed to the [shutdown](../events/shutdown.md) event receive `"change": "restart"`.

## Links
- [i3 documentation](https://i3wm.org/docs/userguide.html#_reloading_restarting_exiting)
