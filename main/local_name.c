/* Runs entirely in the lwIP task, through its callback API: no task or stack of its own. */
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "lwip/igmp.h"
#include "lwip/ip_addr.h"
#include "lwip/tcpip.h"
#include "lwip/udp.h"
#include "local_name.h"
#include "mdns_answer.h"

#define TAG          "NAME"
#define MDNS_PORT    (5353)
#define MAX_QUERY    (512)

static struct udp_pcb *s_pcb;
static struct netif *s_netif;
static ip_addr_t s_group;

static void send_to(const uint8_t *data, size_t len, const ip_addr_t *addr, uint16_t port)
{
    struct pbuf *p = len > 0 ? pbuf_alloc(PBUF_TRANSPORT, len, PBUF_RAM) : NULL;

    if (p != NULL) {
        pbuf_take(p, data, len);
        udp_sendto_if(s_pcb, p, addr, port, s_netif);
        pbuf_free(p);
    }
}

static void received(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr, uint16_t port)
{
    static uint8_t s_query[MAX_QUERY];
    static uint8_t s_answer[MDNS_MAX_ANSWER];
    bool unicast;

    size_t len = pbuf_copy_partial(p, s_query, sizeof(s_query), 0);
    pbuf_free(p);
    /* never answer to other networks */
    if (!ip4_addr_netcmp(ip_2_ip4(addr), netif_ip4_addr(s_netif), netif_ip4_netmask(s_netif))) {
        return;
    }
    len = mdns_answer(s_query, len, CONFIG_WEBRADIO_HOSTNAME, (const uint8_t *)netif_ip4_addr(s_netif), port != MDNS_PORT,
                      s_answer, &unicast);
    if (len > 0) {
        send_to(s_answer, len, unicast ? addr : &s_group, unicast ? port : MDNS_PORT);
    }
}

static void start(void *arg)
{
    uint8_t announcement[MDNS_MAX_ANSWER];

    s_netif = arg;
    IP_ADDR4(&s_group, 224, 0, 0, 251);
    if (s_pcb == NULL) {
        s_pcb = udp_new();
        if (s_pcb == NULL || udp_bind(s_pcb, IP4_ADDR_ANY, MDNS_PORT) != ERR_OK) {
            ESP_LOGE(TAG, "no .local name");
            if (s_pcb != NULL) {
                udp_remove(s_pcb);
                s_pcb = NULL;    /* tried again the next time the network connects */
            }
            return;
        }
        s_pcb->ttl = 255;
        udp_set_multicast_ttl(s_pcb, 255);
        udp_recv(s_pcb, received, NULL);
    }
    igmp_joingroup_netif(s_netif, ip_2_ip4(&s_group));
    send_to(announcement, mdns_announcement(CONFIG_WEBRADIO_HOSTNAME, (const uint8_t *)netif_ip4_addr(s_netif), announcement),
            &s_group, MDNS_PORT);
}

void local_name_start(esp_netif_t *netif)
{
    tcpip_callback(start, esp_netif_get_netif_impl(netif));
}
