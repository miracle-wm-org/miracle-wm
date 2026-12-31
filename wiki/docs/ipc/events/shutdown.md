# shutdown (0x80000006)
Sent right before the miracle shuts down.

## Payload
```json
{
    "change": "restart" | "exit"
}
```

- `restart`: miracle is shutting down because of the [restart](../commands/restart.md) command
- `exit`: miracle is shutting down for any other reason

## Example
The following will be sent during a normal shutdown scenario:

```json
{
    "change": "exit"
}
```
