#ifndef FLUXER_PROTOCOL_H
#define FLUXER_PROTOCOL_H

#include <cstdint>
#include <string>
#include <vector>

namespace Fluxer {

struct GatewayEnvelope {
	int op = -1;
	uint64_t sequence = 0;
	std::string event;
};

struct AuthResponse {
	std::string token;
	std::string ticket;
	bool mfaRequired = false;
	bool totpSupported = false;
};

bool parseGatewayEnvelope(const std::string &json, GatewayEnvelope &envelope, std::string &error);
std::string buildIdentifyPayload(const std::string &token, const std::string &locale);
std::string buildLazyRequestPayload(const std::string &guildId, const std::string &channelId);
std::string buildGuildSyncPayload(const std::string &guildId);
std::string buildVoiceStateUpdatePayload(const std::string &guildId, const std::string &channelId,
                                         const std::string &connectionId, bool selfMute, bool selfDeaf);
std::string buildLoginPayload(const std::string &email, const std::string &password);
std::string buildMfaPayload(const std::string &ticket, const std::string &code);
bool parseAuthResponse(const std::string &json, AuthResponse &response, std::string &error);

enum class LiveKitSignalKind { Unknown, Join, Answer, Offer, Trickle, Leave, Ping, Update, Other };

std::string buildLiveKitRtcUrl(const std::string &endpoint, const std::string &token,
                               const std::string &publisherSdp = {});
LiveKitSignalKind peekLiveKitSignal(const std::string &frame);
bool extractLiveKitLeave(const std::string &frame, int &reason, int &action);
bool extractLiveKitSessionDescription(const std::string &frame, std::string &type, std::string &sdp, uint32_t &id);
bool extractLiveKitTrickle(const std::string &frame, std::string &candidate, int &target);
int extractLiveKitTrackSids(const std::string &frame, std::vector<std::string> &sids);
bool extractLiveKitSubscriptionResult(const std::string &frame, std::string &sid, int &err);
bool extractLiveKitPublishedSid(const std::string &frame, std::string &sid);
std::string buildLiveKitAnswerFrame(const std::string &sdp, uint32_t id);
std::string buildLiveKitOfferFrame(const std::string &sdp, uint32_t id);
bool extractLiveKitMediaSections(const std::string &frame, int &numAudios, int &numVideos);
std::string buildLiveKitSubscribeFrame(const std::vector<std::string> &sids);
std::string buildLiveKitTrackSettingsFrame(const std::vector<std::string> &sids);
std::string buildLiveKitAddTrackFrame(const std::string &cid);
std::string buildLiveKitAddCameraTrackFrame(uint32_t ssrc);
std::string buildLiveKitTrickleFrame(const std::string &candidate, const std::string &sdpMid, int sdpMLineIndex,
                                     int target = 0);

} // namespace Fluxer

#endif
