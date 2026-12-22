"""Generate the seven original default bell cues (requires ffmpeg)."""
from pathlib import Path
import math
import subprocess
import struct
import wave
import tempfile
root = Path(__file__).resolve().parent.parent / "resources"
root.mkdir(exist_ok=True)
rates = {"d1": 1568, "d2": 1397, "d3": 1245, "d4": 1047, "d56": 880, "d78": 784, "d912": 659}
sr = 44100
duration = .29
for name, freq in rates.items():
    with tempfile.TemporaryDirectory() as tmp:
        wav = Path(tmp) / "bell.wav"
        with wave.open(str(wav), "wb") as w:
            w.setparams((1, 2, sr, 0, "NONE", "not compressed"))
            samples = []
            for i in range(int(sr * duration)):
                t = i / sr
                attack = min(1, t / .0025)
                end = min(1, (duration-t) / .025)
                tone = (math.sin(2*math.pi*freq*t)*math.exp(-t*17)
                        + .30*math.sin(2*math.pi*freq*2.01*t)*math.exp(-t*30)
                        + .12*math.sin(2*math.pi*freq*3.98*t)*math.exp(-t*53))
                samples.append(struct.pack("<h", int(16000*attack*end*tone)))
            w.writeframes(b"".join(samples))
        subprocess.run(["ffmpeg","-v","error","-y","-i",str(wav),"-codec:a","libmp3lame","-b:a","128k",str(root/(name+".mp3"))], check=True)
