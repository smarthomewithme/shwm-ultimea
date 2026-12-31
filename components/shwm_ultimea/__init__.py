import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import ble_client, media_player

DEPENDENCIES = ["ble_client"]
AUTO_LOAD = ["media_player"]
ns = cg.esphome_ns.namespace("shwm_ultimea")
Ultimea = ns.class_("Ultimea", cg.Component, ble_client.BLEClientNode, media_player.MediaPlayer)

CONFIG_SCHEMA = (
    media_player.media_player_schema(Ultimea)
    .extend(ble_client.BLE_CLIENT_SCHEMA)
    .extend(cv.COMPONENT_SCHEMA)
    .extend({cv.Optional("address_type", default="random"): cv.one_of("random","public",lower=True),
             cv.Optional("idle_timeout", default="10s"): cv.All(
        cv.positive_time_period_milliseconds, cv.Range(min=cv.TimePeriod(milliseconds=1000),
                                                       max=cv.TimePeriod(milliseconds=60000))),
        cv.Optional("poll_interval", default="60s"): cv.All(
            cv.positive_time_period_milliseconds, cv.Range(min=cv.TimePeriod(milliseconds=15000),
                                                           max=cv.TimePeriod(milliseconds=600000)))})
)

async def to_code(config):
    var = await media_player.new_media_player(config)
    await cg.register_component(var, config)
    await ble_client.register_ble_node(var, config)
    cg.add(var.set_address_type(config["address_type"]=="random"))
    cg.add(var.set_idle(config["idle_timeout"].total_milliseconds))
    cg.add(var.set_poll_interval(config["poll_interval"].total_milliseconds))
