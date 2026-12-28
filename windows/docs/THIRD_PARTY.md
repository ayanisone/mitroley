# Third-party code in momolay

Every piece below may be used in a closed-source app at any revenue. Ship this list (or the licence texts it
names) with the app, for example in an About box and a `licenses` folder beside the executable.

| Part | What it does | Licence | What shipping it asks of us |
| --- | --- | --- | --- |
| [Visage](https://github.com/VitalAudio/visage) (commit b50ae85) | Interface: windows, GPU drawing, frosted glass, shaders | MIT | Keep its copyright and licence notice |
| [FreeType](https://freetype.org) (pulled in by Visage) | Text rendering | FreeType License (BSD-style) | Credit FreeType in the documentation |
| [glslang](https://github.com/KhronosGroup/glslang), [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) | Build-time shader compiler only; not shipped | BSD-3 / Apache-2.0 | Nothing, they are not in the app |
| [nlohmann/json](https://github.com/nlohmann/json) 3.12.0 | project.json, settings | MIT | Keep the notice |
| [miniaudio](https://github.com/mackron/miniaudio) 0.11.26 | Audio output (WASAPI on Windows, Core Audio on the Mac) | Public domain or MIT-0 | Nothing |
| [FFmpeg](https://ffmpeg.org) 8.1, LGPL build | Reading video frames and every audio file format, writing video with the mix | LGPL v3 (built without GPL or non-free parts) | Link it as separate DLLs the user can replace, ship the LGPL text, say where its source is, do not forbid reverse engineering for debugging those changes |
| [VST3 SDK](https://github.com/steinbergmedia/vst3sdk) 3.8.1 (build 84; pluginterfaces, public.sdk hosting helpers only; in use) | Hosting VST3 plug-ins (Source/Engine/Vst3Host.cpp) | MIT | Keep the notice; the VST name and logo have their own trademark rules |
| [TweetNaCl](https://tweetnacl.cr.yp.to) | Ed25519 check of the serial number (Source/Engine/License.cpp, adapted) | Public domain | Nothing |

System parts, not shipped by us: WinHTTP, DPAPI (crypt32) and Winsock for the web services and the control server, and Windows' own `tar.exe` for unpacking stems.

Not used: JUCE (AGPLv3, or a paid licence above $20,000 a year in revenue).

## FFmpeg

The FFmpeg DLLs come from the LGPL shared build of FFmpeg 8.1 published by FFmpeg-Builds (the Windows builds
linked from ffmpeg.org): `ffmpeg-n8.1.3-41-ga8029b6528-win64-lgpl-shared-8.1.zip`, SHA-256
`03ebc42b7c3956d5397f1033f4caf56d453b99908d47b573ba6c87e4dd72dc43`. They go in `third_party/ffmpeg` (not in git).
Never switch to a `gpl` build: that would make momolay GPL.

Their source is FFmpeg at commit a8029b6528 (`n8.1.3-41`), https://github.com/FFmpeg/FFmpeg/commit/a8029b6528, built with the scripts at https://github.com/FFmpeg-Builds/FFmpeg-Builds. The DLLs sit beside momolay.exe and can be replaced with your own build of the same version.

## Visual C++ runtime

The release zip carries Microsoft's Visual C++ runtime DLLs (msvcp140, msvcp140_atomic_wait, vcruntime140, vcruntime140_1) beside the app, as Microsoft's redistribution terms for Visual Studio allow, so nothing else needs installing.
