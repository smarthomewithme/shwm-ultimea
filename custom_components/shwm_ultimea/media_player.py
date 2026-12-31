import math
from homeassistant.components.media_player import MediaPlayerEntity, MediaPlayerEntityFeature, MediaPlayerState, MediaPlayerDeviceClass
from homeassistant.exceptions import HomeAssistantError
from .entity import UltimeaEntity
from .integration import controller

async def async_setup_entry(hass,entry,async_add_entities):
    async_add_entities([Soundbar(controller(hass,entry))])

class Soundbar(UltimeaEntity,MediaPlayerEntity):
    _attr_name=None
    _attr_device_class=MediaPlayerDeviceClass.SPEAKER

    def __init__(self,coordinator):
        super().__init__(coordinator,"soundbar")

    @property
    def state(self):
        power=(self.coordinator.data or {}).get("power")
        return MediaPlayerState.ON if power==b"\x01" else MediaPlayerState.OFF if power==b"\0" else None

    @property
    def supported_features(self):
        if not self.control:
            return MediaPlayerEntityFeature(0)
        f=MediaPlayerEntityFeature
        fields=self.control["fields"]
        features=f(0)
        if "set" in fields.get("volume",{}):
            features|=f.VOLUME_STEP
            if not fields["volume"].get("relative_only") and not self.control.get("volume_max_unknown"):
                features|=f.VOLUME_SET
        if "set" in fields.get("mute",{}): features|=f.VOLUME_MUTE
        power=fields.get("power",{})
        if "set" in power:
            if power["max"]>=1: features|=f.TURN_ON
            if power["min"]==0: features|=f.TURN_OFF
        if "set" in fields.get("source",{}): features|=f.SELECT_SOURCE
        if "set" in fields.get("mode",{}): features|=f.SELECT_SOUND_MODE
        if "playback" in self.control.get("extensions",[]): features|=f.PLAY|f.PAUSE|f.NEXT_TRACK|f.PREVIOUS_TRACK
        return features

    def value(self,key):
        raw=(self.coordinator.data or {}).get(key)
        return raw[0] if raw else None

    @property
    def volume_level(self):
        if not self.control or self.control.get("volume_max_unknown") or "volume" not in self.control["fields"]: return None
        raw=self.value("volume")
        maxv=self.control["fields"]["volume"]["max"]
        return raw/maxv if raw is not None and 0<=raw<=maxv else None

    @property
    def is_volume_muted(self):
        raw=self.value("mute")
        return raw==self.control["mute_on"] if self.control and raw is not None else None

    @property
    def source_list(self):
        return list(self.control["fields"].get("source",{}).get("labels",{}).values()) if self.control else None

    @property
    def source(self):
        return self.control["fields"].get("source",{}).get("labels",{}).get(str(self.value("source"))) if self.control else None

    @property
    def sound_mode_list(self):
        return list(self.control["fields"].get("mode",{}).get("labels",{}).values())+(["Custom EQ"] if self.control.get("eq") else []) if self.control else None

    @property
    def sound_mode(self):
        if not self.control: return None
        raw=self.value("mode")
        return "Custom EQ" if raw in (7,8) and self.control.get("eq") else self.control["fields"].get("mode",{}).get("labels",{}).get(str(raw))

    async def async_set_volume_level(self,volume):
        if not self.control or not (self.supported_features & MediaPlayerEntityFeature.VOLUME_SET) or not math.isfinite(volume) or not 0<=volume<=1:
            raise HomeAssistantError("Volume unavailable")
        await self.coordinator.run("write_scalar","volume",round(volume*self.control["fields"]["volume"]["max"]))

    async def async_volume_up(self):
        await self.coordinator.run("step_volume",1)

    async def async_volume_down(self):
        await self.coordinator.run("step_volume",-1)

    async def async_mute_volume(self,mute):
        if not self.control: raise HomeAssistantError("Mute unavailable")
        await self.coordinator.run("write_scalar","mute",self.control["mute_on"] if mute else 1-self.control["mute_on"])

    async def async_turn_on(self):
        await self.coordinator.run("write_scalar","power",1)

    async def async_turn_off(self):
        await self.coordinator.run("write_scalar","power",0)

    async def _select(self,field,label):
        if not self.control: raise HomeAssistantError("Control unavailable")
        codes={v:int(k) for k,v in self.control["fields"].get(field,{}).get("labels",{}).items()}
        if label not in codes: raise HomeAssistantError("Unsupported option")
        await self.coordinator.run("write_scalar",field,codes[label])

    async def async_select_source(self,source):
        await self._select("source",source)

    async def async_select_sound_mode(self,sound_mode):
        if sound_mode=="Custom EQ" and self.control and self.control.get("eq"):
            await self.coordinator.run("enter_custom")
        else:
            await self._select("mode",sound_mode)

    async def async_media_play(self): await self.coordinator.run("playback",1)
    async def async_media_pause(self): await self.coordinator.run("playback",2)
    async def async_media_next_track(self): await self.coordinator.run("playback",3)
    async def async_media_previous_track(self): await self.coordinator.run("playback",4)
