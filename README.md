# mitroley

![mitroley: the film on top with a subtitle, the timeline with scenes, tracks, clips and automation below, the session panel on the right, and three sessions open as tabs](docs/screenshot.png)

A Mac app for fitting sound to picture: effects, foley, ambience, music and voice on a timeline
under the film, mixed on a console, and exported for wherever it will be played. Drop in a video,
generate sounds with ElevenLabs, and let the sound follow what the picture does: a track that
follows the scene picks up a cave's reverb the moment the scene becomes a cave. Claude can do the
first pass for you.

![The mixer under the timeline: console strips with pan knobs, long faders and meters, buses, and cables that show where each track is sent](docs/screenshot-mixer.png)

## What is new

| Area | What changed |
| --- | --- |
| Project tabs | Several sessions open side by side in the title bar. Click to switch, + to open or make another. Tabs are remembered. |
| Console mixer | Narrow strips with a name plate, pan knob, lit keys, a long fader and a segmented meter. Double-click a name to rename. The older card style is still in Settings. |
| Cables | Under the strips, each track's output hangs as a cable to its bus or the master. Pull a plug to reroute, or onto another track to sidechain. Hanging or stepped, fading, dotted or flat. |
| Library browser | Down the left side (⌥⌘L): shapes and folders, a dense list of your sounds, a preview at the foot. Click to hear, drag onto a track. |
| Subtitles | Made from the film's speech: in the original language, romanised, or in English (Claude, or Sarvam for Indian languages). Placed on the picture and draggable. |
| Voice isolation | Pulls a voice out of a noisy clip or out of the film's own sound (ElevenLabs). |
| Waveforms | Drawn at true level, sharp at every zoom. Coloured by the track, or by what the sound is made of: warm for lows, green for mids, blue for highs. |
| Fades | Drag a fade handle sideways for length and up or down to bend its curve. Crossfades bend the same way. |
| Automatic crossfades | A clip moved or trimmed into its neighbour gets a crossfade the length of the overlap. |
| Cut tool | A guide line follows the pointer. Click splits; right click removes the shorter side. |
| Automation curves | Drag the handle between two points to bend the stretch into a curve. |
| Zoom | Pinch for time. Pinch with fingers one above the other, hold Option, or move one finger of each hand in opposite directions for track height. The spot under the pointer stays under it. |
| Playhead | Session › Playhead Returns to Start on Stop. |
| Themes | Seven themes; six hang a picture behind the window that moves like cloth in a slow wind. Motion can be Smooth, Light or Still. |
| Arrangement background | Session › Arrangement Background: see-through, tinted, dark or solid. |
| Resource monitor | Processor, memory, graphics memory, frame rate and session size in a corner of the picture (⌥⌘R). |
| Haptics | Taps on the trackpad for faders, knobs and keys, with a switch in Settings. |

## Build and run

Needs macOS 15 or later and the Xcode Command Line Tools (full Xcode is not required).

```bash
./build.sh
```

```bash
open build/mitroley.app
```

API keys go in Settings (⌘,) and are stored in a file only your account can read (`~/Library/Application Support/mitroley/keys.json`): ElevenLabs for generating sounds, voices, stems and voice isolation,
Anthropic for the built-in Claude panel and subtitle translation, and Sarvam (optional) for subtitles in Indian languages.

## How it works

| Idea | What it is |
| --- | --- |
| Scene | A region of the timeline. Detected from cuts on import; split with ⌘B. |
| Space | What a place sounds like: reverb, echo, brightness, and how muffled or quiet direct sound gets there. |
| Track | Follows the scene, sits in one fixed space, or stays dry. Stereo bed or a spatial object with a room position. |
| Clip | A sound on a track, with several takes. Press 1–9 to switch takes while it plays. |
| Automation | Per-track lanes for volume, muffle, space amount and position. |
| Group | Tracks mixed together: one fader, mute and solo, and they fold away. Session › Group Tracks by Kind (⌘G). |
| Revised cut | File › Import Revised Cut (⇧⌘I) compares a new cut with the old one shot by shot and makes a new session where every sound has moved with its picture. Only new or longer shots are left to do. A/B/C in the transport bar switches between cuts on the same moment. |
| Footsteps | On a foley track: Mark Steps, press T on every footfall, Place. One recorded walk is cut into single steps and a different one lands on each mark. |
| Film's own sound | File › Use the Film's Own Sound: as one muted track, or split into stems with ElevenLabs. |

Scenes crossfade into each other over each scene's "Crossfade in" time: short for a hard cut,
a second or more when a character walks from one room into the next.

## Claude

Two ways in, both using the same commands (`Sources/Foley/Commands.swift`):

- **In the app**: the Claude panel (⌘K). Claude looks at frames of the video, reads the storyboard,
  writes scenes and spaces, and fits the clips. Every change can be undone.
- **From Claude Code**: mitroley is an MCP server. This folder's `.mcp.json` already registers it;
  elsewhere, use "Copy Setup Command" in the Claude panel. Claude Code can then combine mitroley with
  other tools, for example ranking takes by ear with an audio-analysis tool.

## Mixing

