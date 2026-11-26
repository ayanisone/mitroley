# Makes the files the self-test reads, in testdata\ (git-ignored), with the FFmpeg in third_party\ffmpeg.
#   click.wav, noise.wav   the two files SelfTest.swift asks for: a short decaying click and white noise, 48 kHz
#   tone44k.wav            1 kHz at -12 dBFS, mono, 44.1 kHz: decoding must resample it and copy it to both sides
#   film.mp4               3 s at 25 fps, 320x180, picture that changes every frame, with a 440 Hz tone
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$ff = Join-Path $root "third_party\ffmpeg\bin\ffmpeg.exe"
if (-not (Test-Path $ff)) { throw "Run tools\get-ffmpeg.ps1 first" }
$out = Join-Path $root "testdata"
New-Item -ItemType Directory -Force $out | Out-Null
function Make([string[]]$a) { & $ff -hide_banner -loglevel error -y @a; if ($LASTEXITCODE) { throw "ffmpeg failed: $a" } }
Make @("-f", "lavfi", "-i", "anoisesrc=d=0.05:c=white:a=0.9:r=48000:s=1,afade=t=out:st=0:d=0.05:curve=exp", "-ac", "2", "-c:a", "pcm_s16le", "$out\click.wav")
Make @("-f", "lavfi", "-i", "anoisesrc=d=1.5:c=white:a=0.25:r=48000:s=2", "-ac", "2", "-c:a", "pcm_s16le", "$out\noise.wav")
Make @("-f", "lavfi", "-i", "aevalsrc=0.2511886432*sin(2*PI*1000*t):s=44100:d=2", "-ac", "1", "-c:a", "pcm_f32le", "$out\tone44k.wav")
Make @("-f", "lavfi", "-i", "testsrc2=s=320x180:r=25:d=3", "-f", "lavfi", "-i", "sine=f=440:d=3:r=48000", "-c:v", "mpeg4", "-q:v", "3", "-g", "25", "-c:a", "aac", "-shortest", "$out\film.mp4")
"Test files are in $out"
