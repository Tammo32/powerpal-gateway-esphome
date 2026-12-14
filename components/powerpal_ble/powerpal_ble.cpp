#include "powerpal_ble.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"

#ifdef USE_ESP32

namespace esphome {
namespace powerpal_ble {

static const char *const TAG = "powerpal_ble";

void Powerpal::dump_config() {
  ESP_LOGCONFIG(TAG, "POWERPAL");
  LOG_SENSOR(" ", "Battery", this->battery_);
  LOG_SENSOR(" ", "Power", this->power_sensor_);
  LOG_SENSOR(" ", "Daily Energy", this->daily_energy_sensor_);
  LOG_SENSOR(" ", "Total Energy", this->energy_sensor_);
}

void Powerpal::setup() {
  this->authenticated_ = false;
  this->pulse_multiplier_ = ((seconds_in_minute * this->reading_batch_size_[0]) / (this->pulses_per_kwh_ / kw_to_w_conversion));
  ESP_LOGD(TAG, "pulse_multiplier_: %f", this->pulse_multiplier_ );

  // Initialize flash preferences
  this->pref_ = global_preferences->make_preference<PowerpalPreferences>(fnv1_hash("powerpal_data"));
  this->load_preferences_();

#ifdef USE_HTTP_REQUEST
    this->stored_measurements_.resize(15);
    this->cloud_uploader_->set_method("POST");
#endif
}

void Powerpal::load_preferences_() {
  PowerpalPreferences prefs;
  if (this->pref_.load(&prefs)) {
    this->total_pulses_ = prefs.total_pulses;
    this->daily_pulses_ = prefs.daily_pulses;
    this->day_of_last_measurement_ = prefs.day_of_last_measurement;

    ESP_LOGI(TAG, "Restored from flash: total_pulses=%llu, daily_pulses=%llu, day=%d",
             this->total_pulses_, this->daily_pulses_, this->day_of_last_measurement_);

    // Publish restored values immediately
    if (this->energy_sensor_ != nullptr) {
      float energy = this->total_pulses_ / this->pulses_per_kwh_;
      this->energy_sensor_->publish_state(energy);
      ESP_LOGI(TAG, "Restored Total Energy: %.3f kWh", energy);
    }

    if (this->daily_energy_sensor_ != nullptr) {
      float daily_energy = this->daily_pulses_ / this->pulses_per_kwh_;
      this->daily_energy_sensor_->publish_state(daily_energy);
      ESP_LOGI(TAG, "Restored Daily Energy: %.3f kWh", daily_energy);
    }
  } else {
    ESP_LOGI(TAG, "No saved data found, starting fresh from 0 kWh");
    this->total_pulses_ = 0;
    this->daily_pulses_ = 0;
    this->day_of_last_measurement_ = 0;
  }
}

void Powerpal::save_preferences_() {
  PowerpalPreferences prefs;
  prefs.total_pulses = this->total_pulses_;
  prefs.daily_pulses = this->daily_pulses_;
  prefs.day_of_last_measurement = this->day_of_last_measurement_;

  if (this->pref_.save(&prefs)) {
    ESP_LOGD(TAG, "Saved to flash: total_pulses=%llu, daily_pulses=%llu",
             this->total_pulses_, this->daily_pulses_);
  } else {
    ESP_LOGW(TAG, "Failed to save preferences to flash");
  }
}

std::string Powerpal::pkt_to_hex_(const uint8_t *data, uint16_t len) {
  char buf[64];
  memset(buf, 0, 64);
  for (int i = 0; i < len; i++)
    sprintf(&buf[i * 2], "%02x", data[i]);
  std::string ret = buf;
  return ret;
}

void Powerpal::decode_(const uint8_t *data, uint16_t length) {
  ESP_LOGD(TAG, "DEC(%d): 0x%s", length, this->pkt_to_hex_(data, length).c_str());
}

void Powerpal::parse_battery_(const uint8_t *data, uint16_t length) {
  ESP_LOGD(TAG, "Battery: DEC(%d): 0x%s", length, this->pkt_to_hex_(data, length).c_str());
  if (length == 1) {
    this->battery_->publish_state(data[0]);
  }
}

void Powerpal::parse_measurement_(const uint8_t *data, uint16_t length) {
  ESP_LOGD(TAG, "Measurement: DEC(%d): 0x%s", length, this->pkt_to_hex_(data, length).c_str());
  if (length >= 6) {
    time_t unix_time = data[0];
    unix_time += (data[1] << 8);
    unix_time += (data[2] << 16);
    unix_time += (data[3] << 24);

    uint16_t pulses_within_interval = data[4];
    pulses_within_interval += data[5] << 8;

    float avg_watts_within_interval = pulses_within_interval * this->pulse_multiplier_;

    ESP_LOGI(TAG, "Timestamp: %ld, Pulses: %d, Average Watts: %f W", unix_time, pulses_within_interval,
             avg_watts_within_interval);

    if (this->power_sensor_ != nullptr) {
      this->power_sensor_->publish_state(avg_watts_within_interval);
    }

    // Accumulate total energy from actual measurements ONLY
    if (this->energy_sensor_ != nullptr) {
      this->total_pulses_ += pulses_within_interval;
      float energy = this->total_pulses_ / this->pulses_per_kwh_;
      this->energy_sensor_->publish_state(energy);
      ESP_LOGD(TAG, "Total pulses: %llu, Total energy: %.3f kWh", this->total_pulses_, energy);
    }

    if (this->daily_energy_sensor_ != nullptr) {
      this->daily_pulses_ += pulses_within_interval;
      float energy = this->daily_pulses_ / this->pulses_per_kwh_;
      this->daily_energy_sensor_->publish_state(energy);

#ifdef USE_TIME
      auto *time_ = *this->time_;
      ESPTime date_of_measurement = time_->now();
      if (date_of_measurement.is_valid()) {
        if (this->day_of_last_measurement_ == 0) { this->day_of_last_measurement_ = date_of_measurement.day_of_year;}
        else if (this->day_of_last_measurement_ != date_of_measurement.day_of_year) {
          ESP_LOGI(TAG, "New day detected, resetting daily energy");
          this->daily_pulses_ = 0;
          this->day_of_last_measurement_ = date_of_measurement.day_of_year;
        }
      } else {
#else
        struct tm *date_of_measurement = ::localtime(&unix_time);
        if (this->day_of_last_measurement_ == 0) { this->day_of_last_measurement_ = date_of_measurement->tm_yday + 1 ;}
        else if (this->day_of_last_measurement_ != date_of_measurement->tm_yday + 1) {
          this->daily_pulses_ = 0;
          this->day_of_last_measurement_ = date_of_measurement->tm_yday + 1;
        }
#endif
#ifdef USE_TIME
      }
#endif
    }

    // Save to flash every 10 measurements (every 10 minutes)
    this->measurements_since_save_++;
    if (this->measurements_since_save_ >= 10) {
      this->save_preferences_();
      this->measurements_since_save_ = 0;
    }

#ifdef USE_HTTP_REQUEST
    if(this->cloud_uploader_ != nullptr) {
      this->store_measurement_(
        pulses_within_interval,
        unix_time,
        (uint32_t)roundf(pulses_within_interval * (this->pulses_per_kwh_ / kw_to_w_conversion)),
        (pulses_within_interval / this->pulses_per_kwh_) * this->energy_cost_
      );
      if (this->stored_measurements_count_ == 14) {
        this->upload_data_to_cloud_();
      }
    }
#endif
  }
}

std::string Powerpal::uuid_to_device_id_(const uint8_t *data, uint16_t length) {
  const char* hexmap[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "a", "b", "c", "d", "e", "f"};
  std::string device_id;
  for (int i = length-1; i >= 0; i--) {
    device_id.append(hexmap[(data[i] & 0xF0) >> 4]);
    device_id.append(hexmap[data[i] & 0x0F]);
  }
  return device_id;
}

std::string Powerpal::serial_to_apikey_(const uint8_t *data, uint16_t length) {
  const char* hexmap[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "a", "b", "c", "d", "e", "f"};
  std::string api_key;
  for (int i = 0; i < length; i++) {
    if ( i == 4 || i == 6 || i == 8 || i == 10 ) {
      api_key.append("-");
    }
    api_key.append(hexmap[(data[i] & 0xF0) >> 4]);
    api_key.append(hexmap[data[i] & 0x0F]);
  }
  return api_key;
}

#ifdef USE_HTTP_REQUEST
void Powerpal::store_measurement_(uint16_t pulses, time_t timestamp, uint32_t watt_hours, float cost) {
  this->stored_measurements_count_++;
  this->stored_measurements_[this->stored_measurements_count_].pulses = pulses;
  this->stored_measurements_[this->stored_measurements_count_].timestamp = timestamp;
  this->stored_measurements_[this->stored_measurements_count_].watt_hours = watt_hours;
  this->stored_measurements_[this->stored_measurements_count_].cost = cost;
}

void Powerpal::upload_data_to_cloud_() {
  this->stored_measurements_count_ = 0;
  if (this->powerpal_device_id_.length() && this->powerpal_apikey_.length()) {
    StaticJsonDocument<2048> doc;
    JsonArray array = doc.to<JsonArray>();
    for (int i = 0; i < 15; i++) {
      JsonObject nested = array.createNestedObject();
      nested["timestamp"] = this->stored_measurements_[i].timestamp;
      nested["pulses"] = this->stored_measurements_[i].pulses;
      nested["watt_hours"] = this->stored_measurements_[i].watt_hours;
      nested["cost"] = this->stored_measurements_[i].cost;
      nested["is_peak"] = false;
    }
    std::string body;
    serializeJson(doc, body);
    this->cloud_uploader_->set_body(body);
    std::vector<http_request::HttpRequestResponseTrigger *> response_triggers_;
    this->cloud_uploader_->send(response_triggers_);
  }
}
#endif

void Powerpal::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                   esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_DISCONNECT_EVT: {
      this->authenticated_ = false;
      // Save on disconnect to preserve data
      this->save_preferences_();
      ESP_LOGI(TAG, "Disconnected, saved data to flash");
      break;
    }
    case ESP_GATTC_SEARCH_CMPL_EVT: {
      auto *pairing_code_char = this->parent_->get_characteristic(POWERPAL_SERVICE_UUID,
                                                                   POWERPAL_CHARACTERISTIC_PAIRING_CODE_UUID);
      if (pairing_code_char == nullptr) {
        ESP_LOGE(TAG, "[%s] No Powerpal Pairing Code Characteristic found", this->parent_->address_str());
        break;
      }
      this->pairing_code_char_handle_ = pairing_code_char->handle;

      auto *reading_batch_size_char = this->parent_->get_characteristic(POWERPAL_SERVICE_UUID,
                                                                         POWERPAL_CHARACTERISTIC_READING_BATCH_SIZE_UUID);
      if (reading_batch_size_char == nullptr) {
        ESP_LOGE(TAG, "[%s] No Powerpal Reading Batch Size Characteristic found", this->parent_->address_str());
        break;
      }
      this->reading_batch_size_char_handle_ = reading_batch_size_char->handle;

      auto *measurement_char = this->parent_->get_characteristic(POWERPAL_SERVICE_UUID,
                                                                  POWERPAL_CHARACTERISTIC_MEASUREMENT_UUID);
      if (measurement_char == nullptr) {
        ESP_LOGE(TAG, "[%s] No Powerpal Measurement Characteristic found", this->parent_->address_str());
        break;
      }
      this->measurement_char_handle_ = measurement_char->handle;

      auto *uuid_char = this->parent_->get_characteristic(POWERPAL_SERVICE_UUID,
                                                           POWERPAL_CHARACTERISTIC_UUID_UUID);
      if (uuid_char == nullptr) {
        ESP_LOGE(TAG, "[%s] No Powerpal UUID Characteristic found", this->parent_->address_str());
        break;
      }
      this->uuid_char_handle_ = uuid_char->handle;

      auto *serial_char = this->parent_->get_characteristic(POWERPAL_SERVICE_UUID,
                                                             POWERPAL_CHARACTERISTIC_SERIAL_UUID);
      if (serial_char == nullptr) {
        ESP_LOGE(TAG, "[%s] No Powerpal Serial Number Characteristic found", this->parent_->address_str());
        break;
      }
      this->serial_number_char_handle_ = serial_char->handle;

      auto *battery_char = this->parent_->get_characteristic(POWERPAL_BATTERY_SERVICE_UUID,
                                                              POWERPAL_BATTERY_CHARACTERISTIC_UUID);
      if (battery_char != nullptr) {
        this->battery_char_handle_ = battery_char->handle;
      }

      ESP_LOGI(TAG, "All characteristics discovered successfully");
      break;
    }
    case ESP_GATTC_READ_CHAR_EVT: {
      ESP_LOGD(TAG, "[%s] ESP_GATTC_READ_CHAR_EVT", this->parent_->address_str());
      if (param->read.status != ESP_GATT_OK) {
        ESP_LOGW(TAG, "Error reading char at handle %d, status=%d", param->read.handle, param->read.status);
        break;
      }

      if (param->read.handle == this->reading_batch_size_char_handle_) {
        ESP_LOGD(TAG, "Received reading_batch_size");
        this->decode_(param->read.value, param->read.value_len);
        if (param->read.value_len == 4) {
          if (param->read.value[0] != this->reading_batch_size_[0]) {
            auto status =
                esp_ble_gattc_write_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                         this->reading_batch_size_char_handle_, sizeof(this->reading_batch_size_),
                                         this->reading_batch_size_, ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE);
            if (status) {
              ESP_LOGW(TAG, "Error writing batch_size, status=%d", status);
            }
          } else {
            auto status = esp_ble_gattc_register_for_notify(this->parent_->get_gattc_if(), this->parent_->get_remote_bda(),
                                                            this->measurement_char_handle_);
            if (status) {
              ESP_LOGW(TAG, "Error subscribing to measurements, status=%d", status);
            }
          }
        }
        break;
      }

