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
# Three to eight channels. Channel c (in the order of WAVE) has its own strength, (c + 1) / 10, and its
# own tone; the low-frequency one, channel 3 from 5.1 on, gets 100 Hz, because Vorbis cuts the rest there.
for count, layout in ((3, "3.0"), (4, "quad"), (5, "5.0"), (6, "5.1"), (7, "6.1"), (8, "7.1")):
    tones = "|".join(f"{(c + 1) / 10}*sin(2*PI*{100 if c == 3 and count > 5 else 400 * (c + 1)}*t)" for c in range(count))
    subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                    f"aevalsrc={tones}:c={layout}:s=48000:d=0.1", "-map_metadata", "-1", "-bitexact",
                    "-c:a", "libvorbis", dest / ("surround.ogg" if count == 6 else f"surround{count}.ogg")], check=True)
# Vorbis and FLAC inside Ogg, cut into many pages.
for suffix, codec in (("ogg", "libvorbis"), ("oga", "flac")):
    subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "sine=440:r=8000:d=0.5",
                    "-map_metadata", "-1", "-bitexact", "-c:a", codec, "-frame_size", "256", "-page_duration", "20000",
                    "-f", "ogg", dest / ("pages." + suffix)], check=True)
