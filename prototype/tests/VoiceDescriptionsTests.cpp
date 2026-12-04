#include "VoiceDescriptions.h"

#include "TestMain.h"

void RunVoiceDescriptionsTests() {
	VoiceDescriptions voices;
	voices.LoadTable(
	    "# prefix\tcharacter\tdescription\n"
	    "\n"
	    "ATR\tAtri\ta bright voice\r\n"
	    "cat\t\ta low voice\n"
	    "min\tMinamo\t\n"
	    "ryu\n");
	CHECK(voices.RowCount() == 2);

	// The first time only; the file name's case does not matter.
	CHECK(voices.Speaker("atr_b101_001", "Atri") == "Atri (a bright voice)");
	CHECK(voices.Speaker("ATR_b101_002", "Atri") == "Atri");

	// A new name for the same voice is tagged again.
	CHECK(voices.Speaker("cat_b101_001", "???") == "??? (a low voice)");
	CHECK(voices.Speaker("cat_b101_002", "Catherine") ==
	      "Catherine (a low voice)");
	CHECK(voices.Speaker("cat_b101_003", "???") == "???");

	// Nothing written for the voice, or no file to tell it by.
	CHECK(voices.Speaker("min_b101_001", "Minamo") == "Minamo");
	CHECK(voices.Speaker("", "Someone") == "Someone");
}
