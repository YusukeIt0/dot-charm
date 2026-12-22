#include <Arduino.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include "paired_route.h"
#include "watch_transport.h"

namespace watchnet {
namespace {
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
Route saved;
uint32_t revision = 0;

struct Attempt {
  Route route;
  uint32_t version = 0, address = 0, resolvedAt = 0;
  bool alternate = false;
};
// esp_http_client_open and its synchronous resolver run on the same task.
// No callback, task or cached handle retains a pointer after open returns.
thread_local Attempt* pending = nullptr;

void discover(const char* host, Route& route) {
  auto* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_netif_dns_info_t server{};
  dns::Question question;
  if (!sta || esp_netif_get_dns_info(sta, ESP_NETIF_DNS_MAIN, &server) != ESP_OK ||
      server.ip.type != ESP_IPADDR_TYPE_V4 || !server.ip.u_addr.ip4.addr ||
      !question.make(host, uint16_t(esp_random()))) return;
  int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (fd < 0) return;
  sockaddr_in resolver{};
  resolver.sin_family = AF_INET;
  resolver.sin_port = htons(53);
  resolver.sin_addr.s_addr = server.ip.u_addr.ip4.addr;
  const timeval limit = {0, 800000};
  if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit)) == 0 &&
      setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit)) == 0 &&
      connect(fd, reinterpret_cast<sockaddr*>(&resolver), sizeof(resolver)) == 0 &&
      send(fd, question.data, question.size, 0) == int(question.size)) {
    uint8_t packet[513];
    const int n = recv(fd, packet, sizeof(packet), 0);
    if (n > 0) question.answer(packet, size_t(n), route, millis());
  }
  close(fd);
}
}  // namespace

void forgetRoute() {
  portENTER_CRITICAL(&lock);
  saved = Route{};
  ++revision;
  portEXIT_CRITICAL(&lock);
}

// The pinned SDK passes only the first DNS address to esp-tls. Keep its
// hostname, SNI, trust roots and client identity intact. Substitute only
// the IPv4 destination of a paired open on this task, after a timeout.
extern "C" int __real_lwip_getaddrinfo(const char*, const char*, const addrinfo*, addrinfo**);
extern "C" int __wrap_lwip_getaddrinfo(const char* host, const char* service,
                                       const addrinfo* hints, addrinfo** out) {
  const int result = __real_lwip_getaddrinfo(host, service, hints, out);
  Attempt* a = pending;
  if (result || !a || a->address || !host || strcmp(host, pairedHost()) ||
      !out || !*out || (*out)->ai_family != AF_INET || !(*out)->ai_addr ||
      (*out)->ai_addrlen < sizeof(sockaddr_in)) return result;
  auto& ip = reinterpret_cast<sockaddr_in*>((*out)->ai_addr)->sin_addr.s_addr;
  if (a->route.avoid(ip, millis())) {
    if (!a->route.cached(millis())) discover(host, a->route);
    if (uint32_t alternate = a->route.cached(millis())) {
      ip = alternate;
      a->alternate = true;
    }
  }
  a->address = ip;
  a->resolvedAt = millis();
  return result;
}

esp_err_t openPaired(esp_http_client_handle_t c, int length, Headers& headers, uint32_t timeout) {
  Attempt attempt;
  portENTER_CRITICAL(&lock);
  attempt.route = saved;
  attempt.version = revision;
  portEXIT_CRITICAL(&lock);

  headers.certificateError = false;
  pending = &attempt;
  const esp_err_t result = esp_http_client_open(c, length);
  pending = nullptr;
  if (!attempt.address) return result; // reused connection or no IPv4 answer

  const uint32_t now = millis();
  const bool expired = routeTimedOut(result == ESP_ERR_HTTP_CONNECT, headers.certificateError,
                                     now - attempt.resolvedAt, timeout);
  if (expired) attempt.route.timeout(attempt.address, now);
  else if (result == ESP_OK) attempt.route.connected(attempt.address, now);
  if (expired || result == ESP_OK) {
    portENTER_CRITICAL(&lock);
    if (revision == attempt.version) {
      saved = attempt.route;
      ++revision;
    }
    portEXIT_CRITICAL(&lock);
  }
  if (Serial && (expired || attempt.alternate))
    Serial.printf("charm: net=route alternate=%u timeout=%u connected=%u\n",
                  unsigned(attempt.alternate), unsigned(expired), unsigned(result == ESP_OK));
  return result;
}
}  // namespace watchnet
