"""One setup entry point for direct BLE/proxy and dedicated ESPHome."""
from __future__ import annotations

import asyncio
import voluptuous as vol
from homeassistant import config_entries
from homeassistant.components import bluetooth
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.helpers.selector import SelectSelector, SelectSelectorConfig, SelectOptionDict
from .ble import connect
from .calibration import Calibration, STEPS
from .const import DOMAIN, BLE, ESP
from .esp_calibration import find_entities, read_esp
from .protocol import COMMON, ProtocolError

def options_schema(key, options):
    return vol.Schema({vol.Required(key):SelectSelector(SelectSelectorConfig(
        options=[SelectOptionDict(value=str(k),label=v) for k,v in options.items()]))})

def esp_devices(hass):
    """Only currently configured native ESPHome nodes with SHWM control entities."""
    devices = {}
    registry = dr.async_get(hass)
    entities = er.async_get(hass)
    for entry in hass.config_entries.async_entries("esphome"):
        for device in dr.async_entries_for_config_entry(registry, entry.entry_id):
            items = er.async_entries_for_device(entities,device.id)
            native = [e for e in items if e.platform == "esphome" and e.config_entry_id==entry.entry_id]
            names = {(e.original_name or "").casefold() for e in native}
            if not {"ble status","verified settings","settings freshness"} <= names:
                continue
            if not any(e.domain=="media_player" for e in native):
                continue
            devices[device.id]=device.name_by_user or device.name or entry.title
    return devices

def discovered(hass):
    result = {}
    for info in bluetooth.async_discovered_service_info(hass,connectable=True):
        name = info.name or ""
        family = name.casefold().startswith(("ultimea","aura","poseidon","apollo","nova","solo","skywave"))
        services={s.casefold() for s in info.service_uuids}
        if COMMON["service"] in services or 3468 in info.manufacturer_data or family:
            result[info.address.upper()] = f"{name or 'ULTIMEA device'} ({info.address})"
    return result

