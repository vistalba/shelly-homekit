# Log

"Settings" → "Log" shows what the device is doing.

![Log](images/log.png)

- **Follow** scrolls to the newest line.
- **Copy all** copies everything, e.g. for a [bug report](https://github.com/vistalba/shelly-homekit/issues). It can contain names of your networks and devices, have a look at it first.

It starts when you open the page, continues while you use the others and connects again after a restart. `http://<device>/debug/log?follow=1` shows it without the web interface.

The log is not saved. What happened before you opened the page is missing, except for the last crash.

## Crash report

![Crash report](images/crash-report.png)

If the device has crashed or was stuck, this section shows when and where. Only the last report is kept, also without power. `http://<device>/debug/crash` has it as text.

Please add it to a bug report, together with what you did before. It does not contain passwords.

For developers: `tools/decode-crash.py report.txt shelly-homekit-<model>.sym.gz` shows the names of the functions. The file with the symbols is in `symbols.tar` of the release.
