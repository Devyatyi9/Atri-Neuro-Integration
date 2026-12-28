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

	// A scene-specific row ("prefix_scene") overrides the general prefix and is
	// tracked on its own so a later-age voice still gets described.
	VoiceDescriptions aged;
	aged.LoadTable(
	    "min\tMinamo\ta soft girl's voice\n"
	    "min_b701\tMinamo (elderly)\ta soft elderly woman's voice\n");
	aged.LoadFirstLines("min\tb701.ks*start#14\n");
	CHECK(aged.Speaker("MIN_b101_001", "Minamo", "") ==
	      "Minamo (a soft girl's voice)");
	CHECK(aged.Speaker("MIN_b701_001", "Minamo", "b701.ks*start#14") ==
	      "Minamo (a soft elderly woman's voice)");
	CHECK(aged.Speaker("MIN_b701_002", "Minamo", "") == "Minamo");
	CHECK(aged.Speaker("MIN_b701_001", "Minamo", "b701.ks*start#14") ==
	      "Minamo (a soft elderly woman's voice)");

	VoiceDescriptions flat;
	flat.LoadTable("atr\tAtri\ta bright voice\n");
	flat.LoadFlatLines(
	    "# prefix\tscene\tfirst\tlast\n"
	    "atr\tb402\t3\t18\r\n"
	    "atr\tb601\t3\t23\n"
	    "bad\tb601\n");
	// Flat from the first line heard: the description waits.
	CHECK(flat.Speaker("ATR_b402_003", "Atri", "") == "Atri (emotionless voice)");
	for (int i = 0; i < 8; ++i) {
		CHECK(flat.Speaker("atr_b402_004", "Atri", "") == "Atri");
	}
	CHECK(flat.Speaker("atr_b402_010", "Atri", "") == "Atri (still emotionless)");
	// Another voice does not touch the run.
	CHECK(flat.Speaker("min_b402_001", "Minamo", "") == "Minamo");
	CHECK(flat.Speaker("atr_b402_019", "Atri", "") ==
	      "Atri (voice back to normal: a bright voice)");
	CHECK(flat.Speaker("atr_b402_020", "Atri", "") == "Atri");
	CHECK(flat.Speaker("atr_b601_003", "Atri", "") ==
	      "Atri (voice turns emotionless)");
	CHECK(flat.Speaker("atr_b601_024", "Atri", "") ==
	      "Atri (voice back to normal)");
	// Entered partway through a run.
	CHECK(flat.Speaker("atr_b601_010", "Atri", "") == "Atri (emotionless voice)");

	VoiceDescriptions quiet;
	quiet.LoadFlatLines(
	    "atr\tb403\t30\t39\n"
	    "atr\tb403\t31\t31\tquiet\n"
	    "atr\tb403\t36\t36\tquiet\r\n");
	// A quiet line says nothing, even as the first one heard.
	CHECK(quiet.Speaker("atr_b403_031", "Atri", "") == "Atri");
	CHECK(quiet.Speaker("atr_b403_030", "Atri", "") ==
	      "Atri (emotionless voice)");
	for (int i = 0; i < 8; ++i) {
		CHECK(quiet.Speaker("atr_b403_032", "Atri", "") == "Atri");
	}
	// The reminder due here waits for the next line.
	CHECK(quiet.Speaker("atr_b403_036", "Atri", "") == "Atri");
	CHECK(quiet.Speaker("atr_b403_037", "Atri", "") ==
	      "Atri (still emotionless)");

	// A different speaker name for the same voice prefix (flashback/dream)
	// starts its own flat state and does not leak "voice back to normal".
	VoiceDescriptions flashback;
	flashback.LoadTable("atr\tAtri\ta bright voice\n");
	flashback.LoadFlatLines(
	    "atr\tb202\t35\t41\n"
	    "atr\tb202\t40\t41\tquiet\n"
	    "atr\tb207\t90\t114\n"
	    "atr\tb301\t1\t25\n"
	    "atr\tb301\t1\t1\tquiet\n");
	CHECK(flashback.Speaker("atr_b202_034", "Atri", "") ==
	      "Atri (a bright voice)");
	CHECK(flashback.Speaker("atr_b202_035", "???", "") ==
	      "??? (emotionless voice)");
	CHECK(flashback.Speaker("atr_b202_041", "???", "") == "???");
	CHECK(flashback.Speaker("atr_b202_042", "Atri", "") == "Atri");
	// Flat Atri in b207 -> quiet Girl in b301 -> Girl starts fresh -> normal Atri
	// in b302 has no stale "voice back to normal".
	CHECK(flashback.Speaker("atr_b207_090", "Atri", "") ==
	      "Atri (voice turns emotionless)");
	CHECK(flashback.Speaker("atr_b301_001", "Girl", "") == "Girl");
	CHECK(flashback.Speaker("atr_b301_002", "Girl", "") ==
	      "Girl (emotionless voice)");
	CHECK(flashback.Speaker("atr_b302_001", "Atri", "") == "Atri");

	// Resetting flat state (e.g. loading an earlier save or returning to title)
	// drops the active run without forgetting voices already heard.
	CHECK(flashback.Speaker("atr_b207_090", "Atri", "") ==
	      "Atri (voice turns emotionless)");
	flashback.ResetFlat();
	CHECK(flashback.Speaker("atr_b101_001", "Atri", "") == "Atri");
	CHECK(flashback.Speaker("atr_b207_090", "Atri", "") ==
	      "Atri (voice turns emotionless)");

	// Replayed lines (voice collection, backlog, quick replay) report non-quiet
	// flat lines without changing the story's flat/heard/told state.
	VoiceDescriptions replay;
	replay.LoadTable("atr\tAtri\ta bright voice\n");
	replay.LoadFlatLines(
	    "atr\tb402\t3\t18\n"
	    "atr\tb402\t5\t5\tquiet\n");
	CHECK(replay.ReplayedSpeaker("atr_b402_003", "Atri") ==
	      "Atri (emotionless voice)");
	CHECK(replay.ReplayedSpeaker("atr_b402_004", "Atri") ==
	      "Atri (emotionless voice)");
	CHECK(replay.ReplayedSpeaker("atr_b402_005", "Atri") == "Atri");
	CHECK(replay.ReplayedSpeaker("atr_b101_001", "Atri") == "Atri");
	CHECK(replay.ReplayedSpeaker("atr_b402_003", "") == "");
	// Story state is untouched: first story line still describes the voice and
	// does not emit a spurious "voice back to normal".
	CHECK(replay.Speaker("atr_b101_001", "Atri", "") == "Atri (a bright voice)");
	CHECK(replay.Speaker("atr_b402_003", "Atri", "") ==
	      "Atri (voice turns emotionless)");
}
