#pragma once

#include <string>
#include <unordered_set>
#include <vector>

// Turns the semantic events emitted by neuro-assets/context_monitor.tjs into
// the single context message Neuro reads.
//
// The monitor emits one line per event, `[event] <type>\t<fields...>`, with
// free text always last so a fixed number of separators can be split off.
// Everything produced during one poll tick is coalesced into one message: that
// tick is the natural batching window and keeps a fast click-through from
// becoming a burst of separate context messages. Lines spoken out loud do not
// come this way: the voice hooks send them as they start.
struct ContextPayload {
	std::string message;
	// False marks something worth reacting to: a choice appearing or being
	// taken, or an unvoiced line she has not been given before, which she may
	// answer or read out. Mixed ticks are not silent -- the actionable part wins.
	bool silent = true;
	// The lines the message holds, by scene and number.
	std::vector<std::string> lines;

	bool Empty() const { return message.empty(); }
};

// The lines, by scene and number, that have already been handed over.
using ToldLines = std::unordered_set<std::string>;

ContextPayload BuildContextPayload(std::string const &monitorOutput,
                                   ToldLines &told);

// A line as context: the name, when one shows, and the text as the hooks report
// it.
std::string DescribeDialogue(std::string const &name, std::string const &text);

// The same line as speech takes it. The speaker is never empty; the words may
// be.
struct SpokenLine {
	std::string speaker;
	std::string text;
};
SpokenLine DescribeSpokenLine(std::string const &name, std::string const &text);

// Whether a string shows the reader anything at all.
//
// A speaker name is treated as absent when it is not, which is what this
// answers: the scenario writes some names as an ideographic space, and the game
// draws the name plate only when there is something to draw, so those lines
// look nameless on screen. Testing for an empty string alone puts a colon in
// front of narration.
bool HasVisibleCharacters(std::string const &text);