      if (param->read.handle == this->battery_char_handle_) {
        ESP_LOGD(TAG, "Received battery");
        this->parse_battery_(param->read.value, param->read.value_len);
        break;
      }

      if (param->read.handle == this->serial_number_char_handle_) {
        this->powerpal_device_id_ = this->uuid_to_device_id_(param->read.value, param->read.value_len);
        ESP_LOGI(TAG, "Powerpal device id: %s", this->powerpal_device_id_.c_str());
#ifdef USE_HTTP_REQUEST
        this->powerpal_api_root_.append(this->powerpal_device_id_);
        this->cloud_uploader_->set_url(this->powerpal_api_root_);
#endif
        break;
      }

      if (param->read.handle == this->uuid_char_handle_) {
        this->powerpal_apikey_ = this->serial_to_apikey_(param->read.value, param->read.value_len);
        ESP_LOGI(TAG, "Powerpal apikey: %s", this->powerpal_apikey_.c_str());
#ifdef USE_HTTP_REQUEST
        http_request::Header acceptheader;
        acceptheader.name = "Accept";
        acceptheader.value = "application/json";
        http_request::Header contentheader;
        contentheader.name = "Content-Type";
        contentheader.value = "application/json";
        http_request::Header authheader;
        authheader.name = "Authorization";
        authheader.value = this->powerpal_apikey_.c_str();
        std::list<http_request::Header> headers;
        headers.push_back(acceptheader);
        headers.push_back(contentheader);
        headers.push_back(authheader);
        this->cloud_uploader_->set_headers(headers);
#endif
        break;
      }

