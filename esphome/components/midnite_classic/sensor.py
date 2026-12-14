import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_BATTERY,
    DEVICE_CLASS_CURRENT,
    DEVICE_CLASS_ENERGY,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLTAGE,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_AMPERE,
    UNIT_CELSIUS,
    UNIT_KILOWATT_HOURS,
    UNIT_PERCENT,
    UNIT_VOLT,
    UNIT_WATT,
)

from . import CONF_MIDNITE_CLASSIC_ID, MidniteClassic

UNIT_AMP_HOURS = "Ah"

# clé YAML -> (unité, décimales, classe d'appareil, classe d'état)
SENSORS = {
    "battery_voltage": (UNIT_VOLT, 1, DEVICE_CLASS_VOLTAGE, STATE_CLASS_MEASUREMENT),
    "battery_current": (UNIT_AMPERE, 1, DEVICE_CLASS_CURRENT, STATE_CLASS_MEASUREMENT),
    "pv_voltage": (UNIT_VOLT, 1, DEVICE_CLASS_VOLTAGE, STATE_CLASS_MEASUREMENT),
    "pv_current": (UNIT_AMPERE, 1, DEVICE_CLASS_CURRENT, STATE_CLASS_MEASUREMENT),
    "power": (UNIT_WATT, 0, DEVICE_CLASS_POWER, STATE_CLASS_MEASUREMENT),
    "energy_today": (UNIT_KILOWATT_HOURS, 1, DEVICE_CLASS_ENERGY, STATE_CLASS_TOTAL_INCREASING),
    "total_energy": (UNIT_KILOWATT_HOURS, 1, DEVICE_CLASS_ENERGY, STATE_CLASS_TOTAL_INCREASING),
    "battery_temperature": (UNIT_CELSIUS, 1, DEVICE_CLASS_TEMPERATURE, STATE_CLASS_MEASUREMENT),
    "fet_temperature": (UNIT_CELSIUS, 1, DEVICE_CLASS_TEMPERATURE, STATE_CLASS_MEASUREMENT),
    "pcb_temperature": (UNIT_CELSIUS, 1, DEVICE_CLASS_TEMPERATURE, STATE_CLASS_MEASUREMENT),
    # WhizBang Jr (shunt sur la batterie, Classic primaire seulement)
    "soc": (UNIT_PERCENT, 0, DEVICE_CLASS_BATTERY, STATE_CLASS_MEASUREMENT),
    "whizbang_current": (UNIT_AMPERE, 1, DEVICE_CLASS_CURRENT, STATE_CLASS_MEASUREMENT),
    "remaining_amp_hours": (UNIT_AMP_HOURS, 0, None, STATE_CLASS_MEASUREMENT),
    "total_amp_hours": (UNIT_AMP_HOURS, 0, None, STATE_CLASS_MEASUREMENT),
    "shunt_temperature": (UNIT_CELSIUS, 0, DEVICE_CLASS_TEMPERATURE, STATE_CLASS_MEASUREMENT),
    # Réglage de la sortie AUX1 (registre 4165) : mode 0 Off, 1 Auto, 2 On ; numéro de fonction
    "aux1_mode": (None, 0, None, STATE_CLASS_MEASUREMENT),
    "aux1_function": (None, 0, None, STATE_CLASS_MEASUREMENT),
    # Seuils AUX1 bas (registre 4166) et haut (4172), valeur brute (% pour SOC% Low/High)
    "aux1_low": (None, 0, None, STATE_CLASS_MEASUREMENT),
    "aux1_high": (None, 0, None, STATE_CLASS_MEASUREMENT),
}


def _schema(unit, acc, dev, state):
    kwargs = {"accuracy_decimals": acc, "state_class": state}
    if unit is not None:
        kwargs["unit_of_measurement"] = unit
    if dev is not None:
        kwargs["device_class"] = dev
    return sensor.sensor_schema(**kwargs)


CONFIG_SCHEMA = cv.Schema(
    {cv.GenerateID(CONF_MIDNITE_CLASSIC_ID): cv.use_id(MidniteClassic)}
).extend({cv.Optional(key): _schema(*spec) for key, spec in SENSORS.items()})


async def to_code(config):
    hub = await cg.get_variable(config[CONF_MIDNITE_CLASSIC_ID])
    for key in SENSORS:
        if key in config:
            sens = await sensor.new_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_sensor")(sens))
