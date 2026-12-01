#include "ContextPayload.h"

#include "TestMain.h"

#include <string>
#include <vector>

// The one message Neuro reads for a poll tick. What matters here is not that a
// line survives the trip -- it is what the trip is allowed to change: a record
// that splits in half, a paragraph flattened into a wall, a silent tick that
// should have asked for a decision.

namespace {

// A tick whose events are all expected to become one context message.
ContextPayload Context(std::string const &output) {
	ToldLines told;
	std::vector<ContextPayload> const payloads =
	    BuildContextPayloads(output, told, true);
	CHECK(payloads.size() <= 1);
	return payloads.empty() ? ContextPayload() : payloads.front();
}

void RunSpokenLineTests() {
	ToldLines told;

	// A line being spoken travels on its own, with what speech needs.
	std::vector<ContextPayload> spoken = BuildContextPayloads(
	    "[event] spoken\t3400\tb1*start#1\tAtri\t\"I'll be your leg!\"\n", told,
	    true);
	CHECK(spoken.size() == 1 && spoken[0].spoken);
	CHECK(spoken[0].speaker == "Atri");
	CHECK(spoken[0].message == "\"I'll be your leg!\"");
	CHECK(spoken[0].durationMs == 3400);

	// Speech needs a speaker, and a voiced line with no name plate has an
	// unknown one.
	spoken = BuildContextPayloads(
	    "[event] spoken\t10\t\t\xE3\x80\x80\tone\\ntwo\n", told, true);
	CHECK(spoken.size() == 1 && spoken[0].speaker == "???");
	CHECK(spoken[0].message == "one\ntwo");

	// It keeps its place between the context around it, which is not merged
	// across it.
	spoken = BuildContextPayloads(
	    "[event] dialogue\t0\ta#1\t\tBefore.\n"
	    "[event] spoken\t10\ta#2\tAtri\tAloud.\n"
	    "[event] dialogue\t0\ta#3\t\tAfter.\n",
	    told, true);
	CHECK(spoken.size() == 3);
	CHECK(spoken.size() == 3 && spoken[0].message == "Before." &&
	      spoken[1].spoken && spoken[2].message == "After.");

	// With speech messages off it is context she only watches.
	spoken = BuildContextPayloads("[event] spoken\t10\ta#4\tAtri\tAloud.\n", told,
	                              false);
	CHECK(spoken.size() == 1 && !spoken[0].spoken && spoken[0].silent);
	CHECK(spoken.size() == 1 && spoken[0].message == "Atri: Aloud.");

	// An unvoiced line is hers to answer once; read again, it is only recalled.
	std::string const line = "[event] dialogue\t0\tb2*start#7\t\tOnce.\n";
	spoken = BuildContextPayloads(line, told, true);
	CHECK(spoken.size() == 1 && !spoken[0].silent);
	spoken = BuildContextPayloads(line, told, true);
	CHECK(spoken.size() == 1 && spoken[0].silent);

	// A line the game cannot name is never taken for a repeat.
	std::string const unnamed = "[event] dialogue\t0\t\t\tAgain.\n";
	BuildContextPayloads(unnamed, told, true);
	spoken = BuildContextPayloads(unnamed, told, true);
	CHECK(spoken.size() == 1 && !spoken[0].silent);

	// Skipped past, and then it counts as handed over.
	spoken = BuildContextPayloads("[event] dialogue\t1\tb2*start#8\t\tFast.\n",
	                              told, true);
	CHECK(spoken.size() == 1 && spoken[0].silent);
	spoken = BuildContextPayloads("[event] dialogue\t0\tb2*start#8\t\tFast.\n",
	                              told, true);
	CHECK(spoken.size() == 1 && spoken[0].silent);
}

}  // namespace

