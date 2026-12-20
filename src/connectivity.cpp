#include "connectivity.h"
#include "zone.h"
#include "interface.h"
#include <M5Unified.h>
#include <WiFi.h>
#include <esp_http_client.h>
#include <esp_sntp.h>
#include <cJSON.h>
#include <sys/time.h>
#include <atomic>
#include <esp_log.h>

// Arduino ships a different esp_crt_bundle.h. Use the IDF bundle linked with esp_http_client.
extern "C" esp_err_t esp_crt_bundle_attach(void* conf);

namespace device {
AccessPoint nearby[maxNetworks];
int found = 0;
Link link = Link::Offline;
Sync sync = Sync::Idle;
bool automatic = true;
int zone = -1;
String savedName, activeName;

namespace {
Preferences* prefs = nullptr;
charm::Network pending;
bool joiningSaved = false, synced = false, scanning = false, showScan = false;
std::atomic<bool> freshAddress{false};
uint32_t joinStart = 0, lastAttempt = 0, lastSync = 0, syncStart = 0, scanStart = 0;
bool waitingTime = false, waitingZone = false, zoneError = false;
uint32_t generation = 0;
struct ZoneResult { uint32_t generation; int index; };
QueueHandle_t zoneResults, timeResults;
bool lookupActive = false;

void setUtc(time_t epoch) {
  timeval value{epoch, 0};
  settimeofday(&value, nullptr);
}

void receivedTime(timeval* value) {
  if (value && timeResults) {
    time_t epoch = value->tv_sec;
    xQueueOverwrite(timeResults, &epoch);
  }
}

bool rememberUtc(time_t epoch) {
  tm utc = {};
  gmtime_r(&epoch, &utc);
  if (!M5.Rtc.setDateTime(m5::rtc_datetime_t(utc))) return false;
  if (prefs && !prefs->getBool("utcRTC", false) && !prefs->putBool("utcRTC", true)) return false;
  synced = true;
  return true;
}

// Only retain the validated IANA zone index. Never log a response or a network identifier.
struct Reply {
  char data[2048] = {};
  size_t length = 0;
  bool overflow = false;
};
esp_err_t collect(esp_http_client_event_t* event) {
  if (event->event_id == HTTP_EVENT_ON_DATA && event->data_len > 0) {
    auto& reply = *static_cast<Reply*>(event->user_data);
    if (size_t(event->data_len) >= sizeof(reply.data) - reply.length) {
      reply.overflow = true;
      return ESP_FAIL;
    }
    memcpy(reply.data + reply.length, event->data, event->data_len);
    reply.length += event->data_len;
  }
  return ESP_OK;
}

void lookup(void* token) {
  ZoneResult result{static_cast<uint32_t>(reinterpret_cast<uintptr_t>(token)), -1};
  Reply reply;
  esp_http_client_config_t config = {};
  config.url = "https://time.now/developer/api/ip";
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.event_handler = collect;
  config.user_data = &reply;
  config.timeout_ms = 6500;
  config.disable_auto_redirect = true;
  config.buffer_size = 1536;
  auto client = esp_http_client_init(&config);
  if (client) {
    if (esp_http_client_perform(client) == ESP_OK &&
        esp_http_client_get_status_code(client) == 200 && !reply.overflow) {
      cJSON* doc = cJSON_Parse(reply.data);
      auto field = doc ? cJSON_GetObjectItemCaseSensitive(doc, "timezone") : nullptr;
      if (cJSON_IsString(field)) result.index = charm::zoneFromName(field->valuestring);
      cJSON_Delete(doc);
    }
    esp_http_client_cleanup(client);
  }
  charm::clearBytes(reply.data, sizeof(reply.data));
  xQueueOverwrite(zoneResults, &result);
  vTaskDelete(nullptr);
}

void cancelSync() {
  ++generation;
  if (waitingTime) esp_sntp_stop();
  waitingTime = waitingZone = false;
  sync = Sync::Idle;
}

void startSync() {
  if (!automatic) return;
  if (!WiFi.isConnected()) {
    sync = Sync::Failed;
    return;
  }
  cancelSync();
  syncStart = lastSync = millis();
  sync = Sync::Busy;
  zoneError = false;
  if (timeResults) {
    xQueueReset(timeResults);
    waitingTime = true;
    sntp_set_time_sync_notification_cb(receivedTime);
    configTime(0, 0, "time.google.com", "time1.google.com");
  }
  waitingZone = true;
  if (!timeResults) zoneError = true;
}

void pollClock(uint32_t now) {
  time_t epoch = 0;
  if (waitingTime && xQueueReceive(timeResults, &epoch, 0)) {
    esp_sntp_stop();
    waitingTime = false;
    if (!charm::validEpoch(epoch) || !rememberUtc(epoch)) zoneError = true;
  }
  ZoneResult result;
  if (zoneResults && xQueueReceive(zoneResults, &result, 0)) {
    lookupActive = false;
    if (result.generation == generation && waitingZone && automatic) {
      if (result.index >= 0) {
        if (zone != result.index && prefs) prefs->putString("zone", charm::zones[result.index].name);
        zone = result.index;
      } else zoneError = true;
      waitingZone = false;
    }
  }
  if (sync != Sync::Busy) return;
  if (waitingZone && !lookupActive && (!waitingTime || now - syncStart >= 4500)) {
    lookupActive = zoneResults && xTaskCreate(lookup, "charm-zone", 12288,
        reinterpret_cast<void*>(uintptr_t(generation)), 1, nullptr) == pdPASS;
    if (!lookupActive) {
      zoneError = true;
      waitingZone = false;
    }
  }
  if (!waitingTime && !waitingZone) sync = zoneError ? Sync::Failed : Sync::Done;
  else if (now - syncStart >= 21000) {
    cancelSync();
    sync = Sync::Failed;
  }
}

void join(bool saved) {
  cancelSync();
  activeName = pending.ssid;
  joiningSaved = saved;
  lastAttempt = joinStart = millis();
  link = Link::Joining;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, true);
  freshAddress.store(false);
  WiFi.begin(pending.ssid, pending.password[0] ? pending.password : nullptr);
}

void finishScan(uint32_t now) {
  int count = WiFi.scanComplete();
  if (count == WIFI_SCAN_RUNNING && now - scanStart < 10000) return;
  scanning = false;
  found = 0;
  for (int i = 0; showScan && i < count && found < maxNetworks; ++i) {
    String name = WiFi.SSID(i);
    if (!name.length() || name.length() > 32) continue;
    bool duplicate = false;
    for (int j = 0; j < found; ++j) duplicate |= name == nearby[j].name;
    if (duplicate) continue;
    auto mode = WiFi.encryptionType(i);
    bool open = mode == WIFI_AUTH_OPEN;
    bool supported = open || mode == WIFI_AUTH_WPA2_PSK || mode == WIFI_AUTH_WPA_WPA2_PSK ||
                     mode == WIFI_AUTH_WPA3_PSK || mode == WIFI_AUTH_WPA2_WPA3_PSK;
    nearby[found++] = {name, open, supported};
  }
  WiFi.scanDelete();
  if (!showScan && savedName.isEmpty() && link == Link::Offline) WiFi.mode(WIFI_OFF);
}
}  // namespace

