"""Explicit HA Download diagnostics: no MAC, device identifiers or secrets."""
from .const import BLE
from .integration import controller
from .protocol import REGISTRY

async def async_get_config_entry_diagnostics(hass,entry):
    result={"registry_revision":REGISTRY["revision"],"connection":entry.data["connection"]}
    if entry.data["connection"]==BLE:
        obj=controller(hass,entry)
        result["identity"]=obj.identity.report() if obj and obj.identity else entry.data.get("identity")
        result["calibration"]=entry.data.get("calibration")
    else:
        result["identity"]=entry.data.get("identity")
        result["calibration"]=entry.data.get("calibration")
    return result
