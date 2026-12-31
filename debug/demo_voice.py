#!/usr/bin/env python3
"""demo_voice - the clips the Demo panel plays, from the phrases of a voice file.

    ./demo_voice.py                                   every line of demos/voice
    ./demo_voice.py cloonix/a2b.py                    the lines of one demo
    ./demo_voice.py ../toy_targz/frr_demo/voice       every line of a toy
    ./demo_voice.py ../toy_targz/frr_demo/voice ospf_sample.py
    ./demo_voice.py --missing     the clips of every voice file missing or
                                  saying another phrase
    ./demo_voice.py --check       those are said, nothing made: exit 1 with any

A line of a voice file is "<area>/<demo>.py  <phrase>", said as the demo
starts, or "<area>/<demo>.py  act <n>  <phrase>", said as its act n starts.
The clips of demos/voice are audio/<area>/<demo>.ogg and
audio/<area>/<demo>.act<n>.ogg of jscloonix, those of a toy
<name>_demo/audio/<demo>.ogg and <demo>.act<n>.ogg. PANEL gives the clips of
the Demo panel itself, audio/<name>.ogg. A clip nobody asks for is removed.
Each clip carries its phrase, the PHRASE tag of its OpusTags, made bit
exact: the same phrase gives the same file.

The clips are files of the tree: a build makes none and never asks for the
voice, doitall.sh runs --check. This script is run by hand when a phrase
changes, on a machine that has internet: the first time it makes a python
venv with kokoro-onnx, and the two files of its model, in ~/kokoro
(KOKORO_DIR).
"""
import glob
import os
import shutil
import subprocess
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TREE = os.path.dirname(HERE)
LIST = os.path.abspath(os.path.join(HERE, "..", "demos", "voice"))
AUDIO = os.path.abspath(os.path.join(HERE, "..", "cloonix", "cloonsrc", "jscloonix",
                                     "jscloonix", "audio"))
MODEL = os.path.abspath(os.path.expanduser(os.environ.get("KOKORO_DIR",
                                                          "~/kokoro")))
VENV = os.path.join(MODEL, "venv")
FILES = ("kokoro-v1.0.onnx", "voices-v1.0.bin")
URL = ("https://github.com/thewh1teagle/kokoro-onnx/releases/download/"
       "model-files-v1.0/")
VOICE = "bf_emma"          # british english, female
SPEED = 0.9                # a little slower than trained, for a foreign ear
PAUSE = 0.5                # seconds between two sentences
BITRATE = "12k"            # opus of speech: the clips ship in every bundle and toy

# the Demo panel's own clips: a demo stopped, before the browser reads why
PANEL = {"demo_failed": "The demo stopped. Here is why."}

def phrases(path, toy):
    """{clip path: (demo, phrase)}; a toy names its clips without the area."""
    out = {}
    audio = os.path.join(os.path.dirname(path), "audio") if toy else AUDIO
    for ln in open(path):
        if not ln.strip() or ln.startswith("#"):
            continue
        w = ln.split(None, 3)
        base = os.path.basename(w[0]) if toy else w[0]
        if w[1] == "act" and len(w) == 4 and w[2].isdigit():
            clip, text = "%s.act%s.ogg" % (base[:-3], w[2]), w[3]
        else:
            clip, text = base[:-3] + ".ogg", ln.split(None, 1)[1]
        out[os.path.join(audio, clip)] = (w[0], text.strip())
    if not toy:
        for name, text in PANEL.items():
            out[os.path.join(AUDIO, name + ".ogg")] = (name, text)
    return out, audio

def clip_phrase(path):
    """The PHRASE tag of an ogg opus clip, None without; the OpusTags packet
    is the first of the second page, whole in it."""
    data = open(path, "rb").read()
    at = data.find(b"OpusTags")
    if at < 0:
        return None
    try:
        at += 8
        at += 4 + int.from_bytes(data[at:at + 4], "little")
        n = int.from_bytes(data[at:at + 4], "little")
        at += 4
        for _ in range(n):
            size = int.from_bytes(data[at:at + 4], "little")
            tag = data[at + 4:at + 4 + size].decode("utf-8")
            at += 4 + size
            if tag.upper().startswith("PHRASE="):
                return tag[len("PHRASE="):]
    except (UnicodeDecodeError, ValueError):
        return None
    return None

