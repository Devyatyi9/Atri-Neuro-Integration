#pragma once

#include <cstddef>
#include <map>
#include <set>
#include <string>

// Tags a speaker's name with what the voice sounds like, which Neuro cannot
// hear for herself.
//
// The words come from a table, one row per voice. A voice file is named after
// its speaker: the part before the first '_'.
class VoiceDescriptions {
 public:
	// Rows as "prefix<TAB>character<TAB>description", one per line. Lines
	// starting with '#' and blank lines are skipped, and so are rows without a
	// description. The character column is for whoever edits the table.
	// Replaces whatever was loaded.
	void LoadTable(std::string const &text);

	// Rows as "prefix<TAB>line key": the lines where a voice is described again.
	// A prefix may have several rows.
	void LoadFirstLines(std::string const &text);

	// The speaker for a line voiced by this file, followed by the description
	// when the line is one of the voice's listed lines or the voice has not been
	// described yet in this run, whatever name it comes under. A name that
	// changes later, as when a stranger is introduced, is not tagged again.
	// `lineKey` names the line the way the scene player does.
	std::string Speaker(std::string const &file,
	                    std::string const &speaker,
	                    std::string const &lineKey);

	size_t RowCount() const { return m_Rows.size(); }

 private:
	std::map<std::string, std::string> m_Rows;
	std::set<std::string> m_FirstLines;
	std::set<std::string> m_Told;
};
