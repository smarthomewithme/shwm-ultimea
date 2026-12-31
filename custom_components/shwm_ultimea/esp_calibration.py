"""HA native ESPHome transport for the shared, read-only guided setup."""
from __future__ import annotations
import asyncio
import json
from homeassistant.helpers import entity_registry as er
from .protocol import Identity, ProtocolError

NAMES={"read calibration":"button","calibration identity":"sensor",
       "calibration abilities":"sensor","calibration values":"sensor"}

def find_entities(hass, device_id):
    keys={}
    for entity in er.async_entries_for_device(er.async_get(hass),device_id):
        # ESPHome text_sensor devices appear as HA sensor entities.
        name=(entity.original_name or "").casefold()
        if entity.platform=="esphome" and NAMES.get(name)==entity.domain and not entity.disabled_by:
            keys[name]=entity.entity_id
    if set(keys)!=set(NAMES):return None
    for entity in er.async_entries_for_device(er.async_get(hass),device_id):
        if entity.platform=="esphome" and entity.domain=="sensor" and (entity.original_name or "").casefold()=="calibration extra" and not entity.disabled_by:
            keys["calibration extra"]=entity.entity_id
    return keys

def decode_parts(parts):
    """Three separate native text sensors; demand the same monotonically increasing sequence."""
    try:
        split=[p.split(":",1) for p in parts]
        sequence=int(split[0][0])
        if sequence<1 or any(int(part[0])!=sequence for part in split):
            raise ValueError("Mixed sequence")
        data=json.loads(split[0][1])
        capabilities=bytes.fromhex(split[1][1])
        values={k:bytes.fromhex(v) for k,v in json.loads(split[2][1]).items() if v}
        if len(split)==4:
            values.update({k:bytes.fromhex(v) for k,v in json.loads(split[3][1]).items() if v})
        if (not isinstance(data["model"],str) or not 1<=len(data["model"])<=40 or
            not all(32<=ord(c)<=126 for c in data["model"]) or type(data["firmware"]) is not int or
            not 0<=data["firmware"]<=65535 or data["protocol"]!=1 or not 1<=len(capabilities)<=64):
            raise ValueError("Invalid identity")
        if set(values)-{"power","volume","source","mode","mute","prompt","brightness","screen","standby"} or values.get("power") not in (b"\x00",b"\x01"):
            raise ValueError("Invalid observation")
        if any(len(v)!=1 for k,v in values.items() if k not in ("mode","standby")) or len(values.get("mode",b""))>64 or len(values.get("standby",b""))>64:
            raise ValueError("Invalid field")
        identity=Identity(data["model"],data["firmware"],data["protocol"],capabilities)
        if bool(identity.control)!=data["qualified"]:
            raise ValueError("Registry mismatch, update both transports")
        return sequence, identity, values
    except (TypeError,ValueError,KeyError,AttributeError) as exc:
        raise ProtocolError("Invalid or incomplete ESP calibration snapshot") from exc

async def read_esp(hass,device_id):
    entities=find_entities(hass,device_id)
    if entities is None: raise ProtocolError("ESP32 firmware does not expose calibration")
    ordered=("calibration identity","calibration abilities","calibration values")
    if "calibration extra" in entities:ordered+=("calibration extra",)
    def current():
        return [(state.state if (state:=hass.states.get(entities[k])) is not None else "") for k in ordered]
    previous=[]
    for part in current():
        try: previous.append(int(part.split(":",1)[0]))
        except ValueError: pass
    baseline=max(previous,default=0)
    await hass.services.async_call("button","press",{"entity_id":entities["read calibration"]},blocking=True)
    async with asyncio.timeout(35):
        while True:
            try:
                sequence,identity,values=decode_parts(current())
                if sequence>baseline:
                    return identity,values
            except ProtocolError:
                pass
            await asyncio.sleep(.5)
