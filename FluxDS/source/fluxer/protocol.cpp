#include "fluxer/protocol.h"
#include <cstdio>
#include <cstring>
#include <vector>
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace Fluxer {

static std::string buildLiveKitJoinRequest(const std::string &publisherSdp);

bool parseGatewayEnvelope(const std::string &json, GatewayEnvelope &envelope, std::string &error) {
	rapidjson::Document doc;
	doc.Parse(json.c_str());
	if (doc.HasParseError() || !doc.IsObject() || !doc.HasMember("op") || !doc["op"].IsInt()) {
		error = "Gateway payload is missing a numeric opcode";
		return false;
	}
	if (doc.HasMember("s") && !doc["s"].IsNull() && !doc["s"].IsUint64()) {
		error = "Gateway payload has an invalid sequence";
		return false;
	}
	if (doc.HasMember("t") && !doc["t"].IsNull() && !doc["t"].IsString()) {
		error = "Gateway payload has an invalid event name";
		return false;
	}

	envelope.op = doc["op"].GetInt();
	envelope.sequence = doc.HasMember("s") && doc["s"].IsUint64() ? doc["s"].GetUint64() : 0;
	envelope.event = doc.HasMember("t") && doc["t"].IsString() ? doc["t"].GetString() : "";
	error.clear();
	return true;
}

std::string buildIdentifyPayload(const std::string &token, const std::string &locale) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("op");
	writer.Int(2);
	writer.Key("d");
	writer.StartObject();
	writer.Key("token");
	writer.String(token.c_str());
	writer.Key("properties");
	writer.StartObject();
	writer.Key("os");
	writer.String("Nintendo 3DS");
	writer.Key("browser");
	writer.String("FluxDS");
	writer.Key("device");
	writer.String("Nintendo 3DS");
	writer.Key("locale");
	writer.String(locale.c_str());
	writer.Key("user_agent");
	writer.String("FluxDS (Nintendo 3DS)");
	writer.Key("browser_version");
	writer.String("1");
	writer.Key("os_version");
	writer.String("3DS");
	writer.Key("build_version");
	writer.String("1");
	writer.Key("e2ee_capable");
	writer.Bool(true);
	writer.EndObject();
	writer.Key("e2ee_capable");
	writer.Bool(true);
	writer.Key("flags");
	writer.Int(0);
	writer.EndObject();
	writer.EndObject();
	return buffer.GetString();
}

std::string buildLazyRequestPayload(const std::string &guildId, const std::string &channelId) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("op");
	writer.Int(14);
	writer.Key("d");
	writer.StartObject();
	writer.Key("subscriptions");
	writer.StartObject();
	writer.Key(guildId.c_str());
	writer.StartObject();
	writer.Key("active");
	writer.Bool(true);
	writer.Key("sync");
	writer.Bool(true);
	writer.Key("typing");
	writer.Bool(true);
	writer.Key("member_list_channels");
	writer.StartObject();
	writer.Key(channelId.c_str());
	writer.StartArray();
	writer.StartArray();
	writer.Int(0);
	writer.Int(99);
	writer.EndArray();
	writer.EndArray();
	writer.EndObject();
	writer.EndObject();
	writer.EndObject();
	writer.EndObject();
	writer.EndObject();
	return buffer.GetString();
}

std::string buildGuildSyncPayload(const std::string &guildId) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("op");
	writer.Int(14);
	writer.Key("d");
	writer.StartObject();
	writer.Key("subscriptions");
	writer.StartObject();
	writer.Key(guildId.c_str());
	writer.StartObject();
	writer.Key("active");
	writer.Bool(true);
	writer.Key("sync");
	writer.Bool(true);
	writer.EndObject();
	writer.EndObject();
	writer.EndObject();
	writer.EndObject();
	return buffer.GetString();
}

