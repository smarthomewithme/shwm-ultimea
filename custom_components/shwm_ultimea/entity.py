from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.update_coordinator import CoordinatorEntity
from .const import DOMAIN

class UltimeaEntity(CoordinatorEntity):
    _attr_has_entity_name=True

    def __init__(self,coordinator,key):
        super().__init__(coordinator)
        entry=coordinator.entry
        self._attr_unique_id=f"{entry.unique_id}:{key}"
        self._attr_device_info=DeviceInfo(identifiers={(DOMAIN,entry.unique_id)},
            manufacturer="ULTIMEA",model=entry.data["model"],name=f"ULTIMEA {entry.data['model']}",
            sw_version=str(entry.data["identity"]["firmware"]))
        self.key=key

    @property
    def raw(self):
        return (self.coordinator.data or {}).get(self.key)

    @property
    def scalar(self):
        value=self.raw
        return value[0] if value and len(value)==1 else None

    @property
    def control(self):
        identity=self.coordinator.identity
        return identity.control if identity else None