| Thing | What it is |
| --- | --- |
| Session format | 7.1.4, 5.1, binaural or stereo, chosen in the transport bar (new sessions take the default from Settings). It decides which speakers the panner and the Room window show and which export is offered first. Every other format can still be exported from it. On a Mac you always listen in two channels: binaurally for the spatial formats, plainly for stereo. |
| Panner | A top-down disc for each spatial track. Speakers light up with the signal they get, the lit arc on the rim shows how widely the sound is spread, and the glow grows as it is lifted. Shift-drag for fine moves, double-click to centre. |
| Mixer | Under the timeline, or in a window of its own: every track as a console strip with fader, pan, mute, solo and a meter, then the buses and the master (⌥⌘M). |
| Sound presets | On any track: Phone call, AM radio, Walkie-talkie, Underwater, Behind a wall, Old record, Robot and more. Each is a short chain of the effects that come with macOS, so it is light, plays live and is in every export. |
| Room for the voice | On a music track: lowers only the frequencies the voice is using, only while it speaks. Written as a new take, so the original is one click away. |
| Library | Your own sounds, measured once and found by shape (click, hit, rise, swell, steady, pulsing), tone, length and pitch (⌥⌘L). Claude looks here before it generates. |
| Master effects | Click the output meter for the rack. It starts empty, so the mix goes out untouched; add an effect when you need it, bypass it with its switch, remove it with ×. |
| Compressor, Limiter | Linked across every channel (one gain from the loudest channel, applied to all, so the image never moves and no channel clips), on the live output and in every export except stems. The limiter also holds the 5.1 and stereo fold-downs under its ceiling. |
| Surround reverb | In surround exports, gives the side, rear and height speakers their own decorrelated copy of each space's reverb. |
| Fold-down trims | Level of the surrounds and heights when the 7.1.4 is folded to fewer speakers. |
| Loudness meter | BS.1770-4 momentary, short-term and integrated loudness and true peak of what is playing, and "Measure full mix" for the 7.1.4, 5.1, stereo fold-down and laptop-and-phone versions. |
| IR reverb | In a space's panel, switch Room to "IR reverb" and load an impulse response (a recording of a real room). It replaces the built-in reverb for that space, live and in exports. Up to six seconds. |
| Music follows the film | On a music track, three switches, all off by default: duck under voice (finds where someone speaks and writes a Volume lane that dips under it), sit in each scene's space, and place in the room as a spatial object. |
| Tools | One key each: V pointer, C scissors, M mute, S solo, R marquee, G gain, F fade. The tools float in a column at the left of the picture. With the scissors, a line shows where the cut will fall. |
| Plug-ins | Audio Unit effects installed on the Mac, per track (inspector › Plug-ins). They run after the track's filters and before its space, live and in every export; their settings are saved in the session. VST and VST3 are not hosted. |
| Track order | Drag a track's name up or down, or ⌥⌘↑ / ⌥⌘↓. |

## Export

Movie with the stereo mix, stereo WAV, binaural WAV, 12-channel 7.1.4 WAV, and an ADM BWF
(7.1.2 bed plus one object per spatial track, with position data) for Atmos workflows in
Logic Pro, Pro Tools, Resolve or the Dolby Atmos Renderer. Files land in the session's
`Exports` folder. Sessions live in `~/Movies/mitroley`.

To hear how the immersive mix translates to smaller systems, these are all folded from one
7.1.4 render, so they are the same mix:

| Format | What it is |
| --- | --- |
| 5.1 surround | 6-channel WAV (L R C LFE Ls Rs). Heights fold into the front at −3 dB, rear surrounds and top rears into the side surrounds at −3 dB. |
| Stereo fold-down (Lo/Ro) | The standard ITU downmix of that 5.1, LFE left out: what a TV or streaming service plays on a stereo set. |
| Stereo for laptop and phone speakers | Keeps as much of the surround impression as two small speakers can: surrounds widened past the speakers, heights brightened, deep bass carried by its harmonics. Aimed at −14 LUFS with peaks held at −1 dBTP; a quiet, peaky mix stops short rather than take more than 12 dB of limiting. The widening backs off if the mono sum would lose more than 3 dB. |
| Mixdown set | A folder with all of the above plus the 7.1.4 and the mono sum of the laptop and phone file (what one phone speaker plays), and `How these translate.txt` with the loudness, true peak, correlation and mono loss of each. |

## Checking the engine

```bash
build/mitroley.app/Contents/MacOS/Foley --selftest /path/to/folder
```

The folder needs a short `click.wav` and `noise.wav`. The test renders a synthetic session
offline and checks scene-following reverb, muffling, sample-locked tracks, panning, automation
and every export format.

## Sharing

File › Share Session packs a session into one .zip with its video and sounds. The other person unzips it and double-clicks the `.mitroley` inside.

`docs/SHARING.md` covers putting this on GitHub, how other people install it and how to send updates.
`docs/MCP.md` covers connecting it to Claude.

## Copyright

Made by Ayan Mitra. Copyright © 2026 Ayan Mitra. All rights reserved. See `LICENSE`.

## Mixer, buses and the dock

- The Mixer opens under the timeline (⌥⌘M) and the Library down the left side (⌥⌘L). Drag their edges to resize; the button at the right of the Mixer's header moves it into a window of its own.
- Each strip has **Pre / Post** (effects before or after the fader), **Duck** (sidechain: dip under every voice or under one chosen track, or make room with EQ) and an **output** (the master, or a bus).
- A bus has its own fader, mute and solo, and can carry one sound preset for everything sent to it.
- In the Library, ↑ and ↓ step through the sounds and play them, Space plays or stops, Return places the sound at the playhead, and a sound can be dragged onto a track.
- Session › Check the Mix at the Cuts looks for the background jumping across a cut, dead air, peaks over -1 dBFS and a chopped ending.
- The timeline scrolls past the end of the film, so sounds can sit after the last frame.
