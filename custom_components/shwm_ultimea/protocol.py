"""Transport-independent SHWM ULTIMEA protocol and qualification gate."""
from __future__ import annotations

import asyncio
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
from typing import Protocol

REGISTRY = json.loads(Path(__file__).with_name("model_registry.json").read_text())
COMMON = REGISTRY["transports"]["common_v1"]
SAFE_READS = REGISTRY["calibration"]["safe_common_reads"]
A30 = next(r for r in REGISTRY["models"] if r["key"] == "aura_a30_v49")
FIELDS = A30["control"]["fields"]


class ProtocolError(Exception):
    """No verified device response."""


class WriteUncertain(ProtocolError):
    """A SET may have occurred; do not retry automatically."""


@dataclass(frozen=True)
class Frame:
    group: int
    command: int
    payload: bytes = b""
    marker: int = 0xAA

    def encode(self) -> bytes:
        if len(self.payload) > 250 or self.marker not in (0xAA, 0xBB):
            raise ProtocolError("Invalid frame")
        checksum = (0xAA + self.group + self.command + sum(self.payload)) & 255
        return bytes([self.marker]) + len(self.payload).to_bytes(2, "little") + bytes(
            [self.group, self.command]) + self.payload + bytes([checksum])

    @classmethod
    def decode(cls, wire: bytes) -> Frame:
        if len(wire) < 6 or wire[0] not in (0xAA, 0xBB):
            raise ProtocolError("Invalid frame marker")
        size = int.from_bytes(wire[1:3], "little")
        if size > 250 or len(wire) != size + 6:
            raise ProtocolError("Invalid frame length")
        frame = cls(wire[3], wire[4], wire[5:-1], wire[0])
        if frame.encode() != wire:
            raise ProtocolError("Invalid checksum")
        return frame


class FrameStream:
    """Bounded notification reassembly (fragmentation and concatenation)."""

    def __init__(self):
        self.buffer = bytearray()

    def feed(self, chunk: bytes) -> list[Frame]:
        self.buffer.extend(chunk)
        if len(self.buffer) > 1024:
            self.buffer.clear()
            return []
        frames = []
        while self.buffer:
            if self.buffer[0] != 0xBB:
                del self.buffer[0]
                continue
            if len(self.buffer) < 3:
                break
            length = int.from_bytes(self.buffer[1:3], "little")
            if length > 250:
                del self.buffer[0]
                continue
            if len(self.buffer) < length + 6:
                break
            raw = bytes(self.buffer[:length+6])
            del self.buffer[:length+6]
            try:
                frames.append(Frame.decode(raw))
            except ProtocolError:
                continue
        return frames


@dataclass(frozen=True)
class Identity:
    model: str
    firmware: int
    protocol: int
    capabilities: bytes
    transport: str = "common_v1"

    @property
    def record(self):
        return next((r for r in REGISTRY["models"] if
                     r["model"] == self.model and (r["firmware"] == self.firmware or (r["firmware"] is None and r.get("control",{}).get("firmware_scope")=="model_level"))
                     and r["protocol"] == self.protocol), None)

    @property
    def control(self):
        record = self.record
        if not record or record["status"] not in ("shwm_verified","external_hardware","external_capture"):
            return None
        control = record.get("control")
        if not control or self.transport != control["transport"]:
            return None
        signature=control.get("capabilities_hex")
        if signature:
            if self.capabilities != bytes.fromhex(signature):
                return None
        elif (len(self.capabilities)<control.get("capability_min_length",17) or
              any(i not in (0,1) for n,i in enumerate(self.capabilities[:17]) if n!=13)):
            return None
        return control

    @property
    def read_only(self):
        record=self.record
        rule=record.get("read_only") if record else None
        return rule if rule and self.capabilities==bytes.fromhex(rule["capabilities_hex"]) else None

    def report(self):
        return {"model": self.model, "firmware": self.firmware,
                "protocol": self.protocol, "transport": self.transport,
                "capabilities_hex": self.capabilities.hex(),
                "qualification": "qualified_profile" if self.control else "observed_only"}


