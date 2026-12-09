#include "VoiceDescriptions.h"

namespace {

// File names reach us in whatever case the scenario wrote them.
std::string Prefix(std::string const &file) {
	std::string prefix = file.substr(0, file.find('_'));
	for (char &c : prefix) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return prefix;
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
		std::string const prefix = Prefix(Trimmed(line.substr(0, first)));
		std::string const description = Trimmed(line.substr(second + 1));
		if (!prefix.empty() && !description.empty()) {
			m_Rows[prefix] = description;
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
			m_FirstLines[prefix] = key;
		}
	}
}

std::string VoiceDescriptions::Speaker(std::string const &file,
                                       std::string const &speaker,
                                       std::string const &lineKey) {
	std::string const prefix = Prefix(file);
	auto const row = m_Rows.find(prefix);
	if (row == m_Rows.end()) {
		return speaker;
	}
	bool const fresh = m_Told.insert(prefix).second;
	auto const first = m_FirstLines.find(prefix);
	bool const storyFirst = first != m_FirstLines.end() && !lineKey.empty() &&
	                        first->second == lineKey;
	if (!fresh && !storyFirst) {
		return speaker;
	}
	return speaker + " (" + row->second + ")";
}
