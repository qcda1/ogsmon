"""Lecture d'un MidNite Solar Classic par Modbus TCP (registres repris de qcda1/MidniteClassic)."""

import esphome.codegen as cg
from esphome.components import socket
import esphome.config_validation as cv
from esphome.components.const import CONF_HOST
from esphome.const import CONF_ADDRESS, CONF_ID, CONF_PORT, CONF_TIMEOUT

CODEOWNERS = ["@qcda1"]
DEPENDENCIES = ["network"]
AUTO_LOAD = ["socket", "sensor", "text_sensor", "binary_sensor"]
MULTI_CONF = True

CONF_MIDNITE_CLASSIC_ID = "midnite_classic_id"

midnite_classic_ns = cg.esphome_ns.namespace("midnite_classic")
MidniteClassic = midnite_classic_ns.class_("MidniteClassic", cg.PollingComponent)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(MidniteClassic),
            # Adresse IP ; peut être remplacée par la page Réglages (chalet_page).
            cv.Optional(CONF_HOST, default=""): cv.Any(cv.All(cv.string, cv.Length(max=0)), socket.ipv4_host),
            cv.Optional(CONF_PORT, default=502): cv.port,
            cv.Optional(CONF_ADDRESS, default=1): cv.int_range(min=0, max=255),
            cv.Optional(
                CONF_TIMEOUT, default="3s"
            ): cv.positive_time_period_milliseconds,
        }
    ).extend(cv.polling_component_schema("10s")),
    socket.consume_sockets(1, "midnite_classic"),
)


async def to_code(config):
    socket.require_tcp_client_link()
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_host(str(config[CONF_HOST])))
    cg.add(var.set_port(config[CONF_PORT]))
    cg.add(var.set_unit_id(config[CONF_ADDRESS]))
    cg.add(var.set_timeout(config[CONF_TIMEOUT]))