std::string buildVoiceStateUpdatePayload(const std::string &guildId, const std::string &channelId,
                                         const std::string &connectionId, bool selfMute, bool selfDeaf) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("op");
	writer.Int(4);
	writer.Key("d");
	writer.StartObject();
	writer.Key("guild_id");
	if (guildId.empty()) {
		writer.Null();
	} else {
		writer.String(guildId.c_str());
	}
	writer.Key("channel_id");
	if (channelId.empty()) {
		writer.Null();
	} else {
		writer.String(channelId.c_str());
	}
	writer.Key("self_mute");
	writer.Bool(selfMute);
	writer.Key("self_deaf");
	writer.Bool(selfDeaf);
	writer.Key("self_video");
	writer.Bool(false);
	writer.Key("self_stream");
	writer.Bool(false);
	writer.Key("is_mobile");
	writer.Bool(true);
	writer.Key("viewer_stream_keys");
	writer.StartArray();
	writer.EndArray();
	writer.Key("connection_id");
	if (connectionId.empty()) {
		writer.Null();
	} else {
		writer.String(connectionId.c_str());
	}
	writer.EndObject();
	writer.EndObject();
	return buffer.GetString();
}

std::string buildLoginPayload(const std::string &email, const std::string &password) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("email");
	writer.String(email.c_str());
	writer.Key("password");
	writer.String(password.c_str());
	writer.EndObject();
	return buffer.GetString();
}

std::string buildMfaPayload(const std::string &ticket, const std::string &code) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("ticket");
	writer.String(ticket.c_str());
	writer.Key("code");
	writer.String(code.c_str());
	writer.EndObject();
	return buffer.GetString();
}

bool parseAuthResponse(const std::string &json, AuthResponse &response, std::string &error) {
	rapidjson::Document doc;
	doc.Parse(json.c_str());
	if (doc.HasParseError() || !doc.IsObject()) {
		error = "Invalid authentication response";
		return false;
	}

	response = AuthResponse();
	if (doc.HasMember("token") && doc["token"].IsString()) {
		response.token = doc["token"].GetString();
		error.clear();
		return true;
	}
	if (doc.HasMember("mfa") && doc["mfa"].IsBool() && doc["mfa"].GetBool() && doc.HasMember("ticket") &&
	    doc["ticket"].IsString()) {
		response.mfaRequired = true;
		response.ticket = doc["ticket"].GetString();
		response.totpSupported = doc.HasMember("totp") && doc["totp"].IsBool() && doc["totp"].GetBool();
		if (response.totpSupported) {
			error.clear();
			return true;
		}
		error = "This account requires WebAuthn; use Fluxer handoff instead.";
		return false;
	}
	error = "Authentication response did not contain a token";
	return false;
}

static std::string urlEncodeQuery(const std::string &s) {
	std::string out;
	out.reserve(s.size());
	for (unsigned char c : s) {
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
		    c == '.' || c == '~') {
			out += static_cast<char>(c);
		} else {
			char buf[4];
			std::snprintf(buf, sizeof(buf), "%%%02X", c);
			out += buf;
		}
	}
	return out;
}

std::string buildLiveKitRtcUrl(const std::string &endpoint, const std::string &token,
                               const std::string &publisherSdp) {
	if (endpoint.empty() || token.empty()) {
		return {};
	}

	std::string host = endpoint;
	while (!host.empty() && host.back() == '/') {
		host.pop_back();
	}
	if (host.compare(0, 8, "https://") == 0) {
		host.replace(0, 8, "wss://");
	} else if (host.compare(0, 7, "http://") == 0) {
		host.replace(0, 7, "ws://");
	} else if (host.compare(0, 6, "wss://") != 0 && host.compare(0, 5, "ws://") != 0) {
		host.insert(0, "wss://");
	}

	const size_t scheme = host.find("://");
	const size_t pathStart = host.find('/', scheme == std::string::npos ? 0 : scheme + 3);
	if (pathStart == std::string::npos) {
		host += "/rtc/v1";
	} else if (host.size() >= 4 && host.compare(host.size() - 4, 4, "/rtc") == 0) {
		host += "/v1";
	} else if (host.find("/rtc/v1") == std::string::npos && host.find("/rtc") == std::string::npos) {
		if (host.back() != '/') {
			host += '/';
		}
		host += "rtc/v1";
	}

	return host + "?access_token=" + urlEncodeQuery(token) +
	       "&join_request=" + urlEncodeQuery(buildLiveKitJoinRequest(publisherSdp));
}

static bool protoReadVarint(const uint8_t *&p, const uint8_t *end, uint64_t &out);

