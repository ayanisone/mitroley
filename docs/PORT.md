# Porting mitroley to Windows

The Mac app (Swift, `ayanisone/mitroley`, `Sources/Foley`) is the reference. This is a rebuild in C++ on JUCE 8,
chosen so the Mac app can move onto the same codebase later. The session file (`project.json`) is the same file on
both systems: every type keeps the JSON it was read from, so fields only the Mac knows survive a round trip.

Read `docs/HANDOVER.md` first: what the app is for, what the owner likes and has rejected, and the rules.

## Build

Needs Visual Studio 2022 Build Tools (C++ workload) and CMake.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
build\mitroley_artefacts\Release\mitroley.exe --selftest testdata
```

The self-test folder needs `click.wav` and `noise.wav`, as on the Mac.

## Licence note

JUCE is dual-licensed (AGPLv3 or a commercial licence). Using it for free means releasing mitroley under the AGPLv3
(or a compatible licence). The Mac repo's LICENSE file still reads "All rights reserved", so it should be changed
to the AGPLv3 before a Windows build is shipped; otherwise a JUCE commercial licence is needed.

## Status by Swift file

Legend: done, partial, not started, Mac only (no Windows counterpart needed).

| Swift file | Lines | Windows | Status |
| --- | ---: | --- | --- |
| Model.swift | 747 | Source/Model/Model.h, Model.cpp, ModelJSON.cpp | done |
| Effects.swift (rack types) | 139 | Model | done (UI part with the master panel) |
| Store.swift | 948 | Source/Store.* | partial: state, undo, open/save; editing commands follow each view |
| Themes.swift (palettes) | 221 | Source/UI/Theme.* | partial: palettes, tokens; backdrops with the look |
| DesignSystem.swift | 473 | Source/UI/Theme.*, UI/Look | partial |
| MixGraph.swift, Player.swift, AudioCache.swift | 901 | Source/Engine | in progress |
| Downmix, BusDynamics, Convolver, EQDuck, Ducking, CutCheck | 1783 | Source/DSP | in progress |
| Exporter.swift | 563 | Source/Engine | in progress |
| Plugins.swift, SoundPresets.swift | 428 | Source/Engine (built-in units + VST3) | in progress |
| SelfTest.swift | 568 | Source/SelfTest.cpp | in progress |
| Library.swift | 847 | measuring in Source/DSP; browser UI not started | partial |
| Flag.swift, GlassScroller.swift, MainView.swift | 1053 | Source/UI/Look, MainWindow | in progress |
| TimelineView, TimelineHost, TimelineScroll, TrackOrder, Tools, Steps | 2423 | Source/UI/Timeline | in progress |
| Console.swift, Mixer.swift, MasterPanel.swift, PannerView.swift | 2138 | Source/UI/Mixer | in progress |
| Inspector.swift, Panels.swift, MoreUI.swift, Extras.swift | 1969 | | not started |
| RoomView.swift | 679 | | not started |
| Commands.swift, Tools/MCP (`foley-mcp`), ControlServer.swift | 1174 | | not started |
| ClaudeAgent.swift, VoiceAgent.swift, VoiceControl.swift, Dictation.swift | 1373 | | not started |
| Services.swift (ElevenLabs, Anthropic), Voice.swift, Dubbing.swift | 881 | | not started |
| Conform.swift (revised cut), VideoAnalysis.swift | 467 | | not started |
| Sessions.swift, Store+More.swift | 745 | | partial (open/save) |
| FoleyApp.swift (menus, commands, launch) | 415 | Source/Main.cpp | partial |
| License.swift | 40 | | checker kept, no gate (per handover) |
| ZoomPreview.swift | 275 | | not started |
