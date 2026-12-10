#pragma once

#include <mutex>
#include <string>
#include <unordered_set>

// The lines the story has handed to her since the game started, so that the
// backlog need not say them again. A line is known by its scene and number,
// "<scene>#<number>", which the history records carry too.
class HeardLines {
 public:
	void Remember(std::string const &key) {
		// Never waited for: this runs on the game's main thread, and a line
		// missed here is only read back in full later.
		std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
		if (lock.owns_lock() && !key.empty()) {
			lines_.insert(key);
		}
	}

	bool Has(std::string const &key) {
		std::lock_guard<std::mutex> lock(mutex_);
		return lines_.count(key) != 0;
	}

 private:
	std::mutex mutex_;
	std::unordered_set<std::string> lines_;
};

inline HeardLines &HeardStoryLines() {
	static HeardLines lines;
	return lines;
}
