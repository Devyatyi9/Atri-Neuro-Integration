#pragma once

#include <set>
#include <string>

// Picks the script exceptions out of the game's own log lines. A failing
// per-frame callback repeats hundreds of times a second, so each place is
// answered once.
class GameErrorWatch {
 public:
	// The place a line reports for the first time, e.g.
	// "gfx_particle.tjs(1)[(function) flipUpdate]"; empty for everything else.
	std::string Observe(std::string const &line);

 private:
	std::set<std::string> m_Seen;
};
