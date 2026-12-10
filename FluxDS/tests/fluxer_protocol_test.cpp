#include "fluxer/endpoints.h"
#include "fluxer/protocol.h"
#include "fluxer/webrtc_h264.h"
#include "fluxer/webrtc_ice.h"
#include "fluxer/webrtc_sdp.h"
#include "fluxer/webrtc_srtp.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <vector>

int main() {
	Fluxer::EndpointConfig endpoints;
	assert(std::string(Fluxer::EndpointConfig::discoveryUrl()) == "https://fluxer.com/.well-known/fluxer");
	assert(endpoints.api("/auth/login") == "https://fluxer.com/api/v1/auth/login");
	assert(endpoints.gateway() == "wss://gateway.fluxer.com?v=1&encoding=json&compress=none");
	assert(endpoints.webOrigin() == "https://fluxer.com");
	assert(endpoints.webapp("") == "https://fluxer.com");
	assert(endpoints.webapp("/login") == "https://fluxer.com/login");
	assert(endpoints.webapp("login?desktop_handoff=1") == "https://fluxer.com/login?desktop_handoff=1");

	const std::string discovery = R"({
		"endpoints": {
			"api_public": "https://chat.example/api/",
			"gateway": "wss://gateway.example/",
			"media": "https://media.example/",
			"static_cdn": "https://static.example/"
		}
	})";
	std::string error;
	assert(endpoints.applyDiscovery(discovery, error));
	assert(error.empty());
	assert(endpoints.api("/channels/1/messages") == "https://chat.example/api/v1/channels/1/messages");
	assert(endpoints.gateway() == "wss://gateway.example?v=1&encoding=json&compress=none");
	assert(endpoints.media("/avatars/1/a.png") == "https://media.example/avatars/1/a.png");

	assert(!endpoints.applyDiscovery(R"({"endpoints":{"gateway":"http://unsafe.example"}})", error));
	assert(!error.empty());
	assert(endpoints.api("/channels/1/messages") == "https://chat.example/api/v1/channels/1/messages");

	const std::string migrated = R"({
		"endpoints": {
			"api": "https://web.fluxer.app/api",
			"api_client": "https://web.fluxer.app/api",
			"api_public": "https://fluxer.com/api",
			"api_transport": "https://transport.example/api",
			"gateway": "wss://gateway.fluxer.com/",
			"media": "https://fluxerusercontent.com/",
			"static_cdn": "https://fluxerstatic.com/",
			"webapp": "https://fluxer.com/"
		}
	})";
	assert(endpoints.applyDiscovery(migrated, error));
	assert(error.empty());
	assert(endpoints.api("/auth/login") == "https://fluxer.com/api/v1/auth/login");
	assert(endpoints.gateway() == "wss://gateway.fluxer.com?v=1&encoding=json&compress=none");
	assert(endpoints.webOrigin() == "https://fluxer.com");
	assert(endpoints.webapp("/login?desktop_handoff=1") == "https://fluxer.com/login?desktop_handoff=1");

	const std::string trailingSlash = R"({
		"endpoints": {
			"api_public": "https://fluxer.com/api/",
			"gateway": "wss://gateway.fluxer.com",
			"media": "https://media.example",
			"static_cdn": "https://static.example"
		}
	})";
	assert(endpoints.applyDiscovery(trailingSlash, error));
	assert(endpoints.api("/channels/1") == "https://fluxer.com/api/v1/channels/1");
	assert(endpoints.webOrigin() == "https://fluxer.com");

	const std::string alreadyVersioned = R"({
		"endpoints": {
			"api_public": "https://fluxer.com/api/v1/",
			"gateway": "wss://gateway.fluxer.com",
			"media": "https://media.example",
			"static_cdn": "https://static.example"
		}
	})";
	assert(endpoints.applyDiscovery(alreadyVersioned, error));
	assert(endpoints.api("/auth/login") == "https://fluxer.com/api/v1/auth/login");

	const std::string clientFallback = R"({
		"endpoints": {
			"api": "https://legacy.example/api",
			"api_client": "https://client.example/api/",
			"gateway": "wss://gateway.example",
			"media": "https://media.example",
			"static_cdn": "https://static.example"
		}
	})";
	assert(endpoints.applyDiscovery(clientFallback, error));
	assert(endpoints.api("/auth/login") == "https://client.example/api/v1/auth/login");

	const std::string apiFallback = R"({
		"endpoints": {
			"api": "https://fluxer.com/api",
			"gateway": "wss://gateway.fluxer.com",
			"media": "https://media.example",
			"static_cdn": "https://static.example",
			"webapp": "https://chat.example"
		}
	})";
	assert(endpoints.applyDiscovery(apiFallback, error));
	assert(endpoints.api("/auth/login") == "https://fluxer.com/api/v1/auth/login");
	assert(endpoints.webOrigin() == "https://chat.example");

	const std::string injected =
	    R"({"endpoints":{"api_public":"https://fluxer.com/api","gateway":"wss://gateway.fluxer.com","media":"https://media.example","static_cdn":"https://static.example","webapp":"https://evil.example\r\nX-Injected: 1"}})";
	assert(endpoints.applyDiscovery(injected, error));
	assert(endpoints.webOrigin() == "https://chat.example");
	assert(endpoints.webOrigin().find('\r') == std::string::npos);
	assert(endpoints.webOrigin().find('\n') == std::string::npos);
	assert(endpoints.api("/auth/login") == "https://fluxer.com/api/v1/auth/login");

	const std::string unsafePublic = R"({
		"endpoints": {
			"api_public": "http://insecure.example/api",
			"api_client": "https://client.example/api",
			"gateway": "wss://gateway.example",
			"media": "https://media.example",
			"static_cdn": "https://static.example",
			"webapp": "http://chat.example"
		}
	})";
	assert(endpoints.applyDiscovery(unsafePublic, error));
	assert(endpoints.api("/auth/login") == "https://client.example/api/v1/auth/login");
	assert(endpoints.webOrigin() == "https://chat.example");

	assert(!endpoints.applyDiscovery(R"({"endpoints":{"api_public":"http://insecure.example/api","gateway":"wss://gateway.example","media":"https://media.example","static_cdn":"https://static.example"}})", error));
	assert(!error.empty());
	assert(endpoints.api("/auth/login") == "https://client.example/api/v1/auth/login");

	Fluxer::GatewayEnvelope envelope;
	assert(Fluxer::parseGatewayEnvelope(R"({"op":10,"d":{"heartbeat_interval":41250}})", envelope, error));
	assert(envelope.op == 10);
	assert(envelope.sequence == 0);
	assert(envelope.event.empty());
	assert(Fluxer::parseGatewayEnvelope(R"({"op":0,"s":42,"t":"MESSAGE_CREATE","d":{}})", envelope, error));
	assert(envelope.sequence == 42);
	assert(envelope.event == "MESSAGE_CREATE");
	assert(!Fluxer::parseGatewayEnvelope(R"({"op":"HELLO"})", envelope, error));

	const std::string identify = Fluxer::buildIdentifyPayload("flx_test", "en-US");
	assert(identify.find(R"("op":2)") != std::string::npos);
	assert(identify.find(R"("token":"flx_test")") != std::string::npos);
	assert(identify.find(R"("browser":"FluxDS")") != std::string::npos);
	assert(identify.find(R"("locale":"en-US")") != std::string::npos);
	assert(identify.find(R"("e2ee_capable":true)") != std::string::npos);
	const std::string lazy = Fluxer::buildLazyRequestPayload("guild", "channel");
	assert(lazy.find(R"("op":14)") != std::string::npos);
	assert(lazy.find(R"("subscriptions":{"guild":{"active":true,"sync":true)") != std::string::npos);
	assert(lazy.find(R"("member_list_channels":{"channel":[[0,99]]})") != std::string::npos);
	const std::string guildSync = Fluxer::buildGuildSyncPayload("guild");
	assert(guildSync.find(R"("op":14)") != std::string::npos);
	assert(guildSync.find(R"("subscriptions":{"guild":{"active":true,"sync":true}})") != std::string::npos);

	const std::string voiceJoin = Fluxer::buildVoiceStateUpdatePayload("g1", "c1", "conn1", true, false);
	assert(voiceJoin.find(R"("op":4)") != std::string::npos);
	assert(voiceJoin.find(R"("guild_id":"g1")") != std::string::npos);
	assert(voiceJoin.find(R"("channel_id":"c1")") != std::string::npos);
	assert(voiceJoin.find(R"("connection_id":"conn1")") != std::string::npos);
	assert(voiceJoin.find(R"("self_mute":true)") != std::string::npos);
	assert(voiceJoin.find(R"("self_deaf":false)") != std::string::npos);
	assert(voiceJoin.find(R"("is_mobile":true)") != std::string::npos);
	const std::string voiceLeave = Fluxer::buildVoiceStateUpdatePayload("g1", "", "conn1", true, true);
	assert(voiceLeave.find(R"("channel_id":null)") != std::string::npos);
	const std::string voiceJoinNew = Fluxer::buildVoiceStateUpdatePayload("g1", "c1", "", true, false);
	assert(voiceJoinNew.find(R"("connection_id":null)") != std::string::npos);

	assert(Fluxer::buildLiveKitRtcUrl("", "tok").empty());
	assert(Fluxer::buildLiveKitRtcUrl("wss://voice.example.com", "").empty());
	const std::string rtc = Fluxer::buildLiveKitRtcUrl("wss://voice.example.com", "aaa.bbb.ccc");
	assert(rtc.find("wss://voice.example.com/rtc/v1?access_token=aaa.bbb.ccc") == 0);
	assert(rtc.find("&join_request=") != std::string::npos);
	const std::string rtcHttps = Fluxer::buildLiveKitRtcUrl("https://voice.example.com/", "a+b/c=");
	assert(rtcHttps.find("wss://voice.example.com/rtc/v1?access_token=a%2Bb%2Fc%3D") == 0);
	assert(Fluxer::buildLiveKitRtcUrl("wss://voice.example.com/rtc", "t").find("/rtc/v1?access_token=t") !=
	       std::string::npos);
	assert(Fluxer::peekLiveKitSignal(std::string(1, '\x0A')) == Fluxer::LiveKitSignalKind::Join);
	assert(Fluxer::peekLiveKitSignal(std::string(1, '\x1A')) == Fluxer::LiveKitSignalKind::Offer);
	assert(Fluxer::peekLiveKitSignal(std::string(1, '\x42')) == Fluxer::LiveKitSignalKind::Leave);
	assert(Fluxer::peekLiveKitSignal(std::string(1, '\x3A')) == Fluxer::LiveKitSignalKind::Leave);
	assert(Fluxer::peekLiveKitSignal("") == Fluxer::LiveKitSignalKind::Unknown);
	const char leaveRaw[] = {'\x42', '\x02', '\x10', '\x07'};
	int leaveReason = 0;
	int leaveAction = 0;
	assert(Fluxer::extractLiveKitLeave(std::string(leaveRaw, sizeof(leaveRaw)), leaveReason, leaveAction));
	assert(leaveReason == 7);

	const std::string answerFrame = Fluxer::buildLiveKitAnswerFrame("v=0\r\no=- 1 2 IN IP4 0.0.0.0\r\n", 7);
	assert(Fluxer::peekLiveKitSignal(answerFrame) == Fluxer::LiveKitSignalKind::Answer);
	std::string sdType;
	std::string sdSdp;
	uint32_t sdId = 0;
	assert(Fluxer::extractLiveKitSessionDescription(answerFrame, sdType, sdSdp, sdId));
	assert(sdType == "answer");
	assert(sdSdp.find("v=0") == 0);
	assert(sdId == 7);

	const std::string offerSdp = "v=0\r\n"
	                             "o=- 1 1 IN IP4 0.0.0.0\r\n"
	                             "s=-\r\n"
	                             "t=0 0\r\n"
	                             "a=fingerprint:sha-256 AA:BB\r\n"
	                             "a=ice-lite\r\n"
	                             "a=group:BUNDLE 0 1\r\n"
	                             "m=application 9 UDP/DTLS/SCTP webrtc-datachannel\r\n"
	                             "a=mid:0\r\n"
	                             "a=ice-ufrag:ufrag1\r\n"
	                             "a=ice-pwd:passwordpasswordpassword\r\n"
	                             "a=candidate:1 1 udp 2130706431 203.0.113.10 59586 typ host\r\n"
	                             "m=audio 9 UDP/TLS/RTP/SAVPF 111 63\r\n"
	                             "a=mid:1\r\n"
	                             "a=sendonly\r\n"
	                             "a=rtpmap:111 opus/48000/2\r\n"
	                             "a=fmtp:111 minptime=10;useinbandfec=1\r\n"
	                             "a=rtpmap:63 red/48000/2\r\n";
	Fluxer::SdpOffer offer;
	assert(Fluxer::parseSdpOffer(offerSdp, offer));
	assert(offer.iceLite);
	assert(offer.iceUfrag == "ufrag1");
	assert(offer.icePwd == "passwordpasswordpassword");
	assert(offer.candidates.size() == 1);
	assert(offer.candidates[0].ip == "203.0.113.10");
	assert(offer.candidates[0].port == 59586);
	assert(offer.media.size() == 2);
	assert(offer.media[1].opusPt == 111);
	assert(offer.media[1].opusFmtp == "minptime=10;useinbandfec=1");

	Fluxer::SdpAnswerParams local;
	local.iceUfrag = "locufrag";
	local.icePwd = "localpwdlocalpwdlocalpwd";
	local.fingerprint =
	    "11:22:33:44:55:66:77:88:99:00:AA:BB:CC:DD:EE:FF:11:22:33:44:55:66:77:88:99:00:AA:BB:CC:DD:EE:FF";
	local.sessionId = 99;
	const std::string answerSdp = Fluxer::buildSdpAnswer(offer, local);
	assert(answerSdp.find("a=setup:active") != std::string::npos);
	assert(answerSdp.find("a=recvonly") != std::string::npos);
	assert(answerSdp.find("a=rtpmap:111 opus/48000/2") != std::string::npos);
	assert(answerSdp.find("a=rtpmap:63 red/48000/2") != std::string::npos);
	assert(answerSdp.find("a=fmtp:63 111/111") != std::string::npos);
	assert(answerSdp.find("m=application") != std::string::npos);
	assert(answerSdp.find("a=ice-ufrag:locufrag") != std::string::npos);

	Fluxer::IceCandidate cand;
	assert(Fluxer::parseIceCandidate("a=candidate:9 1 UDP 123 192.0.2.1 3478 typ srflx", cand));
	assert(cand.transport == "udp");
	assert(cand.ip == "192.0.2.1");
	assert(cand.port == 3478);
	assert(cand.type == "srflx");

	Fluxer::SdpAnswerParams pubLocal;
	pubLocal.iceUfrag = "pubufrag";
	pubLocal.icePwd = "pubpwdpubpwdpubpwdpubpwd";
	pubLocal.fingerprint = local.fingerprint;
	pubLocal.sessionId = 7;
	const std::string pubOffer = Fluxer::buildSdpPublisherOffer(pubLocal);
	assert(pubOffer.find("a=setup:actpass") != std::string::npos);
	assert(pubOffer.find("a=sendrecv") != std::string::npos);
	assert(pubOffer.find("a=recvonly") != std::string::npos);
	assert(pubOffer.find("a=mid:2") != std::string::npos);
	assert(pubOffer.find("a=rtpmap:102 H264/90000") != std::string::npos);
	assert(pubOffer.find("m=audio 9 UDP/TLS/RTP/SAVPF 63 111") != std::string::npos);
	assert(pubOffer.find("a=rtpmap:63 red/48000/2") != std::string::npos);
	assert(pubOffer.find("urn:ietf:params:rtp-hdrext:sdes:mid") != std::string::npos);
	assert(pubOffer.find("a=mid:6") != std::string::npos);
	assert(pubOffer.find("a=mid:7") != std::string::npos);
	assert(pubOffer.find("msid:fluxds camera") == std::string::npos);
	const std::string offerFrame = Fluxer::buildLiveKitOfferFrame("v=0\r\n", 3);
	assert((static_cast<unsigned char>(offerFrame[0]) >> 3) == 1);
	pubLocal.audioSsrc = 42;
	pubLocal.videoSsrc = 99;
	const std::string pubSend = Fluxer::buildSdpPublisherOffer(pubLocal);
	assert(pubSend.find("a=ssrc:42 cname:fluxds") != std::string::npos);
	assert(pubSend.find("a=ssrc:99 msid:fluxds camera") != std::string::npos);
	assert(!Fluxer::buildLiveKitAddTrackFrame("mic").empty());
	assert(!Fluxer::buildLiveKitAddCameraTrackFrame(99).empty());
	assert(pubOffer.find("a=ice-ufrag:pubufrag") != std::string::npos);
	const std::string rtcOffer = Fluxer::buildLiveKitRtcUrl("wss://voice.example.com", "tok", pubOffer);
	assert(rtcOffer.find("&join_request=") != std::string::npos);
	assert(Fluxer::peekLiveKitSignal(std::string(1, '\x2A')) == Fluxer::LiveKitSignalKind::Update);

	const char trackInner[] = {'T', 'R', '_', 'a', 'b', 'c'};
	std::string joinFrame;
	joinFrame.push_back('\x0A');
	joinFrame.push_back(8);
	joinFrame.push_back('\x0A');
	joinFrame.push_back(6);
	joinFrame.append(trackInner, sizeof(trackInner));
	std::vector<std::string> sids;
	assert(Fluxer::extractLiveKitTrackSids(joinFrame, sids) == 1);
	assert(sids[0] == "TR_abc");
	const std::string sub = Fluxer::buildLiveKitSubscribeFrame(sids);
	assert(!sub.empty());
	assert((static_cast<unsigned char>(sub[0]) >> 3) == 6);

	std::string subResult;
	subResult.push_back('\xAA');
	subResult.push_back('\x01');
	subResult.push_back(10);
	subResult.push_back('\x0A');
	subResult.push_back(6);
	subResult.append("TR_abc");
	subResult.push_back('\x10');
	subResult.push_back(1);
	std::string subSid;
	int subErr = -1;
	assert(Fluxer::extractLiveKitSubscriptionResult(subResult, subSid, subErr));
	assert(subSid == "TR_abc");
	assert(subErr == 1);

	std::string published = std::string("\x32\x0a\x12\x08", 4);
	published.push_back('\x0A');
	published.push_back(6);
	published.append("TR_xyz");
	std::string publishedSid;
	assert(Fluxer::extractLiveKitPublishedSid(published, publishedSid));
	assert(publishedSid == "TR_xyz");

	std::string trickleInner;
	const char candLine[] = "candidate:1 1 udp 1 203.0.113.9 9 typ host";
	trickleInner.push_back('\x0A');
	trickleInner.push_back(char(sizeof(candLine) - 1));
	trickleInner.append(candLine, sizeof(candLine) - 1);
	std::string trickleFrame;
	trickleFrame.push_back('\x22');
	trickleFrame.push_back(char(trickleInner.size()));
	trickleFrame += trickleInner;
	std::string trickleCand;
	int trickleTarget = -1;
	assert(Fluxer::extractLiveKitTrickle(trickleFrame, trickleCand, trickleTarget));
	assert(trickleCand.find("203.0.113.9") != std::string::npos);
	assert(trickleTarget == 0);
	assert(Fluxer::srtpSelfCheck());

	assert(Fluxer::webrtcCryptoSelfCheck());
	uint8_t txid[12];
	std::memset(txid, 7, 12);
	const std::vector<uint8_t> stun = Fluxer::buildStunBindingRequest("lu", "ru", "passwordpasswordpassword", txid);
	assert(stun.size() > 20);
	assert(stun[0] == 0 && stun[1] == 1);
	const std::string stunBytes(stun.begin(), stun.end());
	assert(stunBytes.find("ru:lu") != std::string::npos);

	uint8_t success[36] = {};
	success[0] = 0x01;
	success[1] = 0x01;
	success[3] = 16;
	success[4] = 0x21;
	success[5] = 0x12;
	success[6] = 0xA4;
	success[7] = 0x42;
	std::memset(success + 8, 7, 12);
	success[20] = 0x00;
	success[21] = 0x20;
	success[23] = 8;
	success[25] = 0x01;
	const uint16_t xport = uint16_t(3478) ^ 0x2112;
	success[26] = uint8_t(xport >> 8);
	success[27] = uint8_t(xport);
	const uint32_t xip = 0x01020304u ^ 0x2112A442u;
	success[28] = uint8_t(xip >> 24);
	success[29] = uint8_t(xip >> 16);
	success[30] = uint8_t(xip >> 8);
	success[31] = uint8_t(xip);
	std::string mapped;
	int mappedPort = 0;
	assert(Fluxer::parseStunBindingSuccess(success, sizeof(success), txid, mapped, mappedPort));
	assert(mapped == "1.2.3.4");
	assert(mappedPort == 3478);
	assert(Fluxer::isStunBindingRequest(stun.data(), stun.size()));
	const char *stunHex =
	    "000100442112a4420707070707070707070707070006000572753a6c75000000002400047effffff80290008000"
	    "000000000000100250000000800147681fcf8ef579f925ac16fe816ce9cb3e7b9569f802800045f4c11e5";
	char gotHex[256];
	size_t hexOff = 0;
	for (uint8_t b : stun) {
		hexOff += size_t(std::snprintf(gotHex + hexOff, sizeof(gotHex) - hexOff, "%02x", b));
	}
	assert(std::strcmp(gotHex, stunHex) == 0);
	const std::string stunAttrs(stun.begin(), stun.end());
	assert(stunAttrs.find(std::string("\x00\x25\x00\x00", 4)) != std::string::npos);
	const auto framed = Fluxer::frameStunOverTcp(stun);
	assert(framed.size() == stun.size() + 2);
	assert(framed[0] == uint8_t(stun.size() >> 8));
	assert(framed[1] == uint8_t(stun.size()));
	uint8_t stunErr[28] = {};
	stunErr[0] = 0x01;
	stunErr[1] = 0x11;
	stunErr[3] = 8;
	stunErr[4] = 0x21;
	stunErr[5] = 0x12;
	stunErr[6] = 0xA4;
	stunErr[7] = 0x42;
	stunErr[21] = 0x09;
	stunErr[23] = 4;
	stunErr[26] = 4;
	stunErr[27] = 1;
	int stunErrCode = 0;
	assert(Fluxer::parseStunErrorCode(stunErr, sizeof(stunErr), stunErrCode));
	assert(stunErrCode == 401);
	const std::vector<uint8_t> stunOk =
	    Fluxer::buildStunBindingSuccess("passwordpasswordpassword", txid, 0x01020304u, 3478);
	std::string mapped2;
	int mappedPort2 = 0;
	assert(Fluxer::parseStunBindingSuccess(stunOk.data(), stunOk.size(), txid, mapped2, mappedPort2));
	assert(mapped2 == "1.2.3.4");
	assert(mappedPort2 == 3478);

	const std::string login = Fluxer::buildLoginPayload("person@example.com", "secret");
	assert(login == R"({"email":"person@example.com","password":"secret"})");
	const std::string mfa = Fluxer::buildMfaPayload("ticket", "123456");
	assert(mfa == R"({"ticket":"ticket","code":"123456"})");

	Fluxer::AuthResponse auth;
	assert(Fluxer::parseAuthResponse(R"({"token":"flx_abc","user_id":"1"})", auth, error));
	assert(auth.token == "flx_abc");
	assert(!auth.mfaRequired);
	assert(Fluxer::parseAuthResponse(
	    R"({"mfa":true,"ticket":"mfa_ticket","totp":true,"webauthn":false,"allowed_methods":["totp"]})", auth, error));
	assert(auth.mfaRequired);
	assert(auth.totpSupported);
	assert(auth.ticket == "mfa_ticket");
	assert(!Fluxer::parseAuthResponse(R"({"mfa":true,"ticket":"mfa_ticket","totp":false})", auth, error));

	const uint8_t annex[] = {0, 0, 0, 1, 0x67, 0x42, 0xe0, 0x1e, 0, 0, 1, 0x65, 1, 2, 3, 4};
	std::vector<const uint8_t *> nals;
	std::vector<int> nalLens;
	Fluxer::splitAnnexB(annex, int(sizeof(annex)), nals, nalLens);
	assert(nals.size() == 2);
	assert(nalLens[0] == 4);
	assert(nals[0][0] == 0x67);
	uint16_t seq = 1;
	std::vector<std::vector<uint8_t>> pkts;
	Fluxer::packetizeH264(nals[0], nalLens[0], 102, seq, 90000, 99, false, pkts);
	Fluxer::packetizeH264(nals[1], nalLens[1], 102, seq, 90000, 99, true, pkts);
	assert(pkts.size() == 2);
	assert((pkts[1][1] & 0x80) != 0);
	uint8_t big[2000];
	std::memset(big, 5, sizeof(big));
	big[0] = 0x65;
	pkts.clear();
	seq = 8;
	Fluxer::packetizeH264(big, int(sizeof(big)), 102, seq, 1, 2, true, pkts);
	assert(pkts.size() > 1);
	assert((pkts[0][13] & 0x80) != 0);
	assert((pkts.back()[13] & 0x40) != 0);
	std::vector<uint8_t> fu;
	std::vector<std::vector<uint8_t>> rebuilt;
	for (size_t i = 0; i < pkts.size(); i++) {
		const bool mark = (pkts[i][1] & 0x80) != 0;
		Fluxer::depacketizeH264(pkts[i].data() + 12, int(pkts[i].size() - 12), mark, fu, rebuilt);
	}
	assert(rebuilt.size() == 1);
	assert(rebuilt[0].size() == sizeof(big));
	assert(rebuilt[0][0] == 0x65);
	const std::string settings = Fluxer::buildLiveKitTrackSettingsFrame({"TR_abc"});
	assert(!settings.empty());
	assert((static_cast<unsigned char>(settings[0]) >> 3) == 7);
	const char mediaReq[] = {'\xC2', 1, 4, '\x08', 2, '\x10', 3};
	int na = 0;
	int nv = 0;
	assert(Fluxer::extractLiveKitMediaSections(std::string(mediaReq, sizeof(mediaReq)), na, nv));
	assert(na == 2 && nv == 3);
	na = nv = -1;
	const char mediaEmpty[] = {'\xC2', 1, 0};
	assert(!Fluxer::extractLiveKitMediaSections(std::string(mediaEmpty, sizeof(mediaEmpty)), na, nv));
	const char mediaZero[] = {'\xCA', 1, 0};
	assert(Fluxer::extractLiveKitMediaSections(std::string(mediaZero, sizeof(mediaZero)), na, nv));
	assert(na == 0 && nv == 0);
	assert(pubOffer.find("a=rtpmap:96 VP8/90000") != std::string::npos);

	Fluxer::RemoteVideoTrack track;
	bool switched = false;
	assert(!Fluxer::acceptRemoteVideoSsrc(track, 0, 1000, switched));
	assert(Fluxer::acceptRemoteVideoSsrc(track, 11, 1000, switched));
	assert(!switched);
	assert(track.ssrc == 11);
	assert(Fluxer::acceptRemoteVideoSsrc(track, 11, 1100, switched));
	assert(!switched);
	assert(track.lastMs == 1100);
	assert(!Fluxer::acceptRemoteVideoSsrc(track, 22, 1100 + Fluxer::kRemoteVideoGraceMs - 1, switched));
	assert(Fluxer::acceptRemoteVideoSsrc(track, 22, 1100 + Fluxer::kRemoteVideoGraceMs, switched));
	assert(switched);
	assert(track.ssrc == 22);
	assert(!track.haveFrame);
	track.haveFrame = true;
	switched = false;
	assert(Fluxer::acceptRemoteVideoSsrc(track, 22, 3000, switched));
	assert(!switched);
	assert(!Fluxer::acceptRemoteVideoSsrc(track, 33, 3000 + Fluxer::kRemoteVideoStaleMs - 1, switched));
	assert(Fluxer::acceptRemoteVideoSsrc(track, 33, 3000 + Fluxer::kRemoteVideoStaleMs, switched));
	assert(switched);
	assert(track.ssrc == 33);
	assert(!track.haveFrame);

	const uint8_t sps176[] = {0x67, 0x42, 0x00, 0x1e, 0xf4, 0x16, 0x27, 0x20};
	int spsW = 0;
	int spsH = 0;
	assert(Fluxer::h264SpsDimensions(sps176, int(sizeof(sps176)), spsW, spsH));
	assert(spsW == 176 && spsH == 144);
	const uint8_t sps640[] = {0x67, 0x42, 0x00, 0x1e, 0xf4, 0x05, 0x01, 0xef, 0xe8};
	assert(Fluxer::h264SpsDimensions(sps640, int(sizeof(sps640)), spsW, spsH));
	assert(spsW == 640 && spsH == 480);
	assert(!Fluxer::h264SpsDimensions(sps176, 3, spsW, spsH));

	std::cout << "Fluxer protocol checks passed\n";
	return 0;
}
