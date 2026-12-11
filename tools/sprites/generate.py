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
import hashlib
import io
import json
import os
import shutil
import sys
import time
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


def generate(cli, model, prompt, refs, out, manifest):
    """One image from prompt + reference images, saved as PNG at out."""
    from google.genai import types
    from PIL import Image

    contents = [prompt] + [Image.open(r) for r in refs]
    for attempt in range(3):
        try:
            resp = cli.models.generate_content(
                model=model, contents=contents,
                config=types.GenerateContentConfig(response_modalities=["IMAGE", "TEXT"]))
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
                Image.open(io.BytesIO(part.inline_data.data)).convert("RGB").save(out)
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
                  f"second image: all white with light grey engines, dark cockpit and cabin windows, no markings. "
                  f"{GUIDE} {STYLE} {BACKGROUND}")
        print(t)
        generate(cli, a.model, prompt, [proxy, anchor], out, m)
        save_manifest(m)
        time.sleep(2)


def cmd_liveries(a):
    f = fleet()
    cli, m = client(), load_manifest()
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
        desc = f"The livery's main elements: {lv['description']}. " if lv.get("description") else ""
        brand = (f"in {lv['airline']}'s current livery, using the brand colours and tail emblem shown in the second "
                 f"image" if len(refs) > 1 else f"in this livery")
        prompt = (f"Edit the first image: repaint the aircraft {brand}. {desc}Change only the paint: {KEEP} Any "
                  f"lettering must read correctly from this side. Keep the lighting and the clean un-outlined matte "
                  f"flat-shaded style. {STYLE} {BACKGROUND}")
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


def search_model(cli, prompt, images=()):
    from google.genai import types
    from PIL import Image
    for attempt in range(3):
        try:
            resp = cli.models.generate_content(
                model=CHECK_MODEL, contents=[prompt] + [Image.open(i) for i in images],
                config=types.GenerateContentConfig(tools=[types.Tool(google_search=types.GoogleSearch())]))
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


CHECK = """You are checking an illustration of an aircraft against reality.
The image should show a {name} in {airline}'s current livery (ICAO {icao}).
Use web search to confirm what that livery really looks like on this type today.
Judge only the main elements, not fine detail or art style:
  tail fin (colours, emblem), fuselage colours and any cheatline or belly colour,
  titles (wording, colour, rough position), engine nacelle colour, anything obviously wrong
  (another airline's markings, invented elements, garbled text, mirrored lettering).
It will be shown about 300 pixels wide on a small screen. Judge it at that size: only
what a viewer would notice there can fail it (wrong colours or colour layout, wrong or
inverted tail art, wrong titles, wrong airframe shape or added parts). Detail too small
to see there (script vs block lettering, small text, a photo vs an illustration of the
same subject, flags, registration, door outlines) is "minor" at most.
{desc}
Reply with JSON only, no prose around it:
{{"verdict": "pass" | "minor" | "fail",
  "mismatches": ["each main element that differs from the real livery, briefly"],
  "description_errors": ["anything in the description above that is wrong about the real livery"],
  "notes": "one sentence"}}"""


def cmd_check(a):
    from google.genai import types
    from PIL import Image
    f = fleet()
    cli = client()
    path = RAW / "checks.json"
    results = json.loads(path.read_text()) if path.exists() else {}
    for lv in f["liveries"]:
        key = f"{lv['type']}_{lv['icao']}"
        img = RAW / f"{key}.png"
        if (a.only and key not in a.only) or not img.exists():
            continue
        done = results.get(key, {})
        if not a.force and done.get("image_mtime") == int(img.stat().st_mtime) and done.get("verdict") != "unknown":
            continue  # already checked this image
        desc = f"The intended description (may itself be wrong): {lv['description']}" if lv.get("description") else ""
        prompt = CHECK.format(name=f["airframes"][lv["type"]]["name"], airline=lv["airline"], icao=lv["icao"], desc=desc)
        if lv["icao"] == "DFLT":  # nothing real to compare: only that it's unbranded and as described
            prompt = (f"This illustration should show a {f['airframes'][lv['type']]['name']} in a made-up, unbranded "
                      f"house livery: {lv['description']}. Check it has no airline name, logo, text or flag, and "
                      f"matches that description in its main elements. Reply with JSON only: "
                      f'{{"verdict": "pass" | "minor" | "fail", "mismatches": [...], "description_errors": [], '
                      f'"notes": "one sentence"}}')
        text = search_model(cli, prompt, [img])
        try:
            r = json.loads(text[text.index("{"):text.rindex("}") + 1])
        except ValueError:
            r = {"verdict": "unknown", "raw": text[:500]}
        r["checked"] = time.strftime("%Y-%m-%d %H:%M")
        r["image_mtime"] = int(img.stat().st_mtime)
        r["attempts"] = done.get("attempts", 1) + (1 if done and done.get("image_mtime") != r["image_mtime"] else 0)
        results[key] = r
        path.write_text(json.dumps(results, indent=1))
        print(f"{key}: {r.get('verdict')}", flush=True)
        for m in r.get("mismatches", []):
            print(f"  - {m}")
        for m in r.get("description_errors", []):
            print(f"  ? description: {m}")


def cmd_reroll(a):
    """Regenerate liveries the check failed, up to --max attempts each; then they wait for a person."""
    path = RAW / "checks.json"
    results = json.loads(path.read_text()) if path.exists() else {}
    todo = [k for k, r in results.items() if r.get("verdict") == "fail" and r.get("attempts", 1) < a.max]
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
    sl = sub.add_parser("liveries")
    sl.add_argument("--only", nargs="*")
    a = p.parse_args()
    {"models": cmd_models, "anchor": cmd_anchor, "masters": cmd_masters, "liveries": cmd_liveries, "check": cmd_check,
     "describe": cmd_describe, "reroll": cmd_reroll}[a.cmd](a)


if __name__ == "__main__":
    main()