void begin(Preferences* storage) {
  prefs = storage;
  esp_log_level_set("wifi", ESP_LOG_NONE);
  WiFi.persistent(false);
  WiFi.onEvent([](arduino_event_id_t) { freshAddress.store(true); }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  zoneResults = xQueueCreate(1, sizeof(ZoneResult));
  timeResults = xQueueCreate(1, sizeof(time_t));
  setenv("TZ", "UTC0", 1);
  tzset();
  if (!prefs) return;
  // Respect a manual choice made with either legacy switch.
  automatic = prefs->getBool("automatic", prefs->getBool("autoTime", true) &&
                                         prefs->getBool("autoZone", true));
  zone = charm::zoneFromName(prefs->getString("zone", "").c_str());
  if (prefs->getBool("utcRTC", false)) {
    auto date = M5.Rtc.getDateTime();
    if (date.isValid() && charm::validClock(date.date.year, date.time.hours, date.time.minutes)) {
      tm utc = date.get_tm();
      time_t epoch = mktime(&utc);
      if (charm::validEpoch(epoch)) {
        setUtc(epoch);
        synced = true;
      }
    }
  }
  reconnect();
}

void scan() {
  showScan = true;
  if (scanning) return;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  scanStart = millis();
  scanning = WiFi.scanNetworks(true, false, true, 220) == WIFI_SCAN_RUNNING;
  found = scanning ? -1 : 0;
}

void leaveScan() {
  showScan = false;
  for (auto& entry : nearby) entry.name = "";
  if (!scanning && link == Link::Offline && savedName.isEmpty()) WiFi.mode(WIFI_OFF);
}

void connect(const char* ssid, const char* password) {
  if (strlen(ssid) > 32 || strlen(password) > 63) return;
  pending.clear();
  strcpy(pending.ssid, ssid);
  strcpy(pending.password, password);
  if (pending.valid()) join(false);
  else pending.clear();
}

void reconnect() {
  if (!prefs || prefs->getBytesLength("network") != sizeof(pending)) return;
  pending.clear();
  if (prefs->getBytes("network", &pending, sizeof(pending)) == sizeof(pending) && pending.valid()) {
    savedName = pending.ssid;
    join(true);
  } else pending.clear();
}

bool forget() {
  if (prefs && prefs->isKey("network") && !prefs->remove("network")) return false;
  cancelSync();
  pending.clear();
  savedName = activeName = "";
  link = Link::Offline;
  WiFi.disconnect(false, true);
  WiFi.mode(WIFI_OFF);
  return true;
}

void poll(uint32_t now) {
  if (scanning) finishScan(now);
  if (link == Link::Joining) {
    if (freshAddress.load() && WiFi.isConnected() && WiFi.SSID() == activeName) {
      link = Link::Online;
      if (!joiningSaved) {
        if (prefs && prefs->putBytes("network", &pending, sizeof(pending)) == sizeof(pending))
          savedName = pending.ssid;
        else link = Link::SaveError;
      }
      pending.clear();
      if (automatic) startSync();
    } else if (now - joinStart >= 18000) {
      link = Link::Failed;
      WiFi.disconnect(false, true);
      pending.clear();
      lastAttempt = now;
    }
  } else if ((link == Link::Online || link == Link::SaveError) && !WiFi.isConnected()) {
    cancelSync();
    link = Link::Offline;
    lastAttempt = now - 50000;
  } else if ((link == Link::Offline || link == Link::Failed) && savedName.length() &&
             !scanning && !showScan && now - lastAttempt >= 60000) {
    reconnect();
  }
  if ((link == Link::Online || link == Link::SaveError) &&
      sync != Sync::Busy && automatic &&
      now - lastSync >= (sync == Sync::Failed ? 300000u : 21600000u)) startSync();
  pollClock(millis());
}

bool setAutomatic(bool enabled) {
  if (!prefs || !prefs->putBool("automatic", enabled)) return false;
  cancelSync();
  automatic = enabled;
  if (enabled && WiFi.isConnected()) startSync();
  return true;
}

bool selectZone(int id) {
  if (automatic || id < 0 || id >= charm::zoneCount || !prefs) return false;
  if (zone != id && !prefs->putString("zone", charm::zones[id].name)) return false;
  zone = id;
  return true;
}

bool setManualUtc(time_t epoch) {
  if (automatic || !charm::validEpoch(epoch) || !rememberUtc(epoch)) return false;
  setUtc(epoch);
  return true;
}

bool localTime(tm& out) {
  if (!synced || zone < 0) return false;
  time_t utc = time(nullptr);
  if (!charm::validEpoch(utc)) return false;
  time_t local = utc + charm::offsetMinutes(zone, utc) * 60;
  return gmtime_r(&local, &out) != nullptr;
}
bool needsZone() { return synced && zone < 0; }
}  // namespace device
