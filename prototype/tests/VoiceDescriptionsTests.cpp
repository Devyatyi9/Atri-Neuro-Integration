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
	voices.LoadFirstLines(
	    "# prefix\tline\n"
	    "CAT\tb101.ks*start#34\r\n"
	    "atr\tb101.ks*start#234\n"
	    "atr\tb999.ks*start#1\n"
	    "bad\n");

	// Once per voice; the file name's case does not matter.
	CHECK(voices.Speaker("atr_b101_001", "Atri", "") == "Atri (a bright voice)");
	CHECK(voices.Speaker("ATR_b101_002", "Atri", "") == "Atri");

	// A new name for the same voice is not tagged again...
	CHECK(voices.Speaker("cat_b101_001", "???", "b101.ks*start#34") ==
	      "??? (a low voice)");
	CHECK(voices.Speaker("cat_b101_002", "Catherine", "b101.ks*start#36") ==
	      "Catherine");
	// ...but the line where the story first has the voice is, however often
	// it is reached.
	CHECK(voices.Speaker("cat_b101_001", "???", "b101.ks*start#34") ==
	      "??? (a low voice)");
	CHECK(voices.Speaker("atr_b101_001", "Atri", "b101.ks*start#234") ==
	      "Atri (a bright voice)");
	CHECK(voices.Speaker("atr_b101_003", "Atri", "b101.ks*start#300") == "Atri");
	// A voice may list several lines.
	CHECK(voices.Speaker("atr_b999_001", "???", "b999.ks*start#1") ==
	      "??? (a bright voice)");

	// Nothing written for the voice, or no file to tell it by.
	CHECK(voices.Speaker("min_b101_001", "Minamo", "") == "Minamo");
	CHECK(voices.Speaker("", "Someone", "") == "Someone");
}
