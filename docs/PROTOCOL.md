# AtlasDB protocol — local CLI and binary TCP v1

## Local CLI (Phase 2)

With no arguments, the executable opens an interactive in-memory session. `--batch`
suppresses the banner and prompts for redirected input. Without a directory the process
has volatile data; `--data-dir PATH` enables persistent WAL storage. Optional
`--durability sync|buffered` requires a data directory, defaults to sync. EOF or QUIT/EXIT
ends the session. This mode uses no sockets. Errors in individual commands do not terminate
the session; startup storage errors, stream I/O errors or unexpected allocation exceptions
exit nonzero. Commands flush responses in both modes.

- One command per line; LF and CRLF are recognized, as is a final unterminated line.
- Spaces and tabs separate tokens outside quotes. Blank lines are ignored.
- Commands are case-insensitive ASCII and cannot be quoted. Keys/values are case-sensitive.
- Arguments are unquoted printable ASCII without space, tab, quotes or backslashes,
  or double-quoted printable ASCII (including spaces). Inside quotes only `\"` and
  `\\` escapes are accepted. No concatenated arguments or comments.
- Non-ASCII bytes and control characters in the input are rejected. The C++ engine
  itself accepts arbitrary byte strings, including NUL, and empty values. Keys cannot be empty.
- Maximum raw line length before LF is 2,099,232 bytes (including optional CR).
  Excess bytes are drained without unbounded buffer growth; one LIMIT_EXCEEDED response
  is emitted and the session resumes. The direct parser independently checks its input size.
- Wrong arity, invalid escapes or unknown commands yield INVALID_REQUEST. An empty key
  reaches the engine and is rejected. Oversized keys/values or capacity yield LIMIT_EXCEEDED.

| Command | Arguments | Response |
|---|---|---|
| SET | key value | OK or status |
| GET | key | VALUE "escaped value" or status |
| DELETE | key | OK or NOT_FOUND (or error) |
| EXISTS | key | 1 or 0 (or error) |
| EXPIRE | key seconds | OK, NOT_FOUND or error |
| TTL | key | -1 (permanent), positive remaining seconds, NOT_FOUND or error |
| PING | none | PONG or IO_ERROR if storage unhealthy |
| STATS | none | keys=N payload_bytes=N read_ops=N write_ops=N |
| HELP | none | command summary |
| QUIT / EXIT | none | no response; session ends |

GET's VALUE prefix and quotes distinguish empty values and values equal to status words.
Output quotes and backslashes are escaped; nonprintable or non-ASCII stored bytes
are rendered as `\xHH`, output-only notation. Status strings: OK, NOT_FOUND,
INVALID_REQUEST, LIMIT_EXCEEDED, INTERNAL_ERROR, IO_ERROR. Invalid syntax does not count as
an engine call. read_ops counts all dispatched GET/EXISTS/TTL calls, write_ops all
SET/DELETE/EXPIRE calls, including misses, rejected keys and limits; saturate at uint64 max.
PING, STATS, HELP, QUIT and parser errors do not increment counters. STATS is a consistent
mutex-protected snapshot; payload_bytes is the sum of live key and value lengths,
not RSS or allocated storage. Persistent STATS additionally reports
`wal_bytes=N repaired_bytes=N durability=sync|buffered healthy=0|1`.
wal_bytes is the confirmed prefix including the header; a failed append may have
left extra physical bytes. repaired_bytes is the startup truncation count.
When unhealthy, GET/SET/DELETE/EXISTS/EXPIRE/TTL and PING return IO_ERROR until reopen;
STATS is diagnostic, reflects last confirmed in-memory state, not recovered state.
An IO_ERROR command is not proof that the operation did not reach disk.
EXPIRE seconds is unsigned ASCII decimal, 0–31,536,000 (365 days); signs,
non-digits and overflow are invalid. 0 immediately deletes a live key.
Missing or already expired keys return NOT_FOUND and are not logged.
SET clears a prior expiry, DELETE removes it, EXPIRE replaces it. TTL returns
-1 for a permanent live key, otherwise the ceiling of remaining milliseconds/1000.
At the exact deadline the key is absent for all commands. Invalid durations
are rejected before dispatch; the C++ engine also validates bounds. Expiry
reclamation does not increment write_ops. STATS sweeps all due entries for exact
live counts (up to the key cap) and retains its existing output schema.

## TCP protocol v1 (Phase 3, extended in Phase 5)

Apply `--serve` to start a TCP listener instead of the local CLI. Optional `--port N`
defaults to 6380 (0 selects an ephemeral port); the first stdout line identifies
the bound port as `LISTENING 127.0.0.1:N`. Only IPv4 loopback is supported—there
is no bind-address option, authentication or TLS. Do not expose it via port forwarding
or a public gateway. `--serve` and `--batch` are mutually exclusive.