void RunContextPayloadTests() {
	RunSpokenLineTests();

	// Nothing happened, so there is nothing to say. An empty message must not
	// become a context message: Neuro would be interrupted five times a second
	// with the news that the game is still there.
	CHECK(Context("").Empty());

	// Fields are tab-separated with the free text last, so text containing
	// anything except a tab stays in one piece.
	ContextPayload const line =
	    Context("[event] dialogue\t0\t\tAtri\t\"I'll be your leg!\"\n");
	CHECK(line.message == "Atri: \"I'll be your leg!\"");

	// A speaker-less line is narration and stands on its own, without a colon
	// hanging off the front of it.
	ContextPayload const narration = Context(
	    "[event] dialogue\t0\t\t\tCatherine grabs hold of Atri's hand.\n");
	CHECK(narration.message == "Catherine grabs hold of Atri's hand.");

	// The diary inserts are written in paragraphs, and the player sees them
	// that way. A break cannot travel raw -- one event is one line, so it would
	// end the record halfway and leave the rest looking like an event of its
	// own -- so it arrives escaped and is restored here.
	ContextPayload const diary = Context(
	    "[event] dialogue\t0\t\t\txx/xx/xx \\nI woke up.\\n\\nAn order.\n");
	CHECK(diary.message == "xx/xx/xx \nI woke up.\n\nAn order.");

	// A lone backslash is not an escape and must survive as itself.
	ContextPayload const backslash =
	    Context("[event] dialogue\t0\t\t\tone \\ two\n");
	CHECK(backslash.message == "one \\ two");

	// A choice is something that is actually asking for an answer.
	ContextPayload const choice =
	    Context("[event] choice_shown\tLet Atri go.\tTake care of Atri.\n");
	CHECK(choice.message ==
	      "A choice appeared: 1) Let Atri go. 2) Take care of Atri.");
	CHECK(!choice.silent);

	// Context from one tick becomes one message, in order. The actionable part
	// decides the whole tick: a choice that appeared alongside skipped dialogue
	// still has to be answered.
	ContextPayload const mixed = Context(
	    "[event] dialogue\t1\t\tAtri\t\"Umm, err...\"\n"
	    "[event] choice_shown\tLet Atri go.\tTake care of Atri.\n");
	CHECK(mixed.message ==
	      "Atri: \"Umm, err...\"\n"
	      "A choice appeared: 1) Let Atri go. 2) Take care of Atri.");
	CHECK(!mixed.silent);

	// The monitor emits far more than events -- every changed field goes down
	// the same pipe. Those are for the log, not for Neuro.
	CHECK(Context("[scenario] b102.ks\n[line] 1582\n[bgm] BGM09\n").Empty());

	// An event name this build does not know is dropped rather than forwarded
	// raw: the context is a curated surface, not a debug stream.
	CHECK(Context("[event] weather_changed\train\n").Empty());

	// An event with its text missing says nothing, and saying nothing is not
	// the same as saying "".
	CHECK(Context("[event] dialogue\t0\t\tAtri\t\n").Empty());

	// A speaker the reader cannot see is no speaker. The prologue writes some
	// names as an ideographic space, and the game draws no name plate for them,
	// so a colon in front of the line would be ours rather than the game's.
	ContextPayload const ideographic =
	    Context("[event] dialogue\t0\t\t\xE3\x80\x80\tThis world is sinking.\n");
	CHECK(ideographic.message == "This world is sinking.");

	// Several of them, mixed with ordinary spaces, still show nothing.
	ContextPayload const padded = Context(
	    "[event] dialogue\t0\t\t \xE3\x80\x80 \xE3\x80\x80\tStill nameless.\n");
	CHECK(padded.message == "Still nameless.");

	// A real name that merely starts with one keeps its colon: the question is
	// whether anything shows, not whether it starts with a space.
	// The literals are split because a hex escape in C++ swallows every hex
	// digit that follows it, and "A" is one.
	ContextPayload const paddedName = Context(
	    "[event] dialogue\t0\t\t\xE3\x80\x80"
	    "Atri\tI am here.\n");
	CHECK(paddedName.message ==
	      "\xE3\x80\x80"
	      "Atri: I am here.");
}

void RunVisibleCharacterTests() {
	CHECK(!HasVisibleCharacters(""));
	CHECK(!HasVisibleCharacters(" "));
	CHECK(!HasVisibleCharacters("\t\r\n"));
	CHECK(!HasVisibleCharacters("\xE3\x80\x80"));
	CHECK(!HasVisibleCharacters("\xE3\x80\x80\xE3\x80\x80"));
	CHECK(HasVisibleCharacters("A"));
	CHECK(HasVisibleCharacters(" A "));
	CHECK(
	    HasVisibleCharacters("\xE3\x80\x80"
	                         "A"));
	// A truncated sequence is not the ideographic space and must not be eaten
	// as one. Whatever it is, it is not nothing.
	CHECK(HasVisibleCharacters("\xE3\x80"));
}
