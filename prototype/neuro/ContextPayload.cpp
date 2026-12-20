#include "ContextPayload.h"

#include <cstddef>
#include <string>
#include <vector>

namespace {

constexpr char kEventPrefix[] = "[event] ";
constexpr size_t kEventPrefixLength = sizeof(kEventPrefix) - 1;

std::vector<std::string> SplitFields(std::string const &line) {
	std::vector<std::string> fields;
	size_t start = 0;
	while (true) {
		size_t const separator = line.find('\t', start);
		if (separator == std::string::npos) {
			fields.push_back(line.substr(start));
			break;
		}
		fields.push_back(line.substr(start, separator - start));
		start = separator + 1;
	}
	return fields;
}

// Line breaks arrive escaped and are put back here.
//
// A dialogue event is one line with tab-separated fields, so a break carried
// raw would end the record halfway through a sentence and leave the rest
// looking like an event of its own. The diary inserts are written in
// paragraphs, and that shape is part of what the player reads, so it is worth
// carrying rather than flattening.
std::string RestoreBreaks(std::string const &text) {
	std::string restored;
	restored.reserve(text.size());
	for (size_t index = 0; index < text.size(); ++index) {
		if (text[index] == '\\' && index + 1 < text.size() &&
		    text[index + 1] == 'n') {
			restored += '\n';
			++index;
			continue;
		}
		restored += text[index];
	}
	return restored;
}

// Events next to each other become one message.
void AppendContext(ContextPayload &payload,
                   std::string const &description,
                   bool silent) {
	if (description.empty()) {
		return;
	}
	if (!payload.message.empty()) {
		payload.message += "\n";
	}
	payload.message += description;
	payload.silent = payload.silent && silent;
}

void AppendLine(ContextPayload &payload,
                std::string const &key,
                std::string const &description,
                bool silent) {
	AppendContext(payload, description, silent);
	if (!description.empty()) {
		payload.lines.push_back(key);
	}
}

// Puts the lines held back while skipping into the message.
void AppendSkipped(ContextPayload &payload, ToldLines &told) {
	if (told.skipped == 0) {
		return;
	}
	std::string header = "Skipped past " + std::to_string(told.skipped) +
	                     (told.skipped == 1 ? " line" : " lines");
	header += told.skipped > told.tail.size()
	              ? ". The last " + std::to_string(told.tail.size()) + ":"
	              : ":";
	AppendContext(payload, header, true);
	for (auto const &line : told.tail) {
		if (!line.first.empty()) {
			told.keys.insert(line.first);
		}
		// Skipped lines go in one silent dump; leave them out of payload.lines so
		// skipping does not crowd real recent lines out of HeardLines.
		AppendContext(payload, line.second, true);
	}
	told.skipped = 0;
	told.tail.clear();
}

std::string DescribeChoiceShown(std::vector<std::string> const &fields) {
	if (fields.size() < 2) {
		return {};
	}
	std::string description = "A choice appeared:";
	for (size_t index = 1; index < fields.size(); ++index) {
		if (fields[index].empty()) {
			continue;
		}
		description += " " + std::to_string(index) + ") " + fields[index];
	}
	return description;
}

std::string DescribeChoiceMade(std::vector<std::string> const &fields) {
	if (fields.size() < 2 || fields[1].empty()) {
		return {};
	}
	return "Chose: " + fields[1];
}

}  // namespace

bool HasVisibleCharacters(std::string const &text) {
	for (size_t index = 0; index < text.size(); ++index) {
		unsigned char const byte = static_cast<unsigned char>(text[index]);
		if (byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n') {
			continue;
		}
		// The ideographic space, U+3000, spelled out in UTF-8. It is the one the
		// scenario actually uses for a nameless speaker, and it is the reason
		// this function exists rather than a call to isspace.
		if (byte == 0xE3 && index + 2 < text.size() &&
		    static_cast<unsigned char>(text[index + 1]) == 0x80 &&
		    static_cast<unsigned char>(text[index + 2]) == 0x80) {
			index += 2;
			continue;
		}
		return true;
	}
	return false;
}

