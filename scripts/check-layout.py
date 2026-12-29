#!/usr/bin/env python3
"""Finds texts that don't fit after a translation, from two runs of the screenshot test (demo build):

  BELDEX_GUI_LANGUAGE=en BELDEX_GUI_TOUR=ui BELDEX_GUI_TOUR_TEXTS=1 BELDEX_GUI_SHOTS=<dir> <app>    and the same with another language
  scripts/check-layout.py <English dir>/texts.jsonl <other dir>/texts.jsonl translations/beldex-gui_<code>.ts

Reports texts that are cut off, wider than their button, beyond the window or drawn over each other, unless English has
the same there, and texts that are still English.
"""
import json, re, sys
from collections import defaultdict
import xml.etree.ElementTree as ET


def load(path):
    shots = defaultdict(list)
    for line in open(path, encoding="utf-8"):
        t = json.loads(line)
        shots[t["shot"]].append(t)
    return shots


def problems(items):
    out = []
    for t in items:
        if t["cut"]:
            out.append(("cut off", t["text"]))
        if t["box"]:
            left, right = map(float, t["box"].split(","))
            if t["x"] < left - 1 or t["x"] + t["w"] > right + 1:
                out.append(("wider than its button", t["text"]))
        if t.get("panel"):
            left, right = map(float, (t["box"] or f"{t['x']},{t['x'] + t['w']}").split(","))
            if right > float(t["panel"].split(",")[1]) + 1:
                out.append(("outside its panel", t["text"]))
        if t["x"] + t["w"] > t["winW"] + 1 or t["x"] < -1:
            out.append(("beyond the window", t["text"]))
    for i, a in enumerate(items):
        for b in items[i + 1:]:
            if a["layer"] != b["layer"]:
                continue
            w = min(a["x"] + a["w"], b["x"] + b["w"]) - max(a["x"], b["x"])
            h = min(a["y"] + a["h"], b["y"] + b["h"]) - max(a["y"], b["y"])
            if w > 3 and h > 5:
                out.append(("drawn over each other", a["text"] + "  <>  " + b["text"]))
    return out


english, other = load(sys.argv[1]), load(sys.argv[2])
sources = set()
for m in ET.parse(sys.argv[3]).getroot().iter("message"):
    src, t = m.findtext("source"), m.find("translation")
    if m.get("numerus") != "yes" and " " in src and "%" not in src and (t.text or "") != src:
        sources.add(src)
n, seen = 0, set()
for shot, items in other.items():
    base = [k for k, _ in problems(english.get(shot, []))]
    found = problems(items)
    for kind in ("cut off", "wider than its button", "outside its panel", "beyond the window", "drawn over each other"):
        mine = [x for k, x in found if k == kind]
        if len(mine) > base.count(kind):
            for x in mine:
                if (kind, x) not in seen:
                    seen.add((kind, x))
                    n += 1
                    print(f"{shot}: {kind}: {x[:200]!r}")
    for t in items:
        if t["text"] in sources and ("english", t["text"]) not in seen:
            seen.add(("english", t["text"]))
            n += 1
            print(f"{shot}: still English: {t['text'][:160]!r}")
print(f"{len(other)} screens: " + (f"{n} to look at" if n else "all fine"))
sys.exit(1 if n else 0)
