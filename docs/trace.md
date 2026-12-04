# Streamed Trace JSON

Model 3 can emit a machine-readable trace on stderr while keeping program stdout
unchanged:

```sh
build/sqvm run app.sl3 --trace-json >program.out 2>trace.ndjson
```

The format is newline-delimited JSON. It is intentionally append-only and simple
enough to stream into another process without loading the full run in memory.

## Meta

The first line describes the topology:

```json
{
  "format": "oisc-stream-trace-v1",
  "type": "meta",
  "model": 3,
  "streams": 2,
  "strict_channels": true,
  "links": [
    {"source": 1, "target": 0, "channel": 0, "capacity": 1}
  ]
}
```

`links` contains the queues declared by `.queue` or `wrap-streamed --queue`.
When `strict_channels` is true, this list is also the complete allowed topology.

## Events

Every subsequent object has a monotonically increasing `seq` and a `type`.

| Type | Meaning | Important fields |
| --- | --- | --- |
| `step` | An instruction is about to execute | `stream`, `pc`, `a`, `b`, `c`, `retired` |
| `wait` | A stream blocks on send/recv | `direction`, `peer`, `channel`, queue fields |
| `wake` | A blocked stream becomes runnable | same as `wait`, plus transferred `value` |
| `transfer` | A send or receive completes | same as `wake` |
| `halt` | One stream halts | `stream`, `pc`, `retired` |
| `exit` | The whole machine exits | `stream`, `code`, `retired` |
| `deadlock-wait` | One stream is waiting in a deadlock | `direction`, `peer`, `channel`, `pc` |
| `deadlock` | No remaining stream can progress | no extra fields |
| `error` | A runtime or strict-topology error stops the machine | `kind`, `stream`, `pc`, `message` |

`pc` is a string in `bank:offset` hexadecimal form. Unsigned 32-bit instruction
operands are emitted as JSON numbers. `retired` is the machine-wide retired
instruction count after the event's operation.

Example:

```json
{"seq":4,"type":"transfer","direction":"send","stream":1,"peer":0,"channel":3,"value":42,"queue_depth":1,"capacity":3,"retired":1,"pc":"01:000000"}
```

## Validation

The default suite checks that every line is valid JSON, that `seq` is
contiguous, and that successful runs contain step, wait, wake, transfer, halt
and exit events:

```sh
make test
```

`--trace-json` cannot be combined with human `--trace` or `--stats`, so stderr
remains a clean NDJSON stream. A deadlocked machine exits with status 1 after
emitting all `deadlock-wait` events and the final `deadlock` event.

The browser examples can be regenerated from the current VM with:

```sh
make trace-examples
```
