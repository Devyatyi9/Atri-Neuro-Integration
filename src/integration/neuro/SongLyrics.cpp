#include "SongLyrics.h"

#include <cstdlib>
#include <vector>

namespace {

std::string Lowered(std::string text) {
	for (char &c : text) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return text;
}

std::string Trimmed(std::string const &text) {
	size_t begin = 0;
	size_t end = text.size();
	while (begin < end && (text[begin] == ' ' || text[begin] == '\r')) {
		++begin;
	}
	while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\r')) {
		--end;
	}
	return text.substr(begin, end - begin);
}

std::vector<std::string> Split(std::string const &text, char separator) {
	std::vector<std::string> parts;
	size_t start = 0;
	for (;;) {
		size_t const end = text.find(separator, start);
		parts.push_back(text.substr(start, end - start));
		if (end == std::string::npos) {
			break;
		}
		start = end + 1;
	}
	return parts;
}

// Strip language suffix from movie filenames (e.g. "op_en" -> "op").
std::string WithoutLanguage(std::string const &name) {
	for (char const *suffix : {"_en", "_cn", "_tw"}) {
		if (name.size() > 3 && name.compare(name.size() - 3, 3, suffix) == 0) {
			return name.substr(0, name.size() - 3);
		}
	}
	return name;
}

bool StartsWith(std::string const &text, char const *prefix, size_t length) {
	return text.compare(0, length, prefix) == 0;
}

// Backward movement larger than this counts as a restart or loop rather than
// timer jitter between two polls.
constexpr int kRestartThresholdMs = 1500;

}  // namespace

void SongLyrics::LoadTrack(std::string const &track,
                           std::string const &tsvText) {
	std::string const key = Lowered(Trimmed(track));
	if (key.empty()) {
		return;
	}
	std::vector<Line> lines;
	for (std::string const &raw : Split(tsvText, '\n')) {
		std::string const trimmed = Trimmed(raw);
		if (trimmed.empty() || trimmed[0] == '#') {
			continue;
		}
		std::vector<std::string> const fields = Split(trimmed, '\t');
		if (fields.size() < 5) {
			continue;
		}
		Line entry;
		entry.startMs =
		    static_cast<int>(std::strtol(fields[0].c_str(), nullptr, 10));
		entry.endMs = static_cast<int>(std::strtol(fields[1].c_str(), nullptr, 10));
		entry.stanza =
		    static_cast<int>(std::strtol(fields[2].c_str(), nullptr, 10));
		entry.jp = Trimmed(fields[3]);
		entry.en = Trimmed(fields[4]);
		if (entry.endMs < entry.startMs) {
			entry.endMs = entry.startMs;
		}
		if (entry.jp.empty() && entry.en.empty()) {
			continue;
		}
		lines.push_back(entry);
	}
	if (lines.empty()) {
		m_Tracks.erase(key);
		return;
	}
	m_Tracks[key] = lines;
}

void SongLyrics::AddAlias(std::string const &alias, std::string const &target) {
	std::string const from = Lowered(Trimmed(alias));
	std::string const to = Lowered(Trimmed(target));
	if (!from.empty() && !to.empty()) {
		m_Aliases[from] = to;
	}
}

void SongLyrics::Configure(SongLyricsSettings settings) {
	bool const groupingChanged = settings.grouping != m_Settings.grouping;
	bool const turnedOn = settings.enabled && !m_Settings.enabled;
	m_Settings = settings;

	if (turnedOn) {
		m_NextUnit = 0;
		m_Synced = false;
		return;
	}
	if (groupingChanged && !m_CurrentTrack.empty() && m_LastPosMs >= 0) {
		auto const found = m_Tracks.find(m_CurrentTrack);
		if (found != m_Tracks.end()) {
			std::vector<Unit> const units = BuildUnits(found->second);
			m_NextUnit = 0;
			while (m_NextUnit < units.size() &&
			       units[m_NextUnit].startMs <= m_LastPosMs) {
				++m_NextUnit;
			}
		}
	}
}

void SongLyrics::ObserveMonitor(std::string const &monitorOutput) {
	for (std::string const &line : Split(monitorOutput, '\n')) {
		if (StartsWith(line, "[bgm] ", 6)) {
			m_Music = Trimmed(line.substr(6));
		} else if (line == "[bgm]") {
			m_Music.clear();
		} else if (StartsWith(line, "[bgm_playing] ", 14)) {
			m_MusicPlaying = std::strtol(line.c_str() + 14, nullptr, 10) != 0;
		} else if (StartsWith(line, "[movie_file]", 12)) {
			m_Movie = WithoutLanguage(Lowered(Trimmed(line.substr(12))));
		} else if (StartsWith(line, "[skip] ", 7)) {
			m_Skipping = std::strtol(line.c_str() + 7, nullptr, 10) != 0;
		}
	}
	std::string const active = ResolveTrack(ActiveTrack());
	if (active != m_CurrentTrack) {
		m_CurrentTrack = active;
		m_NextUnit = 0;
		m_LastPosMs = -1;
		m_Synced = false;
		m_HeaderSent = false;
	}
}

