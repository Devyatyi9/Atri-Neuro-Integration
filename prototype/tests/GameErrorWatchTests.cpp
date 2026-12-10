#include "GameErrorWatch.h"

#include "TestMain.h"

void RunGameErrorWatchTests() {
	GameErrorWatch watch;
	std::string const line =
	    "15:48:36 ==== An exception occured at "
	    "gfx_particle.tjs(1)[(function) flipUpdate], "
	    "VM ip = 356 ====";
	CHECK(watch.Observe(line) == "gfx_particle.tjs(1)[(function) flipUpdate]");
	CHECK(watch.Observe(line).empty());
	CHECK(watch.Observe("==== An exception occured at a.tjs(2)[f], VM ip = 1") ==
	      "a.tjs(2)[f]");
	CHECK(watch.Observe("an ordinary line").empty());
	CHECK(watch.Observe("==== An exception occured at cut short").empty());
}
