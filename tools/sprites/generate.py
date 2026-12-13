#!/usr/bin/env python3
"""Aircraft sprite masters and liveries from a Gemini image model (docs/sprites_proposal.md).

  uv run --with google-genai --with pillow python tools/sprites/generate.py models
  ... generate.py anchor                 the style anchor, from the A320 proxy (anchors/style_anchor.png)
  ... generate.py masters [TYPE ...]     Stage 1: white airframes (anchors/<TYPE>_WHITE.png)
  ... generate.py liveries [--only B748_DLH] [--force]   Stage 2: raw/<TYPE>_<ICAO>.png
  ... generate.py describe               fill in missing livery descriptions (web search) in fleet.json
  ... generate.py reroll [--max 3]       regenerate liveries the check failed
  ... generate.py check [--only B748_DLH]   compare each livery with the airline's real one
                                         (vision model + web search); raw/checks.json

Shape comes from proxy.py's grey renders (anchors/<TYPE>_PROXY.png): the model
restyles a proxy into a white master, then repaints that master for each
livery, so the pose, outline, windows and size stay the same throughout.

The key comes from GEMINI_API_KEY, or a line GEMINI_API_KEY=... in tools/sprites/.env
(gitignored). The model from --model, GEMINI_IMAGE_MODEL, or the default below.
Existing outputs are kept unless --force. Every image goes on a flat magenta
background (image models don't give transparency); build.py keys it out.
"""
import argparse
import re
import hashlib
import io
import json
import os
import shutil
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ANCHORS, RAW, REFS = HERE / "anchors", HERE / "raw", HERE / "refs"
LOGOS = ROOT / "assets" / "logos" / "src"
DEFAULT_MODEL = "gemini-3-pro-image"
CHECK_MODEL = os.environ.get("GEMINI_CHECK_MODEL", "gemini-3.8-flash")  # reads images, searches the web

BACKGROUND = ("Flat solid pure magenta background (#FF00FF) filling the whole image, "
              "with no gradient, floor, horizon, shadow or reflection.")
STYLE = ("Clean matte flat-shaded vector-like illustration: smooth simple shading, soft daylight "
         "from the upper left, no black ink outlines, no fine panel lines, no text other than "
         "the airline's own markings, no sky, no ground, no drop shadow.")
GUIDE = ("The first image is a rough grey massing model used only as a layout guide. Match its camera angle "
         "and pose (nose toward the lower right), the aircraft's size and position in the frame, its overall "
         "proportions, and where the wings, engines and tail are. Do not copy its surfaces or simplifications: "
         "draw the real aircraft as it actually looks, with its true nose and cockpit window shape, a straight "
         "cabin window line along the fuselage, real engine nacelles and pylons, the wing-to-body fairing, "
         "flap track fairings and correct tail shapes. Do not mirror, rotate, move or resize the aircraft.")
SURFACES = ("A colour edge along the fuselage runs straight on past the wing: it does not follow or climb over the "
            "bulging wing-to-body fairing, and the shading on the first image's fairing is not a paint edge. ")
KEEP = ("Keep exactly the first image's camera angle and pose, outline, proportions, size and position in the "
        "frame, every part, and its windows. Do not mirror, rotate, move or resize the aircraft.")


def fleet():
    return json.loads((HERE / "fleet.json").read_text())


def api_key():
    key = os.environ.get("GEMINI_API_KEY")
    env = HERE / ".env"
    if not key and env.exists():
        for line in env.read_text().splitlines():
            if line.strip().startswith("GEMINI_API_KEY="):
                key = line.split("=", 1)[1].strip().strip('"').strip("'")
    if not key:
        sys.exit("No GEMINI_API_KEY: export it, or put GEMINI_API_KEY=... in tools/sprites/.env")
    return key


def client():
    from google import genai
    return genai.Client(api_key=api_key())


