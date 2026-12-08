"""Writes the page's presets as .vstpreset files that Cubase lists for the plugin.

usage: python make_presets.py OUT_FOLDER
"""
import struct
import sys
from pathlib import Path

CLASS_ID = "6B6E696674794861726D6F6E69657331"   # kClassId in plugin.cpp
STATE_VERSION = 1

# Parameter order and ranges, as in plugin.cpp
RANGES = {"harm": (0, 1.5), "dry": (0, 1.5), "formant": (-12, 12), "width": (0, 1), "detune": (0, 25),
          "reverb": (0, 1), "rough": (0, 1), "scatter": (0, 1), "wobble": (0, 1)}
ORDER = ["harm", "dry", "formant", "width", "detune", "reverb", "rough", "scatter", "wobble",
         "mode", "stack", "track", "freeze", "bypass"]
STACKS = [[0], [0, 12], [-12, 0, 12], [-12, 12], [0, 12, 19], [-24, -12]]

# The PRESETS table from index.html
PRESETS = {
    "First take":  dict(harm=0.9, dry=0.6, formant=0,  width=0.6, detune=7,  reverb=0.25, rough=0,    scatter=0,    wobble=0,   stack=[0],         track=0),
    "Cathedral":   dict(harm=1.0, dry=0.3, formant=0,  width=1,   detune=12, reverb=0.85, rough=0,    scatter=0.15, wobble=0,   stack=[-12, 0, 12], track=0.3),
    "Giants and children": dict(harm=1.0, dry=0.4, formant=0, width=0.8, detune=9, reverb=0.3, rough=0.02, scatter=0, wobble=0.1, stack=[-12, 12], track=1),
    "Alien swarm": dict(harm=0.9, dry=0,   formant=7,  width=1,   detune=25, reverb=0.4,  rough=0.06, scatter=0.3,  wobble=1,   stack=[0, 12, 19], track=0),
    "Monster":     dict(harm=1.1, dry=0,   formant=-8, width=0.4, detune=14, reverb=0.2,  rough=0.25, scatter=0,    wobble=0.2, stack=[-24, -12], track=0),
    "Robot":       dict(mode=1, harm=1.0, dry=0, formant=0, width=0, detune=0,  reverb=0.05, rough=0, scatter=0, wobble=0, stack=[0],         track=0),
    "Robot choir": dict(mode=1, harm=1.0, dry=0, formant=0, width=1, detune=14, reverb=0.6,  rough=0, scatter=0, wobble=0, stack=[-12, 0, 12], track=0),
    "Both worlds": dict(mode=2, harm=0.9, dry=0.3, formant=0, width=0.8, detune=9, reverb=0.4, rough=0, scatter=0, wobble=0, stack=[0, 12], track=0),
    "Whisper cloud": dict(harm=1.2, dry=0, formant=2, width=1, detune=20, reverb=0.8, rough=1, scatter=1, wobble=0.3, stack=[0, 12], track=0),
}


def normalized(p):
    out = []
    for name in ORDER:
        if name in RANGES:
            lo, hi = RANGES[name]
            out.append((p[name] - lo) / (hi - lo))
        elif name == "mode":
            out.append(p.get("mode", 0) / 2)
        elif name == "stack":
            out.append(STACKS.index(p["stack"]) / (len(STACKS) - 1))
        elif name == "track":
            out.append(p["track"])
        else:
            out.append(0.0)  # freeze, bypass off
    return out


def vstpreset(values):
    comp = struct.pack("<ii", STATE_VERSION, len(values)) + struct.pack(f"<{len(values)}d", *values)
    header_size = 4 + 4 + 32 + 8
    list_offset = header_size + len(comp)
    header = b"VST3" + struct.pack("<i", 1) + CLASS_ID.encode("ascii") + struct.pack("<q", list_offset)
    chunk_list = b"List" + struct.pack("<i", 1) + b"Comp" + struct.pack("<qq", header_size, len(comp))
    return header + comp + chunk_list


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    folder.mkdir(parents=True, exist_ok=True)
    for name, p in PRESETS.items():
        (folder / f"{name}.vstpreset").write_bytes(vstpreset(normalized(p)))
        print("wrote", folder / f"{name}.vstpreset")
