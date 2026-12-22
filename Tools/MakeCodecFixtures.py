"""Regenerate small original audio samples. FFmpeg is not a build or runtime dependency."""
from pathlib import Path
import shutil
import subprocess

root = Path(__file__).resolve().parents[1]
dest = root / "Tests/Fixtures"
dest.mkdir(exist_ok=True)
ffmpeg = shutil.which("ffmpeg")
if not ffmpeg:
    from imageio_ffmpeg import get_ffmpeg_exe
    ffmpeg = get_ffmpeg_exe()
for suffix, codec in (("ogg", "libvorbis"), ("mp3", "libmp3lame"), ("flac", "flac")):
    subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i",
                    root / "Samples/Sounds/spark.wav", "-ar", "44100", "-ac", "2",
                    "-af", "pan=stereo|c0=c0|c1=0.35*c0", "-map_metadata", "-1",
                    "-bitexact", "-c:a", codec, dest / ("spark." + suffix)], check=True)
# 5.1: tones of strength .1 to .6; the bass (channel 3) gets a low one, because Vorbis cuts the rest there.
tones = "|".join(f"{(c + 1) / 10}*sin(2*PI*{400 * (c + 1) if c != 3 else 100}*t)" for c in range(6))
subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                f"aevalsrc={tones}:c=5.1:s=48000:d=0.1", "-map_metadata", "-1", "-bitexact",
                "-c:a", "libvorbis", dest / "surround.ogg"], check=True)
