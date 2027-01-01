"""Actual Home Assistant entity registry, no device connection or production state."""
import tempfile
import unittest
from types import MappingProxyType
from homeassistant.core import HomeAssistant
from homeassistant.config_entries import ConfigEntry,ConfigEntries
from homeassistant.helpers import entity_registry as er, device_registry as dr, area_registry as ar, floor_registry as fr, label_registry as lr, category_registry as cr
from custom_components.shwm_ultimea.switch import remove_duplicate_switches
from custom_components.shwm_ultimea.const import DOMAIN

class SwitchRegistryTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.hass=HomeAssistant(self.tmp.name)
        self.hass.config_entries=ConfigEntries(self.hass,{});await self.hass.config_entries.async_initialize()
        await fr.async_load(self.hass);await lr.async_load(self.hass);await cr.async_load(self.hass);await ar.async_load(self.hass);dr.async_setup(self.hass);await dr.async_load(self.hass)
        await er.async_load(self.hass);self.registry=er.async_get(self.hass)
        self.entry=self.make_entry("fixture","entry-a");self.other=self.make_entry("other","entry-b")
        # Seed test config entries without launching integration setup or radio.
        self.hass.config_entries._entries[self.entry.entry_id]=self.entry
        self.hass.config_entries._entries[self.other.entry_id]=self.other
    def make_entry(self,uid,eid):
        return ConfigEntry(data={},discovery_keys=MappingProxyType({}),domain=DOMAIN,entry_id=eid,minor_version=1,options={},pref_disable_new_entities=False,pref_disable_polling=False,source="user",subentries_data=[],title="Fixture",unique_id=uid,version=1)
    async def asyncTearDown(self):
        await self.hass.async_stop(force=True);self.tmp.cleanup()
    def add(self,domain,platform,uid,entry):
        return self.registry.async_get_or_create(domain,platform,uid,config_entry=entry)
    async def test_only_exact_ids_same_config_entry_removed_and_idempotent(self):
        p=self.add("switch",DOMAIN,"fixture:power_switch",self.entry);m=self.add("switch",DOMAIN,"fixture:mute_switch",self.entry)
        # The owner may rename either toggle; cleanup must still use its identity.
        p=self.registry.async_update_entity(p.entity_id,new_entity_id="switch.renamed_test_power")
        preserved=[self.add("media_player",DOMAIN,"fixture:soundbar",self.entry),self.add("switch",DOMAIN,"fixture:xupmix",self.entry),self.add("number",DOMAIN,"fixture:power_switch",self.entry),self.add("switch","other_integration","fixture:power_switch",self.entry),self.add("switch",DOMAIN,"other:mute_switch",self.other),self.add("switch",DOMAIN,"fixture:power_switch_extra",self.entry),self.add("button",DOMAIN,"fixture:preset_save_1",self.entry)]
        for _ in range(2):remove_duplicate_switches(self.hass,self.entry)
        self.assertIsNone(self.registry.async_get(p.entity_id));self.assertIsNone(self.registry.async_get(m.entity_id))
        for item in preserved:self.assertEqual(self.registry.async_get(item.entity_id),item)
    async def test_matching_id_wrong_config_entry_preserved(self):
        p=self.add("switch",DOMAIN,"fixture:power_switch",self.other)
        remove_duplicate_switches(self.hass,self.entry)
        self.assertEqual(self.registry.async_get(p.entity_id),p)
