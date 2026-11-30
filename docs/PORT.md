# momolay: the Windows rebuild of mitroley

The Mac app (Swift, `ayanisone/mitroley`, `Sources/Foley`) is the reference. momolay is its rebuild in plain C++20
on free, closed-source-friendly parts (see `docs/THIRD_PARTY.md`): Visage for the interface (Direct3D 11 here,
Metal on the Mac, so the Mac app can move onto the same code later), miniaudio for audio output, FFmpeg (LGPL) for
media, and the VST3 SDK (MIT) for plug-ins. The session file (`project.json`) is the same file on both systems:
every type keeps the JSON it was read from, so fields only the Mac knows survive a round trip.

Read `docs/HANDOVER.md` first: what the app is for, what the owner likes and has rejected, and the rules.

## Build

Needs Visual Studio 2022 Build Tools (C++ workload) and CMake. Build in a short folder: Visage's shader tools fail
past Windows' 260-character path limit.

```powershell
cmake -S . -B b -G "Visual Studio 17 2022" -A x64
cmake --build b --config Release
b\Release\momolay.exe --selftest testdata
```

The self-test folder needs `click.wav` and `noise.wav`, as on the Mac.

## Licence

No JUCE: everything momolay uses may ship in a closed-source app at any revenue, as long as the notices in
`docs/THIRD_PARTY.md` ship with it and FFmpeg stays an LGPL build in its own DLLs. The first rounds on JUCE are kept
on the `port/*` branches for their logic; their interface code is being redone on Visage.

## Status by Swift file

Legend: done, partial, not started, Mac only (no Windows counterpart needed).

