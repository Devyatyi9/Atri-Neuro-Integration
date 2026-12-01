#include "ContextPayload.h"

#include <cstddef>
#include <cstdlib>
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

// Dialogue text carries its own quotation marks in the scenario data, so none
// are added here; a speaker-less line is narration and stands on its own.
std::string DescribeDialogue(std::string const &speaker,
                             std::string const &escaped) {
	std::string const text = RestoreBreaks(escaped);
	if (text.empty()) {
		return {};
	}
	return HasVisibleCharacters(speaker) ? speaker + ": " + text : text;
}

// Context items next to each other become one message.
void AppendContext(std::vector<ContextPayload> &payloads,
                   std::string const &description,
                   bool silent) {
	if (description.empty()) {
		return;
	}
	if (payloads.empty() || payloads.back().spoken) {
		payloads.push_back({});
	}
	ContextPayload &payload = payloads.back();
	if (!payload.message.empty()) {
		payload.message += "\n";
	}
	payload.message += description;
	payload.silent = payload.silent && silent;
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

ContextPayload DescribeSpokenLine(std::string const &name,
                                  std::string const &text,
                                  int durationMs) {
	ContextPayload payload;
	payload.spoken = true;
	// The name is hidden on screen, so it is not given away here either.
	payload.speaker = HasVisibleCharacters(name) ? name : "???";
	payload.message = RestoreBreaks(text);
	payload.durationMs = durationMs;
	return payload;
}

std::vector<ContextPayload> BuildContextPayloads(
    std::string const &monitorOutput,
    ToldLines &told,
    bool speechMessages) {
	std::vector<ContextPayload> payloads;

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
		// spoken    <ms>    <line>  <name>  <text>
		if (fields[0] == "dialogue" && fields.size() >= 5) {
			std::string const description = DescribeDialogue(fields[3], fields[4]);
			// A line read again after a load or a jump is only recalled, and so
			// is one rushed past in skip mode.
			bool const again = !fields[2].empty() && !told.insert(fields[2]).second;
			AppendContext(payloads, description, again || fields[1] == "1");
		} else if (fields[0] == "spoken" && fields.size() >= 5) {
			if (!speechMessages) {
				AppendContext(payloads, DescribeDialogue(fields[3], fields[4]), true);
			} else if (!fields[4].empty()) {
				payloads.push_back(
				    DescribeSpokenLine(fields[3], fields[4], atoi(fields[1].c_str())));
			}
		} else if (fields[0] == "choice_shown") {
			AppendContext(payloads, DescribeChoiceShown(fields), false);
		} else if (fields[0] == "choice_made") {
			AppendContext(payloads, DescribeChoiceMade(fields), false);
		}
		// Unknown event names are dropped rather than forwarded raw: the context
		// is a curated product surface, not a debug stream.
	}

	return payloads;
}
