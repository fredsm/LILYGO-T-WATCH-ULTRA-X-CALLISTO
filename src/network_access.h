#pragma once
#include <stddef.h>
#include <stdint.h>

// Internet policy is independent of the WiFi radio mode and connection.
// No credentials, HTTP paths, query strings or packet bodies are logged.
struct NetworkActivity {
    uint32_t uptime_ms, epoch, count;
    bool allowed, local;
    char tool[64], destination[96], protocol[12];
};
constexpr size_t NETWORK_ACTIVITY_CAPACITY=48;
void network_access_load();
bool network_access_enabled();
bool network_access_set_enabled(bool enabled);
bool network_access_log_available();
size_t network_activity_count();
bool network_activity_read(size_t newest_index,NetworkActivity& entry);
void network_activity_clear();
// Format the historical UTC time, or uptime when the clock was not set.
void network_activity_format_time(const NetworkActivity& entry,char* out,size_t capacity);
// IPv4 addresses are in canonical numerical order (e.g. 192.168.1.1 = 0xc0a80101).
bool network_ipv4_local(uint32_t ip,uint32_t own=0,uint32_t mask=0);
bool network_ipv6_local(const uint8_t ip[16]);
// Pure decision + metadata logging, also used by the Ethernet egress hook.
bool network_access_check_ip4(const char* tool,uint32_t ip,const char* protocol,uint32_t own=0,uint32_t mask=0);
bool network_access_check_ip6(const char* tool,const uint8_t ip[16],const char* protocol);
// Validate an IP packet before Ethernet output (header only; no payload logged).
bool network_access_check_packet(uint16_t ether_type,const uint8_t* header,size_t length,uint32_t own=0,uint32_t mask=0);
// Known public services do not need to resolve any name while Internet is off.
bool network_access_external(const char* tool,const char* host,const char* protocol);
// Plain HTTP/RTSP require local numeric IPs even when Internet is On.
// Other host/HTTPS URL preflight: Off resolves hostnames before admission;
// every actual outgoing IPv4/IPv6 packet is checked independently on firmware.
bool network_access_host(const char* tool,const char* host,const char* protocol);
bool network_access_url(const char* tool,const char* url);
