from homeassistant.components.switch import SwitchEntity
from homeassistant.helpers import entity_registry as er
from .const import DOMAIN
from .entity import UltimeaEntity
from .integration import controller

def remove_duplicate_switches(hass,entry):
    """Retire only our two redundant 0.3.1 registry entries on BLE setup.

    HA preserves deleted registry metadata for possible reinstatement. Never
    identify a control by display name or entity_id, which the owner may edit.
    """
    if entry.domain!=DOMAIN or not isinstance(entry.unique_id,str) or not entry.unique_id:return
    registry=er.async_get(hass)
    for suffix in ("power_switch","mute_switch"):
        unique_id=f"{entry.unique_id}:{suffix}"
        entity_id=registry.async_get_entity_id("switch",DOMAIN,unique_id)
        if entity_id is None:continue
        entity=registry.async_get(entity_id)
        if entity is not None and entity.config_entry_id==entry.entry_id and entity.domain=="switch" and entity.platform==DOMAIN and entity.unique_id==unique_id:
            registry.async_remove(entity_id)

async def async_setup_entry(hass,entry,async_add_entities):
    obj=controller(hass,entry);c=obj.identity.control or {}
    remove_duplicate_switches(hass,entry)
    async_add_entities([Xupmix(obj)] if "xupmix" in c.get("extensions",[]) else [])

class Xupmix(UltimeaEntity,SwitchEntity):
    _attr_name="X-Upmix"
    def __init__(self,obj):super().__init__(obj,"xupmix")
    @property
    def is_on(self):return self.raw==b"\x01" if self.raw in (b"\x01",b"\x00") else None
    @property
    def available(self):return super().available and self.is_on is not None
    async def async_turn_on(self,**kwargs):await self.coordinator.run("set_extension","xupmix",0,1)
    async def async_turn_off(self,**kwargs):await self.coordinator.run("set_extension","xupmix",0,0)
