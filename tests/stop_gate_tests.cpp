// stop_gate_tests.cpp - unit tests for the stop gate module.
#include "test_harness.h"
#include "gui/stop_gate.h"

// StopGate (GUI Stop / close rules, B2): the UI never waits for the worker
TEST_CASE("stop_gate.stop_gate") {
    using Act = StopGate::Act;
    {
        StopGate g(3.0);
        CHECK_MESSAGE(g.on_close(0) == Act::CloseNow, "close with no run must destroy the window");
        CHECK_MESSAGE(g.on_stop_click(0) == Act::None, "Stop with no run must do nothing");
        CHECK_MESSAGE(!g.tick(100), "no force offer without a run");
    }
    {
        StopGate g(3.0);
        g.on_run_start();
        CHECK_MESSAGE((g.running() && !g.stopping()), "state after start");
        CHECK_MESSAGE((g.on_stop_click(10) == Act::RequestStop && g.stopping()),
                      "first Stop click must request the stop");
        CHECK_MESSAGE(g.on_stop_click(10.5) == Act::None,
                      "second click inside the delay must be ignored (double click)");
        CHECK_MESSAGE((!g.tick(12.9) && !g.force_offered()), "no force offer before the delay");
        CHECK_MESSAGE(g.on_stop_click(12.9) == Act::None, "still no force before the delay");
        CHECK_MESSAGE((g.tick(13.0) && g.force_offered()), "force offered once the delay has passed");
        CHECK_MESSAGE(!g.tick(14.0), "the offer is reported exactly once");
        CHECK_MESSAGE(g.on_stop_click(14.0) == Act::ForceExit, "click on Force quit must end the process");
        CHECK_MESSAGE((g.on_run_done() == Act::None && !g.running() && !g.stopping()),
                      "done without a close request: nothing to do");
    }
    {
        StopGate g(3.0);
        g.on_run_start();
        CHECK_MESSAGE((g.on_close(5) == Act::RequestStop && g.closing() && g.stopping()),
                      "close during a run must request the stop, not close");
        CHECK_MESSAGE((g.on_close(6) == Act::None && g.force_offered()), "a second close only offers Force quit");
        CHECK_MESSAGE(g.on_run_done() == Act::CloseNow, "window must close when the run has ended");
    }
    { // closing again never ends the process: only the Force quit button does
        StopGate g(3.0);
        g.on_run_start();
        CHECK_MESSAGE(g.on_close(0) == Act::RequestStop, "first close");
        CHECK_MESSAGE(g.tick(3.5), "force offered");
        CHECK_MESSAGE(g.on_close(4) == Act::None, "a second close after the delay must not end the process");
        CHECK_MESSAGE(g.on_close(5) == Act::None, "nor a third");
        CHECK_MESSAGE(g.on_stop_click(6) == Act::ForceExit, "Force quit does");
    }
    {
        StopGate g(3.0);
        g.on_run_start();
        CHECK_MESSAGE(g.on_stop_click(1) == Act::RequestStop, "stop");
        CHECK_MESSAGE((g.on_close(2) == Act::None && g.closing() && g.force_offered()),
                      "close after Stop: no second request, remembered, Force quit offered");
        CHECK_MESSAGE(g.on_run_done() == Act::CloseNow, "closes when done");
    }
    {
        StopGate g(3.0);
        g.on_run_start();
        CHECK_MESSAGE(g.on_run_done() == Act::None, "run ended by itself");
        CHECK_MESSAGE(g.on_close(0) == Act::CloseNow, "close after the run ended");
        g.on_run_start();
        CHECK_MESSAGE((!g.stopping() && !g.closing() && !g.force_offered()), "a new run must start with a clean state");
    }
    {
        StopGate g(3.0);
        g.on_run_start();
        CHECK_MESSAGE(!g.tick(1000), "no offer while not stopping, however long the run has been going");
        CHECK_MESSAGE(g.on_stop_click(1000) == Act::RequestStop, "stop late in the run");
        CHECK_MESSAGE((!g.tick(1001) && g.tick(1003)), "offer comes 3 s after the stop request");
    }
}
