from homeassistant.components.select import SelectEntity
from homeassistant.exceptions import HomeAssistantError
from .entity import UltimeaEntity
from .integration import controller
from .extensions import decode_standby
from .protocol import REGISTRY,ProtocolError,decode_eq,Session,A30

async def async_setup_entry(hass,entry,async_add_entities):
    obj=controller(hass,entry);c=obj.identity.control or {}
    entities=[]
    for key,label in (("source","Input source"),("mode","Sound mode")):
        if "set" in c.get("fields",{}).get(key,{}) and c["fields"][key].get("labels"):entities.append(LabelledSetting(obj,key,label))
    if c.get("eq") and obj.identity.record==A30 and "set" in c["fields"].get("wait",{}):entities.append(WaitTime(obj))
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

class LabelledSetting(UltimeaEntity,SelectEntity):
    def __init__(self,obj,key,label):
        # Retain diagnostic sensor IDs; unique IDs are distinct from source/mode sensors.
        super().__init__(obj,key+"_select");self.field=key;self._attr_name=label
    def codes(self):
        spec=(self.control or {}).get("fields",{}).get(self.field,{})
        return {label:int(code) for code,label in spec.get("labels",{}).items() if Session.allowed(spec,int(code))}
    @property
    def options(self):
        return list(self.codes())+(["Custom EQ"] if self.field=="mode" and (self.control or {}).get("eq") else [])
    @property
    def current_option(self):
        raw=(self.coordinator.data or {}).get(self.field,b"")
        if not raw:return None
        if self.field=="mode" and self.control and self.control.get("eq") and len(raw)==41:
            try:return "Custom EQ" if decode_eq(raw)[0] in (7,8) else None
            except ProtocolError:return None
        if len(raw)!=1:
            if self.field!="mode" or not self.control:return None
            try:profile,_=decode_eq(raw)
            except ProtocolError:return None
            if profile not in self.control.get("curve_modes",[]):return None
        return next((label for label,code in self.codes().items() if raw[0]==code),None)
    @property
    def available(self):return super().available and self.control is not None and (self.coordinator.data or {}).get("power")==b"\x01" and bool(self.options)
    async def async_select_option(self,option):
        if not self.available or option not in self.options:raise HomeAssistantError("Unsupported or unavailable option")
        if self.field=="mode" and option=="Custom EQ" and self.control.get("eq"):
            await self.coordinator.run("enter_custom");return
        await self.coordinator.run("write_scalar",self.field,self.codes()[option])

class WaitTime(UltimeaEntity,SelectEntity):
    _attr_name="Wait time"
    # Exact Aura A30 v49 mapping from accepted dedicated ESP firmware.
    LABELS={0:"Never",1:"15 min",2:"30 min",3:"60 min",4:"24 h",5:"48 h"}
    def __init__(self,obj):super().__init__(obj,"wait_time_select")
    @property
    def options(self):
        spec=(self.control or {}).get("fields",{}).get("wait",{})
        return [label for value,label in self.LABELS.items() if Session.allowed(spec,value)]
    @property
    def current_option(self):
        raw=(self.coordinator.data or {}).get("wait",b"")
        return self.LABELS.get(raw[0]) if len(raw)==1 else None
    @property
    def available(self):return super().available and self.control is not None and (self.coordinator.data or {}).get("power")==b"\x01" and bool(self.options)
    async def async_select_option(self,option):
        if not self.available or option not in self.options:raise HomeAssistantError("Unsupported wait time")
        await self.coordinator.run("write_scalar","wait",next(v for v,label in self.LABELS.items() if label==option))
