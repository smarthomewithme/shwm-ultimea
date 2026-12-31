from __future__ import annotations

import asyncio
from datetime import timedelta
import logging

from homeassistant.const import Platform
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.update_coordinator import DataUpdateCoordinator, UpdateFailed
from .ble import connect
from .const import BLE, DOMAIN
from .protocol import ProtocolError, WriteUncertain

_LOGGER=logging.getLogger(__name__)
BLE_PLATFORMS=(Platform.MEDIA_PLAYER,Platform.NUMBER,Platform.SENSOR,Platform.BUTTON,Platform.SELECT,Platform.SWITCH)
ESP_PLATFORMS=(Platform.SENSOR,)

class Controller(DataUpdateCoordinator):
    """Serializes all operations; every transaction rechecks profile identity."""

    def __init__(self,hass,entry):
        super().__init__(hass,_LOGGER,name=entry.title,update_interval=timedelta(seconds=60),config_entry=entry)
        self.entry=entry
        self.address=entry.data["address"]
        self.lock=asyncio.Lock()
        self.identity=None

    def _check(self,identity):
        expected=self.entry.data["identity"]
        if any(identity.report()[key]!=expected[key] for key in ("model","firmware","protocol","transport","capabilities_hex")):
            raise ProtocolError("Device identity or capability changed; repeat setup")

    async def _async_update_data(self):
        async with self.lock:
            try:
                async with asyncio.timeout(60):
                    async with connect(self.hass,self.address) as session:
                        self._check(session.identity)
                        self.identity=session.identity
                        result=await session.snapshot()
                        # A D80 may expose only the selected profile code in
                        # INFO. Retain the last explicitly observed curve for
                        # that same code, not for write authorization.
                        if session.identity.model in ("Poseidon D80","Poseidon D80 Boom"):
                            for kind in ("custom_eq","style"):
                                raw=(self.data or {}).get(kind)
                                mode=result.get("mode")
                                if kind not in result and raw and mode and raw[0]==mode[0]:
                                    result[kind]=raw
                        return result
            except Exception as exc:
                self.identity=None
                raise UpdateFailed("Soundbar unavailable; check Bluetooth or power") from exc

    async def run(self,method,*args):
        async with self.lock:
            try:
                async with asyncio.timeout(60):
                    async with connect(self.hass,self.address) as session:
                        self._check(session.identity)
                        self.identity=session.identity
                        await getattr(session,method)(*args)
                        snapshot=await session.snapshot()
            except Exception as exc:
                self.identity=None
                self.async_set_update_error(UpdateFailed("Command unverified; refresh before retry"))
                raise HomeAssistantError("Command not independently verified. Refresh before retry.") from exc
            self.async_set_updated_data(snapshot)

def controller(hass,entry):
    return hass.data[DOMAIN][entry.entry_id]

async def setup(hass,entry):
    data=hass.data.setdefault(DOMAIN,{})
    if entry.data["connection"]==BLE:
        obj=Controller(hass,entry)
        data[entry.entry_id]=obj
        try:
            await obj.async_config_entry_first_refresh()
            await hass.config_entries.async_forward_entry_setups(entry,BLE_PLATFORMS)
        except BaseException:
            data.pop(entry.entry_id,None)
            raise
    else:
        data[entry.entry_id]=None
        await hass.config_entries.async_forward_entry_setups(entry,ESP_PLATFORMS)
    return True

async def unload(hass,entry):
    platforms=BLE_PLATFORMS if entry.data["connection"]==BLE else ESP_PLATFORMS
    if await hass.config_entries.async_unload_platforms(entry,platforms):
        hass.data[DOMAIN].pop(entry.entry_id,None)
        return True
    return False
