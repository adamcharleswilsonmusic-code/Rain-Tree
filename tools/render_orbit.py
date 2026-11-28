#!/usr/bin/env python3
"""Render one two-minute orbit with stereo sound from the same C code as the FM-1."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DURATION = 120
FPS = 25


def main():
    ffmpeg = os.environ.get("FFMPEG") or shutil.which("ffmpeg")
    if not ffmpeg:
        candidate = Path("/Applications/Shutter Encoder.app/Contents/app/Library/ffmpeg")
        if not candidate.is_file():
            raise SystemExit("Set FFMPEG to an installed ffmpeg binary.")
        ffmpeg = str(candidate)
    destination = ROOT / "previews/cherry-rain.mp4"
    destination.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as folder:
        tmp = Path(folder)
        host = tmp / "render"
        audio = tmp / "performance.s16"
        silent = tmp / "orbit.mp4"
        video = tmp / destination.name
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-DOM_HOST",
            ROOT / "tools/preview_performance.c", ROOT / "firmware/src/app/cherry_scene.c",
            ROOT / "firmware/src/dsp/cherry_audio.c", ROOT / "firmware/src/dsp/cherry_fx.c", "-o", host,
        ], check=True)
        flags = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y"]
        with subprocess.Popen([host, audio, str(DURATION)], stdout=subprocess.PIPE) as renderer:
            try:
                subprocess.run(flags + [
                    "-f", "rawvideo", "-pixel_format", "rgb565be", "-video_size", "240x240",
                    "-framerate", str(FPS), "-i", "pipe:0", "-vf", "scale=480:480:flags=neighbor",
                    "-c:v", "libx264", "-preset", "veryfast", "-crf", "17",
                    "-pix_fmt", "yuv420p", silent,
                ], stdin=renderer.stdout, check=True)
            finally:
                renderer.stdout.close()
            if renderer.wait():
                raise SystemExit("The instrument preview renderer failed.")
        if audio.stat().st_size != DURATION * 44100 * 2 * 2:
            raise SystemExit("The audio and video durations differ.")
        subprocess.run(flags + [
            "-i", silent, "-f", "s16le", "-ar", "44100", "-ac", "2", "-i", audio,
            "-c:v", "copy", "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", video,
        ], check=True)
        video.replace(destination)
    print(destination)


if __name__ == "__main__":
    main()