// Dialogue text carries its own quotation marks in the scenario data, so none
// are added here; a speaker-less line is narration and stands on its own.
std::string DescribeDialogue(std::string const &name,
                             std::string const &escaped) {
	std::string const text = RestoreBreaks(escaped);
	if (text.empty()) {
		return {};
	}
	return HasVisibleCharacters(name) ? name + ": " + text : text;
}

// Scenario speech lines carry their own outer quotes, while speech/started
// servers wrap `text` in quotes themselves; strip one matching outer pair so
// the delivered line is not double-quoted.
std::string StripOuterSpeechQuotes(std::string const &text) {
	struct QuotePair {
		char const *open;
		size_t openLen;
		char const *close;
		size_t closeLen;
	};
	static QuotePair const kPairs[] = {
	    {"\"", 1, "\"", 1},
	    {"\xE3\x80\x8C", 3, "\xE3\x80\x8D", 3},
	    {"\xE3\x80\x8E", 3, "\xE3\x80\x8F", 3},
	    {"\xE2\x80\x9C", 3, "\xE2\x80\x9D", 3},
	};
	for (QuotePair const &pair : kPairs) {
		if (text.size() >= pair.openLen + pair.closeLen &&
		    text.compare(0, pair.openLen, pair.open) == 0 &&
		    text.compare(text.size() - pair.closeLen, pair.closeLen, pair.close) ==
		        0) {
			std::string const inner =
			    text.substr(pair.openLen, text.size() - pair.openLen - pair.closeLen);
			if (inner.find(pair.close) == std::string::npos) {
				return inner;
			}
		}
	}
	return text;
}

SpokenLine DescribeSpokenLine(std::string const &name,
                              std::string const &text) {
	// The name is hidden on screen, so it is not given away here either.
	return {HasVisibleCharacters(name) ? name : "???",
	        StripOuterSpeechQuotes(RestoreBreaks(text))};
}

ContextPayload BuildContextPayload(std::string const &monitorOutput,
                                   ToldLines &told) {
	ContextPayload payload;

	size_t lineStart = 0;
	while (lineStart < monitorOutput.size()) {
		size_t lineEnd = monitorOutput.find('\n', lineStart);
		if (lineEnd == std::string::npos) {
			lineEnd = monitorOutput.size();
		}
		std::string const line =
		    monitorOutput.substr(lineStart, lineEnd - lineStart);
		lineStart = lineEnd + 1;

		// Every other line is a polled state field, which stays research-only
		// output; only whitelisted semantic events reach Neuro.
		if (line.compare(0, kEventPrefixLength, kEventPrefix) != 0) {
			continue;
		}

		std::vector<std::string> const fields =
		    SplitFields(line.substr(kEventPrefixLength));
		if (fields.empty()) {
			continue;
		}

		// dialogue  <skip>  <line>  <name>  <text>
		if (fields[0] == "dialogue" && fields.size() >= 5) {
			std::string const description = DescribeDialogue(fields[3], fields[4]);
			if (fields[1] == "1") {
				if (description.empty()) {
					continue;
				}
				++told.skipped;
				told.tail.emplace_back(fields[2], description);
				if (told.tail.size() > kSkippedTail) {
					told.tail.pop_front();
				}
				continue;
			}
			AppendSkipped(payload, told);
			// A line read again after a load or a jump is only recalled.
			bool const again =
			    !fields[2].empty() && !told.keys.insert(fields[2]).second;
			AppendLine(payload, fields[2], description, again);
		} else if (fields[0] == "skip_end") {
			AppendSkipped(payload, told);
		} else if (fields[0] == "skip_resumed") {
			AppendContext(payload, "Skip mode is on again.", true);
		} else if (fields[0] == "choice_shown") {
			AppendSkipped(payload, told);
			AppendContext(payload, DescribeChoiceShown(fields), false);
		} else if (fields[0] == "choice_made") {
			AppendContext(payload, DescribeChoiceMade(fields), false);
		}
		// Unknown event names are dropped rather than forwarded raw: the context
		// is a curated product surface, not a debug stream.
	}

	return payload;
}
