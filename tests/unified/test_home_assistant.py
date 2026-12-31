"""Actual HA Core flows with deterministic fake radio (no real hardware)."""
import homeassistant
import asyncio
import tempfile
import unittest
from unittest.mock import patch,AsyncMock
from homeassistant.core import HomeAssistant
from homeassistant.config_entries import ConfigEntries
from homeassistant.data_entry_flow import FlowResultType
from custom_components.shwm_ultimea.config_flow import ConfigFlow
from custom_components.shwm_ultimea.protocol import A30,Identity,ProtocolError,REGISTRY
from custom_components.shwm_ultimea.esp_calibration import decode_parts
from custom_components.shwm_ultimea.media_player import Soundbar
from homeassistant.components.media_player import MediaPlayerEntityFeature

class FlowTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.hass=HomeAssistant(self.tmp.name)
        self.hass.config_entries=ConfigEntries(self.hass,{})
        self.flow=ConfigFlow()
        self.flow.hass=self.hass;self.flow.handler="shwm_ultimea";self.flow.flow_id="test"
        self.flow.context={"source":"user"}
    async def asyncTearDown(self):
        await self.hass.async_stop(force=True)
        self.tmp.cleanup()

    async def test_a30_ble(self):
        id=Identity("Aura A30",49,1,bytes.fromhex(A30["control"]["capabilities_hex"]))
        self.flow._read=AsyncMock(return_value=(id,{"power":b"\x01"}))
        with patch("custom_components.shwm_ultimea.config_flow.discovered",return_value={"AA:BB:CC:DD:EE:FF":"Test"}):
            result=await self.flow.async_step_user()
            self.assertEqual(result["step_id"],"user")
            result=await self.flow.async_step_user({"connection":"ble"})
            self.assertEqual(result["step_id"],"ble")
            result=await self.flow.async_step_ble({"device":"AA:BB:CC:DD:EE:FF"})
        self.assertEqual(result["type"],FlowResultType.CREATE_ENTRY)
        self.assertEqual(result["data"]["connection"],"ble")

    async def test_unknown_ble_wizard(self):
        id=Identity("Apollo S90",14,1,b"\x01\x00")
        a={"power":b"\x01","volume":b"\x14","source":b"\x01","mode":b"\x02"}
        b={**a,"volume":b"\x13"}
        self.flow._read=AsyncMock(side_effect=[(id,a),(id,b),(id,a)])
        with patch("custom_components.shwm_ultimea.config_flow.discovered",return_value={"AA:BB:CC:DD:EE:FF":"Test"}):
            result=await self.flow.async_step_ble({"device":"AA:BB:CC:DD:EE:FF"})
        self.assertEqual(result["step_id"],"calibrate")
        result=await self.flow.async_step_calibrate({"action":"capture"})
        self.assertEqual(result["step_id"],"restore")
        result=await self.flow.async_step_restore({})
        self.assertEqual(result["step_id"],"calibrate")
        await self.flow.async_step_calibrate({"action":"skip"})
        result=await self.flow.async_step_calibrate({"action":"skip"})
        self.assertEqual(result["step_id"],"finish")
        result=await self.flow.async_step_finish({})
        self.assertEqual(result["data"]["calibration"]["observed"]["volume"]["changed"],"13")
        self.assertEqual(result["data"]["calibration"]["verified_writes"],[])

    async def test_esp_wizard_same_path(self):
        id=Identity("Apollo S90",14,1,b"\x01")
        a={"power":b"\x01","volume":b"\x14"}
        b={**a,"volume":b"\x13"}
        with patch("custom_components.shwm_ultimea.config_flow.esp_devices",return_value={"device":"Node"}),patch("custom_components.shwm_ultimea.config_flow.find_entities",return_value=True),patch("custom_components.shwm_ultimea.config_flow.read_esp",side_effect=[(id,a),(id,b),(id,a)]):
            result=await self.flow.async_step_user({"connection":"esp32"})
            self.assertEqual(result["step_id"],"esp32")
            result=await self.flow.async_step_esp32({"device":"device"})
            self.assertEqual(result["step_id"],"esp_identify")
            result=await self.flow.async_step_esp_identify({})
            self.assertEqual(result["step_id"],"calibrate")
            result=await self.flow.async_step_calibrate({"action":"capture"})
            self.assertEqual(result["step_id"],"restore")
            result=await self.flow.async_step_restore({})
            self.assertEqual(result["step_id"],"finish")
            result=await self.flow.async_step_finish({})
        self.assertEqual(result["data"]["connection"],"esp32")
        self.assertEqual(result["data"]["calibration"]["origin"],"ha_esphome_guided")
        self.assertEqual(result["data"]["calibration"]["verified_writes"],[])

    async def test_esp_no_node(self):
        with patch("custom_components.shwm_ultimea.config_flow.esp_devices",return_value={}):
            result=await self.flow.async_step_user({"connection":"esp32"})
            self.assertEqual(result["step_id"],"esp_install")

    def test_esp_sequence_gate(self):
        prefix='1:{"model":"Apollo S90","firmware":14,"protocol":1,"qualified":false}'
        valid=[prefix,"1:01",'1:{"power":"01","volume":"14","source":"02","mode":"03"}']
        seq,identity,values=decode_parts(valid)
        self.assertEqual(seq,1);self.assertEqual(values["volume"],b"\x14")
        with self.assertRaises(ProtocolError):decode_parts([prefix,"2:01",valid[2]])
        with self.assertRaises(ProtocolError):decode_parts([prefix.replace("false","true"),valid[1],valid[2]])
