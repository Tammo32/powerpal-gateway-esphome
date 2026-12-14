import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor, ble_client, time as time_
from esphome.const import (
    CONF_ID,
    CONF_BATTERY_LEVEL,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    DEVICE_CLASS_BATTERY,
    DEVICE_CLASS_ENERGY,
    DEVICE_CLASS_POWER,
    UNIT_PERCENT,
    UNIT_KILOWATT_HOURS,
    UNIT_WATT,
)

DEPENDENCIES = ['ble_client']
CODEOWNERS = ['@ashscott']

powerpal_ble_ns = cg.esphome_ns.namespace('powerpal_ble')
Powerpal = powerpal_ble_ns.class_('Powerpal', cg.Component, ble_client.BLEClientNode)

CONF_BLE_CLIENT_ID = 'ble_client_id'
CONF_POWER = 'power'
CONF_DAILY_ENERGY = 'daily_energy'
CONF_ENERGY = 'energy'
CONF_PAIRING_CODE = 'pairing_code'
CONF_NOTIFICATION_INTERVAL = 'notification_interval'
CONF_PULSES_PER_KWH = 'pulses_per_kwh'
CONF_TIME_ID = 'time_id'

CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(Powerpal),
    cv.Required(CONF_BLE_CLIENT_ID): cv.use_id(ble_client.BLEClient),
    cv.Optional(CONF_POWER): sensor.sensor_schema(
        unit_of_measurement=UNIT_WATT,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_POWER,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    cv.Optional(CONF_DAILY_ENERGY): sensor.sensor_schema(
        unit_of_measurement=UNIT_KILOWATT_HOURS,
        accuracy_decimals=3,
        device_class=DEVICE_CLASS_ENERGY,
        state_class=STATE_CLASS_TOTAL_INCREASING,
    ),
    cv.Optional(CONF_ENERGY): sensor.sensor_schema(
        unit_of_measurement=UNIT_KILOWATT_HOURS,
        accuracy_decimals=3,
        device_class=DEVICE_CLASS_ENERGY,
        state_class=STATE_CLASS_TOTAL_INCREASING,
    ),
    cv.Optional(CONF_BATTERY_LEVEL): sensor.sensor_schema(
        unit_of_measurement=UNIT_PERCENT,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_BATTERY,
    ),
    cv.Required(CONF_PAIRING_CODE): cv.int_range(min=0, max=999999),
    cv.Optional(CONF_NOTIFICATION_INTERVAL, default=1): cv.int_range(min=1, max=60),
    cv.Required(CONF_PULSES_PER_KWH): cv.positive_float,
    cv.Required(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
}).extend(cv.COMPONENT_SCHEMA).extend(ble_client.BLE_CLIENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await ble_client.register_ble_node(var, config)

    # Configure sensors
    if CONF_POWER in config:
        sens = await sensor.new_sensor(config[CONF_POWER])
        cg.add(var.set_power_sensor(sens))

    if CONF_DAILY_ENERGY in config:
        sens = await sensor.new_sensor(config[CONF_DAILY_ENERGY])
        cg.add(var.set_daily_energy_sensor(sens))

    if CONF_ENERGY in config:
        sens = await sensor.new_sensor(config[CONF_ENERGY])
        cg.add(var.set_energy_sensor(sens))

    if CONF_BATTERY_LEVEL in config:
        sens = await sensor.new_sensor(config[CONF_BATTERY_LEVEL])
        cg.add(var.set_battery(sens))

    # Configure pairing code
    cg.add(var.set_pairing_code(config[CONF_PAIRING_CODE]))

    # Configure notification interval
    cg.add(var.set_notification_interval(config[CONF_NOTIFICATION_INTERVAL]))

    # Configure pulses per kWh
    cg.add(var.set_pulses_per_kwh(config[CONF_PULSES_PER_KWH]))

    # Configure time component
    time_component = await cg.get_variable(config[CONF_TIME_ID])
    cg.add(var.set_time(time_component))