std::string SongLyrics::ResolveTrack(std::string const &track) const {
	std::string key = WithoutLanguage(Lowered(Trimmed(track)));
	auto const alias = m_Aliases.find(key);
	if (alias != m_Aliases.end()) {
		key = alias->second;
	}
	return m_Tracks.find(key) != m_Tracks.end() ? key : std::string();
}

bool SongLyrics::HasTrack(std::string const &track) const {
	return !ResolveTrack(track).empty();
}

std::string SongLyrics::ActiveTrack() const {
	if (!m_Movie.empty() && HasTrack(m_Movie)) {
		return m_Movie;
	}
	if (m_MusicPlaying && HasTrack(m_Music)) {
		return m_Music;
	}
	return std::string();
}

bool SongLyrics::NeedsPosition() const {
	return m_Settings.enabled && !m_Skipping && !ActiveTrack().empty();
}

void SongLyrics::ResetPlayback() {
	m_CurrentTrack.clear();
	m_NextUnit = 0;
	m_LastPosMs = -1;
	m_Synced = false;
	m_HeaderSent = false;
}

std::vector<SongLyrics::Unit> SongLyrics::BuildUnits(
    std::vector<Line> const &lines) const {
	std::vector<Unit> units;
	for (Line const &line : lines) {
		if (m_Settings.grouping == LyricsGrouping::Stanzas && !units.empty() &&
		    !units.back().lines.empty() &&
		    units.back().lines.back()->stanza == line.stanza) {
			units.back().endMs = line.endMs;
			units.back().lines.push_back(&line);
		} else {
			Unit unit;
			unit.startMs = line.startMs;
			unit.endMs = line.endMs;
			unit.lines.push_back(&line);
			units.push_back(unit);
		}
	}
	return units;
}

std::string SongLyrics::FormatUnit(Unit const &unit, bool includeHeader) const {
	std::string out;
	if (includeHeader) {
		out = "Lyrics:\n";
	}
	bool const both = m_Settings.language == LyricsLanguage::Both;
	// UTF-8 eighth notes (U+266A, U+266B) written as bytes so MSVC without
	// /utf-8 does not reinterpret them through the host ANSI code page.
	char const *const kNote = "\xE2\x99\xAA ";
	char const *const kTransNote = "\xE2\x99\xAB ";
	for (size_t i = 0; i < unit.lines.size(); ++i) {
		Line const *line = unit.lines[i];
		if (i > 0) {
			out += both ? "\n\n" : "\n";
		}
		out += kNote;
		switch (m_Settings.language) {
			case LyricsLanguage::English:
				out += !line->en.empty() ? line->en : line->jp;
				break;
			case LyricsLanguage::Japanese:
				out += !line->jp.empty() ? line->jp : line->en;
				break;
			case LyricsLanguage::Both:
				if (!line->jp.empty() && !line->en.empty()) {
					out += line->jp + "\n" + kTransNote + line->en;
				} else {
					out += !line->en.empty() ? line->en : line->jp;
				}
				break;
		}
	}
	return out;
}

std::string SongLyrics::Advance(int positionMs, bool listening) {
	return AdvanceTrack(ActiveTrack(), positionMs, listening, m_Skipping);
}

std::string SongLyrics::AdvanceTrack(std::string const &track,
                                     int positionMs,
                                     bool listening,
                                     bool skipping) {
	std::string const resolved = ResolveTrack(track);
	if (resolved != m_CurrentTrack) {
		m_CurrentTrack = resolved;
		m_NextUnit = 0;
		m_LastPosMs = -1;
		m_Synced = false;
		m_HeaderSent = false;
	}
	if (resolved.empty() || !m_Settings.enabled || skipping || positionMs < 0) {
		return std::string();
	}

	auto const found = m_Tracks.find(resolved);
	if (found == m_Tracks.end()) {
		return std::string();
	}
	std::vector<Unit> const units = BuildUnits(found->second);

	if (m_LastPosMs >= 0 && positionMs + kRestartThresholdMs < m_LastPosMs) {
		m_NextUnit = 0;
		m_HeaderSent = false;
	}
	if (!m_Synced) {
		m_Synced = true;
		while (m_NextUnit < units.size() && units[m_NextUnit].endMs < positionMs) {
			++m_NextUnit;
		}
	}
	m_LastPosMs = positionMs;

	if (!listening) {
		while (m_NextUnit < units.size() && units[m_NextUnit].endMs < positionMs) {
			++m_NextUnit;
		}
		return std::string();
	}

	// Skip units already finished before this poll so a stall or seek never
	// dumps old stanzas at once.
	while (m_NextUnit < units.size() && units[m_NextUnit].endMs < positionMs) {
		++m_NextUnit;
	}
	if (m_NextUnit < units.size() && positionMs >= units[m_NextUnit].startMs) {
		std::string const text = FormatUnit(units[m_NextUnit], !m_HeaderSent);
		m_HeaderSent = true;
		++m_NextUnit;
		return text;
	}
	return std::string();
}