LiveKitSignalKind peekLiveKitSignal(const std::string &frame) {
	if (frame.empty()) {
		return LiveKitSignalKind::Unknown;
	}
	const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.data());
	const uint8_t *end = p + frame.size();
	uint64_t tag = 0;
	if (!protoReadVarint(p, end, tag)) {
		return LiveKitSignalKind::Unknown;
	}
	const int field = int(tag >> 3);
	switch (field) {
	case 1:
		return LiveKitSignalKind::Join;
	case 2:
		return LiveKitSignalKind::Answer;
	case 3:
		return LiveKitSignalKind::Offer;
	case 4:
		return LiveKitSignalKind::Trickle;
	case 5:
		return LiveKitSignalKind::Update;
	case 7:
	case 8:
		return LiveKitSignalKind::Leave;
	case 18:
	case 20:
		return LiveKitSignalKind::Ping;
	default:
		return LiveKitSignalKind::Other;
	}
}

static bool protoReadVarint(const uint8_t *&p, const uint8_t *end, uint64_t &out) {
	out = 0;
	int shift = 0;
	while (p < end) {
		const uint8_t b = *p++;
		out |= uint64_t(b & 0x7f) << shift;
		if ((b & 0x80) == 0) {
			return true;
		}
		shift += 7;
		if (shift > 63) {
			return false;
		}
	}
	return false;
}

static void protoWriteVarint(std::vector<uint8_t> &out, uint64_t v) {
	while (v >= 0x80) {
		out.push_back(uint8_t(v | 0x80));
		v >>= 7;
	}
	out.push_back(uint8_t(v));
}

static void protoWriteString(std::vector<uint8_t> &out, int field, const std::string &s) {
	protoWriteVarint(out, (uint64_t(field) << 3) | 2);
	protoWriteVarint(out, s.size());
	out.insert(out.end(), s.begin(), s.end());
}

static void protoWriteBytes(std::vector<uint8_t> &out, int field, const std::vector<uint8_t> &bytes) {
	protoWriteVarint(out, (uint64_t(field) << 3) | 2);
	protoWriteVarint(out, bytes.size());
	out.insert(out.end(), bytes.begin(), bytes.end());
}

static void protoWriteUint(std::vector<uint8_t> &out, int field, uint64_t v) {
	protoWriteVarint(out, (uint64_t(field) << 3) | 0);
	protoWriteVarint(out, v);
}

static std::string base64UrlEncode(const std::vector<uint8_t> &data) {
	static const char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	std::string out;
	out.reserve((data.size() + 2) / 3 * 4);
	for (size_t i = 0; i < data.size(); i += 3) {
		const unsigned a = data[i];
		const unsigned b = i + 1 < data.size() ? data[i + 1] : 0;
		const unsigned c = i + 2 < data.size() ? data[i + 2] : 0;
		const unsigned triple = (a << 16) | (b << 8) | c;
		out += tab[(triple >> 18) & 63];
		out += tab[(triple >> 12) & 63];
		if (i + 1 < data.size()) {
			out += tab[(triple >> 6) & 63];
		}
		if (i + 2 < data.size()) {
			out += tab[triple & 63];
		}
	}
	while (out.size() % 4 != 0) {
		out += '=';
	}
	return out;
}

static std::string buildLiveKitJoinRequest(const std::string &publisherSdp) {
	std::vector<uint8_t> client;
	protoWriteUint(client, 1, 1);
	protoWriteString(client, 2, "2.22.3");
	protoWriteUint(client, 3, 17);
	protoWriteString(client, 4, "Nintendo 3DS");
	protoWriteString(client, 5, "3DS");
	protoWriteString(client, 6, "3DS");
	protoWriteUint(client, 12, 2);

	std::vector<uint8_t> settings;
	protoWriteUint(settings, 1, 1);

	std::vector<uint8_t> join;
	protoWriteBytes(join, 1, client);
	protoWriteBytes(join, 2, settings);
	if (!publisherSdp.empty()) {
		std::vector<uint8_t> add;
		protoWriteString(add, 1, "mic");
		protoWriteString(add, 2, "microphone");
		protoWriteUint(add, 8, 2);
		protoWriteBytes(join, 5, add);
		std::vector<uint8_t> cam;
		protoWriteString(cam, 1, "camera");
		protoWriteString(cam, 2, "camera");
		protoWriteUint(cam, 3, 1);
		protoWriteUint(cam, 4, 176);
		protoWriteUint(cam, 5, 144);
		protoWriteUint(cam, 8, 1);
		protoWriteBytes(join, 5, cam);
		std::vector<uint8_t> offer;
		protoWriteString(offer, 1, "offer");
		protoWriteString(offer, 2, publisherSdp);
		protoWriteUint(offer, 3, 1);
		protoWriteBytes(join, 6, offer);
	}

	std::vector<uint8_t> wrapped;
	protoWriteBytes(wrapped, 2, join);
	return base64UrlEncode(wrapped);
}