def pure_background(im):
    """The model sometimes returns a duller magenta, which would key out as a half-clear smear: shift it, and its
    share of the edge pixels, to exactly #FF00FF. Anything that isn't a flat magenta-ish background is left alone."""
    import numpy as np
    a = np.asarray(im).astype(np.float32) / 255
    edge = np.concatenate([a[:8].reshape(-1, 3), a[-8:].reshape(-1, 3), a[:, :8].reshape(-1, 3), a[:, -8:].reshape(-1, 3)])
    bg = np.median(edge, 0)
    level = min(bg[0], bg[2]) - bg[1]
    if level < 0.4 or level > 0.95 or np.percentile(np.abs(edge - bg).max(1), 95) > 0.12:
        return im
    share = np.clip((np.minimum(a[..., 0], a[..., 2]) - a[..., 1]) / level, 0, 1)
    share[share < 0.08] = 0  # paint
    out = a + share[..., None] * (np.array([1, 0, 1], np.float32) - bg)
    from PIL import Image
    return Image.fromarray((np.clip(out, 0, 1) * 255).round().astype(np.uint8))


def generate(cli, model, prompt, refs, out, manifest):
    """One image from prompt + reference images, saved as PNG at out."""
    from google.genai import types
    from PIL import Image

    contents = [prompt] + [Image.open(r) for r in refs]
    for attempt in range(3):
        try:
            resp = cli.models.generate_content(
                model=model, contents=contents,
                config=types.GenerateContentConfig(
                    response_modalities=["IMAGE", "TEXT"],
                    image_config=types.ImageConfig(aspect_ratio="1:1")))  # another shape stretches the aircraft
            break
        except Exception as e:  # rate limits and transient errors: back off, then give up
            if attempt == 2:
                raise
            print(f"  retrying after error: {e}")
            time.sleep(10 * (attempt + 1))
    for cand in resp.candidates or []:
        for part in (cand.content.parts if cand.content else []) or []:
            if getattr(part, "inline_data", None) and part.inline_data.data:
                out.parent.mkdir(parents=True, exist_ok=True)
                pure_background(Image.open(io.BytesIO(part.inline_data.data)).convert("RGB")).save(out)
                manifest[out.name] = {"model": model, "prompt_sha1": hashlib.sha1(prompt.encode()).hexdigest()[:12],
                                      "refs": [r.name for r in refs], "at": time.strftime("%Y-%m-%d %H:%M")}
                print(f"  wrote {out.relative_to(HERE)}")
                return True
    text = " ".join(p.text for c in resp.candidates or [] for p in (c.content.parts if c.content else []) or []
                    if getattr(p, "text", None))
    print(f"  no image for {out.name}: {text[:200]}")
    return False


def load_manifest():
    p = RAW / "manifest.json"
    return json.loads(p.read_text()) if p.exists() else {}


def save_manifest(m):
    RAW.mkdir(exist_ok=True)
    (RAW / "manifest.json").write_text(json.dumps(m, indent=1, sort_keys=True))


def cmd_models(_):
    cli = client()
    for m in cli.models.list():
        name = m.name.split("/")[-1]
        if "image" in name or "imagen" in name:
            print(name)


def cmd_anchor(a):
    out = ANCHORS / "style_anchor.png"
    if out.exists() and not a.force:
        return print(f"{out.relative_to(HERE)} exists (--force to redo)")
    proxy = ANCHORS / "A320_PROXY.png"
    if not proxy.exists():
        sys.exit("Render the proxies first: proxy.py")
    prompt = (f"Draw a real Airbus A320 airliner as a finished illustration: all white with light grey engines, "
              f"dark cockpit and cabin windows, no markings. {GUIDE} {STYLE} {BACKGROUND}")
    m = load_manifest()
    generate(client(), a.model, prompt, [proxy], out, m)
    save_manifest(m)


def cmd_masters(a):
    f = fleet()
    anchor = ANCHORS / "style_anchor.png"
    if not anchor.exists():
        sys.exit("Make the style anchor first: generate.py anchor")
    types_ = a.types or list(f["airframes"])
    cli, m = client(), load_manifest()
    for t in types_:
        af = f["airframes"][t]
        out = ANCHORS / f"{t}_WHITE.png"
        if out.exists() and not a.force:
            continue
        proxy = ANCHORS / f"{t}_PROXY.png"
        if not proxy.exists():
            print(f"{t}: no proxy; run proxy.py {t}")
            continue
        prompt = (f"Draw a real {af['name']} ({af['geometry']}) as a finished illustration in the style of the "
                  f"second image: all white with light grey engines, dark cockpit"
                  f"{'' if af.get('freighter') else ' and cabin'} windows, no markings. "
                  f"{GUIDE} {STYLE} {BACKGROUND}")
        if af.get("freighter"):
            prompt += (" This is a cargo aircraft: the fuselage side is plain, blank skin with NO row of cabin windows "
                       "at all. The second image shows only the drawing style; don't copy its windows or doors.")
        like = ANCHORS / f"{af.get('like')}_WHITE.png"  # a relative already drawn: same fuselage, nose and tail
        if like.exists():
            prompt += (f" The second image is the {f['airframes'][af['like']]['name']}, which shares this aircraft's "
                       "fuselage length, width, nose, doors, window rows and tail: draw those just as it has them.")
        print(t)
        generate(cli, a.model, prompt, [proxy, like if like.exists() else anchor], out, m)
        save_manifest(m)
        time.sleep(2)


