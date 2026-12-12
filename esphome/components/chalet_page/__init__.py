"""Page d'accueil simplifiée pour l'acheteur, avec historique gardé dans l'ESP32.

Sert :
  /              la page (page.html, compressée à la compilation)
  /data.json     valeurs actuelles
  /history.json  historique (un point par intervalle, moyenne des lectures)
  /diag          barre « Accueil » + la page standard d'ESPHome (/?diag=1) dans un cadre
"""

import gzip
from pathlib import Path

import esphome.codegen as cg
from esphome.components import binary_sensor, sensor, text_sensor, web_server_base
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_INTERVAL, CONF_KEY, CONF_SENSOR

CODEOWNERS = ["@qcda1"]
DEPENDENCIES = ["web_server_base"]
AUTO_LOAD = ["web_server_base"]

CONF_SENSORS = "sensors"
CONF_TEXT_SENSORS = "text_sensors"
CONF_BINARY_SENSORS = "binary_sensors"
CONF_HISTORY = "history"
CONF_SIZE = "size"

chalet_page_ns = cg.esphome_ns.namespace("chalet_page")
ChaletPage = chalet_page_ns.class_("ChaletPage", cg.Component)

KEY = cv.All(cv.string_strict, cv.Length(min=1, max=24))

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(ChaletPage),
        cv.GenerateID(web_server_base.CONF_WEB_SERVER_BASE_ID): cv.use_id(
            web_server_base.WebServerBase
        ),
        cv.Optional(CONF_HISTORY, default={}): cv.Schema(
            {
                cv.Optional(CONF_INTERVAL, default="1min"): cv.positive_time_period_milliseconds,
                cv.Optional(CONF_SIZE, default=720): cv.int_range(min=2, max=2000),
            }
        ),
        cv.Optional(CONF_SENSORS, default=[]): cv.ensure_list(
            cv.Schema(
                {
                    cv.Required(CONF_KEY): KEY,
                    cv.Required(CONF_SENSOR): cv.use_id(sensor.Sensor),
                    cv.Optional(CONF_HISTORY, default=False): cv.boolean,
                }
            )
        ),
        cv.Optional(CONF_TEXT_SENSORS, default=[]): cv.ensure_list(
            cv.Schema(
                {
                    cv.Required(CONF_KEY): KEY,
                    cv.Required(CONF_SENSOR): cv.use_id(text_sensor.TextSensor),
                }
            )
        ),
        cv.Optional(CONF_BINARY_SENSORS, default=[]): cv.ensure_list(
            cv.Schema(
                {
                    cv.Required(CONF_KEY): KEY,
                    cv.Required(CONF_SENSOR): cv.use_id(binary_sensor.BinarySensor),
                }
            )
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    base = await cg.get_variable(config[web_server_base.CONF_WEB_SERVER_BASE_ID])
    var = cg.new_Pvariable(config[CONF_ID], base)
    await cg.register_component(var, config)

    hist = config[CONF_HISTORY]
    cg.add(var.set_history(hist[CONF_INTERVAL], hist[CONF_SIZE]))
    for item in config[CONF_SENSORS]:
        s = await cg.get_variable(item[CONF_SENSOR])
        cg.add(var.add_sensor(item[CONF_KEY], s, item[CONF_HISTORY]))
    for item in config[CONF_TEXT_SENSORS]:
        s = await cg.get_variable(item[CONF_SENSOR])
        cg.add(var.add_text_sensor(item[CONF_KEY], s))
    for item in config[CONF_BINARY_SENSORS]:
        s = await cg.get_variable(item[CONF_SENSOR])
        cg.add(var.add_binary_sensor(item[CONF_KEY], s))

    page = (Path(__file__).parent / "page.html").read_bytes()
    data = gzip.compress(page, compresslevel=9, mtime=0)
    body = ", ".join(str(b) for b in data)
    cg.add_global(
        cg.RawStatement(
            f"namespace esphome::chalet_page {{ const uint8_t PAGE_GZ[] = {{{body}}};"
            f" const size_t PAGE_GZ_SIZE = {len(data)}; }}"
        )
    )