static bool protoSkip(const uint8_t *&p, const uint8_t *end, int wire) {
	if (wire == 0) {
		uint64_t v;
		return protoReadVarint(p, end, v);
	}
	if (wire == 1) {
		if (p + 8 > end) {
			return false;
		}
		p += 8;
		return true;
	}
	if (wire == 2) {
		uint64_t n;
		if (!protoReadVarint(p, end, n) || p + n > end) {
			return false;
		}
		p += n;
		return true;
	}
	if (wire == 5) {
		if (p + 4 > end) {
			return false;
		}
		p += 4;
		return true;
	}
	return false;
}

bool extractLiveKitLeave(const std::string &frame, int &reason, int &action) {
	reason = 0;
	action = 0;
	const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.data());
	const uint8_t *end = p + frame.size();
	while (p < end) {
		uint64_t tag = 0;
		if (!protoReadVarint(p, end, tag)) {
			return false;
		}
		const int field = int(tag >> 3);
		const int wire = int(tag & 7);
		if ((field == 7 || field == 8) && wire == 2) {
			uint64_t n = 0;
			if (!protoReadVarint(p, end, n) || p + n > end) {
				return false;
			}
			const uint8_t *q = p;
			const uint8_t *qe = p + n;
			while (q < qe) {
				uint64_t t2 = 0;
				if (!protoReadVarint(q, qe, t2)) {
					return false;
				}
				const int f2 = int(t2 >> 3);
				const int w2 = int(t2 & 7);
				if (w2 == 0) {
					uint64_t v = 0;
					if (!protoReadVarint(q, qe, v)) {
						return false;
					}
					if (f2 == 2) {
						reason = int(v);
					} else if (f2 == 3) {
						action = int(v);
					}
				} else if (!protoSkip(q, qe, w2)) {
					return false;
				}
			}
			return true;
		}
		if (!protoSkip(p, end, wire)) {
			return false;
		}
	}
	return false;
}

bool extractLiveKitSessionDescription(const std::string &frame, std::string &type, std::string &sdp, uint32_t &id) {
	type.clear();
	sdp.clear();
	id = 0;
	const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.data());
	const uint8_t *end = p + frame.size();
	bool found = false;
	while (p < end) {
		uint64_t tag = 0;
		if (!protoReadVarint(p, end, tag)) {
			return false;
		}
		const int field = int(tag >> 3);
		const int wire = int(tag & 7);
		if (wire != 2) {
			if (!protoSkip(p, end, wire)) {
				return false;
			}
			continue;
		}
		uint64_t n = 0;
		if (!protoReadVarint(p, end, n) || p + n > end) {
			return false;
		}
		if (field == 2 || field == 3) {
			const uint8_t *q = p;
			const uint8_t *qe = p + n;
			while (q < qe) {
				uint64_t t2 = 0;
				if (!protoReadVarint(q, qe, t2)) {
					return false;
				}
				const int f2 = int(t2 >> 3);
				const int w2 = int(t2 & 7);
				if (w2 == 2) {
					uint64_t m = 0;
					if (!protoReadVarint(q, qe, m) || q + m > qe) {
						return false;
					}
					if (f2 == 1) {
						type.assign(reinterpret_cast<const char *>(q), size_t(m));
					} else if (f2 == 2) {
						sdp.assign(reinterpret_cast<const char *>(q), size_t(m));
					}
					q += m;
				} else if (w2 == 0) {
					uint64_t v = 0;
					if (!protoReadVarint(q, qe, v)) {
						return false;
					}
					if (f2 == 3) {
						id = uint32_t(v);
					}
				} else if (!protoSkip(q, qe, w2)) {
					return false;
				}
			}
			found = !sdp.empty();
		}
		p += n;
	}
	return found;
}

