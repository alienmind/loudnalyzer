# Contributing

Bug reports and ideas are welcome as [issues](https://github.com/alienmind/loudnalyzer/issues). For a bug, say your system, your DAW and its
version, the version of Loudnalyzer, and which format you use: VST3, VST2, AU, AAX or the app. **Copy all** in the window gives the
measurements as text, with the titles you typed. If the DAW does not find the plugin on Windows, `loudnalyzer-diagnose.cmd` writes a report, see the [README](README.md#if-the-daw-does-not-find-it-windows).

For a larger change, open an issue first, so we can agree on it before you spend time on it.

Reports from hosts are a help too: the plugin was tried in Ableton Live on Windows only. Say what you saw, and where.

## Build and test

[Building](README.md#building) in the README has the commands. The tests run the real plugin with a fake host and a made-up album:

```
cmake --build build --config Release --target LoudnalyzerTests
build/LoudnalyzerTests_artefacts/Release/LoudnalyzerTests.exe
build/LoudnalyzerTests_artefacts/Release/LoudnalyzerTests.exe advice
```

Without a name all sections run, with one only that section. The names are at the top of `tests/LoudnalyzerTests.cpp`. All sections take some
minutes: several can run at the same time in their own windows. `--snapshot ui.png` draws the window without a DAW.

How everything works is in [doc/ARCHITECTURE.md](doc/ARCHITECTURE.md).

## Rules for code

1. **The level inside a track does not change.** One fixed gain per track, changed only in the gap. Exceptions: the compressors, gentle and
   capped, and Peak control, where the limiter may lower single peaks up to its cap.
2. **Nothing goes over the ceiling.** No target, trim or option may ask for more than the peaks allow.
3. **No blocking and no allocation on the audio thread**, in everything reached from `processBlock`. The tests count allocations.
4. **Listen leaves the audio bit for bit the same**, only delayed by the reported latency.
5. **The AI only advises.** It sets no parameter. It gets measurements only, on a button press. The key goes into no plugin state, log or error text.
6. **Plugin codes, the bundle id, parameter ids and the `AppId` of the installer stay as they are**: saved projects and installations find the
   plugin by them.
7. A change comes with a test. Comments say what the code cannot.

## Pull requests

Work in a branch. GitHub builds and tests a pull request on Windows. Say what you tested, and in which DAW.

## License

Loudnalyzer is under the [MIT license](LICENSE), and so is what you contribute.
