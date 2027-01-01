from homeassistant.components.button import ButtonEntity
from homeassistant.exceptions import HomeAssistantError
from .protocol import ProtocolError,decode_eq
from .entity import UltimeaEntity
from .integration import controller

async def async_setup_entry(hass,entry,async_add_entities):
    obj=controller(hass,entry)
    entities=[Refresh(obj)]
    if (obj.identity.control or {}).get("eq"):
        entities.extend([FlatEQ(obj)]+[Preset(obj,index,save) for index in (1,2,3) for save in (True,False)])
    async_add_entities(entities)

class Refresh(UltimeaEntity,ButtonEntity):
    _attr_name="Refresh soundbar"
    def __init__(self,coordinator):
        super().__init__(coordinator,"refresh")
    async def async_press(self):
        await self.coordinator.async_request_refresh()

class FlatEQ(UltimeaEntity,ButtonEntity):
    _attr_name="Flat EQ"
    def __init__(self,obj):super().__init__(obj,"flat_eq")
    @property
    def available(self):
        if not super().available or not (self.control or {}).get("eq") or (self.coordinator.data or {}).get("power")!=b"\x01":return False
        try:return decode_eq((self.coordinator.data or {}).get("mode",b""))[0]==8
        except ProtocolError:return False
    async def async_press(self):
        if not self.available:raise HomeAssistantError("Select Custom EQ first")
        await self.coordinator.run("edit_eq_group",0x3FF,0)

class Preset(UltimeaEntity,ButtonEntity):
    def __init__(self,obj,index,save):
        super().__init__(obj,f"preset_{'save' if save else 'recall'}_{index}")
        self.index=index;self.save=save;self._attr_name=f"{'Save' if save else 'Recall'} preset {index}"
    @property
    def available(self):
        if not super().available or not (self.control or {}).get("eq") or not self.coordinator.preset_storage_ready or (self.coordinator.data or {}).get("power")!=b"\x01":return False
        if not self.save:return str(self.index) in self.coordinator.presets
        raw=(self.coordinator.data or {}).get("mode",b"")
        try:
            from .protocol import Session
            validator=Session(None);validator.identity=self.coordinator.identity;validator._preset_mode(raw)
            return True
        except ProtocolError:return False
    async def async_press(self):
        if not self.available:raise HomeAssistantError("Preset unavailable")
        if self.save:await self.coordinator.save_preset(self.index)
        else:await self.coordinator.recall_preset(self.index)
