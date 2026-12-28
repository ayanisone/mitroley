"""Writes a small session for trying the mixer: testsession/ (git-ignored).

Nine tracks of every kind, a bus with a ready-made sound on it (a group with plug-ins), and a music track that ducks
under the narrator (with its source and the dips in its Volume lane). The narrator and the footsteps get a short
generated WAV each (bursts of noise), so a sidechain made by hand has something to listen to.
Usage: python tools/make_testsession_mixer.py [folder]
"""
import json, math, os, random, struct, sys, uuid, wave

RATE = 48000


def uid():
    return str(uuid.uuid4()).upper()


def fourcc(s):
    return int.from_bytes(s.encode("ascii"), "big")


def write_bursts(path, seconds, bursts, level):
    """Mono 16-bit WAV: silence with bursts of noise at (start, length) seconds, a little smoothed so it sits in the
    speech band."""
    rng = random.Random(7)
    n = int(seconds * RATE)
    frames = bytearray()
    prev = 0.0
    for i in range(n):
        t = i / RATE
        on = any(a <= t < a + d for a, d in bursts)
        v = 0.0
        if on:
            prev = prev * 0.6 + rng.uniform(-1, 1) * 0.4
            v = prev * level * (0.6 + 0.4 * math.sin(t * 2 * math.pi * 4))
        frames += struct.pack("<h", int(max(-1, min(1, v)) * 32767))
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(bytes(frames))


def clip(name, start, duration, file=None):
    c = {"id": uid(), "name": name, "start": start, "duration": duration, "offset": 0, "gain": 0,
         "fadeIn": 0.01, "fadeOut": 0.05, "loop": False, "takes": [], "activeTake": 0, "prompt": "", "pending": 0}
    if file:
        c["takes"] = [{"id": uid(), "file": file, "duration": duration}]
    return c


def track(name, kind, volume=0.0, pan=0.0, file=None, **extra):
    t = {"id": uid(), "name": name, "kind": kind, "volume": volume, "pan": pan, "mute": False, "solo": False,
         "spaceMode": "follow", "send": 1, "lowCut": 20, "highCut": 20000, "spatial": False,
         "position": {"x": pan, "y": 1, "z": 0}, "clips": [clip(name, 1, 8, file)], "automation": {}}
    t.update(extra)
    return t


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "testsession")
    folder = os.path.abspath(folder)
    os.makedirs(folder, exist_ok=True)
    write_bursts(os.path.join(folder, "narrator.wav"), 8, [(0.5, 1.6), (2.8, 2.0), (5.6, 1.5)], 0.7)
    write_bursts(os.path.join(folder, "steps.wav"), 8, [(x * 0.55, 0.12) for x in range(14)], 0.8)

    bus = {"id": uid(), "name": "Radio", "volume": -2.5, "mute": False, "solo": False, "collapsed": False,
           "plugins": [{"id": uid(), "name": "AM radio: " + n, "maker": "Built in", "type": fourcc("aufx"),
                        "subtype": fourcc(c), "manufacturer": fourcc("appl"), "bypass": False, "preset": "AM radio"}
                       for n, c in [("High-pass", "hpas"), ("Low-pass", "lpas"), ("Distortion", "dist"), ("Compressor", "dcmp")]]}
    vo = track("Narrator", "dialogue", -1.0, file="narrator.wav")
    radio = track("Radio voice", "dialogue", -4.0, 0.3, groupID=bus["id"])
    news = track("News bed", "fx", -9.0, -0.4, groupID=bus["id"], fxBeforeFader=True)
    music = track("Score", "music", -6.0, 0.0,
                  duck={"depth": 9, "source": vo["id"]}, lane="volume",
                  automation={"volume": [
                      {"id": uid(), "time": 0.7, "value": 0, "curve": "smooth"},
                      {"id": uid(), "time": 1.0, "value": -9},
                      {"id": uid(), "time": 6.0, "value": -9, "curve": "smooth"},
                      {"id": uid(), "time": 6.6, "value": 0}]})
    tracks = [
        track("Room tone", "ambience", -12.0, 0.0),
        track("City wind", "ambience", -8.5, -0.6, spatial=True, position={"x": -0.6, "y": -0.4, "z": 0.3}),
        track("Footsteps", "foley", -3.0, 0.2, file="steps.wav"),
        track("Cloth", "foley", -10.0, -0.25, mute=True),
        track("Door slam", "fx", 2.0, 0.55),
        vo, radio, news, music,
    ]
    project = {"name": "Mixer test", "fps": 25, "duration": 30, "videoVolume": 0, "tracks": tracks,
               "scenes": [], "spaces": [], "storyboard": "", "storyboardFiles": [], "groups": [bus],
               "masterVolume": -1.5, "mixFormat": "7.1.4",
               "rack": [{"id": uid(), "kind": "limiter", "on": True, "values": {"ceiling": -1, "release": 120}},
                        {"id": uid(), "kind": "loudness", "on": True, "values": {"target": -14}}]}
    with open(os.path.join(folder, "project.json"), "w", encoding="utf-8") as f:
        json.dump(project, f, indent=2, sort_keys=True)
    print("Wrote", os.path.join(folder, "project.json"))


if __name__ == "__main__":
    main()
