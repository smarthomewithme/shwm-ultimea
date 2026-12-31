"""One local BLE session; HA chooses a local adapter or active Bluetooth proxy."""
from __future__ import annotations
import asyncio
from contextlib import asynccontextmanager

from bleak_retry_connector import BleakClientWithServiceCache, establish_connection
from homeassistant.components import bluetooth
from .protocol import COMMON, Frame, FrameStream, ProtocolError, Session

class BleLink:
    def __init__(self, client):
        self.client = client
        self.stream = FrameStream()
        self.pending = None
        self.expected = None
        self.out = None
        self.incoming = None
        self.next_send = 0.0

    def notification(self, _sender, data):
        for frame in self.stream.feed(bytes(data)):
            if (self.pending and not self.pending.done() and
                    (frame.group, frame.command) == self.expected):
                self.pending.set_result(frame.payload)

    async def start(self):
        service = self.client.services.get_service(COMMON["service"])
        if service is None:
            raise ProtocolError("ULTIMEA common service not found")
        self.out = service.get_characteristic(COMMON["write"])
        self.incoming = service.get_characteristic(COMMON["notify"])
        if (self.out is None or self.incoming is None or
                "write-without-response" not in self.out.properties or
                "notify" not in self.incoming.properties):
            raise ProtocolError("Unqualified GATT characteristics")
        await self.client.start_notify(self.incoming, self.notification)

    async def dispatch(self,frame: Frame):
        if self.pending is not None:raise ProtocolError("Concurrent request")
        wire=frame.encode()
        if len(wire)>self.out.max_write_without_response_size:raise ProtocolError("ATT MTU too small")
        await asyncio.sleep(max(0,self.next_send-asyncio.get_running_loop().time()))
        await self.client.write_gatt_char(self.out,wire,response=False)
        await asyncio.sleep(.3)

    async def request(self, frame: Frame):
        if self.pending is not None:
            raise ProtocolError("Concurrent request")
        loop=asyncio.get_running_loop()
        await asyncio.sleep(max(0,self.next_send-loop.time()))
        wire = frame.encode()
        if len(wire) > self.out.max_write_without_response_size:
            raise ProtocolError("ATT MTU too small")
        self.stream.buffer.clear()
        self.expected = (frame.group, frame.command)
        self.pending = asyncio.get_running_loop().create_future()
        future = self.pending
        try:
            await self.client.write_gatt_char(self.out, wire, response=False)
            return await asyncio.wait_for(future, timeout=3.0)
        finally:
            if not future.done():
                future.cancel()
            self.pending = self.expected = None
            self.next_send=loop.time()+(.2 if frame.group==2 else .06)

@asynccontextmanager
async def connect(hass, address):
    device = bluetooth.async_ble_device_from_address(hass, address, connectable=True)
    if device is None:
        raise ProtocolError("Soundbar not reachable via an active Bluetooth adapter/proxy")
    client = await establish_connection(BleakClientWithServiceCache, device, "ULTIMEA", max_attempts=1)
    try:
        link = BleLink(client)
        await link.start()
        session = Session(link)
        await session.identify()
        yield session
    finally:
        if client.is_connected:
            await client.disconnect()
