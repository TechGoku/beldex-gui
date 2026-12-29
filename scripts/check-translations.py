#!/usr/bin/env python3
"""Checks translations/*.ts: nothing missing, placeholders and plural forms right, spacing and endings kept.

  cmake --build <build dir> --target update_translations   # first: brings the files up to date with the app's texts
  scripts/check-translations.py
"""
import glob, os, re, sys
import xml.etree.ElementTree as ET

FORMS = {"de": 2, "es": 2, "fr": 2, "pt_BR": 2, "ru": 3, "en": 2}
KEEP = ["BDX", "BNS", "Beldex", "beldexd", "prepare_registration", "register_master_node", "SigV1", "YYYY-MM-DD", "mainnet", "testnet", "devnet", "Windows Hello", "JSON"]
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "translations")
bad = 0


def complain(lang, source, what):
    global bad
    bad += 1
    print(f"{lang}: {what}\n    {source[:140]!r}")


sources = {}
for path in sorted(glob.glob(os.path.join(root, "beldex-gui_*.ts"))):
    lang = os.path.basename(path)[len("beldex-gui_"):-3]
    seen = set()
    for ctx in ET.parse(path).getroot().iter("context"):
        for m in ctx.iter("message"):
            src, t = m.findtext("source") or "", m.find("translation")
            seen.add((ctx.findtext("name"), src, m.findtext("comment") or ""))
            plural = m.get("numerus") == "yes"
            forms = [f.text or "" for f in t.findall("numerusform")] if plural else [t.text or ""]
            if t.get("type") in ("unfinished", "vanished", "obsolete") or not all(f.strip() for f in forms):
                complain(lang, src, "not translated")
                continue
            if plural and len(forms) != FORMS[lang]:
                complain(lang, src, f"needs {FORMS[lang]} plural forms, has {len(forms)}")
            for f in forms:
                want, got = sorted(set(re.findall(r"%(?:\d+|n)", src))), sorted(set(re.findall(r"%(?:\d+|n)", f)))
                if want != got:
                    complain(lang, src, f"placeholders {got} instead of {want}: {f[:120]!r}")
                if re.match(r"\s*", src).group() != re.match(r"\s*", f).group() or re.search(r"\s*$", src).group() != re.search(r"\s*$", f).group():
                    complain(lang, src, f"spaces or line ends at the start or end differ: {f[:120]!r}")
                if src.count("\n") != f.count("\n"):
                    complain(lang, src, "line breaks differ")
                if bool(re.search(r"\S…$", src)) != bool(re.search(r"\S…$", f)) and not src.endswith(" …"):
                    complain(lang, src, f"the … at the end differs: {f[:120]!r}")
                if lang != "en":
                    for k in KEEP:
                        if re.search(rf"\b{k}\b", src) and k.lower() not in f.lower():
                            complain(lang, src, f"{k} is missing: {f[:120]!r}")
    if lang != "en":
        sources[lang] = seen
for lang, seen in sources.items():
    for other, theirs in sources.items():
        for ctx, src, _ in sorted(theirs - seen):
            complain(lang, src, f"missing from the file (it is in {other})")
print(f"{len(sources)} languages, {max(map(len, sources.values()), default=0)} texts: " + (f"{bad} problems" if bad else "all fine"))
sys.exit(1 if bad else 0)
