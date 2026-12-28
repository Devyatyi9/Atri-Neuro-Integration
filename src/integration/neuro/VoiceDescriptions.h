#pragma once

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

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

	// Rows as "prefix<TAB>scene<TAB>first<TAB>last": runs of voice files, by the
	// number in their names, that are spoken without emotion. A row with a fifth
	// column "quiet" names lines of such a run that take no tag, where it would
	// clash with the moment; the tag then comes on a later line.
	void LoadFlatLines(std::string const &text);

	// The speaker for a line voiced by this file, followed by the description
	// when the line is one of the voice's listed lines or the voice has not been
	// described yet in this run, whatever name it comes under. A name that
	// changes later, as when a stranger is introduced, is not tagged again.
	// `lineKey` names the line the way the scene player does.
	//
	// A voice turning flat or back is tagged on the line where it happens, and
	// a long flat run is tagged again every few lines. The description waits for
	// a line in the usual voice.
	std::string Speaker(std::string const &file,
	                    std::string const &speaker,
	                    std::string const &lineKey);

	// Stateless tag for replayed lines (voice collection, backlog, quick replay):
	// marks non-quiet flat lines without touching story tracking state.
	std::string ReplayedSpeaker(std::string const &file,
	                            std::string const &speaker) const;

	// Clears any active emotionless-voice run (e.g. on save load or returning to
	// the title) without forgetting which voices Neuro has already heard.
	void ResetFlat() { m_Flat.clear(); }

	size_t RowCount() const { return m_Rows.size(); }

 private:
	struct FlatRun {
		std::string prefix;
		std::string scene;
		int first;
		int last;
		bool quiet;
	};

	struct FlatState {
		std::string speaker;
		int lines = 0;
	};

	// Flat lines of a voice between two reminders that it is still flat.
	static int const kReminderEvery = 9;

	// The run holding this file (writing its parsed line number), or the row
	// that keeps it quiet.
	FlatRun const *FlatRunOf(std::string const &file, int &number) const;
	std::string FlatTag(std::string const &prefix,
	                    std::string const &speaker,
	                    bool turning,
	                    bool quiet);

	std::map<std::string, std::string> m_Rows;
	std::set<std::string> m_FirstLines;
	std::set<std::string> m_Told;
	std::set<std::string> m_HeardNormal;
	std::vector<FlatRun> m_FlatRuns;
	// Voices last reported as flat, keyed by prefix and isolated by speaker.
	std::map<std::string, FlatState> m_Flat;
	size_t m_Reminders = 0;
};
