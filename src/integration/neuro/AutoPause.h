#pragma once

#include <cstdint>
#include <mutex>

enum class AutoPauseMode {
	Off,
	// After every line.
	Line,
	// Where voiced and unvoiced lines meet, within the line limits.
	Boundary,
};

struct AutoPauseRules {
	AutoPauseMode mode;
	int minLines;
	int maxLines;
	// How long to hold while nothing says that Neuro is speaking, and the cap
	// once she is.
	std::uint64_t waitMs;
	std::uint64_t maxWaitMs;
};

// Decides where auto mode waits for Neuro, so that she has a silent moment to
// speak in, and when it moves on. Called from the game's thread and from the
// connection's; times are milliseconds of one clock.
class AutoPause {
 public:
	// Whether the line after the current one is voiced, when the game can tell.
	enum class Next { Unknown, Unvoiced, Voiced };

	// Auto mode is about to leave a finished line. True holds it there.
	bool LineEnded(AutoPauseRules const &rules,
	               bool voiced,
	               Next next,
	               std::uint64_t now);
	bool Holding(std::uint64_t now);
	// Ends the hold. False when there was none.
	bool Release(std::uint64_t now);
	// Neuro's report on her own speech; final once she has finished.
	void SpeechFinished(bool isFinal, std::uint64_t now);
	void Reset();

 private:
	bool Expired(std::uint64_t now) const;

	std::mutex m_Mutex;
	int m_Lines = 0;
	bool m_Holding = false;
	std::uint64_t m_Since = 0;
	bool m_Speaking = false;
	std::uint64_t m_SpokeAt = 0;
	std::uint64_t m_WaitMs = 0;
	std::uint64_t m_MaxWaitMs = 0;
};

AutoPause &GetAutoPause();
