#!/usr/bin/env python3
"""Render the firmware scene into a real-time GIF and four camera-angle stills."""
# SPDX-License-Identifier: GPL-3.0-only
import argparse
import ctypes as C
from pathlib import Path
import subprocess
import tempfile

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "firmware/src/app/cherry_scene.c"
ORDER = [4, 1, 7, 2, 5, 0, 6, 3]
U32 = C.c_uint32
U8 = C.c_uint8
U16 = C.c_uint16


def render(output, seconds, fps):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        lib_path = str(Path(temp) / "cherry_scene.so")
        subprocess.run(["cc", "-std=c11", "-O2", "-shared", "-fPIC", "-Wall", "-Wextra",
                        "-Werror", str(SOURCE), "-o", lib_path], check=True)
        scene = C.CDLL(lib_path)
        scene.cherry_scene_draw.argtypes = [C.POINTER(U16), U32, C.POINTER(U32), C.POINTER(U8), C.c_int]
        scene.cherry_scene_set_drop.argtypes = [C.c_uint, C.c_uint, U32, U32, U8, U8]
        scene.cherry_scene_init()
        pixels, hits, strengths = (U16*(240*240))(), (U32*8)(), (U8*8)()
        def frame(now, strikes=True):
            for i in range(8): hits[i],strengths[i] = 0,0
            if strikes:
                for event in range(max(0,now//1500-7),now//1500+2):
                    when = 800 + event*1500
                    branch = ORDER[event%8]
                    if when<=now: hits[branch],strengths[branch] = when,105
                    elif when-560<=now:
                        scene.cherry_scene_set_drop(0,branch,when-560,when,105,0)
            scene.cherry_scene_draw(pixels,now,hits,strengths,42)
            # LCD words are stored as big-endian RGB565 bytes.
            data = C.string_at(pixels,240*240*2)
            rgb = bytearray(240*240*3)
            for j in range(0,len(data),2):
                v=(data[j]<<8)|data[j+1]
                r,g,b=(v>>11)&31,(v>>5)&63,v&31
                k=(j>>1)*3
                rgb[k:k+3]=bytes(((r<<3)|(r>>2),(g<<2)|(g>>4),(b<<3)|(b>>2)))
            return Image.frombytes("RGB",(240,240),bytes(rgb))
        frames = [frame(round(i*1000/fps)) for i in range(seconds*fps)]
        # Sample the changing canopy throughout the clip. Sharing one palette
        # keeps the background steady without forcing later hues into pinks.
        count = min(32, len(frames))
        samples = Image.new("RGB", (120, 120 * count))
        for i in range(count):
            frame_index = i * (len(frames) - 1) // max(1, count - 1)
            tile = frames[frame_index].resize((120, 120), Image.Resampling.NEAREST)
            samples.paste(tile, (0, 120 * i))
        master = samples.quantize(colors=246, method=Image.Quantize.MEDIANCUT)
        images = [im.quantize(palette=master,dither=Image.Dither.NONE) for im in frames]
        # GIF stores hundredths of a second. Alternate frame delays to keep
        # the full clip at the firmware clock rate (including common 12 fps).
        delays = [(round((i+1)*100/fps)-round(i*100/fps))*10 for i in range(len(images))]
        images[0].save(output/"cherry-rain.gif",save_all=True,append_images=images[1:],
                       duration=delays,loop=0,disposal=1,optimize=False)
        scene.cherry_scene_init()
        # Four equally spaced azimuths with identical lighting and optics.
        sheet = Image.new("RGB",(488,488),(39,56,63))
        for i,time in enumerate([0,30000,60000,90000]):
            shot=frame(time,False)
            sheet.paste(shot,((i%2)*248,(i//2)*248))
        sheet.save(output/"cherry-rain-orbit.png")

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output",type=Path,default=ROOT/"previews")
    parser.add_argument("--seconds",type=int,default=10)
    parser.add_argument("--fps",type=int,default=12)
    args=parser.parse_args()
    render(args.output,args.seconds,args.fps)
