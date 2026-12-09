#ifndef WEBRTC_ICE_H
#define WEBRTC_ICE_H

#include <cstdint>
#include <string>
#include <vector>

namespace Fluxer {

std::vector<uint8_t> buildStunBindingRequest(const std::string &localUfrag, const std::string &remoteUfrag,
                                             const std::string &remotePwd, const uint8_t txid[12]);
std::vector<uint8_t> buildStunBindingSuccess(const std::string &localPwd, const uint8_t txid[12], uint32_t ipHost,
                                             uint16_t portHost);
bool isStunBindingRequest(const uint8_t *data, size_t len);
bool parseStunBindingSuccess(const uint8_t *data, size_t len, const uint8_t txid[12], std::string &mappedIp,
                             int &mappedPort);
bool parseStunErrorCode(const uint8_t *data, size_t len, int &code);
std::vector<uint8_t> frameStunOverTcp(const std::vector<uint8_t> &stun);
bool webrtcCryptoSelfCheck();

} // namespace Fluxer

#endif