def cmd_liveries(a):
    f = fleet()
    cli, m = client(), load_manifest()
    checks = json.loads((RAW / "checks.json").read_text()) if (RAW / "checks.json").exists() else {}
    for lv in f["liveries"]:
        key = f"{lv['type']}_{lv['icao']}"
        if a.only and key not in a.only:
            continue
        out = RAW / f"{key}.png"
        if out.exists() and not a.force:
            continue
        master = ANCHORS / f"{lv['type']}_WHITE.png"
        if not master.exists():
            print(f"{key}: no master {master.name}; run generate.py masters {lv['type']}")
            continue
        refs = [master]
        if lv["icao"] != "DFLT":  # the house livery has no brand to copy
            ref = REFS / f"{lv['icao']}.png"
            if not ref.exists():  # seed from the firmware's logo sources (both stay out of git)
                src = LOGOS / f"{lv['iata']}.png"
                if not src.exists():
                    print(f"{key}: no reference {ref.relative_to(HERE)} and no {src.name} logo")
                    continue
                REFS.mkdir(exist_ok=True)
                shutil.copy(src, ref)
            refs.append(ref)
        shots, own_type = photos(lv)
        shots = [p for p in shots if "tail" in p.stem or "rear" in p.stem]  # the others are for the check: here their pose got copied
        look = ""
        if shots:
            refs += shots
            look = (f"Images 3 onward are photographs of the real livery{'' if own_type else ' (on one of the airline’s other types)'}; "
                    "some may show the other side or be mirrored. Copy the paint from them: the exact artwork, where each "
                    "band and colour edge starts and ends, and which parts stay white. They are for the paint only, never "
                    "the shape, pose, viewpoint, background or lighting: those all come from the first image, nose toward the lower right. ")
        if facts(f, lv):
            look += "The real paint, exactly: " + facts(f, lv) + " "
        # What the last check found wrong, so a re-roll is not a blind one.
        found = [x for x in checks.get(key, {}).get("mismatches", []) if "(wrong)" in x]
        if found:
            look += "An earlier attempt got these parts wrong; get them right: " + "; ".join(found) + ". "
        desc = f"The livery's main elements: {lv['description']}. " if lv.get("description") else ""
        brand = (f"in {lv['airline']}'s current livery, using the brand colours and tail emblem shown in the second "
                 f"image" if len(refs) > 1 else f"in this livery")
        prompt = (f"Edit the first image: repaint the aircraft {brand}. {desc}{look}{SURFACES}Change only the paint: {KEEP} Any "
                  f"lettering must read correctly from this side. Keep the lighting and the clean un-outlined matte "
                  f"flat-shaded style. {STYLE} {BACKGROUND}")
        if getattr(a, "fix", False) and out.exists():
            refs[0] = out
            prompt = (f"The first image is an illustration of a {f['airframes'][lv['type']]['name']} in {lv['airline']}'s livery that is "
                      f"nearly right. Correct only its paint where it differs from this. {desc}{look}{SURFACES}Leave everything "
                      f"that is already right untouched. {KEEP} {STYLE} {BACKGROUND}")
        print(key, flush=True)
        try:  # one failure (a refusal, a rate limit) doesn't stop the batch
            generate(cli, a.model, prompt, refs, out, m)
        except Exception as e:
            print(f"  failed: {e}", flush=True)
            time.sleep(30)
        save_manifest(m)
        time.sleep(2)


