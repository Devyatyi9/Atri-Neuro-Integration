#pragma once

#include <algorithm>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>

// The lines most recently sent to her, so that the backlog need not say them
// again. Only a few are kept: her context drops older ones, and nothing tells
// when. A line is known by "<scene>#<number>@<lang>" so switching display
// language does not hide unread translations.
class HeardLines {
 public:
	static constexpr std::size_t kRecent = 50;

	static std::string Key(std::string const &lineKey, int language) {
		if (lineKey.empty() || language < 0) {
			return lineKey;
		}
		return lineKey + "@" + std::to_string(language);
	}

	void Remember(std::string const &key) {
		// Never waited for: this runs on the game's main thread, and a line
		// missed here is only read back in full later.
		std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
		if (!lock.owns_lock() || key.empty()) {
			return;
		}
		auto const found = std::find(lines_.begin(), lines_.end(), key);
		if (found != lines_.end()) {
			lines_.erase(found);
		}
		lines_.push_back(key);
		if (lines_.size() > kRecent) {
			lines_.pop_front();
		}
	}

	void Remember(std::string const &lineKey, int language) {
		Remember(Key(lineKey, language));
	}

	bool Has(std::string const &key) {
		std::lock_guard<std::mutex> lock(mutex_);
		return std::find(lines_.begin(), lines_.end(), key) != lines_.end();
	}

	bool Has(std::string const &lineKey, int language) {
		return Has(Key(lineKey, language));
	}

 private:
	std::mutex mutex_;
	std::deque<std::string> lines_;
};

inline HeardLines &HeardStoryLines() {
	static HeardLines lines;
	return lines;
}
