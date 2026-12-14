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
