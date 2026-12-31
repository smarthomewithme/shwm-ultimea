import unittest
from custom_components.shwm_ultimea.protocol import REGISTRY,ProtocolError,encode_eq,decode_eq
from custom_components.shwm_ultimea.extensions import decode_level,prepare,matches,decode_standby

class Extensions(unittest.TestCase):
    def test_signed_level(self):
        raw=bytes.fromhex("fa0a06fa0a06fa0a060ad80a")
        self.assertEqual(decode_level("tone",raw),[10,-40,10])
        self.assertEqual(prepare("tone",raw,2,20,{}),bytes.fromhex("0ad814"))
        self.assertTrue(matches("tone",bytes.fromhex("0ad814"),raw[:-1]+bytes([20])))
        for val in (-70,65,13):
            with self.assertRaises(ProtocolError):prepare("tone",raw,2,val,{})
        with self.assertRaises(ProtocolError):decode_level("tone",b"\x00"*12)

    def test_standby(self):
        raw=bytes.fromhex("0f000300000f003c00")
        self.assertEqual(decode_standby(raw),(15,[0,15,60]))
        self.assertEqual(prepare("standby",raw,0,60,{}),b"\x3c\x00")
        with self.assertRaises(ProtocolError):prepare("standby",raw,0,30,{})

    def test_style_and_eq(self):
        control={"external_eq_profile":7,"style_family":"standard"}
        custom=encode_eq(7,[0]*10)
        value=prepare("custom_eq",custom,3,15,control)
        self.assertEqual(decode_eq(value)[1][3],15)
        with self.assertRaises(ProtocolError):prepare("custom_eq",encode_eq(8,[0]*10),3,15,control)
        style=encode_eq(8,[0]*10)
        target=prepare("style",style,0,"rock",control)
        self.assertEqual(decode_eq(target)[1],REGISTRY["style_presets"]["standard"]["rock"])
        with self.assertRaises(ProtocolError):prepare("style",style,0,"right",control)
        self.assertEqual(len(prepare("style",style,0,"right",{**control,"style_family":"apollo"})),41)

class ExtensionSession(unittest.IsolatedAsyncioTestCase):
    async def test_d80_scalar_selector_readback(self):
        from custom_components.shwm_ultimea.protocol import Identity,Session
        class Link:
            def __init__(self):self.current=encode_eq(7,[0]*10);self.tx=[]
            async def request(self,f):
                self.tx.append(f)
                if f.group==1:
                    if f.command==13:return b"\x01"
                    if f.command==8:return b"\x07"
                if f.group==2 and f.command==4:
                    if f.payload==b"\x07":return self.current
                    self.current=f.payload;return self.current
                raise AssertionError(f)
        link=Link();session=Session(link);session.identity=Identity("Poseidon D80 Boom",60,1,bytes(18))
        result=await session.set_extension("custom_eq",0,10)
        self.assertEqual(decode_eq(result)[1][0],10)
        self.assertEqual([f.payload for f in link.tx if f.group==2],[b"\x07",result,b"\x07"])
    async def test_xupmix_fresh_readback_without_echo(self):
        from custom_components.shwm_ultimea.protocol import Identity,Session
        class Link:
            def __init__(self):self.value=b"\0";self.writes=0
            async def request(self,f):
                if f.group==1 and f.command==13:return b"\x01"
                if f.group==1 and f.command==24:return self.value
                if f.group==2 and f.command==22:
                    self.writes+=1;self.value=f.payload;raise TimeoutError()
                raise AssertionError(f)
        link=Link();session=Session(link);session.identity=Identity("Poseidon D80 Boom",60,1,bytes(18))
        self.assertEqual(await session.set_extension("xupmix",0,1),b"\x01")
        self.assertEqual(link.writes,1)
