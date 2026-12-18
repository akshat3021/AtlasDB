"""AtlasDB loopback binary protocol client. No third-party dependencies."""
import argparse
import socket
import struct

MAX_PAYLOAD = 1052672
COMMANDS = {"GET": (1, 1), "SET": (2, 2), "DELETE": (3, 1),
            "EXISTS": (4, 1), "PING": (5, 0), "STATS": (6, 0), "EXPIRE": (7, 2), "TTL": (8, 1)}
STATUSES = ("OK", "NOT_FOUND", "INVALID_REQUEST", "LIMIT_EXCEEDED",
            "IO_ERROR", "INTERNAL_ERROR", "SERVER_BUSY")


def request_frame(command, *args):
    opcode, arity = COMMANDS[command.upper()]
    if len(args) != arity or any(not isinstance(arg, bytes) for arg in args):
        raise ValueError("wrong argument count or non-bytes argument")
    if 2 + sum(4 + len(arg) for arg in args) > MAX_PAYLOAD:
        raise ValueError("request exceeds frame limit")
    payload = bytes((opcode, arity)) + b"".join(struct.pack(">I", len(a)) + a for a in args)
    return struct.pack(">I", len(payload)) + payload


def receive_exact(sock, length):
    chunks = bytearray()
    while len(chunks) < length:
        part = sock.recv(length - len(chunks))
        if not part:
            raise EOFError("connection closed; write outcome may be uncertain")
        chunks.extend(part)
    return bytes(chunks)


def read_response(sock):
    length = struct.unpack(">I", receive_exact(sock, 4))[0]
    if not 2 <= length <= MAX_PAYLOAD:
        raise ValueError("invalid response length")
    payload = receive_exact(sock, length)
    code, count = payload[:2]
    if code >= len(STATUSES):
        raise ValueError("unknown response status")
    fields = []
    pos = 2
    for _ in range(count):
        if pos + 4 > length:
            raise ValueError("short response field header")
        size = struct.unpack_from(">I", payload, pos)[0]
        pos += 4
        if size > length - pos:
            raise ValueError("short response field")
        fields.append(payload[pos:pos + size])
        pos += size
    if pos != length:
        raise ValueError("trailing response data")
    return STATUSES[code], fields


class Client:
    """One ordered connection. Does not retry commands automatically."""
    def __init__(self, port=6380, timeout=10):
        self.socket = socket.create_connection(("127.0.0.1", port), timeout=timeout)

    def command(self, command, *args):
        try:
            self.socket.sendall(request_frame(command, *args))
            return read_response(self.socket)
        except BaseException:
            self.close()
            raise

    def close(self):
        self.socket.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def main():
    parser = argparse.ArgumentParser(description="Send a single AtlasDB command locally.")
    parser.add_argument("--port", type=int, default=6380)
    parser.add_argument("command", type=str.upper, choices=COMMANDS)
    parser.add_argument("args", nargs="*")
    args = parser.parse_args()
    try:
        with Client(args.port) as client:
            status, fields = client.command(args.command, *(s.encode("utf-8") for s in args.args))
        print(status)
        for field in fields:
            # repr avoids interpreting control characters on the terminal.
            print(repr(field) if args.command == "GET" else field.decode("ascii"))
        return 0 if status == "OK" else 1
    except (OSError, EOFError, ValueError) as exc:
        print(f"Command failed: {exc}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