bool extractLiveKitTrickle(const std::string &frame, std::string &candidate, int &target) {
	candidate.clear();
	target = 0;
	const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.data());
	const uint8_t *end = p + frame.size();
	while (p < end) {
		uint64_t tag = 0;
		if (!protoReadVarint(p, end, tag)) {
			return false;
		}
		const int field = int(tag >> 3);
		const int wire = int(tag & 7);
		if (field == 4 && wire == 2) {
			uint64_t n = 0;
			if (!protoReadVarint(p, end, n) || p + n > end) {
				return false;
			}
			const uint8_t *q = p;
			const uint8_t *qe = p + n;
			while (q < qe) {
				uint64_t t2 = 0;
				if (!protoReadVarint(q, qe, t2)) {
					return false;
				}
				const int f2 = int(t2 >> 3);
				const int w2 = int(t2 & 7);
				if (w2 == 2) {
					uint64_t m = 0;
					if (!protoReadVarint(q, qe, m) || q + m > qe) {
						return false;
					}
					if (f2 == 1) {
						candidate.assign(reinterpret_cast<const char *>(q), size_t(m));
					}
					q += m;
				} else if (w2 == 0) {
					uint64_t v = 0;
					if (!protoReadVarint(q, qe, v)) {
						return false;
					}
					if (f2 == 2) {
						target = int(v);
					}
				} else if (!protoSkip(q, qe, w2)) {
					return false;
				}
			}
			return !candidate.empty();
		}
		if (!protoSkip(p, end, wire)) {
			return false;
		}
	}
	return false;
}

int extractLiveKitTrackSids(const std::string &frame, std::vector<std::string> &sids) {
	sids.clear();
	const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.data());
	const uint8_t *end = p + frame.size();
	std::vector<const uint8_t *> stackP = {p};
	std::vector<const uint8_t *> stackE = {end};
	while (!stackP.empty()) {
		const uint8_t *cur = stackP.back();
		const uint8_t *lim = stackE.back();
		stackP.pop_back();
		stackE.pop_back();
		while (cur < lim) {
			uint64_t tag = 0;
			if (!protoReadVarint(cur, lim, tag)) {
				break;
			}
			const int wire = int(tag & 7);
			if (wire == 2) {
				uint64_t n = 0;
				if (!protoReadVarint(cur, lim, n) || cur + n > lim) {
					break;
				}
				if (n >= 3 && n < 128 && cur[0] == 'T' && cur[1] == 'R' && cur[2] == '_') {
					const std::string sid(reinterpret_cast<const char *>(cur), size_t(n));
					bool seen = false;
					for (const auto &s : sids) {
						if (s == sid) {
							seen = true;
							break;
						}
					}
					if (!seen) {
						sids.push_back(sid);
					}
				} else if (n > 0) {
					stackP.push_back(cur);
					stackE.push_back(cur + n);
				}
				cur += n;
			} else if (!protoSkip(cur, lim, wire)) {
				break;
			}
		}
	}
	return int(sids.size());
}

bool extractLiveKitSubscriptionResult(const std::string &frame, std::string &sid, int &err) {
	sid.clear();
	err = -1;
	const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.data());
	const uint8_t *end = p + frame.size();
	while (p < end) {
		uint64_t tag = 0;
		if (!protoReadVarint(p, end, tag)) {
			return false;
		}
		const int field = int(tag >> 3);
		const int wire = int(tag & 7);
		if (field == 21 && wire == 2) {
			uint64_t n = 0;
			if (!protoReadVarint(p, end, n) || p + n > end) {
				return false;
			}
			const uint8_t *q = p;
			const uint8_t *qe = p + n;
			while (q < qe) {
				uint64_t t2 = 0;
				if (!protoReadVarint(q, qe, t2)) {
					break;
				}
				const int f2 = int(t2 >> 3);
				const int w2 = int(t2 & 7);
				if (w2 == 2) {
					uint64_t m = 0;
					if (!protoReadVarint(q, qe, m) || q + m > qe) {
						break;
					}
					if (f2 == 1) {
						sid.assign(reinterpret_cast<const char *>(q), size_t(m));
					}
					q += m;
				} else if (w2 == 0) {
					uint64_t v = 0;
					if (!protoReadVarint(q, qe, v)) {
						break;
					}
					if (f2 == 2) {
						err = int(v);
					}
				} else if (!protoSkip(q, qe, w2)) {
					break;
				}
			}
			return err >= 0 || !sid.empty();
		}
		if (!protoSkip(p, end, wire)) {
			return false;
		}
	}
	return false;
}

