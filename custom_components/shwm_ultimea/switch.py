from homeassistant.components.switch import SwitchEntity
from .entity import UltimeaEntity
from .integration import controller

async def async_setup_entry(hass,entry,async_add_entities):
    obj=controller(hass,entry);c=obj.identity.control or {}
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
