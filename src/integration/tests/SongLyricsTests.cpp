#include "SongLyrics.h"

#include "TestMain.h"

void RunSongLyricsTests() {
	char const *const kSample =
	    "# header\n"
	    "1000\t2000\t1\tjp1\ten1\n"
	    "2200\t3500\t1\tjp2\ten2\n"
	    "4000\t5000\t2\tjp3\ten3\n";
	std::string const note = "\xE2\x99\xAA ";
	std::string const transNote = "\xE2\x99\xAB ";

	// Stanza grouping (default): header once on the first chunk, note on each
	// line.
	SongLyrics lyrics;
	lyrics.LoadTrack("op", kSample);
	lyrics.AddAlias("op_short", "op");
	CHECK(lyrics.TrackCount() == 1);
	CHECK(lyrics.HasTrack("op"));
	CHECK(lyrics.HasTrack("OP_SHORT"));
	CHECK(lyrics.HasTrack("op_en"));
	CHECK(!lyrics.HasTrack("bgm01"));

	CHECK(lyrics.AdvanceTrack("op", 500, true, false).empty());
	CHECK(lyrics.AdvanceTrack("op", 1000, true, false) ==
	      "Lyrics:\n" + note + "en1\n" + note + "en2");
	// Second line in the same stanza does not fire separately.
	CHECK(lyrics.AdvanceTrack("op", 2500, true, false).empty());
	// Subsequent chunks omit the "Lyrics:" header.
	CHECK(lyrics.AdvanceTrack("op", 4000, true, false) == note + "en3");
	CHECK(lyrics.AdvanceTrack("op", 4500, true, false).empty());

	// Line grouping emits each line at its own start timestamp.
	SongLyrics byLine;
	byLine.LoadTrack("op", kSample);
	byLine.Configure({true, LyricsLanguage::English, LyricsGrouping::Lines});
	CHECK(byLine.AdvanceTrack("op", 1000, true, false) ==
	      "Lyrics:\n" + note + "en1");
	CHECK(byLine.AdvanceTrack("op", 2200, true, false) == note + "en2");
	CHECK(byLine.AdvanceTrack("op", 4000, true, false) == note + "en3");

	// Languages: Japanese and Both (stacked two lines per sung line).
	SongLyrics jp;
	jp.LoadTrack("op", kSample);
	jp.Configure({true, LyricsLanguage::Japanese, LyricsGrouping::Stanzas});
	CHECK(jp.AdvanceTrack("op", 1000, true, false) ==
	      "Lyrics:\n" + note + "jp1\n" + note + "jp2");

	SongLyrics both;
	both.LoadTrack("op", kSample);
	both.Configure({true, LyricsLanguage::Both, LyricsGrouping::Stanzas});
	CHECK(both.AdvanceTrack("op", 1000, true, false) ==
	      "Lyrics:\n" + note + "jp1\n" + transNote + "en1\n\n" + note + "jp2\n" +
	          transNote + "en2");
	CHECK(both.AdvanceTrack("op", 4000, true, false) ==
	      note + "jp3\n" + transNote + "en3");

	// Restart / loop replays from start and re-emits the "Lyrics:" header once.
	CHECK(byLine.AdvanceTrack("op", 100, true, false).empty());
	CHECK(byLine.AdvanceTrack("op", 1000, true, false) ==
	      "Lyrics:\n" + note + "en1");

	// Joining mid-song skips stanzas that already ended, rather than dumping all.
	SongLyrics late;
	late.LoadTrack("op", kSample);
	CHECK(late.AdvanceTrack("op", 4100, true, false) ==
	      "Lyrics:\n" + note + "en3");

	// Not listening advances past finished units silently.
	SongLyrics away;
	away.LoadTrack("op", kSample);
	CHECK(away.AdvanceTrack("op", 1200, false, false).empty());
	CHECK(away.AdvanceTrack("op", 3800, false, false).empty());
	CHECK(away.AdvanceTrack("op", 4000, true, false) ==
	      "Lyrics:\n" + note + "en3");

	// Switching grouping mid-song continues from the next unstarted unit.
	SongLyrics midSwitch;
	midSwitch.LoadTrack("op", kSample);
	CHECK(midSwitch.AdvanceTrack("op", 1000, true, false) ==
	      "Lyrics:\n" + note + "en1\n" + note + "en2");
	midSwitch.Configure({true, LyricsLanguage::English, LyricsGrouping::Lines});
	CHECK(midSwitch.AdvanceTrack("op", 2200, true, false) == note + "en2");

	// Monitor observation gates NeedsPosition to tracks with loaded lyrics.
	SongLyrics monitored;
	monitored.LoadTrack("op", kSample);
	monitored.AddAlias("op_short", "op");
	monitored.ObserveMonitor("[bgm] BGM01\n[bgm_playing] 1\n");
	CHECK(!monitored.NeedsPosition());
	monitored.ObserveMonitor("[bgm] op_short\n[bgm_playing] 1\n");
	CHECK(monitored.NeedsPosition());
	CHECK(monitored.Advance(1000, true) ==
	      "Lyrics:\n" + note + "en1\n" + note + "en2");
	monitored.ObserveMonitor("[skip] 1\n");
	CHECK(monitored.NeedsPosition());
	monitored.ObserveMonitor("[skip] 3\n");
	CHECK(!monitored.NeedsPosition());
	monitored.ObserveMonitor("[skip] 0\n[bgm_playing] 0\n");
	CHECK(!monitored.NeedsPosition());
	monitored.ObserveMonitor("[movie_file] op_en\n");
	CHECK(monitored.NeedsPosition());
	CHECK(monitored.Advance(1000, true) ==
	      "Lyrics:\n" + note + "en1\n" + note + "en2");
	monitored.ObserveMonitor("[movie_file] \n");
	CHECK(!monitored.NeedsPosition());
}