bool extractLiveKitPublishedSid(const std::string &frame, std::string &sid) {
	sid.clear();
	const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.data());
	const uint8_t *end = p + frame.size();
	while (p < end) {
		uint64_t tag = 0;
		if (!protoReadVarint(p, end, tag)) {
			return false;
		}
		const int field = int(tag >> 3);
		const int wire = int(tag & 7);
		if (field == 6 && wire == 2) {
			uint64_t n = 0;
			if (!protoReadVarint(p, end, n) || p + n > end) {
				return false;
			}
			const uint8_t *q = p;
			const uint8_t *qe = p + n;
			while (q < qe) {
				uint64_t t2 = 0;
				if (!protoReadVarint(q, qe, t2)) {
					break;
				}
				const int f2 = int(t2 >> 3);
				const int w2 = int(t2 & 7);
				if (w2 == 2) {
					uint64_t m = 0;
					if (!protoReadVarint(q, qe, m) || q + m > qe) {
						break;
					}
					if (f2 == 2) {
						const uint8_t *r = q;
						const uint8_t *re = q + m;
						while (r < re) {
							uint64_t t3 = 0;
							if (!protoReadVarint(r, re, t3)) {
								break;
							}
							const int f3 = int(t3 >> 3);
							const int w3 = int(t3 & 7);
							if (w3 == 2) {
								uint64_t k = 0;
								if (!protoReadVarint(r, re, k) || r + k > re) {
									break;
								}
								if (f3 == 1 && k >= 3 && r[0] == 'T' && r[1] == 'R' && r[2] == '_') {
									sid.assign(reinterpret_cast<const char *>(r), size_t(k));
								}
								r += k;
							} else if (!protoSkip(r, re, w3)) {
								break;
							}
						}
					}
					q += m;
				} else if (!protoSkip(q, qe, w2)) {
					break;
				}
			}
			return !sid.empty();
		}
		if (!protoSkip(p, end, wire)) {
			return false;
		}
	}
	return false;
}

std::string buildLiveKitAddTrackFrame(const std::string &cid) {
	if (cid.empty()) {
		return {};
	}
	std::vector<uint8_t> inner;
	protoWriteString(inner, 1, cid);
	protoWriteString(inner, 2, "microphone");
	protoWriteUint(inner, 8, 2);
	std::vector<uint8_t> outer;
	protoWriteBytes(outer, 4, inner);
	return std::string(outer.begin(), outer.end());
}

std::string buildLiveKitAddCameraTrackFrame(uint32_t ssrc) {
	std::vector<uint8_t> layer;
	protoWriteUint(layer, 1, 0);
	protoWriteUint(layer, 2, 176);
	protoWriteUint(layer, 3, 144);
	protoWriteUint(layer, 4, 80000);
	if (ssrc) {
		protoWriteUint(layer, 5, ssrc);
	}
	std::vector<uint8_t> inner;
	protoWriteString(inner, 1, "camera");
	protoWriteString(inner, 2, "camera");
	protoWriteUint(inner, 3, 1);
	protoWriteUint(inner, 4, 176);
	protoWriteUint(inner, 5, 144);
	protoWriteUint(inner, 8, 1);
	protoWriteBytes(inner, 9, layer);
	std::vector<uint8_t> outer;
	protoWriteBytes(outer, 4, inner);
	return std::string(outer.begin(), outer.end());
}

std::string buildLiveKitSubscribeFrame(const std::vector<std::string> &sids) {
	if (sids.empty()) {
		return {};
	}
	std::vector<uint8_t> inner;
	for (const auto &sid : sids) {
		protoWriteString(inner, 1, sid);
	}
	protoWriteUint(inner, 2, 1);
	for (const auto &sid : sids) {
		std::vector<uint8_t> tracks;
		protoWriteString(tracks, 2, sid);
		protoWriteBytes(inner, 3, tracks);
	}
	std::vector<uint8_t> outer;
	protoWriteBytes(outer, 6, inner);
	return std::string(outer.begin(), outer.end());
}

