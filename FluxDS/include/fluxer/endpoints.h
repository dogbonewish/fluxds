#ifndef FLUXER_ENDPOINTS_H
#define FLUXER_ENDPOINTS_H

#include <string>

namespace Fluxer {

class EndpointConfig {
  public:
	EndpointConfig();

	static EndpointConfig &getInstance();

	bool applyDiscovery(const std::string &json, std::string &error);
	void reset();

	std::string api(const std::string &path) const;
	std::string gateway() const;
	std::string media(const std::string &path) const;
	std::string staticCdn(const std::string &path) const;
	std::string webapp(const std::string &path) const;
	std::string webOrigin() const;

	static const char *discoveryUrl();

  private:
	std::string apiBase;
	std::string gatewayBase;
	std::string mediaBase;
	std::string staticBase;
	std::string webappBase;

	static std::string join(const std::string &base, const std::string &path);
};

} // namespace Fluxer

#endif