class ConfigFlow(config_entries.ConfigFlow, domain=DOMAIN):
    VERSION=1

    def __init__(self):
        self.address=None
        self.connection=BLE
        self.esp_device=None
        self.calibration=None
        self.changed=None
        self.step_index=0

    async def async_step_user(self,user_input=None):
        if user_input:
            if user_input["connection"] == BLE:
                self.connection=BLE
                return await self.async_step_ble()
            self.connection=ESP
            return await self.async_step_esp32()
        return self.async_show_form(step_id="user",data_schema=options_schema("connection",{
            BLE:"Bluetooth / existing Bluetooth Proxy", ESP:"Dedicated ESP32 (native ESPHome)"}))

    async def _read(self):
        if self.connection==ESP:
            return await read_esp(self.hass,self.esp_device)
        async with asyncio.timeout(35):
            async with connect(self.hass,self.address) as session:
                return session.identity, await session.snapshot()

    async def async_step_ble(self,user_input=None):
        errors={}
        candidates=discovered(self.hass)
        if user_input:
            address=user_input["device"].upper()
            if address not in candidates:
                errors["base"]="not_found"
            else:
                self.address=address
                await self.async_set_unique_id(f"ble:{address}")
                self._abort_if_unique_id_configured()
                try:
                    identity,baseline=await self._read()
                except Exception:
                    errors["base"]="cannot_connect"
                else:
                    self.initial_identity=identity
                    if identity.control:
                        return self.async_create_entry(title=f"ULTIMEA {identity.model}",
                            data={"connection":BLE,"address":address,"model":identity.model,
                                  "identity":identity.report(),"calibration":None})
                    if baseline.get("power")!=b"\x01":
                        errors["base"]="wake_soundbar"
                    else:
                        self.calibration=Calibration(identity,baseline,origin="ha_ble_guided")
                        self.step_index=0
                        return await self.async_step_calibrate()
        # If discovery is empty, the user can refresh without input.
        if not candidates:
            return self.async_show_form(step_id="ble_retry",data_schema=vol.Schema({}),
                errors={"base":"not_found"})
        return self.async_show_form(step_id="ble",data_schema=options_schema("device",candidates),errors=errors)

    async def async_step_ble_retry(self,user_input=None):
        return await self.async_step_ble()

    async def async_step_calibrate(self,user_input=None):
        if self.step_index >= len(STEPS):
            return await self.async_step_finish()
        field=STEPS[self.step_index]
        error={}
        if user_input is not None:
            action=user_input["action"]
            if action=="skip":
                self.step_index+=1
                return await self.async_step_calibrate()
            try:
                identity,values=await self._read()
                self.calibration.verify_identity(identity)
                if values.get(field) is None or values[field]==self.calibration.baseline[field]:
                    raise ProtocolError("No change")
                if values.get("power")!=b"\x01":
                    raise ProtocolError("Power lost")
                if field=="volume" and (len(values[field])!=1 or abs(values[field][0]-self.calibration.baseline[field][0])!=1):
                    raise ProtocolError("Wrong number of steps")
                self.changed=values
                return await self.async_step_restore()
            except Exception:
                error["base"]="change_not_observed"
        current=self.calibration.baseline.get(field)
        if current is None:
            self.step_index+=1
            return await self.async_step_calibrate()
        return self.async_show_form(step_id="calibrate",data_schema=options_schema("action",{
            "capture":"I changed it — read the soundbar", "skip":"Skip this function"}),
            description_placeholders={"model":self.calibration.identity.model,"field":field,
                "instruction":{"volume":"Press volume DOWN once (UP once only if already at zero).",
                               "mode":"Select another factory sound mode.",
                               "source":"Select another available input."}[field]},
            errors=error)

    async def async_step_restore(self,user_input=None):
        field=STEPS[self.step_index]
        error={}
        if user_input is not None:
            try:
                identity,values=await self._read()
                self.calibration.verify_identity(identity)
                self.calibration.record(field,self.changed,values)
                self.changed=None
                # Factory mode/source may change volume; refresh baseline for
                # remaining steps rather than assuming no side effects.
                self.calibration.baseline=values
                self.step_index+=1
                return await self.async_step_calibrate()
            except Exception:
                error["base"]="restore_not_observed"
        return self.async_show_form(step_id="restore",data_schema=vol.Schema({}),
            description_placeholders={"field":field},errors=error)

    async def async_step_finish(self,user_input=None):
        if user_input is not None:
            model=self.calibration.identity.model
            data={"connection":self.connection,"model":model,
                  "identity":self.calibration.identity.report(),"calibration":self.calibration.report()}
            if self.connection==BLE: data["address"]=self.address
            else: data["device_id"]=self.esp_device
            return self.async_create_entry(title=f"ULTIMEA {model} (observed)",data=data)
        return self.async_show_form(step_id="finish",data_schema=vol.Schema({}),
            description_placeholders={"count":str(len(self.calibration.observations))})

    async def async_step_esp32(self,user_input=None):
        devices=esp_devices(self.hass)
        if not devices:
            return self.async_show_form(step_id="esp_install",data_schema=vol.Schema({}),
                description_placeholders={"installer":"https://smarthomewithme.com/ultimea-aura-a30-home-assistant/"})
        if user_input:
            device=user_input["device"]
            if device not in devices:
                return self.async_abort(reason="not_found")
            await self.async_set_unique_id(f"esp32:{device}")
            self._abort_if_unique_id_configured()
            self.esp_device=device
            self.connection=ESP
            if find_entities(self.hass,device):
                return await self.async_step_esp_identify()
            return self.async_create_entry(title=f"ULTIMEA via {devices[device]}",
                data={"connection":ESP,"device_id":device})
        return self.async_show_form(step_id="esp32",data_schema=options_schema("device",devices))

    async def async_step_esp_install(self,user_input=None):
        return await self.async_step_esp32()

    async def async_step_esp_identify(self,user_input=None):
        errors={}
        if user_input is not None:
            try:
                identity,baseline=await self._read()
            except Exception:
                errors["base"]="cannot_connect"
            else:
                if identity.control:
                    return self.async_create_entry(title=f"ULTIMEA {identity.model} via ESP32",
                      data={"connection":ESP,"device_id":self.esp_device,
                            "identity":identity.report(),"model":identity.model})
                if baseline.get("power")==b"\x01":
                    self.calibration=Calibration(identity,baseline,origin="ha_esphome_guided")
                    self.step_index=0
                    return await self.async_step_calibrate()
                errors["base"]="wake_soundbar"
        return self.async_show_form(step_id="esp_identify",data_schema=vol.Schema({}),errors=errors)
