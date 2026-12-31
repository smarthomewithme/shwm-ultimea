from homeassistant.components.select import SelectEntity
from homeassistant.exceptions import HomeAssistantError
from .entity import UltimeaEntity
from .integration import controller
from .extensions import decode_standby
from .protocol import REGISTRY,ProtocolError,decode_eq

async def async_setup_entry(hass,entry,async_add_entities):
    obj=controller(hass,entry);c=obj.identity.control or {}
    entities=[]
    if "standby" in c.get("extensions",[]):entities.append(Standby(obj))
    if "style" in c.get("extensions",[]):entities.append(Style(obj))
    async_add_entities(entities)

class Standby(UltimeaEntity,SelectEntity):
    _attr_name="Auto standby"
    def __init__(self,obj):super().__init__(obj,"standby")
    def decoded(self):
        try:return decode_standby(self.raw or b"")
        except ProtocolError:return None,[]
    @staticmethod
    def label(value):return "Never" if value==0 else f"{value} min"
    @property
    def options(self):return [self.label(v) for v in self.decoded()[1]]
    @property
    def current_option(self):
        value=self.decoded()[0]
        return self.label(value) if value is not None else None
    @property
    def available(self):return super().available and bool(self.options)
    async def async_select_option(self,option):
        for v in self.decoded()[1]:
            if option==self.label(v):
                await self.coordinator.run("set_extension","standby",0,v);return
        raise HomeAssistantError("Unsupported standby time")

class Style(UltimeaEntity,SelectEntity):
    _attr_name="Style preset"
    def __init__(self,obj):super().__init__(obj,"style")
    def presets(self):
        return REGISTRY["style_presets"].get(self.control.get("style_family"),{}) if self.control else {}
    @property
    def options(self):return [x.title() for x in self.presets()]
    @property
    def current_option(self):
        try:profile,gains=decode_eq(self.raw or b"")
        except ProtocolError:return None
        if profile!=8:return None
        return next((k.title() for k,v in self.presets().items() if v==gains),None)
    @property
    def available(self):
        try:return super().available and decode_eq(self.raw or b"")[0]==8
        except ProtocolError:return False
    async def async_select_option(self,option):
        if not self.available or option.lower() not in self.presets():raise HomeAssistantError("Select Style mode first")
        await self.coordinator.run("set_extension","style",0,option.lower())
