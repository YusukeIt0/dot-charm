#include "watch_history.h"
#include "history_copy.h"
#include <Arduino.h>
#include <esp_partition.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <new>

namespace {
constexpr char partitionName[] = "history";
constexpr char turns[] = "turns";

class Journal {
  nvs_handle_t handle = 0;
  char name[12];

  const char* key(uint32_t sequence) {
    snprintf(name, sizeof(name), "t%08lx", static_cast<unsigned long>(sequence));
    return name;
  }

 public:
  bool open(bool& fresh) {
    // Keep Arduino's default NVS lookup confined to the user settings partition.
    const auto* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
        static_cast<esp_partition_subtype_t>(0x41), partitionName);
    if (!part || part->address != 0x9a0000 || part->size != charm::historyBytes ||
        nvs_flash_init_partition_ptr(part) != ESP_OK) return false;
    // Clearing the namespace leaves it present, so examples never return.
    auto result = nvs_open_from_partition(partitionName, turns, NVS_READONLY, &handle);
    fresh = result == ESP_ERR_NVS_NOT_FOUND;
    if (result == ESP_OK) nvs_close(handle);
    else if (!fresh) return false;
    return nvs_open_from_partition(partitionName, turns, NVS_READWRITE, &handle) == ESP_OK;
  }

  bool list(uint32_t* keys, size_t capacity, size_t& count) {
    size_t entries = 0;
    if (nvs_get_used_entry_count(handle, &entries) != ESP_OK) return false;
    auto it = nvs_entry_find(partitionName, turns, NVS_TYPE_ANY);
    while (it) {
      nvs_entry_info_t info{};
      nvs_entry_info(it, &info);
      uint32_t id = strtoul(info.key + 1, nullptr, 16);
      if (info.type != NVS_TYPE_BLOB || count >= capacity || !id || strcmp(info.key, key(id))) {
        nvs_release_iterator(it);
        return false;
      }
      keys[count++] = id;
      it = nvs_entry_next(it);
    }
    return !entries || count;
  }

  bool read(uint32_t id, void* bytes, size_t& size) {
    return nvs_get_blob(handle, key(id), bytes, &size) == ESP_OK;
  }
  bool write(uint32_t id, const void* bytes, size_t size) {
    return nvs_set_blob(handle, key(id), bytes, size) == ESP_OK && nvs_commit(handle) == ESP_OK;
  }
  bool erase(uint32_t id) {
    return nvs_erase_key(handle, key(id)) == ESP_OK && nvs_commit(handle) == ESP_OK;
  }
  bool clear() {
    return nvs_erase_all(handle) == ESP_OK && nvs_commit(handle) == ESP_OK;
  }
};

Journal journal;
charm::History* cache = nullptr;
bool mounted = false;
}  // namespace

namespace device {
const charm::History* history() {
  if (cache) return mounted && cache->available() ? cache : nullptr;
  void* memory = ps_malloc(sizeof(charm::History));
  if (!memory) return nullptr;
  cache = new (memory) charm::History;
  bool fresh = false;
  if (!journal.open(fresh) || !cache->restore(journal)) return nullptr;
  if (fresh) {
    uint32_t index = 0;
    for (auto& pair : charm::historyCopy[0].examples) {
      if (!cache->append(journal, pair.question, pair.answer, 0, ++index)) return nullptr;
    }
  }
  mounted = true;
  return cache;
}

bool clearHistory() {
  return history() && cache->clear(journal);
}
}  // namespace device
