#pragma once
// Minimal ESP-IDF configuration surface for the host policy unit test.
using esp_err_t=int;
struct esp_http_client_config_t {
    const char* url=nullptr;
    esp_err_t (*crt_bundle_attach)(void*)=nullptr;
    bool skip_cert_common_name_check=true;
    bool disable_auto_redirect=false;
};