| Swift file | Lines | Windows | Status |
| --- | ---: | --- | --- |
| Model.swift | 747 | Source/Model/Model.h, Model.cpp, ModelJSON.cpp | done (keyframe `bend`, FadeShape.bent as bentShape, crossfadeOverlaps and cutAway on the model, all self-tested) |
| Effects.swift (rack types) | 139 | Model | done (UI part with the master panel) |
| Store.swift | 948 | Source/Store.*, UI/Wiring.cpp | partial: state, undo, open/save with plug-in states captured, loop, film-only and the monitor (stereo/spatial, shared by the transport and set_monitor); editing commands live with each view |
| Themes.swift | 221 | Source/UI/Theme.* (Theme::tints, the arrangement background choices; Store::arrangementTint, Settings "laneTint", also in Settings > Arrangement background; the timeline draws it), UI/Look (Pictures, ThemePicker, HintBox, Glass) | done (backdrop pictures built into the exe, own picture per theme in %APPDATA%\momolay\Backdrops) |
| DesignSystem.swift | 473 | Source/UI/Theme.*, UI/Look (Look, Controls, Glass, Icons) | partial: buttons, chips, segmented pill, slider (Type a Value on right-click, three looks from Settings > Sliders), knob, glass, hints done; TimeEntry (right-aligned), QuietField/Editor in Inspector/Form; LengthChoice not yet |
| MixGraph.swift, Player.swift, AudioCache.swift | 901 | Source/Engine (MixGraph, LiveEngine on miniaudio), Source/DSP/AudioCache; waveform extremes and bands in Source/UI/Timeline/TimelineMedia (PeakCache, at the waveDetail setting) | done (no node rebind on cut switch: the graph is rebuilt). As on the Mac since 65cabdb, the tick sets the mix only while playing; stopping, seeking and edits set it themselves. Return on stop (Player.returnOnStop, Settings "returnOnStop") |
| Downmix, BusDynamics, Convolver, EQDuck, Ducking, CutCheck | 1783 | Source/DSP | done (ducking and carving wired to the mixer; the cut check sheet is UI/Sheets/CutCheckSheet, Ctrl+Alt+K) |
| Exporter.swift | 563 | Source/Engine/Exporter, Mux (FFmpeg) | done |
| Plugins.swift, SoundPresets.swift | 428 | Source/Engine/Plugins, Vst3Host | done; plug-in windows in Source/UI/PluginWindows (a VST3's own IPlugView in a Win32 window owned by the main window, opened from the inspector's plug-in rows and the mixer's output and bus menus; built-ins get a parameter list with a slider each) |
| SelfTest.swift | 568 | Source/SelfTest.cpp | done: every check, plus movie export and the live device |
| Library.swift | 847 | Source/DSP/Library (measuring, search, index), Source/UI/Library/LibraryView (browser down the left, Ctrl+Alt+L, and docked under the timeline) | done: click plays, double-click places, drag onto a track |
| Flag.swift, GlassScroller.swift, MainView.swift | 1053 | Source/UI/Look (Backdrop, Scroller, PicturePane, Transport, ToolStrip, Dock), MainWindow | done, except the voice agent strip, crash bar, splash and the cues-to-generate button |
| TimelineView, TimelineHost, TimelineScroll, TrackOrder, Tools, Steps | 2423 | Source/UI/Timeline (mounted in the window) | partial: drawing, editing, scrolling, zoom, hints, library drops (with the sound's name tag) done. Up to 32fb0d9: FL-style waveforms (signed level, solid band zoomed out, a line and sample dots zoomed in, waveColour 0/1/2 with the colour blended along the clip on a dark body), track height zoom about the row under the pointer (Ctrl+Alt+wheel), zoom to fit covers the extent with the Mac's zoom cap, playhead its own frame, automation curves (bend handle mid-stretch, double-click straightens; thin line with a wash), fades and crossfades bend by dragging up/down, cut tool guide and right-click cut-away, overlaps crossfade on move/trim, laneTint setting under the lanes, as on the Mac, names column and corner a solid tint, no colour bar in the track names. Stems and download menus to come |
| Console.swift, Mixer.swift, MasterPanel.swift, PannerView.swift | 2138 | Source/UI/Mixer | done: console, cards, cables, panels, master panel on the live loudness meter; mounted in the dock. Cards are compact in the dock and tall, with the count and hint in a footer, in the mixer's own window (900 by 520, as on the Mac) |
| Inspector.swift, Panels.swift, MoreUI.swift, Extras.swift | 1969 | Source/UI/Inspector, Source/StoreEdits (edits and the hooks into the commands layer, Source/Commands/InspectorHooks); Settings and Export sheets in Source/UI/Sheets | partial: session, clip, track, scene, space and group panels; Settings (no voice helper section, no ElevenLabs key check), Export. Recompose, Split into Stems on a clip and Fill Ambience done (ops::recompose, splitClipIntoStems, fillAmbience; checked offline). Extras.swift in Source/UI/Extras: the opening (name and chime), crash reports (an unhandled-exception filter writes %APPDATA%\momolay\Reports; the next launch offers to show it, nothing is sent), speaker split for any multichannel file (a WAV read directly; anything else through Media::decodeChannels, every channel at 48 kHz in the file's own order; self-test on a 5.1 FLAC) |
| RoomView.swift | 679 | Source/UI/Sheets/RoomWindow (own window, Ctrl+R or the cube in the toolbar) | done: room drawn on the canvas with its own perspective camera (no SceneKit); the strip's top edge and the lines between its columns drag (meter height 140-420, loudness 140-340, list 110-340, kept in Settings) |
| Commands.swift, Tools/MCP (`foley-mcp`), ControlServer.swift | 1174 | Source/Commands (Commands, Tools, Session, Frames, ControlServer), Source/Mcp (`momolay-mcp`), docs/MCP.md | done: all 39 tools, checked offline with `--commandtest` (each call's error is cleared first, so a failing check shows its own message; get_frames and analyze_video say there is no video, as on the Mac); `import_revised_video` runs the conform (UI/Sheets/Versions); debug_* tools are Mac only |
| ClaudeAgent.swift, VoiceAgent.swift, VoiceControl.swift, Dictation.swift | 1373 | Source/Commands/Agent, Source/UI/Claude (panel in the side slot, Ctrl+K) | partial: agents (up to four), panel, undo, Stop (closes the request in flight), agent rename, file drop and dictation (Windows.Media.SpeechRecognition, Source/Services/Dictation; built, not tried with a microphone) done. VoiceAgent and VoiceControl (Source/Commands/VoiceAgent): setting the agent up on the account, the prompt, the conversation's events, tool calls and the interface commands done and checked offline; TODO: the live WebSocket and the microphone and speaker (needs a key and agent minutes), the helper's Settings section and toolbar button |
| Services.swift (ElevenLabs, Anthropic), Voice.swift, Dubbing.swift | 881 | Source/Services (Http on WinHTTP, Secrets: %APPDATA%\momolay\keys.json sealed whole with DPAPI, user-only ACL, ElevenLabs), Source/Commands/Session | done: requests checked offline, never sent; Voice-over inspector section; Dub sheet (Source/UI/Sheets/DubSheet, File > Dub Into Other Languages) |
| Conform.swift (revised cut), VideoAnalysis.swift | 467 | Source/DSP/Conform, VideoAnalysis, ConformTool (--cuts, --conform); UI/Sheets/Versions (Ctrl+Shift+I, A/B/C switch by the transport) | done: cuts, conform and the cut chain; frame grabs, strips and the filmstrip helpers belong to the Claude tools |
| Sessions.swift, Store+More.swift | 745 | Source/UI/Sessions, FileMenu (Ctrl+N, O, S, Shift+S, I), Source/UI/SessionTabs, Source/Commands/Session | partial: project tabs (top centre of the picture, evenly spaced capsules, close on hover, right-click Close Tab / Show in Explorer, + for new or open; Store.tabs kept in Settings as "openTabs", a renamed session keeps its tab), new, open, recent, save as, rename, share (zip through tar.exe), import video and sound (a surround WAV can come in as one track per speaker), the film's own sound; Store+More's generation helpers live in Commands/Session |
| Subtitles.swift | 391 | Source/Services/Subtitles (Claude and Sarvam requests and answers, which line and words show), Source/Commands/SubtitleOps (make, translate, isolate a voice), Source/UI/Look/SubtitlePlate (the words on the picture and the button), Source/UI/Sheets/SubtitleSheet | done: subtitles in the original, romanised or English (Claude Sonnet, or Sarvam: its key in Settings, SARVAM_API_KEY as the fallback, "Subtitles into English by"); placed at the bottom, the top, beside the picture or dragged anywhere (double-click puts it back), in the pane and in the picture's own window; Ctrl+Alt+U shows and hides them. Voice isolation: Isolate the Voice in the clip inspector (a new take) and File > Use the Film's Own Sound > Voices Only, on a Track. The Mac does not export subtitles, so neither does this. Requests built and answers read offline only (`--commandtest`, SubtitleTest.cpp), never sent. The panel is a sheet here, not a popover |
| FoleyApp.swift (menus, commands, launch) | 415 | Source/Main.cpp, UI/FileMenu | partial: the Session menu's Arrangement Background and Playhead Returns to Start on Stop sit at the foot of the File menu (no menu bar here) |
| License.swift | 40 | Source/Engine/License (Ed25519 check, no secret key) | checker kept, no gate (per handover) |
| Vitals.swift (resource monitor) | 179 | Source/UI/Look/Vitals (card over the picture pane; Settings > Resource monitor) | done: momolay's CPU (GetProcessTimes, per cent of one core as on the Mac), the whole machine's (GetSystemTimes), private memory (GetProcessMemoryInfo), the audio callback's load (Engine::load, measured in the miniaudio callback), backdrop fps and session size on disk; drag to a corner, cross or right click hides it. Graphics memory and thermal state left out (no plain Windows counterpart). No menu item yet (Session menu belongs to Main.cpp) |
| ZoomPreview.swift | 275 | | not needed: the timeline already draws in one pass on the canvas, so a pinch never lays out views. Its pinch fixes (measure a second pinch from what is shown, stop at the ends, keep the reached row height) hold by construction: the wheel zoom reads the live scale and scroll each step and clampScroll bounds it |
