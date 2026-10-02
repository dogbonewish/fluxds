#ifndef MESSAGE_SCREEN_H
#define MESSAGE_SCREEN_H

#include "fluxer/fluxer_client.h"
#include "fluxer/types.h"
#include "ui/screen_manager.h"
#include "ui/emoji_picker.h"
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace UI {

class MessageScreen : public Screen {
  public:
	MessageScreen(const std::string &channelId, const std::string &channelName);
	virtual ~MessageScreen();

	void update() override;
	void renderTop(C3D_RenderTarget *target) override;
	void renderBottom(C3D_RenderTarget *target) override;
	void onEnter() override;
	bool hidesMenu() const override;

  private:
	std::string channelId;
	std::string channelName;
	std::string truncatedChannelName;
	int channelType;
	std::string rulesChannelId;
	std::string channelTopic;
	std::string guildId;
	std::vector<Fluxer::Message> messages;
	int selectedIndex;
	std::recursive_mutex messageMutex;
	bool isLoading;
	bool isFetchingHistory;
	bool requestHistoryFetch;
	bool scrollInitialized;
	bool showNewMessageIndicator;
	int newMessageCount;
	bool isForumView;
	bool hasMoreHistory;
	uint32_t lastImageGeneration;

	int keyRepeatTimer;
	static const int REPEAT_INITIAL_DELAY = 25;
	static const int REPEAT_INTERVAL = 8;

	std::vector<float> messagePositions;
	std::vector<float> messageHeights;
	std::unordered_map<size_t, float> embedHeightCache;
	float targetScrollY;
	float currentScrollY;
	float totalContentHeight;

	bool isMenuOpen;
	int menuIndex;
	std::vector<std::string> menuOptions;
	std::vector<std::string> menuActions;
	std::set<std::string> pendingMemberFetches;
	std::map<std::string, uint64_t> failedMemberFetches;
	std::shared_ptr<bool> aliveToken;
	enum class BottomScreenMode { TOPIC, EMOJI_PICKER };
	BottomScreenMode bottomMode;

	std::unique_ptr<EmojiPicker> emojiPicker;

	void renderMenu();
	std::unordered_set<std::string> getVisibleTwemojis();

	void fetchMessages();
	void fetchOlderMessages();
	float drawMessage(const Fluxer::Message &msg, float y, float maxWidth, bool isSelected, bool showHeader);
	float drawForumMessage(const Fluxer::Message &msg, float y, bool isSelected);
	float drawSystemMessage(const Fluxer::Message &msg, float y, float topMargin, float height);
	float drawReplyPreview(const Fluxer::Message &msg, float x, float y);
	float drawForwardHeader(const Fluxer::Message &msg, float x, float y);
	float drawAuthorHeader(const Fluxer::Message &msg, float x, float y, bool showHeader);
	float drawMessageContent(const Fluxer::Message &msg, float x, float y);
	float drawAttachments(const Fluxer::Message &msg, float x, float y, float maxWidth);
	float drawStickers(const Fluxer::Message &msg, float x, float y, float maxWidth);
	float drawReactions(const Fluxer::Message &msg, float x, float y, bool isSelected);
	float calculateMessageHeight(const Fluxer::Message &msg, bool showHeader);
	float calculateEmbedHeight(const Fluxer::Embed &embed, float maxWidth);
	float renderEmbed(const Fluxer::Embed &embed, float x, float y, float maxWidth);
	void openKeyboard();
	void showMessageOptions();

	void scrollToBottom();
	void rebuildLayoutCache();
	void ensureSelectionVisible();
	void catchUpMessages();

	struct KeyboardResult {
		int button;
		std::string text;
	};
	KeyboardResult runKeyboard(const std::string &hint, const std::string &initialText = "");

	void renderReactionIcon();
};

} // namespace UI

#endif // MESSAGE_SCREEN_H