std::string buildLiveKitTrackSettingsFrame(const std::vector<std::string> &sids) {
	if (sids.empty()) {
		return {};
	}
	std::vector<uint8_t> inner;
	for (const auto &sid : sids) {
		protoWriteString(inner, 1, sid);
	}
	protoWriteUint(inner, 3, 0);
	protoWriteUint(inner, 5, 176);
	protoWriteUint(inner, 6, 144);
	protoWriteUint(inner, 7, 15);
	std::vector<uint8_t> outer;
	protoWriteBytes(outer, 7, inner);
	return std::string(outer.begin(), outer.end());
}

static std::string buildLiveKitSdpFrame(int field, const char *type, const std::string &sdp, uint32_t id) {
	std::vector<uint8_t> inner;
	protoWriteString(inner, 1, type);
	protoWriteString(inner, 2, sdp);
	if (id) {
		protoWriteVarint(inner, (3u << 3) | 0);
		protoWriteVarint(inner, id);
	}
	std::vector<uint8_t> outer;
	protoWriteVarint(outer, (uint32_t(field) << 3) | 2);
	protoWriteVarint(outer, inner.size());
	outer.insert(outer.end(), inner.begin(), inner.end());
	return std::string(outer.begin(), outer.end());
}

std::string buildLiveKitAnswerFrame(const std::string &sdp, uint32_t id) {
	return buildLiveKitSdpFrame(2, "answer", sdp, id);
}

std::string buildLiveKitOfferFrame(const std::string &sdp, uint32_t id) {
	return buildLiveKitSdpFrame(1, "offer", sdp, id);
}

bool extractLiveKitMediaSections(const std::string &frame, int &numAudios, int &numVideos) {
	numAudios = 0;
	numVideos = 0;
	const uint8_t *p = reinterpret_cast<const uint8_t *>(frame.data());
	const uint8_t *end = p + frame.size();
	while (p < end) {
		uint64_t tag = 0;
		if (!protoReadVarint(p, end, tag)) {
			return false;
		}
		const int field = int(tag >> 3);
		const int wire = int(tag & 7);
		if ((field == 25 || field == 24) && wire == 2) {
			uint64_t n = 0;
			if (!protoReadVarint(p, end, n) || p + n > end) {
				return false;
			}
			const uint8_t *q = p;
			const uint8_t *qe = p + n;
			p += n;
			while (q < qe) {
				uint64_t t2 = 0;
				if (!protoReadVarint(q, qe, t2)) {
					break;
				}
				const int f2 = int(t2 >> 3);
				const int w2 = int(t2 & 7);
				if (w2 == 0) {
					uint64_t v = 0;
					if (!protoReadVarint(q, qe, v)) {
						break;
					}
					if (f2 == 1) {
						numAudios = int(v);
					} else if (f2 == 2) {
						numVideos = int(v);
					}
				} else if (!protoSkip(q, qe, w2)) {
					break;
				}
			}
			return field == 25 || numAudios > 0 || numVideos > 0;
		}
		if (!protoSkip(p, end, wire)) {
			return false;
		}
	}
	return false;
}

std::string buildLiveKitTrickleFrame(const std::string &candidate, const std::string &sdpMid, int sdpMLineIndex,
                                     int target) {
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("candidate");
	writer.String(candidate.c_str());
	writer.Key("sdpMid");
	writer.String(sdpMid.c_str());
	writer.Key("sdpMLineIndex");
	writer.Int(sdpMLineIndex);
	writer.EndObject();

	std::vector<uint8_t> inner;
	protoWriteString(inner, 1, buffer.GetString());
	if (target) {
		protoWriteUint(inner, 2, uint64_t(target));
	}
	std::vector<uint8_t> outer;
	protoWriteVarint(outer, (3u << 3) | 2);
	protoWriteVarint(outer, inner.size());
	outer.insert(outer.end(), inner.begin(), inner.end());
	return std::string(outer.begin(), outer.end());
}

} // namespace Fluxer
