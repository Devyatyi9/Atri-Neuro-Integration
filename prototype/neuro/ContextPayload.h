#pragma once

#include <string>
#include <unordered_set>
#include <vector>

// Turns the semantic events emitted by neuro-assets/context_monitor.tjs into
// what Neuro is told.
//
// The monitor emits one line per event, `[event] <type>\t<fields...>`, with
// free text always last so a fixed number of separators can be split off.
// Events of one poll tick that travel as context are coalesced into one
// message: that tick is the natural batching window and keeps a fast
// click-through from becoming a burst of separate context messages. A line
// spoken out loud travels on its own, as speech.
struct ContextPayload {
	// The context message, or the words of a spoken line.
	std::string message;
	// False marks something worth reacting to: a choice appearing or being
	// taken, or an unvoiced line she has not been given before, which she may
	// answer or read out. Mixed ticks are not silent -- the actionable part wins.
	bool silent = true;
	// A line being spoken out loud; the two fields below are only for these.
	bool spoken = false;
	std::string speaker;
	int durationMs = 0;

	bool Empty() const { return message.empty(); }
};

// The lines, by scene and number, that have already been handed over.
using ToldLines = std::unordered_set<std::string>;

// In the order the events happened. With speech messages off, a spoken line
// goes as silent context.
std::vector<ContextPayload> BuildContextPayloads(
    std::string const &monitorOutput,
    ToldLines &told,
    bool speechMessages);

// A line to send as speech, from the name and the text as the monitor reports
// them. The speaker is never empty; the words may be.
ContextPayload DescribeSpokenLine(std::string const &name,
                                  std::string const &text,
                                  int durationMs);

// Whether a string shows the reader anything at all.
//
// A speaker name is treated as absent when it is not, which is what this
// answers: the scenario writes some names as an ideographic space, and the game
// draws the name plate only when there is something to draw, so those lines
// look nameless on screen. Testing for an empty string alone puts a colon in
// front of narration.
bool HasVisibleCharacters(std::string const &text);
