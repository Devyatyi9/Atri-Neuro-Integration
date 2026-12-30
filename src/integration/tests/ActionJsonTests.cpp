#include "ActionJson.h"

#include <string>

#include "TestMain.h"

namespace {

// The payloads are written out as text rather than built from values on
// purpose. The cases worth catching -- a bare fraction where an integer
// belongs, two signs, a literal past the end of int -- are the ones a JSON
// encoder would never produce and a hand-rolled reader gets wrong.
void ExpectInteger(char const *json, char const *key, int expected) {
	int out = -999;
	bool const ok = ParseJsonInteger(json, key, out);
	ReportCheck(ok && out == expected, __FILE__, __LINE__, json);
}

void ExpectIntegerRefused(char const *json, char const *key) {
	int out = -999;
	bool const ok = ParseJsonInteger(json, key, out);
	ReportCheck(!ok && out == -999, __FILE__, __LINE__, json);
}

void ExpectBoolean(char const *json, char const *key, int expected) {
	int out = -999;
	bool const ok = ParseJsonBoolean(json, key, out);
	ReportCheck(ok && out == expected, __FILE__, __LINE__, json);
}

void ExpectBooleanRefused(char const *json, char const *key) {
	int out = -999;
	bool const ok = ParseJsonBoolean(json, key, out);
	ReportCheck(!ok && out == -999, __FILE__, __LINE__, json);
}

void ExpectString(char const *json, char const *key, char const *expected) {
	std::string out("untouched");
	bool const ok = ParseJsonString(json, key, out);
	ReportCheck(ok && out == expected, __FILE__, __LINE__, json);
}

void ExpectStringRefused(char const *json, char const *key) {
	std::string out("untouched");
	bool const ok = ParseJsonString(json, key, out);
	ReportCheck(!ok && out == "untouched", __FILE__, __LINE__, json);
}

}  // namespace

void RunActionJsonTests() {
	ExpectInteger(R"({"slot": 3})", "\"slot\"", 3);
	ExpectInteger(R"({"slot":10})", "\"slot\"", 10);
	ExpectInteger(R"({"slot": -2 })", "\"slot\"", -2);
	ExpectInteger(R"({"slot":0})", "\"slot\"", 0);
	ExpectInteger(R"({"page": 4, "slot": 5})", "\"slot\"", 5);
	ExpectInteger("{\"slot\":\n\t6\n}", "\"slot\"", 6);

	// Each of these can be misread as a number the handlers would accept, which
	// is how a fraction becomes a real page turn.
	ExpectIntegerRefused(R"({"slot": 2.9})", "\"slot\"");
	ExpectIntegerRefused(R"({"slot": 1-2})", "\"slot\"");
	ExpectIntegerRefused(R"({"slot": --3})", "\"slot\"");
	ExpectIntegerRefused(R"({"slot": 99999999999})", "\"slot\"");
	ExpectIntegerRefused(R"({"slot": 1e3})", "\"slot\"");
	ExpectIntegerRefused(R"({"slot": "3"})", "\"slot\"");
	ExpectIntegerRefused(R"({"slot": true})", "\"slot\"");
	ExpectIntegerRefused(R"({"slot": null})", "\"slot\"");
	ExpectIntegerRefused(R"({"slot": })", "\"slot\"");
	ExpectIntegerRefused(R"({"other": 7})", "\"slot\"");
	ExpectIntegerRefused("", "\"slot\"");

	ExpectBoolean(R"({"confirm": true})", "\"confirm\"", 1);
	ExpectBoolean(R"({"confirm":false})", "\"confirm\"", 0);
	ExpectBoolean(R"({"confirm": true })", "\"confirm\"", 1);
	ExpectBoolean(R"({"confirm": false, "slot": 2})", "\"confirm\"", 0);

	ExpectBooleanRefused(R"({"confirm": truthy})", "\"confirm\"");
	ExpectBooleanRefused(R"({"confirm": falsey})", "\"confirm\"");
	ExpectBooleanRefused(R"({"confirm": 1})", "\"confirm\"");
	ExpectBooleanRefused(R"({"confirm": "true"})", "\"confirm\"");
	ExpectBooleanRefused(R"({"other": true})", "\"confirm\"");

	ExpectString(R"({"text": "hello"})", "\"text\"", "hello");
	ExpectString(R"({"text": ""})", "\"text\"", "");
	ExpectString(R"({"text": "a b, c"})", "\"text\"", "a b, c");
	ExpectString("{\"text\": \"he said \\\"hi\\\" back\"}", "\"text\"",
	             "he said \"hi\" back");
	ExpectString("{\"text\": \"a \\\\ b\"}", "\"text\"", "a \\ b");
	ExpectString("{\"text\": \"line\\nbreak\"}", "\"text\"", "line\nbreak");
	// Escaped and raw non-ASCII have to land on the same bytes: which one
	// arrives depends on the encoder at the other end, not on the text.
	ExpectString("{\"text\": \"\\u0416\"}", "\"text\"", "\xd0\x96");
	ExpectString("{\"text\": \"\xd0\x96\"}", "\"text\"", "\xd0\x96");
	ExpectString("{\"text\": \"\\ud83d\\ude00\"}", "\"text\"",
	             "\xf0\x9f\x98\x80");
	ExpectString(R"({"other": "x", "text": "y"})", "\"text\"", "y");

	ExpectStringRefused(R"({"text": 5})", "\"text\"");
	ExpectStringRefused(R"({"text": "unclosed})", "\"text\"");

	ReportCheck(HasJsonKey(R"({"page": 2})", "\"page\""), __FILE__, __LINE__,
	            "HasJsonKey present");
	ReportCheck(!HasJsonKey(R"({"text": "see \"page\" 2"})", "\"page\""),
	            __FILE__, __LINE__, "HasJsonKey ignores key inside string");
	ReportCheck(!HasJsonKey(R"({"nested": {"page": 2}})", "\"page\""), __FILE__,
	            __LINE__, "HasJsonKey ignores nested key");
	ExpectStringRefused("{\"text\": \"bad\\q\"}", "\"text\"");
	ExpectStringRefused("{\"text\": \"\\u04\"}", "\"text\"");
	// A lone half of a surrogate pair is not a character.
	ExpectStringRefused("{\"text\": \"\\ud83d\"}", "\"text\"");
	ExpectStringRefused("{\"text\": \"\\ude00\"}", "\"text\"");
	ExpectStringRefused("{\"text\": \"a\\u0000b\"}", "\"text\"");
	ExpectStringRefused(R"({"other": "x"})", "\"text\"");
	// String values matching another key name must not be parsed as keys.
	{
		int page = 0;
		CHECK(
		    !ParseJsonInteger(R"({"text": "page", "line": 2})", "\"page\"", page));
		CHECK(
		    ParseJsonInteger(R"({"text": "page", "line": 2})", "\"line\"", page) &&
		    page == 2);
	}

	// An action whose schema has no properties arrives with no data at all,
	// which reaches the plugin as an empty string.
	CHECK(IsEmptyJsonObject(""));
	CHECK(IsEmptyJsonObject("   "));
	CHECK(IsEmptyJsonObject("{}"));
	CHECK(IsEmptyJsonObject("{ }"));
	CHECK(IsEmptyJsonObject("  { \n }  "));
	CHECK(IsEmptyJsonObject("  {}  "));
	CHECK(!IsEmptyJsonObject(R"({"slot": 1})"));
	CHECK(!IsEmptyJsonObject("[]"));
}
