from homeassistant.components.button import ButtonEntity
from .entity import UltimeaEntity
from .integration import controller

async def async_setup_entry(hass,entry,async_add_entities):
    async_add_entities([Refresh(controller(hass,entry))])

class Refresh(UltimeaEntity,ButtonEntity):
    _attr_name="Refresh soundbar"
    def __init__(self,coordinator):
        super().__init__(coordinator,"refresh")
    async def async_press(self):
        await self.coordinator.async_request_refresh()