DESCRIBE = """Describe {airline}'s current livery as painted on its {name} (ICAO {icao}), as it looks today.
Use web search to check. List only the main elements someone painting a small illustration needs:
tail fin (colours, emblem and its size and position), fuselage colours and any cheatline or belly colour,
titles (exact wording, colour, position), engine nacelle colours, and anything distinctive.
Reply with one line of plain prose, at most 70 words, semicolon-separated, no preamble."""


def search_model(cli, prompt, images=(), search=True):
    """images: paths, or (label, path) pairs. Without search the model has only what it's shown."""
    from google.genai import types
    from PIL import Image
    contents = [prompt]
    for i in images:
        contents += [i[0], Image.open(i[1])] if isinstance(i, tuple) else [Image.open(i)]
    for attempt in range(3):
        try:
            resp = cli.models.generate_content(
                model=CHECK_MODEL, contents=contents,
                config=types.GenerateContentConfig(
                    tools=[types.Tool(google_search=types.GoogleSearch())] if search else None))
            return resp.text or ""
        except Exception as e:
            print(f"  retrying after error: {e}", flush=True)
            time.sleep(15 * (attempt + 1))
    return ""


def cmd_describe(a):
    """Fill in missing livery descriptions from a web-searching model (fleet.json, kept)."""
    f = fleet()
    cli = client()
    for lv in f["liveries"]:
        key = f"{lv['type']}_{lv['icao']}"
        if (a.only and key not in a.only) or lv.get("description"):
            continue
        text = search_model(cli, DESCRIBE.format(airline=lv["airline"], name=f["airframes"][lv["type"]]["name"],
                                                 icao=lv["icao"])).strip().strip('"').rstrip(".")
        if not text:
            print(f"{key}: no description", flush=True)
            continue
        lv["description"] = text
        (HERE / "fleet.json").write_text(json.dumps(f, indent=1) + "\n")
        print(f"{key}: {text}", flush=True)


# Judged part by part: one overall verdict let a sprite pass on its general look with a
# part plainly wrong (Delta's blue painted over the wing-root bulge, an invented aurora).
CHECK_VERSION = 6  # bump when the check changes: older verdicts are then redone
REGIONS = {
    "tail": "the fin: colours AND the exact kind of artwork (a hard-edged emblem, crisp bands, a face, a soft glow "
            "are all different), its direction, how much of the fin it covers",
    "rear_fuselage": "the fuselage behind the wing: colours, and where each band or colour edge starts, runs and ends",
    "wing_root": "the fuselage just above and around the near wing where it meets the body, including the bulging "
                 "wing-to-body fairing and the strip between the wing's top surface and the windows",
    "belly": "the lower fuselage: its colour, and the line where it meets the colour above, all the way from nose to tail",
    "engine": "the nacelle's colours and markings",
    "titles": "the airline name and any logo by it: wording, colour, size, position, not mirrored or garbled",
    "colours": "the base colour of the fuselage, wings, tailplane and wingtips",
}

CHECK = """You are checking an illustration of an aircraft's paint against reality. Assume nothing is right.
It should show a {name} in {airline}'s current livery (ICAO {icao}).
Image 1 is the illustration; image 2 is a close-up of its tail and rear fuselage; image 3 is a close-up of its
wing root, belly and engine.
{photos}
The aircraft's shape is traced from a drawing checked separately: judge only the paint, not the shape, the
parts drawn, shading, art style, flags, registration or small print.

For each region: first write exactly what is painted in the illustration, from the close-ups; then what the real
aircraft has there; then compare. A colour edge is part of the livery: if the real edge runs smoothly underneath
and the illustrated one climbs over a bulge or above the wing, that is wrong. "Same theme" or "similar colours" is
not a match if the artwork is of another kind or layout.
  "same": matches, allowing for a simplified drawing (small logos, fine patterns and text left out)
  "minor": a difference a viewer wouldn't notice on a screen with the aircraft about 300 pixels wide
  "wrong": a viewer who knows this airline would notice it at that size
  "unsure": you could not establish what the real aircraft has there

Regions:
{regions}

Reply with JSON only, no prose around it:
{{"regions": {{"<region>": {{"drawn": "...", "real": "...", "match": "same" | "minor" | "wrong" | "unsure"}}, ...}},
  "notes": "one sentence"}}"""