def parse_uint(payload: bytes) -> int:
    if len(payload) not in (1, 2):
        raise ProtocolError("Invalid identity integer")
    return int.from_bytes(payload, "little")


def parse_model(payload: bytes) -> str:
    name = payload.rstrip(b"\0")
    if not name or len(name) > 40 or any(not 32 <= i <= 126 for i in name):
        raise ProtocolError("Invalid identity name")
    return name.decode("ascii")


def validate_hello(payload: bytes):
    if len(payload) != 2 or (hashlib.md5(bytes([payload[0]]), usedforsecurity=False).digest()[-1]+5) & 255 != payload[1]:
        raise ProtocolError("Handshake refused")


class Link(Protocol):
    async def request(self, frame: Frame) -> bytes: ...


class Session:
    """Only explicit reads or exact-profile writes are issued."""

    def __init__(self, link: Link):
        self.link = link
        self.identity: Identity | None = None
        self.observed_curves={}

    async def identify(self) -> Identity:
        self.identity = None
        validate_hello(await self.link.request(Frame(0, 1, bytes([0xAA, 0xAD]))))
        protocol = parse_uint(await self.link.request(Frame(1, 1)))
        if protocol != 1:
            raise ProtocolError("Unsupported protocol; use USB calibration")
        model = parse_model(await self.link.request(Frame(1, 2)))
        firmware = parse_uint(await self.link.request(Frame(1, 5)))
        capabilities = await self.link.request(Frame(0, 0))
        if not 1 <= len(capabilities) <= 64:
            raise ProtocolError("Invalid capabilities")
        self.identity = Identity(model, firmware, protocol, capabilities)
        return self.identity

    def _identity(self) -> Identity:
        if self.identity is None:
            raise ProtocolError("Fresh identity required")
        return self.identity

    async def read(self, field: str) -> bytes:
        identity = self._identity()
        commands = identity.control["fields"] if identity.control else None
        if commands is not None and field in commands:
            command = commands[field]["get"]
        elif field in SAFE_READS:
            command = SAFE_READS[field]
        elif identity.read_only and field in identity.read_only["fields"]:
            command=identity.read_only["fields"][field]
        else:
            raise ProtocolError("Read not qualified")
        payload = await self.link.request(Frame(1, command))
        if field == "mode" and identity.control:
            if len(payload) == 1:
                return payload
            # Curve is readable only with a documented mode table; scalar
            # selection is distinct from permission to write an EQ curve.
            if identity.control.get("eq") or identity.control.get("curve_modes") or identity.control.get("advanced_evidence"):
                decode_eq(payload)
            else:
                raise ProtocolError("Unexpected mode payload")
        elif field == "mode" and not identity.control:
            if not 1 <= len(payload) <= 64:
                raise ProtocolError("Invalid mode observation")
        elif field=="standby" and identity.read_only:
            from .extensions import decode_standby
            decode_standby(payload)
        elif len(payload) != 1 or (field in ("power","mute") and payload[0] > 1):
            raise ProtocolError("Invalid scalar observation")
        if field=="source" and identity.control:
            aliases=identity.control["fields"].get(field,{}).get("read_aliases",{})
            payload=bytes([aliases.get(str(payload[0]),payload[0])])
        return payload

    async def snapshot(self) -> dict[str, bytes]:
        identity = self._identity()
        values = {}
        values["power"] = await self.read("power")
        if values["power"] == b"\0":
            return values
        fields = identity.control["fields"] if identity.control else {**SAFE_READS,**(identity.read_only["fields"] if identity.read_only else {})}
        for field in fields:
            if field != "power":
                try:
                    values[field] = await self.read(field)
                except (ProtocolError,TimeoutError):
                    if identity.control and field in ("power","volume"):
                        raise
                    # Distinct read opcodes; a late response to the missing
                    # optional field cannot satisfy the following request.
                    continue
        if identity.control:
            for kind in identity.control.get("extensions",[]):
                if kind=="playback":continue
                try:values[kind]=await self.read_extension(kind)
                except (ProtocolError,TimeoutError):
                    raw=self.observed_curves.get(kind)
                    if raw and values.get("mode") and raw[0]==values["mode"][0]:
                        values[kind]=raw
        return values

    @staticmethod
    def allowed(spec,value):
        return ("set" in spec and type(value) is int and spec["min"]<=value<=spec["max"] and
                ("values" not in spec or value in spec["values"]))

    async def step_volume(self,direction:int) -> bytes:
        control=self._identity().control
        if not control or direction not in (-1,1) or "volume" not in control["fields"]:
            raise ProtocolError("Relative control unavailable")
        spec=control["fields"]["volume"]
        if await self.read("power")!=b"\x01":raise ProtocolError("Soundbar must be awake")
        previous=await self.read("volume")
        if len(previous)!=1 or not spec["min"]<=previous[0]<=spec["max"]:
            raise ProtocolError("Volume baseline out of bounds")
        target=previous[0]+direction
        if direction==1 and target>spec.get("increase_ceiling",spec["max"]):
            raise ProtocolError("Volume increase exceeds qualified limit")
        if not self.allowed(spec,target):
            raise ProtocolError("Volume limit reached")
        return await self._set_and_verify("volume",bytes([target]))

    async def read_extension(self,kind,allow_selector=False):
        from .extensions import WIRE,validate
        control=self._identity().control
        if not control or kind not in control.get("extensions",[]) or not WIRE[kind].get("get"):
            raise ProtocolError("Advanced read not qualified")
        value=await self.link.request(Frame(1,WIRE[kind]["get"]))
        d80=self._identity().record["key"] in ("poseidon_d80","poseidon_d80_boom")
        selected={"custom_eq":7,"style":8}.get(kind)
        if allow_selector and d80 and selected is not None and value==bytes([selected]):
            # D80 INFO can expose only the current profile code. The upstream
            # active same-mode selector retrieves the stored full table.
            # Only perform it in an explicit user transaction, never polling.
            value=await self.link.request(Frame(2,4,bytes([selected])))
            if decode_eq(value)[0]!=selected:raise ProtocolError("Selected curve retrieval mismatch")
        validate(kind,value)
        if kind in ("custom_eq","style"):self.observed_curves[kind]=value
        return value

    async def set_extension(self,kind,index,value):
        from .extensions import WIRE,prepare,matches,validate
        control=self._identity().control
        if not control or kind not in control.get("extensions",[]) or await self.read("power")!=b"\x01":
            raise ProtocolError("Advanced control unavailable")
        baseline=await self.read_extension(kind,allow_selector=True)
        payload=prepare(kind,baseline,index,value,control)
        if matches(kind,payload,baseline):return baseline
        spec=WIRE[kind]
        try:
            try:
                ack=await self.link.request(Frame(2,spec["set"],payload))
            except TimeoutError:
                if kind!="xupmix":raise
                # D80 can omit the echo. Fresh GET is authoritative; never
                # resend the write or accept an unrelated push.
                ack=None
            if ack is not None and ack!=payload:
                raise ProtocolError("Advanced SET echo mismatch")
            await asyncio.sleep(.2)
            observed=await self.read_extension(kind,allow_selector=True)
            if not matches(kind,payload,observed):raise ProtocolError("Advanced readback mismatch")
            return observed
        except asyncio.CancelledError:raise
        except Exception as exc:raise WriteUncertain("Advanced write not independently verified") from exc

    async def playback(self,value):
        control=self._identity().control
        if not control or "playback" not in control.get("extensions",[]) or value not in (1,2,3,4):
            raise ProtocolError("Playback not qualified")
        if await self.read("power")!=b"\x01" or await self.read("source")!=b"\x02":
            raise ProtocolError("Playback requires Bluetooth input")
        frame=Frame(2,23,bytes([value]))
        if value in (3,4):
            # AVRCP next/previous have no BLE ACK; issue exactly once and
            # never claim a physical playback state or retry.
            await self.link.dispatch(frame)
            return
        try:
            if await self.link.request(frame)!=bytes([2,value]):
                raise ProtocolError("Playback ACK mismatch")
        except Exception as exc:raise WriteUncertain("Playback response uncertain") from exc

    async def write_scalar(self, field: str, value: int) -> bytes:
        control = self._identity().control
        if not control or field not in control["fields"] or type(value) is not int:
            raise ProtocolError("Write not qualified")
        spec = control["fields"][field]
        if not self.allowed(spec,value) or spec.get("relative_only"):
            raise ProtocolError("Value outside qualified range")
        if field != "power" and await self.read("power") != b"\x01":
            raise ProtocolError("Soundbar must be awake")
        previous = await self.read(field)
        if previous == bytes([value]) and not (field=="mode" and value in control.get("curve_modes",[])):
            return previous
        return await self._set_and_verify(field, bytes([value]))

    async def _set_and_verify(self, field: str, payload: bytes, curve_entry=False) -> bytes:
        control = self._identity().control
        if not control or field not in control["fields"]:
            raise ProtocolError("Write not qualified")
        spec = control["fields"][field]
        # Independent final wire gate: no arbitrary setter or payload.
        scalar_ok = len(payload)==1 and self.allowed(spec,payload[0])
        curve_ok = False
        if field == "mode" and control.get("eq"):
            if curve_entry:
                curve_ok = payload == bytes([control["eq"]["custom_entry"]])
            elif len(payload) == 41:
                decode_eq(payload)
                curve_ok = True
        if not scalar_ok and not curve_ok:
            raise ProtocolError("Unqualified SET payload")
        table_select=field=="mode" and len(payload)==1 and payload[0] in control.get("curve_modes",[])
        try:
            ack = await self.link.request(Frame(2, spec["set"], payload))
            if curve_entry or table_select:
                profile, _ = decode_eq(ack)
                if profile != payload[0]:
                    raise ProtocolError("Custom entry ACK mismatch")
            elif ack != payload:
                raise ProtocolError("SET echo mismatch")
            await asyncio.sleep(.2)
            observed = await self.read(field)
            if curve_entry or table_select:
                if observed != ack and not (table_select and observed==payload):
                    raise ProtocolError("Custom readback mismatch")
                if table_select and len(ack)==41:
                    self.observed_curves["custom_eq" if payload[0]==7 else "style"]=ack
            elif observed != payload:
                raise ProtocolError("Independent readback mismatch")
            return observed
        except asyncio.CancelledError:
            raise
        except Exception as exc:
            raise WriteUncertain("Write not independently verified; refresh before retry") from exc

    async def enter_custom(self) -> bytes:
        if not self._identity().control or not self._identity().control.get("eq") or await self.read("power") != b"\x01":
            raise ProtocolError("Custom EQ not qualified or powered off")
        baseline = await self.read("mode")
        if len(baseline) == 41:
            profile,_ = decode_eq(baseline)
            if profile == 8:
                return baseline
            raise ProtocolError("Custom 07 must be left using a verified factory mode first")
        return await self._set_and_verify("mode", b"\x08", curve_entry=True)

    async def edit_eq(self, index: int, gain: int) -> bytes:
        if not 0 <= index < 10 or type(gain) is not int or gain % 5 or not -60 <= gain <= 60:
            raise ProtocolError("Invalid EQ gain")
        if not self._identity().control or not self._identity().control.get("eq") or await self.read("power") != b"\x01":
            raise ProtocolError("EQ not qualified")
        raw = await self.read("mode")
        profile, gains = decode_eq(raw)
        if profile != 8:
            raise ProtocolError("Select Custom EQ first")
        gains[index] = gain
        target = encode_eq(profile, gains)
        return raw if target == raw else await self._set_and_verify("mode",target)

    async def edit_eq_group(self, mask: int, gain: int) -> bytes:
        """Use exactly the three proven simple-EQ groups or the Flat EQ mask."""
        if type(mask) is not int or mask not in (0x00F,0x030,0x3C0,0x3FF) or type(gain) is not int or gain % 5 or not -60<=gain<=60 or (mask==0x3FF and gain!=0):
            raise ProtocolError("Invalid simple EQ value")
        if not self._identity().control or not self._identity().control.get("eq") or await self.read("power")!=b"\x01":
            raise ProtocolError("EQ unavailable")
        raw=await self.read("mode");profile,gains=decode_eq(raw)
        if profile!=8:raise ProtocolError("Select Custom EQ first")
        target=encode_eq(profile,[gain if mask&(1<<i) else old for i,old in enumerate(gains)])
        return raw if target==raw else await self._set_and_verify("mode",target)

    def _preset_mode(self, raw):
        control=self._identity().control
        if not control or not control.get("eq") or not isinstance(raw,bytes):raise ProtocolError("Preset unavailable")
        if len(raw)==1 and self.allowed(control["fields"]["mode"],raw[0]):return raw
        profile,gains=decode_eq(raw)
        if profile!=8 or any(gain%5 for gain in gains):raise ProtocolError("Preset requires a verified factory mode or Custom EQ 08")
        return raw

    async def capture_preset(self):
        if await self.read("power")!=b"\x01":raise ProtocolError("Soundbar must be awake")
        return self._preset_mode(await self.read("mode"))

    async def recall_preset(self, raw):
        """Restore only a verified mode/curve. Preserve freshly observed non-mode controls."""
        raw=self._preset_mode(raw)
        control=self._identity().control
        fields=[field for field in control["fields"] if field!="mode"]
        before={field:await self.read(field) for field in fields}
        if before["power"]!=b"\x01" or any(len(value)!=1 for value in before.values()):raise ProtocolError("Incomplete preset baseline")
        if len(raw)==1:
            observed=await self.write_scalar("mode",raw[0])
        else:
            current=await self.read("mode")
            if len(current)==1:
                current=await self.enter_custom()
            if decode_eq(current)[0]!=8:raise ProtocolError("Select a factory mode then Custom EQ first")
            observed=current if current==raw else await self._set_and_verify("mode",raw)
        if observed!=raw:raise WriteUncertain("Preset mode not verified")
        after={field:await self.read(field) for field in fields}
        changed={field for field in fields if before[field]!=after[field]}
        # Same bounded compensation as the accepted ESP transport: only live
        # volume or brightness, never old values from a saved preset.
        if changed and changed<={"volume","brightness"}:
            if any(not self.allowed(control["fields"][field],before[field][0]) for field in changed):raise WriteUncertain("Preset changed an unqualified scalar")
            for field in ("volume","brightness"):
                if field in changed:await self.write_scalar(field,before[field][0])
            after={field:await self.read(field) for field in fields}
            changed={field for field in fields if before[field]!=after[field]}
        if changed or await self.read("mode")!=raw:raise WriteUncertain("Preset not fully verified; check soundbar settings")
        return raw


def decode_eq(raw: bytes) -> tuple[int,list[int]]:
    eq = A30["control"]["eq"]
    if len(raw) != 41 or raw[0] not in eq["profiles"]:
        raise ProtocolError("Invalid EQ profile")
    gains = []
    for i, freq in enumerate(eq["frequencies"]):
        pos = 1 + i*4
        if int.from_bytes(raw[pos:pos+2],"little") != freq:
            raise ProtocolError("Unexpected EQ frequencies")
        value = int.from_bytes(raw[pos+2:pos+4],"little",signed=True)
        if not eq["raw_min"] <= value <= eq["raw_max"]:
            raise ProtocolError("Invalid EQ range")
        gains.append(value)
    return raw[0],gains


def encode_eq(profile: int, gains: list[int]) -> bytes:
    eq = A30["control"]["eq"]
    if len(gains)!=10 or profile not in eq["profiles"] or any(type(v) is not int or not -60<=v<=60 for v in gains):
        raise ProtocolError("Invalid EQ curve")
    return bytes([profile])+b"".join(freq.to_bytes(2,"little")+value.to_bytes(2,"little",signed=True)
                       for freq,value in zip(eq["frequencies"],gains))
