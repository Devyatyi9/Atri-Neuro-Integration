#include "AutoPause.h"

#include "TestMain.h"

void RunAutoPauseTests() {
	using Next = AutoPause::Next;
	AutoPauseRules const boundary = {AutoPauseMode::Boundary, 3, 5, 100, 1000};

	{
		// A boundary counts from the minimum on; the maximum needs none.
		AutoPause pause;
		CHECK(!pause.LineEnded(boundary, true, Next::Unvoiced, 0));
		CHECK(!pause.LineEnded(boundary, false, Next::Voiced, 0));
		CHECK(pause.LineEnded(boundary, true, Next::Unvoiced, 0));
		CHECK(!pause.LineEnded(boundary, true, Next::Voiced, 0));
		CHECK(!pause.LineEnded(boundary, true, Next::Voiced, 0));
		CHECK(!pause.LineEnded(boundary, true, Next::Voiced, 0));
		CHECK(!pause.LineEnded(boundary, true, Next::Unknown, 0));
		CHECK(pause.LineEnded(boundary, true, Next::Voiced, 0));
	}
	{
		AutoPause pause;
		AutoPauseRules rules = boundary;
		rules.mode = AutoPauseMode::Line;
		CHECK(pause.LineEnded(rules, true, Next::Voiced, 0));
		CHECK(pause.LineEnded(rules, false, Next::Unknown, 0));
		rules.mode = AutoPauseMode::Off;
		CHECK(!pause.LineEnded(rules, true, Next::Unvoiced, 0));
		CHECK(!pause.Holding(0));
	}

	AutoPauseRules const line = {AutoPauseMode::Line, 1, 1, 100, 1000};
	{
		// Silence ends the hold after the short wait.
		AutoPause pause;
		pause.LineEnded(line, true, Next::Voiced, 500);
		CHECK(pause.Holding(599));
		CHECK(!pause.Holding(600));
		CHECK(!pause.Release(600));
	}
	{
		// Speech stretches the wait to the cap; its end releases.
		AutoPause pause;
		pause.LineEnded(line, true, Next::Voiced, 0);
		pause.SpeechFinished(false, 50);
		CHECK(pause.Holding(900));
		pause.SpeechFinished(true, 900);
		CHECK(!pause.Holding(901));
		pause.LineEnded(line, true, Next::Voiced, 1000);
		pause.SpeechFinished(false, 1050);
		CHECK(!pause.Holding(2000));
	}
	{
		// Speaking when the line ends counts; a stale report does not.
		AutoPause pause;
		pause.SpeechFinished(false, 0);
		pause.LineEnded(line, true, Next::Voiced, 10);
		CHECK(pause.Holding(500));
		pause.LineEnded(line, true, Next::Voiced, 5000);
		CHECK(!pause.Holding(5100));
	}
	{
		AutoPause pause;
		pause.LineEnded(line, true, Next::Voiced, 0);
		CHECK(pause.Release(10));
		CHECK(!pause.Holding(10));
		CHECK(!pause.Release(10));
		pause.LineEnded(line, true, Next::Voiced, 20);
		pause.Reset();
		CHECK(!pause.Holding(20));
	}
}
