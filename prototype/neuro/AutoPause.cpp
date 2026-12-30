#include "AutoPause.h"

bool AutoPause::LineEnded(AutoPauseRules const &rules,
                          bool voiced,
                          Next next,
                          std::uint64_t now) {
	std::lock_guard<std::mutex> lock(m_Mutex);
	m_Holding = false;
	if (rules.mode == AutoPauseMode::Off) {
		return false;
	}
	++m_Lines;
	bool const boundary =
	    next != Next::Unknown && voiced != (next == Next::Voiced);
	if (rules.mode == AutoPauseMode::Boundary && m_Lines < rules.maxLines &&
	    !(boundary && m_Lines >= rules.minLines)) {
		return false;
	}
	m_Lines = 0;
	m_Holding = true;
	m_Since = now;
	m_WaitMs = rules.waitMs;
	m_MaxWaitMs = rules.maxWaitMs;
	// A final report that never came must not stretch every later pause.
	if (m_Speaking && now >= m_SpokeAt && now - m_SpokeAt >= m_MaxWaitMs) {
		m_Speaking = false;
	}
	return true;
}

bool AutoPause::Expired(std::uint64_t now) const {
	return now >= m_Since &&
	       now - m_Since >= (m_Speaking ? m_MaxWaitMs : m_WaitMs);
}

bool AutoPause::Holding(std::uint64_t now) {
	std::lock_guard<std::mutex> lock(m_Mutex);
	if (m_Holding && Expired(now)) {
		m_Holding = false;
	}
	return m_Holding;
}

bool AutoPause::Release(std::uint64_t now) {
	std::lock_guard<std::mutex> lock(m_Mutex);
	bool const held = m_Holding && !Expired(now);
	m_Holding = false;
	return held;
}

void AutoPause::SpeechFinished(bool isFinal, std::uint64_t now) {
	std::lock_guard<std::mutex> lock(m_Mutex);
	m_Speaking = !isFinal;
	m_SpokeAt = now;
	if (isFinal) {
		m_Holding = false;
	}
}

void AutoPause::Reset() {
	std::lock_guard<std::mutex> lock(m_Mutex);
	m_Lines = 0;
	m_Holding = false;
	m_Speaking = false;
}

AutoPause &GetAutoPause() {
	static AutoPause instance;
	return instance;
}
