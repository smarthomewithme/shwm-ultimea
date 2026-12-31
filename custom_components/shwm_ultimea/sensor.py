from homeassistant.components.sensor import SensorEntity
from homeassistant.helpers.entity import EntityCategory
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.helpers.event import async_track_state_change_event
from .const import BLE,DOMAIN
from .entity import UltimeaEntity
from .integration import controller

async def async_setup_entry(hass,entry,async_add_entities):
    if entry.data["connection"]==BLE:
        obj=controller(hass,entry)
        keys=["volume","source","mode"]
        if obj.identity.read_only:keys.extend(obj.identity.read_only["fields"])
        async_add_entities([Qualification(obj)]+[Observation(obj,key) for key in keys])
    else:
        async_add_entities([EspLink(hass,entry)])

class Qualification(UltimeaEntity,SensorEntity):
    _attr_name="Model support"
    _attr_entity_category=EntityCategory.DIAGNOSTIC
    def __init__(self,coordinator):
        super().__init__(coordinator,"qualification")
    @property
    def native_value(self):
        identity=self.coordinator.identity
        return "Qualified profile" if identity and identity.control else "Observed only"
    @property
    def extra_state_attributes(self):
        identity=self.coordinator.identity
        return identity.report() if identity else {}

class Observation(UltimeaEntity,SensorEntity):
    _attr_entity_category=EntityCategory.DIAGNOSTIC
    def __init__(self,coordinator,key):
        super().__init__(coordinator,key)
        self._attr_name=f"Observed {key} code"
    @property
    def native_value(self):
        raw=self.raw
        return raw.hex() if raw else None

class EspLink(SensorEntity):
    """No duplicate media player or BLE connection; link to native ESPHome device."""
    _attr_name="SHWM ULTIMEA connection"
    _attr_entity_category=EntityCategory.DIAGNOSTIC
    def __init__(self,hass,entry):
        self.hass=hass
        self.device_id=entry.data["device_id"]
        self._attr_unique_id=f"{entry.unique_id}:connection"
        self.tracked=[]
        device=dr.async_get(hass).async_get(self.device_id)
        if device:
            self._attr_device_info={"identifiers":device.identifiers,
                                    "connections":device.connections}
        self.tracked=[e.entity_id for e in er.async_entries_for_device(er.async_get(hass),self.device_id)
                      if e.platform=="esphome" and e.domain=="media_player"]
    @property
    def native_value(self):
        if not self.tracked: return "ESPHome node not found"
        for entity in self.tracked:
            state=self.hass.states.get(entity)
            if state is not None and state.state not in ("unknown","unavailable"):
                return "Connected via native ESPHome"
        return "ESPHome unavailable"
    async def async_added_to_hass(self):
        await super().async_added_to_hass()
        if self.tracked:
            self.async_on_remove(async_track_state_change_event(self.hass,self.tracked,
                lambda event:self.async_write_ha_state()))
    @property
    def extra_state_attributes(self):
        return {"native_control_entities":self.tracked}
