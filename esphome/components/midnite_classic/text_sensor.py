import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv

from . import CONF_MIDNITE_CLASSIC_ID, MidniteClassic

# config_change : description du dernier changement des réglages AUX (registres 4165-4172)
TEXT_SENSORS = ["charge_stage", "rest_reason", "name", "config_change"]

CONFIG_SCHEMA = cv.Schema(
    {cv.GenerateID(CONF_MIDNITE_CLASSIC_ID): cv.use_id(MidniteClassic)}
).extend({cv.Optional(key): text_sensor.text_sensor_schema() for key in TEXT_SENSORS})


async def to_code(config):
    hub = await cg.get_variable(config[CONF_MIDNITE_CLASSIC_ID])
    for key in TEXT_SENSORS:
        if key in config:
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_text_sensor")(sens))
