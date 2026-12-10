#include "GameErrorWatch.h"

std::string GameErrorWatch::Observe(std::string const &line) {
	// The engine spells it this way.
	static char const kStart[] = "==== An exception occured at ";
	std::size_t const start = line.find(kStart);
	if (start == std::string::npos) {
		return {};
	}
	std::size_t const from = start + sizeof(kStart) - 1;
	std::size_t const to = line.find(", VM ip", from);
	if (to == std::string::npos || to == from) {
		return {};
	}
	std::string const place = line.substr(from, to - from);
	return m_Seen.insert(place).second ? place : std::string();
}
