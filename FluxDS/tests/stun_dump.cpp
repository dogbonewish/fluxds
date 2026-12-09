#include "fluxer/webrtc_ice.h"
#include <cstdio>
#include <cstring>

int main(int argc, char **argv) {
	uint8_t txid[12];
	std::memset(txid, 7, 12);
	const char *localUfrag = argc > 1 ? argv[1] : "lu";
	const char *remoteUfrag = argc > 2 ? argv[2] : "ru";
	const char *remotePwd = argc > 3 ? argv[3] : "passwordpasswordpassword";
	const std::vector<uint8_t> stun =
	    Fluxer::buildStunBindingRequest(localUfrag, remoteUfrag, remotePwd, txid);
	for (uint8_t b : stun) {
		std::printf("%02x", b);
	}
	std::printf("\n");
	return stun.empty();
}