WITH_PHOTOS = ("Images 4 onward are photographs of the real livery. Take what is real ONLY from them, never from memory: "
               "describe what you see there. A part hidden, in shadow or seen too small proves nothing. "
               "They may show the other side of the aircraft, or be mirrored: artwork on the fin is mirrored from side "
               "to side.{type_note}")
FACTS = " A person checked the photographs and wrote down what the paint is; where you disagree, this is right: "
NO_PHOTOS = ("There is no photograph to compare with: use web search to establish what is really painted in each region "
             "on this type today, and answer \"unsure\" where you can't.")


def photos(lv):
    """Photographs of the real livery, refs/photos/<TYPE>_<ICAO>_*.png, else <ICAO>_*.png for the airline's
    usual scheme on any type (gitignored)."""
    d = REFS / "photos"
    own = sorted(d.glob(f"{lv['type']}_{lv['icao']}_*.png"))
    return (own, True) if own else (sorted(d.glob(f"{lv['icao']}_*.png")), False)


def facts(f, lv):
    """What a person established from the photographs (fleet.json "facts"), by livery or airline."""
    own = photos(lv)[1]
    return f.get("facts", {}).get(f"{lv['type']}_{lv['icao']}" if own else lv["icao"], "")


def closeups(img):
    """The tail, and the wing root with the belly and engine, cropped from an image and enlarged."""
    from PIL import Image
    sys.path.insert(0, str(HERE))
    import build
    x0, y0, x1, y1 = build.bbox(build.key(img)[1])
    w, h = x1 - x0, y1 - y0
    im, out = Image.open(img).convert("RGB"), []
    for name, (l, t, r, b) in {"tail": (0.0, 0.0, 0.48, 0.72), "wing": (0.28, 0.40, 0.88, 1.0)}.items():
        c = im.crop((int(x0 + l * w), int(y0 + t * h), int(x0 + r * w), int(y0 + b * h)))
        path = RAW / "as_shown" / f"{img.stem}_{name}.png"
        path.parent.mkdir(parents=True, exist_ok=True)
        c.resize((1024, round(1024 * c.height / c.width)), Image.LANCZOS).save(path)
        out.append(path)
    return out


RECHECK = """

A first look called these regions wrong: {regions}. Judge every region again from scratch, and be especially careful
with those: look at the same part of the aircraft in the close-up and in the evidence before you answer."""


def ask(cli, prompt, images, search=True):
    text = search_model(cli, prompt, images, search)
    try:
        return json.loads(text[text.index("{"):text.rindex("}") + 1])
    except ValueError:
        return {"verdict": "unknown", "raw": text[:500]}


def confirm(first, second):
    """A region is wrong only if two separate looks both say so; one look alone makes it minor."""
    for k, v in (first.get("regions") or {}).items():
        if v.get("match") == "wrong" and (second.get("regions") or {}).get(k, {}).get("match") in ("same", "minor"):
            v["match"], v["second_look"] = "minor", second["regions"][k].get("real")
    return first


MAX_DRIFT = 0.06  # build.py's default: past this it rejects the sprite


def measured(img, type_):
    """Faults that are measured, not judged: a moved or turned aircraft, a background that won't key out."""
    import numpy as np
    from PIL import Image
    sys.path.insert(0, str(HERE))
    import build
    out = []
    master = ANCHORS / f"{type_}_WHITE.png"
    if master.exists():
        locked, drift = build.lock(*build.key(img), *build.key(master), MAX_DRIFT)
        if locked is None:
            out.append(f"outline (wrong): {drift:.0%} off the white master: the aircraft was moved, turned or redrawn; "
                       "keep the first image's pose exactly, nose toward the lower right")
    a = np.asarray(Image.open(img).convert("RGB")).astype(float) / 255
    edge = np.concatenate([a[:8].reshape(-1, 3), a[-8:].reshape(-1, 3), a[:, :8].reshape(-1, 3), a[:, -8:].reshape(-1, 3)])
    magenta = float(np.percentile(np.minimum(edge[:, 0], edge[:, 2]) - edge[:, 1], 5))
    if magenta < 0.75:  # build.key() calls the background fully clear from here up
        out.append(f"background (wrong): not pure magenta ({magenta:.2f}); it must be exactly #FF00FF")
    return out


