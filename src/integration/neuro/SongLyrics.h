#pragma once

#include <map>
#include <string>
#include <vector>

enum class LyricsLanguage {
	English,
	Japanese,
	Both,
};

enum class LyricsGrouping {
	Stanzas,
	Lines,
};

struct SongLyricsSettings {
	bool enabled = true;
	LyricsLanguage language = LyricsLanguage::English;
	LyricsGrouping grouping = LyricsGrouping::Stanzas;
};

// Delivers timed song lyrics into context as playback advances.
//
// Each track is loaded from a tab-separated table (start_ms, end_ms, stanza,
// jp, en). Track state follows the context monitor's diff lines so position
// polling only runs while a track with lyrics is actually playing.
class SongLyrics {
 public:
	struct Line {
		int startMs = 0;
		int endMs = 0;
		int stanza = 0;
		std::string jp;
		std::string en;
	};

	void LoadTrack(std::string const &track, std::string const &tsvText);
	void AddAlias(std::string const &alias, std::string const &target);

	void Configure(SongLyricsSettings settings);
	SongLyricsSettings Settings() const { return m_Settings; }

	// Tracks which movie or BGM is active from context_monitor output.
	void ObserveMonitor(std::string const &monitorOutput);

	// True only while an active, non-skipped track has loaded lyrics and
	// delivery is enabled -- gates position polling on the main thread.
	bool NeedsPosition() const;
	bool HasTrack(std::string const &track) const;
	std::string ActiveTrack() const;
	size_t TrackCount() const { return m_Tracks.size(); }

	// Advances playback to `positionMs` for the active track and returns the
	// next due stanza or line, or empty when nothing is due.
	std::string Advance(int positionMs, bool listening);

	// Explicit track form for unit tests and callers without monitor diffs.
	std::string AdvanceTrack(std::string const &track,
	                         int positionMs,
	                         bool listening,
	                         bool skipping);

	void ResetPlayback();

 private:
	struct Unit {
		int startMs = 0;
		int endMs = 0;
		std::vector<Line const *> lines;
	};

	std::string ResolveTrack(std::string const &track) const;
	std::vector<Unit> BuildUnits(std::vector<Line> const &lines) const;
	std::string FormatUnit(Unit const &unit, bool includeHeader) const;

	SongLyricsSettings m_Settings;
	std::map<std::string, std::vector<Line>> m_Tracks;
	std::map<std::string, std::string> m_Aliases;

	// Last state seen from the monitor.
	std::string m_Music;
	std::string m_Movie;
	bool m_MusicPlaying = false;
	bool m_Skipping = false;

	// Delivery cursor for the track currently being followed.
	std::string m_CurrentTrack;
	size_t m_NextUnit = 0;
	int m_LastPosMs = -1;
	bool m_Synced = false;
	bool m_HeaderSent = false;
};
