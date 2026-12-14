#!/usr/bin/env python3
"""mitroley relay. Copyright (c) 2026 Ayan Mitra. All rights reserved.

Lets people work on one mitroley session from different networks. The Mac sharing a session and the Macs joining it
each connect out to this program, and it passes their messages between them. It cannot read them: every message is
encrypted on the Macs with a secret that never comes here.

Needs only Python 3.8 or newer, nothing else.

    python3 relay.py                 listens on port 8787
    PORT=9000 python3 relay.py       another port

It speaks WebSocket, so it can sit behind nginx or Caddy for a wss:// address.
"""
import asyncio, base64, hashlib, json, os, re, struct, sys, time

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
MAX_MESSAGE = 2 << 20      # bytes in one message
MAX_ROOMS = 300
MAX_GUESTS = 12
IDLE = 90                  # seconds of silence before a connection is dropped (the Macs ping every 20)
SEND_WAIT = 30             # seconds a slow receiver is waited for
ROOM = re.compile(r"^[A-Z0-9]{4,12}$")


class Closed(Exception):
    pass


class Socket:
    def __init__(self, reader, writer):
        self.r, self.w = reader, writer
        self.lock = asyncio.Lock()
        self.open = True

    async def send(self, op, data=b""):
        if not self.open:
            return
        n = len(data)
        if n < 126:
            head = struct.pack("!BB", 0x80 | op, n)
        elif n < 65536:
            head = struct.pack("!BBH", 0x80 | op, 126, n)
        else:
            head = struct.pack("!BBQ", 0x80 | op, 127, n)
        try:
            async with self.lock:
                self.w.write(head + data)
                await asyncio.wait_for(self.w.drain(), SEND_WAIT)
        except Exception:
            self.open = False
            self.w.close()

    async def text(self, obj):
        await self.send(1, json.dumps(obj).encode())

    async def close(self, code=1000, why=""):
        if self.open:
            if why:
                # The reason goes first and the line is held a moment: a line closed straight after it opens can be
                # seen by the Mac as a failed connection, with the reason lost.
                await self.text({"bye": why})
                self.open = False
                asyncio.ensure_future(self._finish(code))
                return
            await self._finish(code, wait=0)
            return
        self._drop()

    async def _finish(self, code, wait=1.0):
        if wait:
            await asyncio.sleep(wait)
        n = struct.pack("!BBH", 0x88, 2, code)
        try:
            async with self.lock:
                self.w.write(n)
                await asyncio.wait_for(self.w.drain(), 5)
        except Exception:
            pass
        self.open = False
        self._drop()

    def _drop(self):
        try:
            self.w.close()
        except Exception:
            pass

    async def _frame(self):
        b = await asyncio.wait_for(self.r.readexactly(2), IDLE)
        fin, op, masked, n = b[0] & 0x80, b[0] & 0x0F, b[1] & 0x80, b[1] & 0x7F
        if n == 126:
            n = struct.unpack("!H", await self.r.readexactly(2))[0]
        elif n == 127:
            n = struct.unpack("!Q", await self.r.readexactly(8))[0]
        if n > MAX_MESSAGE or not masked:
            raise Closed()
        mask = await self.r.readexactly(4)
        data = await asyncio.wait_for(self.r.readexactly(n), IDLE)
        if n:
            # Unmask in one go: far faster than a byte at a time.
            key = (mask * (n // 4 + 1))[:n]
            data = (int.from_bytes(data, "big") ^ int.from_bytes(key, "big")).to_bytes(n, "big")
        return fin, op, data

    async def recv(self):
        """The next whole message as (is_text, bytes). Raises Closed when the other end goes."""
        parts, kind, size = [], None, 0
        while True:
            try:
                fin, op, data = await self._frame()
            except (asyncio.IncompleteReadError, asyncio.TimeoutError, ConnectionError, OSError):
                raise Closed()
            if op == 8:
                raise Closed()
            if op == 9:
                await self.send(10, data)
                continue
            if op == 10:
                continue
            if op in (1, 2):
                kind, parts, size = op, [], 0
            elif op != 0 or kind is None:
                raise Closed()
            parts.append(data)
            size += len(data)
            if size > MAX_MESSAGE:
                raise Closed()
            if fin:
                return kind == 1, b"".join(parts)


class Room:
    def __init__(self, host):
        self.host = host
        self.guests = {}
        self.next = 1


rooms = {}


async def handshake(reader, writer):
    """Answers the opening request. Returns the path asked for, or None when it was not a WebSocket request."""
    head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 10)
    if len(head) > 8192:
        return None
    lines = head.decode("latin-1").split("\r\n")
    parts = lines[0].split(" ")
    if len(parts) < 2 or parts[0] != "GET":
        return None
    headers = {}
    for line in lines[1:]:
        if ":" in line:
            k, v = line.split(":", 1)
            headers[k.strip().lower()] = v.strip()
    key = headers.get("sec-websocket-key")
    if "websocket" not in headers.get("upgrade", "").lower() or not key:
        body = b"mitroley relay\n"
        writer.write(b"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %d\r\nConnection: close\r\n\r\n" % len(body) + body)
        await writer.drain()
        return None
    accept = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
    writer.write(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n" % accept).encode())
    await writer.drain()
    return parts[1].split("?")[0]


async def serve_host(sock, name):
    if name in rooms:
        return await sock.close(4009, "taken")
    if len(rooms) >= MAX_ROOMS:
        return await sock.close(4008, "busy")
    room = rooms[name] = Room(sock)
    log("room %s opened (%d open)" % (name, len(rooms)))
    await sock.text({"ready": True})
    try:
        while True:
            is_text, data = await sock.recv()
            if is_text:
                try:
                    m = json.loads(data)
                except ValueError:
                    continue
                g = room.guests.pop(m.get("kick"), None) if isinstance(m, dict) else None
                if g:
                    # A wrong secret, or the one sharing has let this person go.
                    await g.close(4001, "ended" if m.get("why") == "ended" else "code")
            elif len(data) >= 4:
                g = room.guests.get(struct.unpack("!I", data[:4])[0])
                if g:
                    await g.send(2, data[4:])
    except Closed:
        pass
    finally:
        rooms.pop(name, None)
        for g in list(room.guests.values()):
            await g.close(4000, "ended")
        log("room %s closed" % name)


async def serve_guest(sock, name):
    room = rooms.get(name)
    if room is None:
        return await sock.close(4004, "none")
    if len(room.guests) >= MAX_GUESTS:
        return await sock.close(4008, "full")
    n = room.next
    room.next += 1
    room.guests[n] = sock
    tag = struct.pack("!I", n)
    await sock.text({"ready": True})
    await room.host.text({"joined": n})
    try:
        while True:
            is_text, data = await sock.recv()
            if not is_text:
                await room.host.send(2, tag + data)
    except Closed:
        pass
    finally:
        if room.guests.pop(n, None) is not None:
            await room.host.text({"left": n})


async def client(reader, writer):
    sock = None
    try:
        path = await handshake(reader, writer)
        if path is None:
            return
        sock = Socket(reader, writer)
        m = re.match(r"^/(host|join)/([^/]+)$", path)
        if not m or not ROOM.match(m.group(2)):
            return await sock.close(4002, "bad")
        await (serve_host if m.group(1) == "host" else serve_guest)(sock, m.group(2))
    except Exception:
        pass
    finally:
        if sock:
            await sock.close()
        else:
            try:
                writer.close()
            except Exception:
                pass


def log(text):
    print(time.strftime("%Y-%m-%d %H:%M:%S"), text, flush=True)


async def main():
    port = int(os.environ.get("PORT", "8787"))
    server = await asyncio.start_server(client, os.environ.get("HOST", "0.0.0.0"), port, limit=MAX_MESSAGE + 64)
    log("mitroley relay listening on port %d" % port)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        sys.exit(0)
