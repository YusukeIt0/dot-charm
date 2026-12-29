"""Exercise kernel notifications without changing the host's network."""
import asyncio
import struct
import unittest
from unittest.mock import AsyncMock, patch

from dotcharm.host.routes import _possible_path, watch_routes


def message(kind, body):
    return struct.pack("=IHHII", 16 + len(body), kind, 0, 0, 0) + body


def link(flags):
    return message(16, struct.pack("=BBHiII", 0, 0, 0, 1, flags, 0))


def address(family, flags=0, scope=0):
    return message(20, struct.pack("=BBBBI", family, 24, flags, scope, 1))


def route(family, prefix=0, kind=1):
    return message(24, struct.pack("=8BI", family, prefix, 0, 0, 254, 0, 0, kind, 0))


class Routes(unittest.IsolatedAsyncioTestCase):
    def test_only_possible_paths_in_complete_messages(self):
        for packet in (link(0x41), address(2), address(10), route(2), route(10)):
            self.assertTrue(_possible_path(packet))
            self.assertTrue(_possible_path(link(0) + packet))
            self.assertFalse(_possible_path(packet[:-1]))
        for packet in (link(1), link(0x49), address(10, flags=0x40), address(2, scope=253),
                       route(2, prefix=24), route(10, kind=7), message(25, bytes(12)),
                       bytes(16) + link(0x41), message(20, b"")):
            self.assertFalse(_possible_path(packet))

    async def test_only_kernel_events_coalesce_and_cancellation_closes_socket(self):
        loop = asyncio.get_running_loop()
        packets = asyncio.Queue()
        refreshed = asyncio.Event()

        async def receive(sock, size):
            return await packets.get()

        retry = AsyncMock(side_effect=refreshed.set)
        with patch("dotcharm.host.routes.socket") as socket, \
                patch("dotcharm.host.routes._possible_path", wraps=_possible_path) as parse, \
                patch.object(loop, "sock_recvfrom", side_effect=receive):
            sock = socket.socket.return_value
            packets.put_nowait((link(0x41), (123, 1)))
            packets.put_nowait((link(0), (0, 1)))
            task = asyncio.create_task(watch_routes(retry))
            try:
                await asyncio.sleep(0)
                parse.assert_called_once_with(link(0))
                retry.assert_not_awaited()
                for packet in (link(0x41), address(2), route(2)):
                    packets.put_nowait((packet, (0, 1)))
                await asyncio.wait_for(refreshed.wait(), 2)
                self.assertTrue(packets.empty())
                packets.put_nowait((route(10), (0, 1)))
                await asyncio.sleep(0)
                self.assertTrue(packets.empty())
            finally:
                task.cancel()
                with self.assertRaises(asyncio.CancelledError):
                    await task
            sock.__exit__.assert_called_once()
            retry.assert_awaited_once_with()

    async def test_unavailable_notifications_leave_normal_polling_alone(self):
        retry = AsyncMock()
        with patch("dotcharm.host.routes.socket") as socket:
            socket.socket.side_effect = OSError
            await watch_routes(retry)
            socket.socket.side_effect = None
            sock = socket.socket.return_value
            sock.bind.side_effect = PermissionError
            await watch_routes(retry)
            sock.bind.side_effect = None
            with patch.object(asyncio.get_running_loop(), "sock_recvfrom", side_effect=OSError):
                await watch_routes(retry)
            self.assertEqual(sock.__exit__.call_count, 2)
        retry.assert_not_awaited()
