"""Page d'accueil simplifiée pour l'acheteur, avec historique gardé dans l'ESP32.

Sert :
  /              la page (page.html, compressée à la compilation)
  /data.json     valeurs actuelles
  /history.json  historique (un point par intervalle, moyenne des lectures)
  /events.json   journal d'événements (génératrice, changements de configuration)
  /settime?t=    donne l'heure du navigateur si l'ESP32 ne l'a pas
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
CONF_SD_CARD = "sd_card"
CONF_CS_PIN = "cs_pin"
CONF_CLK_PIN = "clk_pin"
CONF_MOSI_PIN = "mosi_pin"
CONF_MISO_PIN = "miso_pin"
CONF_FREQUENCY = "frequency"
CONF_RETENTION = "retention"
CONF_EVENTS = "events"
CONF_GENERATOR = "generator"
CONF_RUNNING = "running"
CONF_POWER = "power"
CONF_CONFIG = "config"
CONF_LABEL = "label"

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
        # Historique long sur carte SD (SPI). Optionnel.
        cv.Optional(CONF_SD_CARD): cv.All(
            cv.only_on_esp32,
            cv.Schema(
                {
                    cv.Optional(CONF_CS_PIN, default=5): cv.int_range(min=0, max=39),
                    cv.Optional(CONF_CLK_PIN, default=18): cv.int_range(min=0, max=39),
                    cv.Optional(CONF_MOSI_PIN, default=23): cv.int_range(min=0, max=39),
                    cv.Optional(CONF_MISO_PIN, default=19): cv.int_range(min=0, max=39),
                    cv.Optional(CONF_FREQUENCY, default="10MHz"): cv.All(
                        cv.frequency, cv.Range(min=400e3, max=20e6)
                    ),
                    cv.Optional(CONF_INTERVAL, default="30s"): cv.All(
                        cv.positive_time_period_milliseconds,
                        cv.Range(min=cv.TimePeriod(seconds=5)),
                    ),
                    cv.Optional(CONF_RETENTION, default="365d"): cv.positive_time_period_seconds,
                }
            ),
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
        # Journal d'événements au bas de la page.
        cv.Optional(CONF_EVENTS, default={}): cv.Schema(
            {
                # Génératrice : démarrage/arrêt, énergie estimée fournie à la batterie.
                cv.Optional(CONF_GENERATOR): cv.Schema(
                    {
                        cv.Required(CONF_RUNNING): cv.use_id(binary_sensor.BinarySensor),
                        cv.Optional(CONF_POWER): cv.use_id(sensor.Sensor),
                    }
                ),
                # Capteurs texte qui décrivent un changement de configuration (affiché en rouge).
                cv.Optional(CONF_CONFIG, default=[]): cv.ensure_list(
                    cv.Schema(
                        {
                            cv.Required(CONF_LABEL): cv.string_strict,
                            cv.Required(CONF_SENSOR): cv.use_id(text_sensor.TextSensor),
                        }
                    )
                ),
            }
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    base = await cg.get_variable(config[web_server_base.CONF_WEB_SERVER_BASE_ID])
    var = cg.new_Pvariable(config[CONF_ID], base)
    await cg.register_component(var, config)

    if sd := config.get(CONF_SD_CARD):
        from esphome.components import esp32

        cg.add_define("USE_CHALET_SD")
        for comp in ("fatfs", "wear_levelling", "sdmmc", "esp_driver_sdspi", "esp_driver_sdmmc"):
            esp32.include_builtin_idf_component(comp)
        # Sans ces deux appels, ESPHome compile FATFS et les fonctions de dossier
        # (mkdir, opendir...) en version minimale : l'écriture sur la carte échoue.
        esp32.require_fatfs()
        esp32.require_vfs_dir()
        cg.add(
            var.set_sd(
                sd[CONF_CS_PIN],
                sd[CONF_CLK_PIN],
                sd[CONF_MOSI_PIN],
                sd[CONF_MISO_PIN],
                int(sd[CONF_FREQUENCY] / 1000),
                sd[CONF_INTERVAL],
                sd[CONF_RETENTION].total_seconds // 86400,
            )
        )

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

    events = config[CONF_EVENTS]
    if gen := events.get(CONF_GENERATOR):
        running = await cg.get_variable(gen[CONF_RUNNING])
        power = await cg.get_variable(gen[CONF_POWER]) if CONF_POWER in gen else cg.nullptr
        cg.add(var.set_generator(running, power))
    for item in events[CONF_CONFIG]:
        s = await cg.get_variable(item[CONF_SENSOR])
        cg.add(var.add_config_source(item[CONF_LABEL], s))

    page = (Path(__file__).parent / "page.html").read_bytes()
    data = gzip.compress(page, compresslevel=9, mtime=0)
    body = ", ".join(str(b) for b in data)
    cg.add_global(
        cg.RawStatement(
            f"namespace esphome::chalet_page {{ const uint8_t PAGE_GZ[] = {{{body}}};"
            f" const size_t PAGE_GZ_SIZE = {len(data)}; }}"
        )
    )
