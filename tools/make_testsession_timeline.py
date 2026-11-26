# Writes a small session for trying the timeline: generated WAVs, a 30 s film and a project.json in the format
# ModelJSON reads. The film is the test film looped with its colours drifting, made with FFmpeg.
# Usage: python -I tools/make_testsession_timeline.py <folder> [ffmpeg.exe] [film.mp4]
import json, math, os, random, shutil, struct, subprocess, sys, uuid, wave

SR = 48000
folder = sys.argv[1]
audio = os.path.join(folder, "Audio")
os.makedirs(audio, exist_ok=True)
random.seed(7)

def uid():
    return str(uuid.uuid4()).upper()

def write_wav(name, seconds, sample):
    path = os.path.join(audio, name)
    n = int(seconds * SR)
    with wave.open(path, "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
        frames = bytearray()
        for i in range(n):
            l, r = sample(i / SR)
            frames += struct.pack("<hh", int(max(-1, min(1, l)) * 32000), int(max(-1, min(1, r)) * 32000))
        w.writeframes(bytes(frames))
    return "Audio/" + name, seconds

def wind(t):
    s = 0.25 + 0.2 * math.sin(t * 0.7) + 0.1 * math.sin(t * 2.3)
    return random.uniform(-1, 1) * s, random.uniform(-1, 1) * s

def steps(t):
    k = t % 0.55
    e = math.exp(-k * 38) if k < 0.25 else 0
    v = random.uniform(-1, 1) * e * 0.9
    return v, v

def whoosh(t):
    e = math.sin(math.pi * min(1, t / 1.6)) ** 2
    v = random.uniform(-1, 1) * e * 0.7
    return v, v

def hit(t):
    e = math.exp(-t * 6)
    v = (random.uniform(-1, 1) * 0.6 + math.sin(t * 2 * math.pi * 70) * 0.5) * e
    return v, v

def tone(t):
    e = 0.4 + 0.2 * math.sin(t * 1.3)
    v = (math.sin(t * 2 * math.pi * 220) + 0.5 * math.sin(t * 2 * math.pi * 330)) * 0.35 * e
    return v, v * 0.9

files = {
    "wind": write_wav("wind.wav", 12, wind),
    "steps": write_wav("steps.wav", 6, steps),
    "whoosh": write_wav("whoosh.wav", 1.6, whoosh),
    "whoosh2": write_wav("whoosh2.wav", 1.6, whoosh),
    "hit": write_wav("hit.wav", 1.2, hit),
    "music": write_wav("music.wav", 14, tone),
}

def take(key):
    f, d = files[key]
    return {"id": uid(), "file": f, "duration": d}

def clip(name, start, duration, key=None, **extra):
    c = {"id": uid(), "name": name, "start": start, "duration": duration, "offset": 0, "gain": 0,
         "fadeIn": 0.01, "fadeOut": 0.05, "loop": False, "takes": [take(key)] if key else [], "activeTake": 0,
         "prompt": "", "pending": 0}
    c.update(extra)
    return c

def track(name, kind, clips, **extra):
    t = {"id": uid(), "name": name, "kind": kind, "volume": 0, "pan": 0, "mute": False, "solo": False,
         "spaceMode": "follow", "send": 1, "lowCut": 20, "highCut": 20000, "spatial": kind in ("foley", "fx"),
         "position": {"x": 0, "y": 1, "z": 0}, "clips": clips, "automation": {}}
    t.update(extra)
    return t

hall = {"id": uid(), "name": "Hall", "hue": 0.58, "reverb": "largeHall", "wet": 0.3, "tone": 9000, "echo": 0,
        "echoTime": 0.18, "echoFeedback": 0.3, "muffle": 20000, "dryTrim": 0, "ambiencePrompt": ""}
street = {"id": uid(), "name": "Street", "hue": 0.08, "reverb": "smallRoom", "wet": 0.12, "tone": 9000, "echo": 0,
          "echoTime": 0.18, "echoFeedback": 0.3, "muffle": 20000, "dryTrim": 0, "ambiencePrompt": ""}

scenes = [
    {"id": uid(), "start": 0, "end": 7.5, "name": "Opening clouds", "spaceID": street["id"], "transition": 0.12, "note": ""},
    {"id": uid(), "start": 7.5, "end": 15, "name": "Into the hall", "spaceID": hall["id"], "transition": 1.2, "note": ""},
    {"id": uid(), "start": 15, "end": 22, "name": "Footsteps", "spaceID": hall["id"], "transition": 0.12, "note": "", "status": "new"},
    {"id": uid(), "start": 22, "end": 30, "name": "Outside again", "spaceID": street["id"], "transition": 0.8, "note": ""},
]

# Two clips that overlap by 0.6 s with matching fades: a crossfade.
a = clip("Whoosh A", 3.0, 1.5, "whoosh", fadeIn=0.2, fadeOut=0.6)
b = clip("Whoosh B", 3.9, 1.5, "whoosh2", fadeIn=0.6, fadeOut=0.3, fadeInShape="sCurve")
a["fadeOutShape"] = "sCurve"

ambience = track("Ambience A", "ambience", [clip("Wind bed", 0.5, 24, "wind", loop=True, fadeIn=1.5, fadeOut=2.0)],
                 lane="volume")
ambience["automation"]["volume"] = [
    {"id": uid(), "time": 1.0, "value": -6}, {"id": uid(), "time": 6.0, "value": 0},
    {"id": uid(), "time": 9.0, "value": -12, "curve": "smooth"}, {"id": uid(), "time": 14.0, "value": -3, "curve": "hold"},
    {"id": uid(), "time": 18.0, "value": 2}, {"id": uid(), "time": 26.0, "value": -9},
]
group = {"id": uid(), "name": "SFX", "volume": 0, "mute": False, "solo": False, "collapsed": False}
foley = track("Foley", "foley", [clip("Steps on stone", 15.2, 6, "steps", fadeOut=0.3)], groupID=group["id"])
hit_clip = clip("Door slam", 9.0, 1.2, "hit", fadeOut=0.4)
hit_clip["takes"].append(take("whoosh"))
fx = track("FX", "fx", [a, b, hit_clip,
                        clip("Thunder", 12.0, 2.5, None, prompt="distant thunder roll"),
                        clip("Muted hit", 20.0, 1.2, "hit", muted=True)], groupID=group["id"])
music = track("Score", "music", [clip("Theme", 8.0, 14, "music", fadeIn=2, fadeOut=3, fadeOutShape="slow")], spaceMode="dry")

here = os.path.dirname(os.path.abspath(__file__))
ffmpeg = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, "..", "third_party", "ffmpeg", "bin", "ffmpeg.exe")
film = sys.argv[3] if len(sys.argv) > 3 else os.path.join(here, "..", "testdata", "film.mp4")
video = None
if os.path.exists(ffmpeg) and os.path.exists(film):
    out = os.path.join(folder, "film.mp4")
    subprocess.run([ffmpeg, "-y", "-v", "error", "-stream_loop", "-1", "-i", film, "-t", "30",
                    "-vf", "hue=h=t*11:s=1.2", "-an", "-c:v", "mpeg4", "-q:v", "4", out], check=False)
    if os.path.exists(out):
        video = {"path": "film.mp4", "duration": 30.0, "fps": 25, "width": 320, "height": 180}

project = {"name": "Timeline test", "fps": 25, "duration": 30, "videoVolume": 0, "tracks": [ambience, foley, fx, music],
           "scenes": scenes, "spaces": [hall, street], "storyboard": "", "storyboardFiles": [], "groups": [group],
           "loopStart": 12.0, "loopEnd": 16.5}
if video:
    project["video"] = video
with open(os.path.join(folder, "project.json"), "w") as f:
    json.dump(project, f, indent=2, sort_keys=True)
print("wrote", folder)
