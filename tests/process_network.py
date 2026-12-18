"""Loopback integration tests using real TCP and the standard-library client."""
from concurrent.futures import ThreadPoolExecutor
import pathlib
import queue
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
from atlas_client import Client, MAX_PAYLOAD, read_response, request_frame


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


class Server:
    def __init__(self, program, *args):
        self.p = subprocess.Popen(
            [program, "--serve", "--port", "0", *args],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        q = queue.Queue()
        threading.Thread(target=lambda: q.put(self.p.stdout.readline()), daemon=True).start()
        try:
            line = q.get(timeout=10)
            require(line.startswith("LISTENING 127.0.0.1:"), "server failed to start")
            self.port = int(line.rsplit(":", 1)[1])
        except BaseException:
            self.close()
            raise

    def connect(self):
        return socket.create_connection(("127.0.0.1", self.port), timeout=4)

    def stop(self, graceful=False):
        if self.p.poll() is None:
            if graceful:
                self.p.send_signal(signal.SIGTERM)
            else:
                self.p.kill()
        return self.p.wait(timeout=8)

    def close(self):
        try:
            self.stop()
        finally:
            self.p.stdout.close()
            self.p.stderr.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def cmd(sock, command, *args):
    sock.sendall(request_frame(command, *args))
    return read_response(sock)


def closed(sock):
    try:
        require(sock.recv(1) == b"", "connection did not close")
    except ConnectionResetError:
        pass


def connect_available(server):
    # Reclaim a just-closed worker without depending on the accept-loop scheduling.
    deadline = time.monotonic() + 4
    while time.monotonic() < deadline:
        s = server.connect()
        try:
            status, fields = cmd(s, "PING")
            if (status, fields) == ("OK", [b"PONG"]):
                return s
            require(status == "SERVER_BUSY", "unexpected response when retrying slot")
        except (ConnectionResetError, BrokenPipeError, EOFError):
            pass
        except BaseException:
            s.close()
            raise
        s.close()
        time.sleep(.05)
    raise RuntimeError("worker slot not reclaimed")


def open_slot(server):
    with connect_available(server):
        pass


def crud(program):
    with Server(program) as server, Client(server.port) as c:
        require(c.command("PING") == ("OK", [b"PONG"]), "ping")
        key, value = b"k\x00\xff", b"\x00\xff\r\n"
        require(c.command("GET", key) == ("NOT_FOUND", []), "miss")
        require(c.command("SET", key, value) == ("OK", []), "binary set")
        require(c.command("GET", key) == ("OK", [value]), "binary get")
        require(c.command("EXISTS", key) == ("OK", [b"1"]), "exists")
        require(c.command("SET", key, b"") == ("OK", []), "overwrite")
        require(c.command("GET", key) == ("OK", [b""]), "empty value distinct")
        require(c.command("DELETE", key) == ("OK", []), "delete")
        require(c.command("GET", key) == ("NOT_FOUND", []), "deleted")
        require(c.command("EXISTS", key) == ("OK", [b"0"]), "exists miss")
        status, fields = c.command("STATS")
        require(status == "OK" and b"keys=0" in fields and b"read_ops=6" in fields and
                b"write_ops=3" in fields and b"persistent=0" in fields, "stats")


def fragmentation(program):
    with Server(program) as server, server.connect() as s:
        frame = request_frame("SET", b"fragmented", b"some value")
        for i in range(0, len(frame), 2):
            s.sendall(frame[i:i+2])
            time.sleep(.005)
        require(read_response(s) == ("OK", []), "split header and payload")
        s.sendall(request_frame("GET", b"fragmented") + request_frame("PING") +
                  request_frame("DELETE", b"fragmented") + request_frame("GET", b"fragmented"))
        require(read_response(s) == ("OK", [b"some value"]), "combined 1")
        require(read_response(s) == ("OK", [b"PONG"]), "combined 2")
        require(read_response(s) == ("OK", []), "combined 3")
        require(read_response(s) == ("NOT_FOUND", []), "combined 4")


def malformed(program):
    with Server(program) as server:
        for raw, expected in [
            (struct.pack(">I", 0), "INVALID_REQUEST"),
            (struct.pack(">I", MAX_PAYLOAD+1), "LIMIT_EXCEEDED"),
            (struct.pack(">I", 2)+b"\xff\x00", "INVALID_REQUEST"),
            (struct.pack(">I", 2)+b"\x01\x00", "INVALID_REQUEST"),
            (struct.pack(">I", 6)+b"\x01\x01\xff\xff\xff\xff", "INVALID_REQUEST"),
            (struct.pack(">I", 3)+b"\x05\x00x", "INVALID_REQUEST")]:
            with server.connect() as s:
                s.sendall(raw)
                require(read_response(s) == (expected, []), "malformed status")
                closed(s)
        # Disconnect mid-frame; a second client still works.
        with server.connect() as s:
            s.sendall(struct.pack(">I", 100)+b"\x02")
        open_slot(server)


def limits(program):
    with Server(program) as server, server.connect() as s:
        key, value = b"k"*1024, bytes(range(256))*4096
        require(cmd(s,"SET",key,value)==("OK",[]),"max SET")
        require(cmd(s,"GET",key)==("OK",[value]),"max binary GET")
        require(cmd(s,"SET",key+b"x",b"")==("LIMIT_EXCEEDED",[]),"key cap")
        require(cmd(s,"SET",key,value+b"x")==("LIMIT_EXCEEDED",[]),"value cap")
        require(cmd(s,"SET",b"",b"")==("INVALID_REQUEST",[]),"empty key")
        require(cmd(s,"GET",key)==("OK",[value]),"rejected overwrite changed value")
        require(cmd(s,"PING")==("OK",[b"PONG"]),"connection survives engine rejection")


def concurrent(program):
    with Server(program) as server:
        def worker(i):
            with Client(server.port) as c:
                for j in range(40):
                    key=f"{i}:{j}".encode()
                    require(c.command("SET",key,key)==("OK",[]),"concurrent set")
                    require(c.command("GET",key)==("OK",[key]),"concurrent get")
                    if j%2 == 0:
                        require(c.command("DELETE",key)==("OK",[]),"concurrent delete")
        with ThreadPoolExecutor(max_workers=4) as pool:
            list(pool.map(worker,range(4)))
        with Client(server.port) as c:
            status,fields=c.command("STATS")
            require(status=="OK" and b"keys=80" in fields and b"write_ops=240" in fields and
                    b"read_ops=160" in fields,"concurrent totals")


def capacity(program):
    with Server(program,"--max-clients","2") as server:
        with server.connect() as a, server.connect() as b:
            require(cmd(a,"PING")==("OK",[b"PONG"]),"admit first")
            require(cmd(b,"PING")==("OK",[b"PONG"]),"admit second")
            with server.connect() as excess:
                require(read_response(excess)==("SERVER_BUSY",[]),"busy response")
                closed(excess)
            require(cmd(a,"PING")==("OK",[b"PONG"]),"existing connection unaffected")
        open_slot(server)


def deadlines(program):
    with Server(program,"--max-clients","1","--idle-ms","800","--request-ms","800") as server:
        with server.connect() as idle:
            closed(idle)
        with connect_available(server) as slow:
            frame=request_frame("PING")
            slow.sendall(frame[:1])
            time.sleep(.25)
            slow.sendall(frame[1:2])
            time.sleep(.25)
            slow.sendall(frame[2:3])
            # No complete frame, despite repeated bytes. Absolute deadline expires.
            closed(slow)
        open_slot(server)


def slow_reader(program):
    with Server(program,"--max-clients","1","--request-ms","1000") as server:
        with server.connect() as slow:
            slow.setsockopt(socket.SOL_SOCKET,socket.SO_RCVBUF,1024)
            require(cmd(slow,"SET",b"k",b"v"*(1024*1024))==("OK",[]),"seed")
            # Many large replies overwhelm a non-reading peer's receive window.
            slow.sendall(request_frame("GET",b"k")*32)
            time.sleep(2.5)
            open_slot(server)  # Must work even while the slow socket stays open.


def persistence(program):
    with tempfile.TemporaryDirectory(prefix="atlasdb-net-") as directory:
        with Server(program,"--data-dir",directory) as server:
            with Client(server.port) as c:
                require(c.command("SET",b"k\x00",b"v\xff")==("OK",[]),"persist ACK")
                require(c.command("SET",b"gone",b"x")==("OK",[]),"seed delete")
                require(c.command("DELETE",b"gone")==("OK",[]),"delete ACK")
            server.stop()  # Actual process kill, not destructor.
        with Server(program,"--data-dir",directory) as server, Client(server.port) as c:
            require(c.command("GET",b"k\x00")==("OK",[b"v\xff"]),"persistent restart")
            require(c.command("GET",b"gone")==("NOT_FOUND",[]),"delete recovered")
            status,fields=c.command("STATS")
            require(status=="OK" and b"persistent=1" in fields and b"durability=sync" in fields,"persistent stats")


def ttl(program):
    with tempfile.TemporaryDirectory(prefix="atlas-ttl-net-") as directory:
        with Server(program,"--data-dir",directory) as server, Client(server.port) as c:
            key=b"k\x00"
            require(c.command("SET",key,b"old")==("OK",[]),"set")
            require(c.command("TTL",key)==("OK",[b"-1"]),"permanent")
            require(c.command("EXPIRE",key,b"3")==("OK",[]),"expire")
            require(c.command("EXPIRE",key,b"-1")==("INVALID_REQUEST",[]),"bad duration")
            status, fields = c.command("TTL",key)
            require(status=="OK" and len(fields)==1 and 1<=int(fields[0])<=3,"positive ttl")
            require(c.command("SET",b"keep",b"v")==("OK",[]),"timed mutation")
            server.stop()
        time.sleep(3.15)
        with Server(program,"--data-dir",directory) as server, Client(server.port) as c:
            require(c.command("GET",key)==("NOT_FOUND",[]),"expired across process kill")
            require(c.command("TTL",key)==("NOT_FOUND",[]),"ttl missing")
            require(c.command("GET",b"keep")==("OK",[b"v"]),"other key persisted")
            require(c.command("EXPIRE",b"keep",b"0")==("OK",[]),"zero expiry")
            require(c.command("EXISTS",b"keep")==("OK",[b"0"]),"immediate removal")


def stress(program):
    # Eight simultaneous workers, disjoint binary keys, expiry/recreation and
    # buffered process-only recovery. This is correctness, not a timing test.
    with tempfile.TemporaryDirectory(prefix="atlas-stress-") as directory:
        opts = ("--data-dir", directory, "--durability", "buffered", "--max-clients", "9")
        with Server(program,*opts) as server, Client(server.port) as control:
            gate = threading.Barrier(8, timeout=20)
            def worker(i):
                with Client(server.port, timeout=20) as c:
                    gate.wait()
                    for j in range(32):
                        k = bytes((i, j)) + b"\x00"
                        v = bytes(range(256))
                        require(c.command("SET",k,v)==("OK",[]),"stress set")
                        require(c.command("EXPIRE",k,b"30")==("OK",[]),"stress expiry")
                        require(c.command("SET",k,v[::-1])==("OK",[]),"stress overwrite")
                        require(c.command("TTL",k)==("OK",[b"-1"]),"stress deadline cleared")
                        require(c.command("GET",k)==("OK",[v[::-1]]),"stress binary")
                        if j % 2 == 0:
                            require(c.command("EXPIRE",k,b"0")==("OK",[]),"stress immediate expiry")
                            require(c.command("GET",k)==("NOT_FOUND",[]),"stress missing")
            with ThreadPoolExecutor(max_workers=8) as pool:
                list(pool.map(worker,range(8)))
            status, fields = control.command("STATS")
            require(status=="OK" and b"keys=128" in fields and b"write_ops=896" in fields
                    and b"read_ops=640" in fields and b"healthy=1" in fields,"stress counters")
            server.stop()
        with Server(program,*opts) as server, Client(server.port) as c:
            v = bytes(range(255,-1,-1))
            for i in range(8):
                for j in range(32):
                    k=bytes((i,j))+b"\x00"
                    require(c.command("GET",k)==(("NOT_FOUND",[]) if j%2==0 else ("OK",[v])),"stress recovery")


def shutdown(program):
    with Server(program,"--idle-ms","30000","--request-ms","30000") as server:
        with server.connect() as idle, server.connect() as partial:
            require(cmd(idle,"PING")==("OK",[b"PONG"]),"idle worker ready")
            partial.sendall(b"\x00")
            require(server.stop(graceful=True)==0,"graceful SIGTERM exit")
            closed(idle)
            closed(partial)


def cli_options(program):
    for args in (["--port","1"],["--serve","--batch"],["--serve","--port","65536"],
                 ["--serve","--port","-1"],["--serve","--max-clients","0"],
                 ["--serve","--request-ms","0"],["--serve","--idle-ms","120001"],
                 ["--serve","--port","0","--port","0"],["--serve","--port","12abc"]):
        p=subprocess.run([program,*args],capture_output=True,timeout=5)
        require(p.returncode==2,"invalid server arguments accepted")


if __name__ == "__main__":
    program,case=sys.argv[1:]
    {"crud":crud,"fragmentation":fragmentation,"malformed":malformed,
     "limits":limits,"concurrent":concurrent,"capacity":capacity,"deadlines":deadlines,
     "slow_reader":slow_reader,"persistence":persistence,"shutdown":shutdown,
     "cli_options":cli_options,"ttl":ttl,"stress":stress}[case](program)
