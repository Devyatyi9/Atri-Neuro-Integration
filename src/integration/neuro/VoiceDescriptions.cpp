#include "VoiceDescriptions.h"

#include <cstdlib>

namespace {

std::string Lowered(std::string text) {
	for (char &c : text) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return text;
}

// File names reach us in whatever case the scenario wrote them.
std::string Prefix(std::string const &file) {
	return Lowered(file.substr(0, file.find('_')));
}

// "prefix_scene" from "prefix_scene_number", or empty when absent.
std::string SceneKey(std::string const &file) {
	size_t const first = file.find('_');
	size_t const second =
	    first == std::string::npos ? first : file.find('_', first + 1);
	if (second == std::string::npos) {
		return {};
	}
	return Lowered(file.substr(0, second));
}

std::string Trimmed(std::string const &text) {
	size_t const begin = text.find_first_not_of(" \r");
	if (begin == std::string::npos) {
		return {};
	}
	return text.substr(begin, text.find_last_not_of(" \r") - begin + 1);
}

}  // namespace

void VoiceDescriptions::LoadTable(std::string const &text) {
	m_Rows.clear();
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos) {
			end = text.size();
		}
		std::string const line = Trimmed(text.substr(start, end - start));
		start = end + 1;
		if (line.empty() || line[0] == '#') {
			continue;
		}
		size_t const first = line.find('\t');
		size_t const second =
		    first == std::string::npos ? first : line.find('\t', first + 1);
		if (second == std::string::npos) {
			continue;
		}
		std::string const key = Lowered(Trimmed(line.substr(0, first)));
		std::string const description = Trimmed(line.substr(second + 1));
		if (!key.empty() && !description.empty()) {
			m_Rows[key] = description;
		}
	}
}

void VoiceDescriptions::LoadFirstLines(std::string const &text) {
	m_FirstLines.clear();
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos) {
			end = text.size();
		}
		std::string const line = Trimmed(text.substr(start, end - start));
		start = end + 1;
		size_t const tab = line.find('\t');
		if (line.empty() || line[0] == '#' || tab == std::string::npos) {
			continue;
		}
		std::string const prefix = Prefix(Trimmed(line.substr(0, tab)));
		std::string const key = Trimmed(line.substr(tab + 1));
		if (!prefix.empty() && !key.empty()) {
			std::string entry = prefix;
			entry += '\t';
			entry += key;
			m_FirstLines.insert(std::move(entry));
		}
	}
}

void VoiceDescriptions::LoadFlatLines(std::string const &text) {
	m_FlatRuns.clear();
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos) {
			end = text.size();
		}
		std::string const line = Trimmed(text.substr(start, end - start));
		start = end + 1;
		if (line.empty() || line[0] == '#') {
			continue;
		}
		size_t const first = line.find('\t');
		size_t const second =
		    first == std::string::npos ? first : line.find('\t', first + 1);
		size_t const third =
		    second == std::string::npos ? second : line.find('\t', second + 1);
		if (third == std::string::npos) {
			continue;
		}
		m_FlatRuns.push_back(
		    {Prefix(Trimmed(line.substr(0, first))),
		     Lowered(Trimmed(line.substr(first + 1, second - first - 1))),
		     static_cast<int>(std::strtol(line.c_str() + second + 1, nullptr, 10)),
		     static_cast<int>(std::strtol(line.c_str() + third + 1, nullptr, 10)),
		     line.find("\tquiet", third + 1) != std::string::npos});
	}
}

// A voice file is named "prefix_scene_number".
VoiceDescriptions::FlatRun const *VoiceDescriptions::FlatRunOf(
    std::string const &file,
    int &number) const {
	size_t const first = file.find('_');
	size_t const second =
	    first == std::string::npos ? first : file.find('_', first + 1);
	if (second == std::string::npos) {
		return nullptr;
	}
	std::string const prefix = Prefix(file);
	std::string const scene = Lowered(file.substr(first + 1, second - first - 1));
	number =
	    static_cast<int>(std::strtol(file.c_str() + second + 1, nullptr, 10));
	FlatRun const *found = nullptr;
	for (FlatRun const &run : m_FlatRuns) {
		if (run.prefix == prefix && run.scene == scene && number >= run.first &&
		    number <= run.last) {
			if (run.quiet) {
				return &run;
			}
			found = &run;
		}
	}
	return found;
}

// What to say of a voice on a flat line; empty between reminders.
std::string VoiceDescriptions::FlatTag(std::string const &prefix,
                                       std::string const &speaker,
                                       bool turning,
                                       bool quiet) {
	auto flat = m_Flat.find(prefix);
	if (flat != m_Flat.end() && flat->second.speaker != speaker) {
		m_Flat.erase(flat);
		flat = m_Flat.end();
	}
	if (flat == m_Flat.end()) {
		if (quiet) {
			return {};
		}
		m_Flat[prefix] = {speaker, 0};
		// Entered partway, as from a save, the voice is not turning; nor has a
		// speaker never heard in their usual voice anything to turn from.
		return turning && m_HeardNormal.count(prefix + "\t" + speaker) > 0
		           ? "voice turns emotionless"
		           : "emotionless voice";
	}
	if (++flat->second.lines < kReminderEvery || quiet) {
		return {};
	}
	flat->second.lines = 0;
	static char const *const kReminders[] = {"still emotionless",
	                                         "still in a flat voice",
	                                         "voice still without emotion"};
	return kReminders[m_Reminders++ % 3];
}

std::string VoiceDescriptions::Speaker(std::string const &file,
                                       std::string const &speaker,
                                       std::string const &lineKey) {
	std::string const prefix = Prefix(file);
	std::string tag;
	int number = 0;
	if (FlatRun const *const run = FlatRunOf(file, number)) {
		tag = FlatTag(prefix, speaker, number == run->first, run->quiet);
	} else {
		auto const flat = m_Flat.find(prefix);
		if (flat != m_Flat.end()) {
			if (flat->second.speaker == speaker) {
				tag = "voice back to normal";
			}
			m_Flat.erase(flat);
		}
		m_HeardNormal.insert(prefix + "\t" + speaker);
		std::string const sceneKey = SceneKey(file);
		auto row = sceneKey.empty() ? m_Rows.end() : m_Rows.find(sceneKey);
		if (row == m_Rows.end()) {
			row = m_Rows.find(prefix);
		}
		if (row != m_Rows.end()) {
			bool const fresh = m_Told.insert(row->first).second;
			bool const storyFirst =
			    !lineKey.empty() && m_FirstLines.count(prefix + "\t" + lineKey) > 0;
			if (fresh || storyFirst) {
				tag += (tag.empty() ? "" : ": ") + row->second;
			}
		}
	}
	return tag.empty() ? speaker : speaker + " (" + tag + ")";
}

std::string VoiceDescriptions::ReplayedSpeaker(
    std::string const &file,
    std::string const &speaker) const {
	if (speaker.empty()) {
		return speaker;
	}
	int number = 0;
	FlatRun const *const run = FlatRunOf(file, number);
	if (run != nullptr && !run->quiet) {
		return speaker + " (emotionless voice)";
	}
	return speaker;
}
