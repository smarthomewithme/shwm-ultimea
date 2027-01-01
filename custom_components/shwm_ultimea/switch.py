from homeassistant.components.switch import SwitchEntity
from homeassistant.exceptions import HomeAssistantError
from .protocol import A30,Session
from .entity import UltimeaEntity
from .integration import controller

async def async_setup_entry(hass,entry,async_add_entities):
    obj=controller(hass,entry);c=obj.identity.control or {}
    entities=[Xupmix(obj)] if "xupmix" in c.get("extensions",[]) else []
    if obj.identity.record==A30 and c:
        for field,label,on_value in (("power","Power",1),("mute","Mute",c["mute_on"])):
            spec=c["fields"].get(field,{})
            if Session.allowed(spec,0) and Session.allowed(spec,1):entities.append(BinarySetting(obj,field,label,on_value))
    async_add_entities(entities)

class Xupmix(UltimeaEntity,SwitchEntity):
    _attr_name="X-Upmix"
    def __init__(self,obj):super().__init__(obj,"xupmix")
    @property
    def is_on(self):return self.raw==b"\x01" if self.raw in (b"\x01",b"\x00") else None
    @property
    def available(self):return super().available and self.is_on is not None
    async def async_turn_on(self,**kwargs):await self.coordinator.run("set_extension","xupmix",0,1)
    async def async_turn_off(self,**kwargs):await self.coordinator.run("set_extension","xupmix",0,0)

class BinarySetting(UltimeaEntity,SwitchEntity):
    def __init__(self,obj,field,label,on_value):
        super().__init__(obj,field+"_switch");self.field=field;self._attr_name=label;self.on_value=on_value
    @property
    def is_on(self):
        raw=(self.coordinator.data or {}).get(self.field)
        return raw==bytes([self.on_value]) if raw in (b"\0",b"\1") else None
    @property
    def available(self):
        return super().available and self.control is not None and self.is_on is not None and (self.field=="power" or (self.coordinator.data or {}).get("power")==b"\1")
    async def async_turn_on(self,**kwargs):
        if not self.available:raise HomeAssistantError("Control unavailable")
        await self.coordinator.run("write_scalar",self.field,self.on_value)
    async def async_turn_off(self,**kwargs):
        if not self.available:raise HomeAssistantError("Control unavailable")
        await self.coordinator.run("write_scalar",self.field,1-self.on_value)