def step(cmd, fix):
    print(" ".join(cmd))
    if subprocess.run(cmd).returncode:
        sys.exit("%s failed, %s" % (cmd[0], fix))

def kokoro():
    """Kokoro of the venv of MODEL, the venv made the first time and this
    script played again by its python"""
    try:
        from kokoro_onnx import Kokoro
        return Kokoro
    except ImportError:
        pass
    py = os.path.join(VENV, "bin", "python3")
    if os.path.realpath(sys.prefix) == os.path.realpath(VENV):
        sys.exit("kokoro_onnx is not in %s, remove it and run again:\n"
                 "rm -rf %s" % (VENV, VENV))
    if not os.path.exists(py):
        os.makedirs(MODEL, exist_ok=True)
        step([sys.executable, "-m", "venv", VENV],
             "python3-venv is needed:\nsudo apt install python3-venv")
    if subprocess.run([py, "-c", "import kokoro_onnx"],
                      stderr=subprocess.DEVNULL).returncode:
        step([py, "-m", "pip", "install", "kokoro-onnx"],
             "kokoro-onnx takes python 3.10 to 3.13")
    os.execv(py, [py, os.path.abspath(__file__)] + sys.argv[1:])

def model():
    """The two files of the model in MODEL, fetched the first time"""
    for f in FILES:
        path = os.path.join(MODEL, f)
        if os.path.exists(path):
            continue
        print("fetching %s" % (URL + f))
        try:
            urllib.request.urlretrieve(URL + f, path + ".part")
        except OSError as err:
            sys.exit("%s: %s, fetch it by hand:\ncd %s\nwget %s"
                     % (URL + f, err, MODEL, URL + f))
        os.rename(path + ".part", path)
    return [os.path.join(MODEL, f) for f in FILES]

def speak(tts, text, out):
    import numpy
    parts = []
    for sentence in text.replace(". ", ".\n").split("\n"):
        samples, rate = tts.create(sentence, voice=VOICE, speed=SPEED,
                                   lang="en-gb")
        parts += [samples, numpy.zeros(int(rate * PAUSE), numpy.float32)]
    os.makedirs(os.path.dirname(out), exist_ok=True)
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "f32le",
                    "-ar", str(rate), "-ac", "1", "-i", "-",
                    "-c:a", "libopus", "-b:a", BITRATE, "-application", "voip",
                    "-fflags", "+bitexact", "-flags:a", "+bitexact",
                    "-metadata", "PHRASE=" + text, out],
                   input=numpy.concatenate(parts[:-1]).tobytes(), check=True)

def missing():
    """[(clip, phrase)] of every voice file, the tree's and its toys', the
    clip not there or saying another phrase"""
    todo = []
    for path, toy in [(LIST, False)] + [
            (v, True) for v in sorted(glob.glob(os.path.join(
                TREE, "toy_targz", "*_demo", "voice")))]:
        clips, _ = phrases(path, toy)
        todo += [(out, text) for out, (_, text) in sorted(clips.items())
                 if not os.path.exists(out) or clip_phrase(out) != text]
    return todo

def voice():
    if not shutil.which("ffmpeg"):
        sys.exit("ffmpeg is needed:\nsudo apt install ffmpeg")
    return kokoro()(*model())

def main():
    args = sys.argv[1:]
    if args in (["--missing"], ["--check"]):
        todo = missing()
        tts = voice() if todo and args == ["--missing"] else None
        for out, text in todo:
            if tts:
                speak(tts, text, out)
            print("%s %s" % ("made" if tts else "no clip",
                             os.path.relpath(out, TREE)))
        return int(bool(todo) and not tts)
    toy = bool(args) and os.path.basename(args[0]) == "voice"
    path = os.path.abspath(args.pop(0)) if toy else LIST
    clips, audio = phrases(path, toy)
    tts = voice()
    for old in glob.glob(os.path.join(audio, "**", "*.ogg"), recursive=True):
        if old not in clips:
            os.remove(old)
            print("removed %s" % os.path.relpath(old, audio))
    for out, (demo, text) in sorted(clips.items()):
        if args and demo not in args and os.path.basename(demo) not in args:
            continue
        speak(tts, text, out)
        print("%-40s %6d bytes  %s" % (os.path.relpath(out, audio),
                                       os.path.getsize(out), text))

    return 0

if __name__ == "__main__":
    sys.exit(main())