def judge(r):
    """The verdict from the regions, decided here and not by the model. An unanswered region is no pass."""
    got = r.get("regions") or {}
    if any(got.get(k, {}).get("match") not in ("same", "minor", "wrong", "unsure") for k in REGIONS):
        return "unknown", ["reply left out: " + ", ".join(k for k in REGIONS if k not in got)]
    bad = [(k, v) for k, v in got.items() if k in REGIONS and v["match"] in ("wrong", "minor")]
    verdict = "fail" if any(v["match"] == "wrong" for _, v in bad) else "minor" if bad else "pass"
    return verdict, [f"{k} ({v['match']}): drawn {v.get('drawn')}; real {v.get('real')}" for k, v in bad]


def as_shown(img, type_):
    """The livery as the board will show it: build.py trims it to its white master's
    outline, so a winglet or engine the model added (or lost) is the master's again.
    Falls back to the raw image if it can't be locked."""
    import numpy as np
    from PIL import Image
    sys.path.insert(0, str(HERE))
    import build
    master = ANCHORS / f"{type_}_WHITE.png"
    if not master.exists():
        return img
    rgb, alpha = build.key(img)
    m_rgb, m_alpha = build.key(master)
    locked, _ = build.lock(rgb, alpha, m_rgb, m_alpha, 0.06)
    if locked is None:
        return img
    paint, a = locked
    if a.shape != m_alpha.shape:  # aligned by box: put it back where the master sits
        mb = build.bbox(m_alpha)
        full_p = np.zeros(m_rgb.shape, np.float32)
        full_a = np.zeros(m_alpha.shape, np.float32)
        full_p[mb[1]:mb[3], mb[0]:mb[2]] = paint
        full_a[mb[1]:mb[3], mb[0]:mb[2]] = a
        paint, a = full_p, full_a
    bg = np.array([1.0, 0.0, 1.0], np.float32)
    out = paint * a[..., None] + bg * (1 - a[..., None])
    path = RAW / "as_shown" / img.name
    path.parent.mkdir(exist_ok=True)
    Image.fromarray((np.clip(out, 0, 1) * 255).astype(np.uint8)).save(path)
    return path


def cmd_check(a):
    from google.genai import types
    from PIL import Image
    f = fleet()
    cli = client()
    path = RAW / "checks.json"
    results = json.loads(path.read_text()) if path.exists() else {}
    lock = threading.Lock()

    def one(lv):
        key = f"{lv['type']}_{lv['icao']}"
        img = RAW / f"{key}.png"
        if (a.only and key not in a.only) or not img.exists():
            return
        done = results.get(key, {})
        if not a.force and done.get("image_mtime") == int(img.stat().st_mtime) and done.get("verdict") != "unknown" \
                and (lv["icao"] == "DFLT" or done.get("check_version") == CHECK_VERSION):
            return  # already checked this image
        faults = measured(img, lv["type"])
        refs, own_type = photos(lv)
        note = "" if own_type else (" They may show another of the airline's types in the same scheme: compare the "
                                    "paint, not the type.")
        # The description that steered the drawing is left out: shown it, the check agreed with its mistakes.
        prompt = CHECK.format(name=f["airframes"][lv["type"]]["name"], airline=lv["airline"], icao=lv["icao"],
                              photos=(WITH_PHOTOS.format(type_note=note) if refs else NO_PHOTOS)
                              + (FACTS + facts(f, lv) if facts(f, lv) else ""),
                              regions="\n".join(f"  {k}: {v}" for k, v in REGIONS.items()))
        shown = as_shown(img, lv["type"])
        images = [("Image 1, the illustration:", shown)]
        if lv["icao"] == "DFLT":  # nothing real to compare: only that it's unbranded and as described
            prompt = (f"This illustration should show a {f['airframes'][lv['type']]['name']} in a made-up, unbranded "
                      f"house livery: {lv['description']}. Check it has no airline name, logo, text or flag, and "
                      f"matches that description in its main elements. Reply with JSON only: "
                      f'{{"verdict": "pass" | "minor" | "fail", "mismatches": [...], "description_errors": [], '
                      f'"notes": "one sentence"}}')
        else:
            close = closeups(shown)
            images += [("Image 2, the illustration's tail and rear fuselage:", close[0]),
                       ("Image 3, the illustration's wing root, belly and engine:", close[1])]
            images += [(f"Image {n}, PHOTOGRAPH of the real livery:", p) for n, p in enumerate(refs, 4)]
        # No need to ask about the paint of an image that can't be used.
        r = {"verdict": "fail", "mismatches": faults} if faults else ask(cli, prompt, images, search=not refs)
        wrong = [k for k, v in (r.get("regions") or {}).items() if v.get("match") == "wrong"]
        if wrong and lv["icao"] != "DFLT":
            r = confirm(r, ask(cli, prompt + RECHECK.format(regions=", ".join(wrong)), images,
                               search=not refs))
        if lv["icao"] != "DFLT" and "raw" not in r and not faults:
            r["verdict"], r["mismatches"] = judge(r)
            r["unsure"] = [k for k, v in (r.get("regions") or {}).items() if v.get("match") == "unsure"]
            r["photos"] = [p.name for p in refs]
        r["check_version"] = CHECK_VERSION
        r["checked"] = time.strftime("%Y-%m-%d %H:%M")
        r["image_mtime"] = int(img.stat().st_mtime)
        r["attempts"] = done.get("attempts", 1) + (1 if done and done.get("image_mtime") != r["image_mtime"] else 0)
        if r.get("verdict") == "unknown" and done.get("image_mtime") == r["image_mtime"] \
                and done.get("verdict") in ("pass", "minor", "fail"):
            print(f"{key}: no answer, keeping the earlier verdict ({done['verdict']})", flush=True)
            return
        with lock:
            results[key] = r
            path.write_text(json.dumps(results, indent=1))
        print(f"{key}: {r.get('verdict')}" + ("" if refs or lv["icao"] == "DFLT" else " (no photo)")
              + (f", unsure: {', '.join(r['unsure'])}" if r.get("unsure") else ""), flush=True)
        for m in r.get("mismatches", []):
            print(f"  - {m}")
        for m in r.get("description_errors", []):
            print(f"  ? description: {m}")

    with ThreadPoolExecutor(a.jobs) as pool:
        list(pool.map(one, f["liveries"]))


