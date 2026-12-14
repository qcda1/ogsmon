import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_MIDNITE_CLASSIC_ID, MidniteClassic

CONF_ONLINE = "online"
CONF_WHIZBANG_JR = "whizbang_jr"  # WhizBang Jr présent (AUX2 en fonction 18)
CONF_AUX1 = "aux1"  # sortie AUX1 active (InfoFlags, registre 4130, bit 14)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_MIDNITE_CLASSIC_ID): cv.use_id(MidniteClassic),
        cv.Optional(CONF_ONLINE): binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_AUX1): binary_sensor.binary_sensor_schema(),
        cv.Optional(CONF_WHIZBANG_JR): binary_sensor.binary_sensor_schema(),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_MIDNITE_CLASSIC_ID])
    if CONF_ONLINE in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_ONLINE])
        cg.add(hub.set_online_binary_sensor(sens))
    if CONF_AUX1 in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_AUX1])
        cg.add(hub.set_aux1_binary_sensor(sens))
    if CONF_WHIZBANG_JR in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_WHIZBANG_JR])
        cg.add(hub.set_whizbang_jr_binary_sensor(sens))
