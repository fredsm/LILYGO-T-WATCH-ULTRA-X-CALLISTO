// lwIP's Ethernet output is the common egress point for normal IPv4/IPv6
// traffic on STA and SoftAP. Link wrapping covers SDK/Arduino TCP, UDP, DNS,
// ICMP, and existing sockets without changing WiFi association or DHCP.
#ifndef TWATCH_SIMULATOR
#include "network_access.h"
#include <lwip/etharp.h>
#include <lwip/netif.h>
#include <lwip/pbuf.h>
#include <lwip/inet.h>
#include <netif/ethernet.h>
extern "C" err_t __real_ethernet_output(struct netif*,struct pbuf*,const struct eth_addr*,const struct eth_addr*,u16_t);
extern "C" err_t __wrap_ethernet_output(struct netif* n,struct pbuf* p,const struct eth_addr* src,const struct eth_addr* dst,u16_t type){
    // eth_type is host byte order. pbuf still begins at the IP header.
    if(type==0x0800||type==0x86dd){
        uint8_t header[40];auto needed=type==0x0800?20:40;
        if(pbuf_copy_partial(p,header,needed,0)!=needed)return ERR_VAL;
        if(!network_access_check_packet(type,header,needed,lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(n))),lwip_ntohl(ip4_addr_get_u32(netif_ip4_netmask(n)))))return ERR_RTE;
    }
    // Non-IP link-layer control (ARP etc.) is unaffected.
    return __real_ethernet_output(n,p,src,dst,type);
}
#endif