### Framing (requests and responses)

All lengths use unsigned **big-endian** 32-bit integers. A frame consists of a 4-byte
payload length (not including itself), followed by exactly that many payload bytes.
Allowed payload size: 2 through 1,052,672 bytes inclusive.

Request payload:

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 1 | Command ID |
| 1 | 1 | Argument count |
| 2 onward | variable | Each argument: 4-byte length followed by exactly that many raw bytes |

There is no newline, escaping, text encoding or NUL termination. Arguments are binary-safe.
A zero-length value is allowed; a zero-length key is rejected by the Engine.
The parser validates exact argument count, all lengths and the complete payload boundary
before copying argument bytes. Unknown command IDs, wrong arity and malformed payload
are invalid. The engine independently enforces key/value and aggregate storage limits.

Response payload uses the same frame and field encoding, except byte 0 is the status
code and byte 1 is the response field count. One response per well-formed request, in
request order. No pipelined execution, multiplexing, automatic retries or exactly-once semantics.
Clients may send multiple frames together; the server processes them sequentially.
A failed connection after dispatch does not prove a mutation did not apply.

| ID | Command | Arguments | OK fields |
|---:|---|---|---|
| 1 | GET | key | 1 raw value (possibly empty) |
| 2 | SET | key, value | 0 |
| 3 | DELETE | key | 0 |
| 4 | EXISTS | key | 1 ASCII field: 1 or 0 |
| 5 | PING | none | 1 ASCII field: PONG |
| 6 | STATS | none | 9 ASCII fields (see below) |
| 7 | EXPIRE | key, ASCII seconds | 0 |
| 8 | TTL | key | 1 ASCII signed decimal field (-1 or positive seconds) |

| Code | Name |
|---:|---|
| 0 | OK |
| 1 | NOT_FOUND |
| 2 | INVALID_REQUEST |
| 3 | LIMIT_EXCEEDED |
| 4 | IO_ERROR |
| 5 | INTERNAL_ERROR |
| 6 | SERVER_BUSY |

Non-OK responses have zero fields. GET/DELETE misses yield NOT_FOUND;
EXISTS for a missing key succeeds with 0. Validly framed commands rejected by
the engine do not close the connection. A malformed payload or too-small frame
gets INVALID_REQUEST then close; oversized length gets LIMIT_EXCEEDED then close
without allocating/reading its body. EOF, read/write deadline and transport error
close the connection; errors are best effort if the socket is writable. Admission
at capacity receives an unsolicited SERVER_BUSY frame and close, best effort;
there is no additional worker or request queue.

STATS always returns the following nine fields in order (ASCII decimal integers
except durability): keys=N, payload_bytes=N, read_ops=N, write_ops=N,
persistent=0|1, wal_bytes=N, repaired_bytes=N, durability=none|sync|buffered,
healthy=0|1. Volatile mode uses zero WAL counts and durability=none.
The snapshot is engine-wide across all clients; replay doesn't increment counters.

### Golden examples (hexadecimal)

```text
PING request:    000000020500
PONG response:   0000000a000100000004504f4e47
GET k request:   000000070101000000016b
NOT_FOUND:       000000020100
SET k NUL,x:     0000000d0202000000016b000000020078
OK empty fields: 000000020000
```

### Bounds and deadlines

Default 8 active workers/connections, configurable 1–64 with `--max-clients`.
The OS manages a bounded listen backlog requested at that size; no unbounded
application-level queue. Default idle deadline 30,000 ms for the first header byte
(`--idle-ms`), absolute 5,000 ms for the remainder of the request frame from
the first byte (`--request-ms`), and separate same-duration response write
deadline. Both timeout flags accept 20–120,000 ms. Partial reads/writes never reset
the frame deadline. Timeouts bound network waits, not engine dispatch or OS disk sync.
The implementation polls nonblocking sockets at at most 100 ms intervals for shutdown.
SIGINT/Ctrl+C and SIGTERM request stop, stop accepting, cancel socket waits and join
workers; in-progress engine writes may finish before shutdown. Linux SIGTERM verified;
Windows console signal behavior still pending verification for Phase 3.

A client cannot hold a lock while waiting on another client's socket response.
A single engine mutex serializes map/WAL access. The native handles are RAII-owned;
no whole-file/network queue allocation is driven by an unchecked frame length.
Default worker memory remains bounded by a small number of frame/value copies per
client, but no total RSS ceiling is promised. No authentication, encryption, remote bind,
multiplexing, TLS or cross-language compatibility claims beyond the included Python client.
