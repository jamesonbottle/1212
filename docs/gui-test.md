# GUI: manual checklist

CI runs the unit tests and `ddr5ramtest.exe --selftest` (hidden window, 5 s run on 64 MB). Everything below needs a
person at a real Windows 10/11 machine. Note the date, Windows version and commit with the results.

## Looks and input
- [ ] 100 %, 150 % and 200 % scaling: nothing cut off or overlapping, on every tab.
- [ ] Two monitors with different scaling: drag the window between them, stays sharp.
- [ ] Settings > Accessibility > Text size, raised while the program runs.
- [ ] High contrast, switched on while the program runs: readable, no custom colours.
- [ ] Keyboard only: Tab / Shift+Tab order, Alt+letter keys, Enter starts, Esc closes.
- [ ] Narrator: every field and list is read with its name, in a sensible order.
- [ ] `abc`, `0`, `-5`, a huge number and a pasted `12 34` in each number field: message, Start disabled.

## Running
- [ ] Stop, then Start again.
- [ ] Stop pressed twice; close during a run.
- [ ] Sign out during a run: the log has the closing lines, no process is left.
- [ ] Sleep and wake during a run: status ends in "(interrupted by sleep)".
- [ ] A second start brings the first window forward.
- [ ] A run with injected errors (the GUI has no inject build; use memory set up to fail): beep, taskbar flash, red count.

## Failure cases
- [ ] Without "Lock pages in memory": "Large pages: no: no privilege"; the help box steps work.
- [ ] With the privilege: "Large pages: yes".
- [ ] `%LOCALAPPDATA%\ddr5ramtest` made read-only: the Output tab names the `%TEMP%` log.
- [ ] Disk full while errors are reported: "log file incomplete".
- [ ] Application Verifier and a debug-CRT leak check over some start/stop cycles.
