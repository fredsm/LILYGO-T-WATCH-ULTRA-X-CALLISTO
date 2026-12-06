#pragma once
// Firmware HTTP clients use the platform trust bundle, with hostname and
// certificate verification enabled. Never fall back to insecure TLS.
#ifndef TWATCH_SIMULATOR
#include <esp_http_client.h>
#include <sdkconfig.h>
#include <cstring>
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
// ESP-IDF ABI: avoid Arduino's same-named certificate-bundle header.
extern "C" esp_err_t esp_crt_bundle_attach(void*);
#endif
inline bool tls_configure_verified(esp_http_client_config_t& cfg){
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    if(!cfg.url||std::strncmp(cfg.url,"https://",8)!=0)return false;
    cfg.crt_bundle_attach=esp_crt_bundle_attach;
    cfg.skip_cert_common_name_check=false;
    cfg.disable_auto_redirect=true;
    return true;
#else
    (void)cfg;return false;
#endif
}
#endif
