#include "AudioContext.h"

#include "TestMain.h"

void RunAudioContextTests() {
	AudioContext audio;
	audio.LoadTable(
	    "# file\treport\tname\tdescription\n"
	    "\n"
	    "BGM01\t\tThe Sunken City\t\n"
	    "bgm02\t\tHope's Light\ta gentle ray of hope through the depths\n"
	    "se171\tboth\t\train against the windows\n"
	    "se200\tstart\n"
	    "se300\toff\n"
	    "se400\tboth\t\ta door slamming\r\n");
	CHECK(audio.RowCount() == 6);

	// Nothing changed, nothing said.
	CHECK(audio.Describe("").empty());
	CHECK(audio.Describe("[line] 12\n[lang_text] \"x\"\n").empty());

	// A track without a description goes by its name, in brackets; the file
	// name's case does not matter.
	CHECK(audio.Describe("[bgm] BGM01\n[bgm_playing] 1\n") ==
	      "You hear music: [The Sunken City].");
	// Said once, not on every poll.
	CHECK(audio.Describe("[line] 13\n").empty());

	// A described one replaces it without a "stops" in between.
	CHECK(audio.Describe("[bgm] BGM02\n") ==
	      "You hear music: a gentle ray of hope through the depths.");
	CHECK(audio.Describe("[bgm_playing] 0\n") == "The music stops.");
	CHECK(audio.Describe("[bgm_playing] 1\n") ==
	      "You hear music: a gentle ray of hope through the depths.");
	CHECK(audio.Describe("[bgm] \n") == "The music stops.");

	// A track the table does not know is not said, and switching onto one from a
	// described track still announces that the previous music stopped.
	CHECK(audio.Describe("[bgm] BGM02\n[bgm_playing] 1\n") ==
	      "You hear music: a gentle ray of hope through the depths.");
	// Case changes alone do not re-announce the same track.
	CHECK(audio.Describe("[bgm] bgm02\n").empty());
	CHECK(audio.Describe("[bgm] ed_voonly\n") == "The music stops.");
	CHECK(audio.Describe("[bgm] \n").empty());

	// What starts while nobody listens is told once somebody does.
	AudioContext away;
	away.LoadTable("bgm01\t\t\ta calm theme\n");
	away.SetListening(false);
	CHECK(away.Describe("[bgm] BGM01\n[bgm_playing] 1\n").empty());
	away.SetListening(true);
	CHECK(away.Describe("") == "You hear music: a calm theme.");
	CHECK(away.Describe("").empty());

	// A description written as a sentence does not get a second period.
	AudioContext dotted;
	dotted.LoadTable("bgm01\t\t\ta calm theme.\n");
	CHECK(dotted.Describe("[bgm] BGM01\n[bgm_playing] 1\n") ==
	      "You hear music: a calm theme.");

	// Loops come as a set: what joined starts, what left stops.
	CHECK(audio.Describe("[loopse] se171,se200\n") ==
	      "You hear rain against the windows.\nYou hear [se200].");
	// "start" keeps the end quiet; "both" says it.
	CHECK(audio.Describe("[loopse] se999\n") ==
	      "You no longer hear rain against the windows.");
	CHECK(audio.Describe("[loopse] \n").empty());

	// A loop's end goes unsaid unless its row asks for it.
	AudioContext plain;
	plain.LoadTable("se500\t\t\tsteps on gravel\n");
	CHECK(plain.Describe("[loopse] se500\n") == "You hear steps on gravel.");
	CHECK(plain.Describe("[loopse] \n").empty());

	// One-shot effects: once per poll, "off" never, one without a row never.
	CHECK(audio.Describe("[event] se\tse400\n[event] se\tse400\n"
	                     "[event] se\tse300\n[event] se\tse012\n") ==
	      "You hear a door slamming.");

	// Plain click-skip (1 or 2) does not suppress sounds; real skip (>= 3) does.
	CHECK(audio.Describe("[skip] 1\n[event] se\tse400\n") ==
	      "You hear a door slamming.");
	CHECK(audio
	          .Describe("[skip] 3\n[bgm] BGM01\n[loopse] se171\n"
	                    "[event] se\tse012\n")
	          .empty());
	CHECK(audio.Describe("[loopse] \n[bgm] BGM02\n").empty());
	CHECK(audio.Describe("[skip] 0\n") ==
	      "You hear music: a gentle ray of hope through the depths.");

	// Music and sounds can be switched off apart.
	AudioContext musicOnly;
	musicOnly.SetKinds(true, false);
	CHECK(musicOnly.Describe("[bgm] BGM09\n[bgm_playing] 1\n[loopse] se171\n"
	                         "[event] se\tse671\n") ==
	      "You hear music: [BGM09].");
	AudioContext soundsOnly;
	soundsOnly.SetKinds(false, true);
	CHECK(soundsOnly.Describe("[bgm] BGM09\n[bgm_playing] 1\n[loopse] se171\n"
	                          "[event] se\tse671\n") ==
	      "You hear [se171].\nYou hear [se671].");
	CHECK(soundsOnly.Describe("[bgm_playing] 0\n").empty());

	// A video with a row is heard in place of the music; one without is not.
	AudioContext video;
	video.LoadTable(
	    "bgm01\t\t\ta calm theme\nsong\t\t\ta rock song\nop\t\t\t=song\n");
	video.Describe("[bgm] BGM01\n[bgm_playing] 1\n");
	CHECK(video.Describe("[movie_file] op_en\n[bgm_playing] 0\n") ==
	      "You hear music: a rock song.");
	CHECK(video.Describe("[movie_file] \n") == "The music stops.");
	CHECK(video.Describe("[movie_file] clip\n").empty());

	// With no table at all every sound goes by its file name.
	AudioContext bare;
	CHECK(bare.Describe("[bgm] BGM09\n[bgm_playing] 1\n[event] se\tse671\n") ==
	      "You hear music: [BGM09].\nYou hear [se671].");

	// Direct music lookup mirrors what Describe reports, without the period.
	CHECK(audio.DescribeMusic("BGM02", true, "") ==
	      "a gentle ray of hope through the depths");
	CHECK(audio.DescribeMusic("BGM01", true, "") == "[The Sunken City]");
	CHECK(audio.DescribeMusic("BGM02", false, "").empty());
	CHECK(audio.DescribeMusic("", true, "").empty());
	CHECK(audio.DescribeMusic("unknown_track", true, "").empty());
	CHECK(audio.DescribeMusic("se300", true, "").empty());
	CHECK(dotted.DescribeMusic("bgm01", true, "") == "a calm theme");
	CHECK(video.DescribeMusic("bgm01", true, "op_en") == "a rock song");
	CHECK(video.DescribeMusic("bgm01", true, "clip") == "a calm theme");
	CHECK(video.DescribeMusic("bgm01", false, "op_en") == "a rock song");
}
