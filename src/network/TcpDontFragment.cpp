#include "TcpDontFragment.h"

#include <Logging.h>
#include <WiFi.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <lwip/netif.h>
#include <lwip/pbuf.h>

#include "Ipv4DontFragment.h"

namespace {

netif_output_fn lwipOutput = nullptr;  // the station's own output; read and written with lwIP locked

// For every IPv4 packet the station sends, on lwIP's task or the sender's own, with lwIP locked. The header is finished
// and in one piece.
err_t outputWithFlag(struct netif* station, struct pbuf* packet, const ip4_addr_t* to) {
  Ipv4DontFragment::setOnTcp(static_cast<uint8_t*>(packet->payload), packet->len);
  return lwipOutput(station, packet, to);
}

// With lwIP locked, as adding and removing a netif is: no packet is on its way through the old output, and the
// station's netif cannot go away in here.
esp_err_t takeOverOutput(void*) {
  esp_netif_t* const handle = WiFi.STA.netif();
  auto* const station = handle ? static_cast<struct netif*>(esp_netif_get_netif_impl(handle)) : nullptr;
  if (!station || !station->output) return ESP_ERR_NOT_FOUND;
  if (station->output == outputWithFlag) return ESP_OK;
  lwipOutput = station->output;
  station->output = outputWithFlag;
  return ESP_OK;
}

}  // namespace

void TcpDontFragment::applyToEveryJoin() {
  // At the join, before the address: no TCP packet goes out without an address. At every one, because the netif is made
  // anew when Wi-Fi goes off and on.
  WiFi.onEvent(
      [](arduino_event_id_t, arduino_event_info_t) {
        const esp_err_t err = esp_netif_tcpip_exec(takeOverOutput, nullptr);
        if (err == ESP_OK) {
          LOG_DBG("WIFI", "TCP goes out with Don't Fragment");
        } else {
          LOG_ERR("WIFI", "Don't Fragment not set: %d", err);
        }
      },
      ARDUINO_EVENT_WIFI_STA_CONNECTED);
}
