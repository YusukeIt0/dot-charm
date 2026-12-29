"""Listen for Linux network recovery hints without probing an external host."""
import asyncio
import socket
import struct

# Linux rtnetlink.h multicast groups: link, IPv4/IPv6 addresses and routes.
_GROUPS = 0x01 | 0x10 | 0x100 | 0x40 | 0x400
_HEADER = struct.Struct("=IHHII")
_NEWLINK, _NEWADDR, _NEWROUTE = 16, 20, 24
_IP = (2, 10)  # Linux AF_INET, AF_INET6


def _possible_path(data):
    offset = 0
    while len(data) - offset >= _HEADER.size:
        size, kind, _, _, _ = _HEADER.unpack_from(data, offset)
        if size < _HEADER.size or offset + size > len(data):
            return False
        body = data[offset + _HEADER.size:offset + size]
        offset += (size + 3) & ~3
        if kind == _NEWLINK and len(body) >= 16:
            flags, = struct.unpack_from("=I", body, 8)
            if flags & 0x49 == 0x41:  # UP and RUNNING, excluding LOOPBACK
                return True
        elif kind == _NEWADDR and len(body) >= 8 and body[0] in _IP:
            if body[3] == 0 and not body[2] & 0x48:  # global, not tentative or DAD-failed
                return True
        elif kind == _NEWROUTE and len(body) >= 12 and body[0] in _IP:
            if body[1] == 0 and body[7] == 1:  # unicast default route
                return True
    return False


async def watch_routes(refresh):
    loop = asyncio.get_running_loop()
    try:
        sock = socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, socket.NETLINK_ROUTE)
    except (AttributeError, OSError):
        return
    with sock:
        try:
            sock.setblocking(False)
            sock.bind((0, _GROUPS))
            while True:
                data, sender = await loop.sock_recvfrom(sock, 65536)
                if sender[0] != 0 or not _possible_path(data):
                    continue
                # Link, address and route updates often arrive together. Give
                # the route time to settle, without extending the window.
                try:
                    async with asyncio.timeout(0.5):
                        while True:
                            await loop.sock_recvfrom(sock, 65536)
                except TimeoutError:
                    pass
                await refresh()
        except (OSError, NotImplementedError):
            # Restricted environments can still use the relay's normal retry.
            return
