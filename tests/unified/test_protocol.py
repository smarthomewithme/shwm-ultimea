import asyncio, copy, unittest
from custom_components.shwm_ultimea.protocol import (
    Frame,FrameStream,Identity,Session,ProtocolError,WriteUncertain,REGISTRY,A30,encode_eq,decode_eq)
from custom_components.shwm_ultimea.calibration import Calibration

def identity_for(record):
    c=record["control"]
    caps=bytes.fromhex(c["capabilities_hex"]) if c.get("capabilities_hex") else bytes(18)
    return Identity(record["model"],record["firmware"] or 60,record["protocol"],caps)

class Link:
    def __init__(self,identity):
        self.identity=identity
        self.requests=[]
        self.values={13:b"\x01",7:b"\x09",14:b"\x01",6:b"\x01",8:b"\x01",10:b"\x01",15:b"\x02",12:b"\x02",11:b"\x01"}
        self.wrong=False
    async def request(self,f):
        self.requests.append(f)
        i=self.identity
        if (f.group,f.command)==(0,1):return b"\x55\xf0"
        if (f.group,f.command)==(1,1):return i.protocol.to_bytes(2,"little")
        if (f.group,f.command)==(1,2):return i.model.encode()
        if (f.group,f.command)==(1,5):return i.firmware.to_bytes(2,"little")
        if (f.group,f.command)==(0,0):return i.capabilities
        if f.group==1:return self.values[f.command]
        if f.group==2:
            for field,spec in i.control["fields"].items():
                if spec.get("set")==f.command:
                    if not self.wrong:
                        value=f.payload
                        if field=="source" and i.control["fields"][field].get("read_aliases") and value==b"\x10":
                            value=b"\0"
                        self.values[spec["get"]]=value
                    return f.payload
        raise AssertionError(f)

class ProtocolTests(unittest.IsolatedAsyncioTestCase):
    def test_codec(self):
        wire=Frame(1,7,b"\x14",0xbb).encode()
        self.assertEqual(Frame.decode(wire).payload,b"\x14")
        s=FrameStream()
        self.assertEqual(s.feed(wire[:3]),[])
        self.assertEqual(s.feed(wire[3:]+wire),[Frame.decode(wire)]*2)
        with self.assertRaises(ProtocolError):Frame.decode(wire[:-1]+bytes([wire[-1]^1]))

    async def test_all_enabled(self):
        enabled=[r for r in REGISTRY["models"] if r.get("control")]
        self.assertEqual(len(enabled),12)
        for record in enabled:
            with self.subTest(model=record["model"]):
                identity=identity_for(record)
                link=Link(identity)
                session=Session(link)
                self.assertEqual(await session.identify(),identity)
                self.assertIsNotNone(identity.control)
                volume=identity.control["fields"]["volume"]
                if volume.get("relative_only"):
                    with self.assertRaises(ProtocolError):await session.write_scalar("volume",10)
                    self.assertEqual(await session.step_volume(1),b"\x0a")
                else:
                    self.assertEqual(await session.write_scalar("volume",10),b"\x0a")
                if "16" in identity.control["fields"]["source"]["labels"]:
                    self.assertEqual(await session.write_scalar("source",16),b"\x10")
                writes=len([f for f in link.requests if f.group==2])
                with self.assertRaises(ProtocolError):await session.write_scalar("volume",255)
                if record["key"]!="aura_a30_v49":
                    with self.assertRaises(ProtocolError):await session.edit_eq(0,5)
                self.assertEqual(len([f for f in link.requests if f.group==2]),writes)
                # Changed capabilities cannot inherit controls from profile.
                bad=Identity(identity.model,identity.firmware,identity.protocol,b"\xff"*18)
                self.assertIsNone(bad.control)

    async def test_unknown_and_m20_identity_distinct(self):
        for model,fw in [("Apollo S90",14),("Poseidon M20",4),("Unknown",1)]:
            link=Link(Identity(model,fw,1,b"\x01\x00"))
            session=Session(link)
            await session.identify()
            self.assertIsNone(session.identity.control)
            self.assertIn("volume",await session.snapshot())
            with self.assertRaises(ProtocolError):await session.write_scalar("volume",10)
            self.assertFalse(any(f.group==2 for f in link.requests))

    async def test_no_retry_after_mismatch(self):
        link=Link(identity_for(A30));session=Session(link);await session.identify()
        link.wrong=True
        with self.assertRaises(WriteUncertain):await session.write_scalar("volume",12)
        self.assertEqual(sum(f.group==2 for f in link.requests),1)

    def test_calibration(self):
        id=Identity("Apollo S90",14,1,b"\x01")
        original={"power":b"\x01","volume":b"\x14"}
        for origin in ["ha_ble_guided","ha_esphome_guided"]:
            c=Calibration(id,original,origin)
            c.record("volume",{"volume":b"\x13"},original)
            self.assertEqual(c.report()["verified_writes"],[])
            self.assertEqual(c.report()["origin"],origin)
            with self.assertRaises(ProtocolError): c.record("volume",{"volume":b"\x11"},original)
            with self.assertRaises(ProtocolError): c.verify_identity(Identity("Other",14,1,b"\x01"))

    def test_eq(self):
        raw=encode_eq(8,[-60,0,60,0,0,0,0,0,0,0])
        self.assertEqual(decode_eq(raw)[1][:3],[-60,0,60])

class ReadOnlyTests(unittest.IsolatedAsyncioTestCase):
    async def test_reported_read_only_settings(self):
        for record in REGISTRY["models"]:
            if not record.get("read_only"):continue
            rule=record["read_only"]
            identity=Identity(record["model"],record["firmware"],1,bytes.fromhex(rule["capabilities_hex"]))
            link=Link(identity)
            link.values[23]=bytes.fromhex("0f000300000f003c00")
            session=Session(link);await session.identify()
            self.assertIsNone(session.identity.control)
            self.assertIsNotNone(session.identity.read_only)
            data=await session.snapshot()
            self.assertTrue(set(rule["fields"])<=set(data))
            with self.assertRaises(ProtocolError):await session.write_scalar("mute",0)
            self.assertFalse(any(f.group==2 for f in link.requests))
