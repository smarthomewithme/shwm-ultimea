from homeassistant.components.number import NumberEntity, NumberMode
from homeassistant.exceptions import HomeAssistantError
from .entity import UltimeaEntity
from .integration import controller
from .protocol import A30, ProtocolError, decode_eq, REGISTRY
from .extensions import decode_level, WIRE

async def async_setup_entry(hass,entry,async_add_entities):
    obj=controller(hass,entry)
    if not obj.identity.control:
        return
    control=obj.identity.control
    async_add_entities([Scalar(obj,key,label) for key,label in (
        ("prompt","Prompt volume"),("brightness","Display brightness"),
        ("screen","Screen shutdown code"),("wait","Wait time code"))
        if "set" in control["fields"].get(key,{})]+([
        EQBand(obj,index,freq) for index,freq in enumerate(A30["control"]["eq"]["frequencies"])] if control.get("eq") else [])+[
        AdvancedLevel(obj,kind,i,label) for kind,labels in (
            ("tone",["Bass","Midrange","Treble"]),("surround",["Surround level"]),
            ("height",["Up-firing level"])) if kind in control.get("extensions",[])
            for i,label in enumerate(labels)]+[
        ExternalEQ(obj,index,freq) for index,freq in enumerate(A30["control"]["eq"]["frequencies"])
        if "custom_eq" in control.get("extensions",[])])

class Scalar(UltimeaEntity,NumberEntity):
    _attr_mode=NumberMode.SLIDER
    _attr_native_step=1
    def __init__(self,coordinator,key,label):
        super().__init__(coordinator,key)
        self._attr_name=label
        spec=coordinator.identity.control["fields"][key]
        self._attr_native_min_value=spec["min"]
        self._attr_native_max_value=spec["max"]

    @property
    def available(self):
        return super().available and self.control is not None and self.scalar is not None

    @property
    def native_value(self): return self.scalar

    async def async_set_native_value(self,value):
        if not self.available or value!=int(value): raise HomeAssistantError("Invalid or unavailable value")
        await self.coordinator.run("write_scalar",self.key,int(value))

class EQBand(UltimeaEntity,NumberEntity):
    _attr_mode=NumberMode.SLIDER
    _attr_native_min_value=-6
    _attr_native_max_value=6
    _attr_native_step=.5
    _attr_native_unit_of_measurement="dB"

    def __init__(self,coordinator,index,freq):
        super().__init__(coordinator,f"eq_{index}")
        self.index=index
        self._attr_name=f"EQ {freq} Hz"

    @property
    def native_value(self):
        try:
            profile,gains=decode_eq((self.coordinator.data or {}).get("mode",b""))
            return gains[self.index]/10 if profile==8 else None
        except ProtocolError: return None

    @property
    def available(self):
        return super().available and self.control is not None and self.native_value is not None

    async def async_set_native_value(self,value):
        if not self.available: raise HomeAssistantError("Select Custom EQ first")
        await self.coordinator.run("edit_eq",self.index,round(value*10))


class AdvancedLevel(UltimeaEntity,NumberEntity):
    _attr_mode=NumberMode.SLIDER
    _attr_native_step=1
    _attr_native_unit_of_measurement="dB"
    def __init__(self,coordinator,kind,index,label):
        super().__init__(coordinator,f"{kind}_{index}")
        self.kind=kind;self.index=index
        limit=WIRE[kind]["limit"]/10
        self._attr_native_min_value=-limit;self._attr_native_max_value=limit
        self._attr_name=label
    @property
    def native_value(self):
        try:return decode_level(self.kind,(self.coordinator.data or {}).get(self.kind,b""))[self.index]/10
        except ProtocolError:return None
    @property
    def available(self):
        return super().available and self.native_value is not None
    async def async_set_native_value(self,value):
        if not self.available:raise HomeAssistantError("Level unavailable")
        await self.coordinator.run("set_extension",self.kind,self.index,round(value*10))

class ExternalEQ(UltimeaEntity,NumberEntity):
    _attr_mode=NumberMode.SLIDER
    _attr_native_min_value=-6
    _attr_native_max_value=6
    _attr_native_step=.5
    _attr_native_unit_of_measurement="dB"
    def __init__(self,coordinator,index,freq):
        super().__init__(coordinator,f"external_eq_{index}")
        self.index=index;self._attr_name=f"EQ {freq} Hz"
    @property
    def native_value(self):
        try:
            profile,gains=decode_eq((self.coordinator.data or {}).get("custom_eq",b""))
            return gains[self.index]/10 if self.control and profile==self.control.get("external_eq_profile") else None
        except ProtocolError:return None
    @property
    def available(self):return super().available and self.native_value is not None
    async def async_set_native_value(self,value):
        if not self.available:raise HomeAssistantError("Select Custom EQ first")
        await self.coordinator.run("set_extension","custom_eq",self.index,round(value*10))
