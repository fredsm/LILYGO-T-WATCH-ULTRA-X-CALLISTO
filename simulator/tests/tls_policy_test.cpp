#include "../../src/tls_policy.h"
#include <cstdio>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"TLS policy check failed: %s\n",#x);return 1;}}while(0)
extern "C" esp_err_t esp_crt_bundle_attach(void*){return 0;}
int main(){
    esp_http_client_config_t cfg{};
    CHECK(!tls_configure_verified(cfg));
    cfg.url="http://example.com";
    CHECK(!tls_configure_verified(cfg));
    cfg.url="https://example.com";
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    CHECK(tls_configure_verified(cfg));
    CHECK(cfg.crt_bundle_attach==esp_crt_bundle_attach);
    CHECK(!cfg.skip_cert_common_name_check&&cfg.disable_auto_redirect);
#else
    CHECK(!tls_configure_verified(cfg));
    CHECK(!cfg.crt_bundle_attach);
#endif
    return 0;
}
