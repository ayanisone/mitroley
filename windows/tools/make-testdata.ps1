# Makes the files the self-test reads, in testdata\ (git-ignored), with the FFmpeg in third_party\ffmpeg.
#   click.wav, noise.wav   the two files SelfTest.swift asks for: a short decaying click and white noise, 48 kHz
#   tone44k.wav            1 kHz at -12 dBFS, mono, 44.1 kHz: decoding must resample it and copy it to both sides
#   surround51.flac        5.1 FLAC at 44.1 kHz, 1 s; channel n (1-6, FL FR FC LFE BL BR) is a tone at 300*n Hz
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
$tones = (1..6 | ForEach-Object { "0.25*sin(2*PI*$(300 * $_)*t)" }) -join "|"
Make @("-f", "lavfi", "-i", "aevalsrc=${tones}:s=44100:d=1:c=5.1", "-c:a", "flac", "$out\surround51.flac")
Make @("-f", "lavfi", "-i", "testsrc2=s=320x180:r=25:d=3", "-f", "lavfi", "-i", "sine=f=440:d=3:r=48000", "-c:v", "mpeg4", "-q:v", "3", "-g", "25", "-c:a", "aac", "-shortest", "$out\film.mp4")
# Two cuts of one film for cut detection and the conform, four shots of 2 s at 25 fps (A testsrc2, B mandelbrot,
# C smptehdbars, D testsrc). cuts_a.mp4 is A B C D, cuts at 2, 4, 6. cuts_b.mp4 is the revised cut B A C D with A
# running 3 s: B moved to the front, A moved and lengthened, C and D moved 1 s later.
$src = @("-f", "lavfi", "-i", "testsrc2=s=320x180:r=25:d=4", "-f", "lavfi", "-i", "mandelbrot=s=320x180:r=25", "-f", "lavfi", "-i", "smptehdbars=s=320x180:r=25:d=4", "-f", "lavfi", "-i", "testsrc=s=320x180:r=25:d=4")
$graph = "[0]trim=start_frame=0:end_frame={0},setpts=PTS-STARTPTS[a];[1]trim=start_frame=0:end_frame=50,setpts=PTS-STARTPTS[b];[2]trim=start_frame=0:end_frame=50,setpts=PTS-STARTPTS[c];[3]trim=start_frame=0:end_frame=50,setpts=PTS-STARTPTS[d];{1}concat=n=4:v=1:a=0,format=yuv420p[v]"
Make ($src + @("-filter_complex", ($graph -f 50, "[a][b][c][d]"), "-map", "[v]", "-c:v", "mpeg4", "-q:v", "3", "-g", "25", "$out\cuts_a.mp4"))
Make ($src + @("-filter_complex", ($graph -f 75, "[b][a][c][d]"), "-map", "[v]", "-c:v", "mpeg4", "-q:v", "3", "-g", "25", "$out\cuts_b.mp4"))
"Test files are in $out"
