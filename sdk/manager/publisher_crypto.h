#pragma once
#include "package.h"
namespace twatch::addons {
// PEM SubjectPublicKeyInfo, P-256 only. Fingerprint is SHA256 canonical DER
// SPKI; the private signing key never appears on the watch.
class PublisherCrypto final : public Crypto {
public:
    explicit PublisherCrypto(std::string pem):pem_(std::move(pem)){}
    bool hash(const uint8_t*,size_t,Digest&)const override;
    bool verify(const uint8_t*,size_t,const uint8_t*,size_t)const override;
    bool fingerprint(Digest&)const override;
private:
    std::string pem_;
};
}
