"""Site web du moniteur (variante sans écran). Lit tout dans le noyau chalet_core.

Sert :
  /              la page (page.html, compressée à la compilation)
  /data.json     valeurs actuelles
  /history.json  historique (un point par intervalle, moyenne des lectures)
  /events.json   journal d'événements (génératrice, changements de configuration)
  /reglages      réglages de l'installation (adresses, SmartShunt, génératrice, batterie)
  (point d'accès) choix du Wi-Fi (portail.html), à la place de la page de captive_portal
  /maj           mise à jour du logiciel (maj.html), envoyée à /update
  /settime?t=    donne l'heure du navigateur si l'ESP32 ne l'a pas
  /diag          barre « Accueil » + la page standard d'ESPHome (/?diag=1) dans un cadre
"""

import gzip
from pathlib import Path

import esphome.codegen as cg
from esphome.components import esp32, web_server, web_server_base
from esphome.components.chalet_core import ChaletCore
import esphome.config_validation as cv
from esphome.const import (
    CONF_ESPHOME,
    CONF_ID,
    CONF_NAME,
    CONF_PROJECT,
    CONF_VERSION,
    CONF_WEB_SERVER_ID,
)
from esphome.core import CORE

CODEOWNERS = ["@qcda1"]
DEPENDENCIES = ["web_server", "chalet_core"]
AUTO_LOAD = ["web_server_base"]

CONF_CORE_ID = "core_id"
CONF_DIAG_GROUPS = "diag_groups"
CONF_ENTITIES = "entities"
CONF_WEIGHT = "weight"

chalet_page_ns = cg.esphome_ns.namespace("chalet_page")
ChaletPage = chalet_page_ns.class_("ChaletPage", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(ChaletPage),
        cv.GenerateID(CONF_CORE_ID): cv.use_id(ChaletCore),
        cv.GenerateID(web_server_base.CONF_WEB_SERVER_BASE_ID): cv.use_id(
            web_server_base.WebServerBase
        ),
        cv.GenerateID(CONF_WEB_SERVER_ID): cv.use_id(web_server.WebServer),
        # Groupes de la page /diag (page standard d'ESPHome). Déclarés ici plutôt que sur
        # chaque capteur, pour que le noyau commun ne dépende pas du site web.
        cv.Optional(CONF_DIAG_GROUPS, default=[]): cv.ensure_list(
            cv.Schema(
                {
                    cv.Required(CONF_NAME): cv.string,
                    cv.Required(CONF_WEIGHT): cv.float_,
                    cv.Required(CONF_ENTITIES): cv.ensure_list(cv.use_id(cg.EntityBase)),
                }
            )
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    base = await cg.get_variable(config[web_server_base.CONF_WEB_SERVER_BASE_ID])
    core = await cg.get_variable(config[CONF_CORE_ID])
    var = cg.new_Pvariable(config[CONF_ID], base, core)
    await cg.register_component(var, config)

    if config[CONF_DIAG_GROUPS]:
        ws = await cg.get_variable(config[CONF_WEB_SERVER_ID])
        cg.add_define("USE_WEBSERVER_SORTING")
        for i, group in enumerate(config[CONF_DIAG_GROUPS]):
            gid = 0x0C4A1E00 + i + 1
            cg.add(ws.add_sorting_group(gid, group[CONF_NAME], group[CONF_WEIGHT]))
            # Ordre dans le groupe : celui de la liste.
            for weight, ent_id in enumerate(group[CONF_ENTITIES]):
                ent = await cg.get_variable(ent_id)
                cg.add(ws.add_entity_config(ent, weight, gid))

    # Version du projet dans l'en-tête du firmware (sinon : celle d'ESPHome). La page
    # Mise à jour la lit dans le fichier choisi.
    if project := CORE.config[CONF_ESPHOME].get(CONF_PROJECT):
        esp32.add_idf_sdkconfig_option("CONFIG_APP_PROJECT_VER_FROM_CONFIG", True)
        esp32.add_idf_sdkconfig_option("CONFIG_APP_PROJECT_VER", project[CONF_VERSION])

    for name, file in (("PAGE_GZ", "page.html"), ("MAJ_GZ", "maj.html"), ("PORTAIL_GZ", "portail.html")):
        page = (Path(__file__).parent / file).read_bytes()
        data = gzip.compress(page, compresslevel=9, mtime=0)
        body = ", ".join(str(b) for b in data)
        cg.add_global(
            cg.RawStatement(
                f"namespace esphome::chalet_page {{ const uint8_t {name}[] = {{{body}}};"
                f" const size_t {name}_SIZE = {len(data)}; }}"
            )
        )
