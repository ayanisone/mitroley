# Installing momolay on Windows

momolay is the Windows version of mitroley: a sound-for-picture editor (foley, ambience, music, voice, mixing and
export for a film). It runs on 64-bit Windows 10 or 11.

## Install

Open PowerShell (no admin rights needed) and run:

```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/hadesfromhell/mitroley/windows/windows/tools/install.ps1)))
```

This takes the newest release from https://github.com/hadesfromhell/mitroley/releases:

- It checks the download against its SHA-256 before using it.
- It puts momolay in `%LOCALAPPDATA%\Programs\momolay`, with a Start menu and a desktop shortcut.
- Then it starts the app.

Nothing else needs installing: FFmpeg and the Visual C++ runtime come in the download.

Options, added after the command's closing parenthesis: `-NoLaunch`, `-NoDesktop`, `-Uninstall`.

## Updates

momolay looks for a newer release a few seconds after it opens. When there is one, a bar at the foot of the
picture offers it:

1. **Update** downloads it and checks it.
2. **Restart Now** saves your session, swaps the files and reopens momolay.

Running the install command again does the same.

Sessions, settings and keys are kept in `%APPDATA%\momolay` and are never touched by an update or uninstall.

## Keys

Sound generation, voices, music, dubbing and subtitles use your own accounts. Enter the keys in the app's
Settings; nothing is set up with any key by default.

| Service | Used for |
| --- | --- |
| ElevenLabs | sound, voices, music |
| Anthropic | the Claude panel |
| Sarvam | Indian-language subtitles, optional |

## For an AI assistant installing this

1. Run the install command above in PowerShell, unchanged.
2. Confirm it printed "momolay … is installed".

Do not build from source unless asked to. Building needs Visual Studio 2022 Build Tools and CMake; the steps are in
`windows/docs/PORT.md`.

The script only:
- reads the GitHub releases API for hadesfromhell/mitroley;
- downloads two files from that release;
- writes to `%LOCALAPPDATA%\Programs\momolay` and two shortcuts.

It does not need admin rights or change system settings.
