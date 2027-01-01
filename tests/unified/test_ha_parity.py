"""HA entity parity on exact owner-observed Aura A30 V49; synthetic radio only."""
import asyncio
import unittest
from types import SimpleNamespace
from unittest.mock import AsyncMock, patch
from homeassistant.exceptions import HomeAssistantError
from homeassistant.components.media_player import MediaPlayerEntityFeature
from custom_components.shwm_ultimea.media_player import Soundbar
from custom_components.shwm_ultimea import select,number,button,switch
from custom_components.shwm_ultimea.integration import Controller
from custom_components.shwm_ultimea.protocol import A30,REGISTRY,Identity,Session,ProtocolError,WriteUncertain,encode_eq,decode_eq
from test_protocol import Link,identity_for

class ParityTests(unittest.IsolatedAsyncioTestCase):
    def fixture(self,identity=None):
        identity=identity or identity_for(A30)
        entry=SimpleNamespace(unique_id='fixture',entry_id='ep',data={'model':identity.model,'identity':identity.report()})
        obj=SimpleNamespace(entry=entry,identity=identity,data={'power':b'\1','source':b'\2','mode':b'\3','wait':b'\2','mute':b'\0'},last_update_success=True,run=AsyncMock(),preset_storage_ready=True,presets={},save_preset=AsyncMock(),recall_preset=AsyncMock())
        hass=SimpleNamespace(data={'shwm_ultimea':{'ep':obj}})
        return hass,entry,obj
    async def entities(self,module,hass,entry):
        out=[];await module.async_setup_entry(hass,entry,out.extend);return out
    async def test_owner_identity_and_selects(self):
        hass,entry,obj=self.fixture();self.assertEqual(obj.identity.report()['qualification'],'qualified_profile');self.assertEqual(obj.identity.firmware,49)
        source,mode,wait=await self.entities(select,hass,entry)
        self.assertEqual(source.options,['Optical','Bluetooth','AUX','USB']);self.assertEqual(source.current_option,'Bluetooth')
        self.assertEqual(mode.current_option,'Voice');self.assertEqual(mode.options,['Movie','Music','Voice','Sport','Night','Game','Custom EQ'])
        self.assertEqual(wait.current_option,'30 min');self.assertEqual(wait.options,['Never','15 min','30 min','60 min','24 h','48 h'])
        await source.async_select_option('USB');await mode.async_select_option('Custom EQ');await wait.async_select_option('48 h')
        self.assertEqual([call.args for call in obj.run.await_args_list],[('write_scalar','source',4),('enter_custom',),('write_scalar','wait',5)])
        with self.assertRaises(HomeAssistantError):await source.async_select_option('HDMI')
        with self.assertRaises(HomeAssistantError):await wait.async_select_option('7 d')
    async def test_eq_available_only_custom_and_masks(self):
        hass,entry,obj=self.fixture();entities=await self.entities(number,hass,entry);controls=[e for e in entities if isinstance(e,number.SimpleEQ)]
        self.assertEqual([e.mask for e in controls],[15,48,960]);self.assertFalse(any(e.available for e in controls));self.assertTrue(all(e.native_value is None for e in controls))
        obj.data['mode']=encode_eq(8,[10,20,10,20,0,0,-10,-10,-10,-10]);self.assertTrue(all(e.available for e in controls))
        self.assertEqual([e.native_value for e in controls],[None,0,-1])
        await controls[0].async_set_native_value(2.5);obj.run.assert_awaited_once_with('edit_eq_group',15,25)
        with self.assertRaises(HomeAssistantError):await controls[0].async_set_native_value(2.3)
        obj.data['mode']=encode_eq(7,[0]*10);self.assertFalse(any(e.available for e in controls))
    async def test_flat_and_local_slots(self):
        hass,entry,obj=self.fixture();entities=await self.entities(button,hass,entry);flat=next(e for e in entities if isinstance(e,button.FlatEQ));save=next(e for e in entities if isinstance(e,button.Preset) and e.save);recall=next(e for e in entities if isinstance(e,button.Preset) and not e.save)
        self.assertFalse(flat.available);self.assertTrue(save.available);self.assertFalse(recall.available)
        await save.async_press();obj.save_preset.assert_awaited_once_with(1)
        obj.data['mode']=encode_eq(8,[5]*10);obj.presets={'1':'03'};self.assertTrue(flat.available);self.assertTrue(recall.available)
        await flat.async_press();obj.run.assert_awaited_once_with('edit_eq_group',1023,0)
        await recall.async_press();obj.recall_preset.assert_awaited_once_with(1)
        obj.preset_storage_ready=False;self.assertFalse(save.available or recall.available)
    async def test_unknown_no_controls_and_d70_only_source(self):
        for identity in (Identity('Aura A30',50,1,bytes.fromhex(A30['control']['capabilities_hex'])),Identity('Aura A30',49,1,b'\xff'*18)):
            h,e,o=self.fixture(identity);self.assertEqual(await self.entities(select,h,e),[]);self.assertEqual(await self.entities(number,h,e),[]);self.assertEqual(len(await self.entities(button,h,e)),1)
        d70=next(r for r in REGISTRY['models'] if r['key']=='poseidon_d70_v50');h,e,o=self.fixture(identity_for(d70));sels=await self.entities(select,h,e);self.assertEqual(len(sels),1);self.assertIn('ARC',sels[0].options)
    async def test_a30_power_mute_only_media_player(self):
        h,e,o=self.fixture()
        with patch.object(switch,"remove_duplicate_switches") as cleanup:
            self.assertEqual(await self.entities(switch,h,e),[])
            cleanup.assert_called_once_with(h,e)
        player=Soundbar(o);features=player.supported_features
        self.assertTrue(features&MediaPlayerEntityFeature.TURN_ON and features&MediaPlayerEntityFeature.TURN_OFF and features&MediaPlayerEntityFeature.VOLUME_MUTE)
        await player.async_mute_volume(False);await player.async_turn_off()
        self.assertEqual([x.args for x in o.run.await_args_list],[("write_scalar","mute",1),("write_scalar","power",0)])
        d80=next(r for r in REGISTRY["models"] if r["key"]=="poseidon_d80_boom");h,e,o=self.fixture(identity_for(d80))
        with patch.object(switch,"remove_duplicate_switches"):
            entities=await self.entities(switch,h,e)
        self.assertEqual(len(entities),1);self.assertIsInstance(entities[0],switch.Xupmix)
    async def test_store_preserves_existing_slot_on_failed_write(self):
        obj=SimpleNamespace(preset_storage_ready=True,preset_lock=asyncio.Lock(),presets={'1':'03'},run=AsyncMock(return_value=b'\2'),preset_store=SimpleNamespace(async_save=AsyncMock(side_effect=OSError('synthetic disk failure')),async_load=AsyncMock(return_value={'1':'03'})),async_update_listeners=lambda:None)
        with self.assertRaises(OSError):await Controller.save_preset(obj,1)
        self.assertEqual(obj.presets,{'1':'03'})
        obj.preset_store.async_save.side_effect=None
        with self.assertRaises(HomeAssistantError):await Controller.save_preset(obj,1)
        self.assertEqual(obj.presets,{'1':'03'})
        obj.preset_store.async_load.return_value={'1':'02'};await Controller.save_preset(obj,1);self.assertEqual(obj.presets,{'1':'02'})
        await Controller.recall_preset(obj,1);obj.run.assert_awaited_with('recall_preset',b'\2')
    async def test_wire_group_and_flat(self):
        link=Link(identity_for(A30));session=Session(link);await session.identify();link.values[8]=encode_eq(8,[10]*10)
        raw=await session.edit_eq_group(15,25);self.assertEqual(decode_eq(raw)[1],[25]*4+[10]*6)
        self.assertEqual(decode_eq(await session.edit_eq_group(1023,0))[1],[0]*10)
        before=len([f for f in link.requests if f.group==2]);link.values[8]=b'\3'
        with self.assertRaises(ProtocolError):await session.edit_eq_group(15,25)
        self.assertEqual(len([f for f in link.requests if f.group==2]),before)
    async def test_wire_preset_capture_and_recall_only_mode(self):
        link=Link(identity_for(A30));session=Session(link);await session.identify();link.values[8]=b'\3'
        saved=await session.capture_preset();self.assertEqual(saved,b'\3');self.assertFalse(any(f.group==2 for f in link.requests))
        link.values[8]=b'\2';self.assertEqual(await session.recall_preset(saved),b'\3');self.assertEqual([(f.command,f.payload) for f in link.requests if f.group==2],[(4,b'\3')])
        link.values[8]=encode_eq(8,[10]*10);saved=await session.capture_preset();link.values[8]=encode_eq(8,[5]*10)
        self.assertEqual(await session.recall_preset(saved),saved);self.assertEqual([f.command for f in link.requests if f.group==2],[4,4])
        link.wrong=True
        with self.assertRaises(WriteUncertain):await session.recall_preset(b'\2')
        self.assertEqual([f.command for f in link.requests if f.group==2],[4,4,4])