def cmd_reroll(a):
    """Regenerate liveries the check failed, up to --max attempts each; then they wait for a person."""
    path = RAW / "checks.json"
    results = json.loads(path.read_text()) if path.exists() else {}
    # Liveries marked "strict" (the airlines seen most) must pass outright: "minor" is re-rolled too.
    strict = {f"{lv['type']}_{lv['icao']}" for lv in fleet()["liveries"] if lv.get("strict")}
    # ...except a 737 MAX's missing split winglets or nacelle chevrons: the white masters
    # don't draw them, so no re-roll can, and they're a few pixels on the board (accepted).
    def only_max_detail(r):
        ms = r.get("mismatches", [])
        return bool(ms) and all(re.search(r"winglet|chevron|serrat", m, re.I) for m in ms)
    todo = [k for k, r in results.items()
            if (r.get("verdict") == "fail" or (k in strict and r.get("verdict") == "minor" and not only_max_detail(r)))
            and r.get("attempts", 1) < a.max]
    if not todo:
        return
    print("rerolling: " + " ".join(todo), flush=True)
    a.only, a.force = todo, True
    cmd_liveries(a)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--model", default=os.environ.get("GEMINI_IMAGE_MODEL", DEFAULT_MODEL))
    p.add_argument("--force", action="store_true", help="redo outputs that already exist")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("models")
    sub.add_parser("anchor")
    sm = sub.add_parser("masters")
    sm.add_argument("types", nargs="*")
    sub.add_parser("describe").add_argument("--only", nargs="*")
    sr = sub.add_parser("reroll")
    sr.add_argument("--max", type=int, default=3)
    sc = sub.add_parser("check")
    sc.add_argument("--only", nargs="*")
    sc.add_argument("--jobs", type=int, default=8, help="checks to run at once")
    sl = sub.add_parser("liveries")
    sl.add_argument("--only", nargs="*")
    sl.add_argument("--fix", action="store_true", help="edit the existing livery image instead of repainting the white one")
    a = p.parse_args()
    {"models": cmd_models, "anchor": cmd_anchor, "masters": cmd_masters, "liveries": cmd_liveries, "check": cmd_check,
     "describe": cmd_describe, "reroll": cmd_reroll}[a.cmd](a)


if __name__ == "__main__":
    main()