      break;
    }

    case ESP_GATTC_WRITE_CHAR_EVT: {
      ESP_LOGD(TAG, "[%s] ESP_GATTC_WRITE_CHAR_EVT", this->parent_->address_str());
      if (param->write.status != ESP_GATT_OK) {
        ESP_LOGW(TAG, "Error writing char at handle %d, status=%d", param->write.handle, param->write.status);
        break;
      }

      if (param->write.handle == this->pairing_code_char_handle_ && !this->authenticated_) {
        this->authenticated_ = true;
        ESP_LOGI(TAG, "Authentication successful");

        auto read_reading_batch_size_status =
            esp_ble_gattc_read_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                    this->reading_batch_size_char_handle_, ESP_GATT_AUTH_REQ_NONE);
        if (read_reading_batch_size_status) {
          ESP_LOGW(TAG, "Error reading batch size, status=%d", read_reading_batch_size_status);
        }

        if (!this->powerpal_apikey_.length()) {
          auto read_uuid_status = esp_ble_gattc_read_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                                            this->uuid_char_handle_, ESP_GATT_AUTH_REQ_NONE);
          if (read_uuid_status) {
            ESP_LOGW(TAG, "Error reading uuid, status=%d", read_uuid_status);
          }
        }

        if (!this->powerpal_device_id_.length()) {
          auto read_serial_number_status = esp_ble_gattc_read_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                                            this->serial_number_char_handle_, ESP_GATT_AUTH_REQ_NONE);
          if (read_serial_number_status) {
            ESP_LOGW(TAG, "Error reading serial number, status=%d", read_serial_number_status);
          }
        }

        if (this->battery_ != nullptr && this->battery_char_handle_ != 0) {
          auto read_battery_status = esp_ble_gattc_read_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                                             this->battery_char_handle_, ESP_GATT_AUTH_REQ_NONE);
          if (read_battery_status) {
            ESP_LOGW(TAG, "Error reading battery, status=%d", read_battery_status);
          }

          auto notify_battery_status = esp_ble_gattc_register_for_notify(
              this->parent_->get_gattc_if(), this->parent_->get_remote_bda(), this->battery_char_handle_);
          if (notify_battery_status) {
            ESP_LOGW(TAG, "Error subscribing to battery, status=%d", notify_battery_status);
          }
        }

        break;
      }

      if (param->write.handle == this->reading_batch_size_char_handle_) {
        auto status = esp_ble_gattc_register_for_notify(this->parent_->get_gattc_if(), this->parent_->get_remote_bda(),
                                                        this->measurement_char_handle_);
        if (status) {
          ESP_LOGW(TAG, "Error subscribing to measurements, status=%d", status);
        } else {
          ESP_LOGI(TAG, "Subscribed to measurement notifications");
        }
        break;
      }

      break;
    }

    case ESP_GATTC_NOTIFY_EVT: {
      ESP_LOGD(TAG, "[%s] Received Notification", this->parent_->address_str());

      if (param->notify.handle == this->battery_char_handle_) {
        ESP_LOGD(TAG, "Battery notification");
        this->parse_battery_(param->notify.value, param->notify.value_len);
        break;
      }

      if (param->notify.handle == this->measurement_char_handle_) {
        ESP_LOGD(TAG, "Measurement notification");
        this->parse_measurement_(param->notify.value, param->notify.value_len);
        break;
      }
      break;
    }
    default:
      break;
  }
}

void Powerpal::gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  switch (event) {
    case ESP_GAP_BLE_AUTH_CMPL_EVT: {
      if (param->ble_security.auth_cmpl.success) {
        ESP_LOGI(TAG, "[%s] Writing pairing code to Powerpal", this->parent_->address_str());
        auto status = esp_ble_gattc_write_char(this->parent()->get_gattc_if(), this->parent()->get_conn_id(),
                                               this->pairing_code_char_handle_, sizeof(this->pairing_code_),
                                               this->pairing_code_, ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE);
        if (status) {
          ESP_LOGW(TAG, "Error writing pairing code, status=%d", status);
        }
      }
      break;
    }
    default:
      break;
  }
}

}  // namespace powerpal_ble
}  // namespace esphome

#endif
