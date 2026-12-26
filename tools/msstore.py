"""Upload LycanZip's MSIX, release notes and store listing to the Microsoft Store (Partner Center submission API).

Adapted from the same tool of another project; apply() also adds languages and the license terms (tools/test_msstore.py).
The metadata folder is made by tools/store_listing.py (no arguments) in dist/store-listing/<VERSION>/msstore/:

  msstore/release-notes/<lang>.txt                  "What's new in this version" (max 1500)
  msstore/listings/<lang>/description.txt           (max 10000)
  msstore/listings/<lang>/features.txt              product features, one per line (max 20, 200 each)
  msstore/listings/<lang>/keywords.txt              search terms, one per line (max 7)
  msstore/listings/<lang>/images/screenshots/*.png  desktop screenshots, in file name order
                                                    (max 10, PNG, 1366x768 or larger, 50 MB each)

<lang> is the listing language as in assets/store/texts.json (zh-TW, en-US); Partner Center uses it in lower case.
The app is found by the identity name in the package dist/LycanZip-<VERSION>-x64-store.msix (made by release-all).

Usage (from the repo root):
  python tools/msstore.py --dry-run --msix --images
  python tools/msstore.py --msix --images --manual      # submitted; after certification, published by hand
  python tools/msstore.py --msix                        # package and release notes, submitted

Partner Center takes in the uploaded files only at the commit: a --no-commit draft still shows the
old package and screenshots there. To check the new ones before they go live, use --manual and look
at the submission after certification, then press "Publish now" in Partner Center.
  python tools/msstore.py --status                      # the pending submission's status

Credentials: config/msstore.json (not committed) with tenantId, clientId, clientSecret of the
Microsoft Entra application added in Partner Center (Account settings > User management) as Manager.
Needs `pip install requests`. The first submission of a new app must be made in Partner Center by hand,
and a submission once changed in Partner Center can no longer be changed through the API.
"""

import argparse
import copy
import io
import json
import re
import struct
import sys
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
API = "https://manage.devcenter.microsoft.com/v1.0/my"
NOTES_LIMIT = 1500
DESCRIPTION_LIMIT = 10000
FEATURES, FEATURE_LIMIT = 20, 200
KEYWORDS = 7
SCREENSHOTS, SCREENSHOT_BYTES = 10, 50 * 1024 * 1024


def read(path):
    return path.read_text(encoding="utf-8").strip()


def lines(path):
    return [l.strip() for l in read(path).splitlines() if l.strip()]


VERSION = read(ROOT / "VERSION")
STORE_MSIX = ROOT / "dist" / f"LycanZip-{VERSION}-x64-store.msix"
LICENSE_TERMS = ROOT / "assets" / "store" / "license-terms.txt"


def identity_name(msix):
    if not msix.exists():
        sys.exit(f"{msix}: missing (scripts\\release-all.ps1 -Owner Aegisulf)")
    with zipfile.ZipFile(msix) as z:
        manifest = z.read("AppxManifest.xml").decode("utf-8")
    return re.search(r'<Identity\b[^>]*\bName="([^"]+)"', manifest).group(1)


def png_size(path):
    head = path.read_bytes()[:24]
    if head[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    return struct.unpack(">II", head[16:24])


def collect(app, want_notes, want_listing, want_images):
    """Reads and checks the metadata; returns (notes, listings, screenshots, errors)."""
    store = app / "msstore"
    errors, notes, listings, shots = [], {}, {}, {}
    if want_notes:
        for f in sorted((store / "release-notes").glob("*.txt")):
            notes[f.stem] = read(f)
            if len(notes[f.stem]) > NOTES_LIMIT:
                errors.append(f"{f}: {len(notes[f.stem])} > {NOTES_LIMIT} characters")
        if not notes:
            errors.append(f"{store / 'release-notes'}: no <lang>.txt")
    for lang_dir in sorted(p for p in (store / "listings").glob("*") if p.is_dir()):
        lang = lang_dir.name
        # A language without description.txt keeps its texts in Partner Center (only the license terms change)
        if want_listing and (lang_dir / "description.txt").exists():
            listing = {}
            f = lang_dir / "description.txt"
            listing["description"] = read(f)
            if len(listing["description"]) > DESCRIPTION_LIMIT:
                errors.append(f"{f}: {len(listing['description'])} > {DESCRIPTION_LIMIT} characters")
            f = lang_dir / "features.txt"
            if f.exists():
                listing["features"] = lines(f)
                if len(listing["features"]) > FEATURES:
                    errors.append(f"{f}: {len(listing['features'])} > {FEATURES} features")
                errors += [f"{f}: a feature is {len(x)} > {FEATURE_LIMIT} characters: {x[:30]}..."
                           for x in listing["features"] if len(x) > FEATURE_LIMIT]
            f = lang_dir / "keywords.txt"
            if f.exists():
                listing["keywords"] = lines(f)
                if len(listing["keywords"]) > KEYWORDS:
                    errors.append(f"{f}: {len(listing['keywords'])} > {KEYWORDS} search terms")
            listings[lang] = listing
        if want_images:
            files = sorted((lang_dir / "images" / "screenshots").glob("*.png"))
            if len(files) > SCREENSHOTS:
                errors.append(f"{lang_dir}: {len(files)} > {SCREENSHOTS} screenshots")
            for f in files:
                size = png_size(f)
                if not size:
                    errors.append(f"{f}: not a PNG")
                elif max(size) < 1366 or min(size) < 768:
                    errors.append(f"{f}: {size[0]}x{size[1]} is smaller than 1366x768")
                if f.stat().st_size > SCREENSHOT_BYTES:
                    errors.append(f"{f}: larger than 50 MB")
            if files:
                shots[lang] = files
    return notes, listings, shots, errors


def apply(sub, msix, notes, listings, shots, license_terms=None):
    """Changes the submission (a copy of the last published one) in place; returns {name in the zip: file}.
    A language the submission does not have yet is added as a copy of the en-us listing without its images, but only
    when its own description comes with it (--listing); license_terms goes into every listing."""
    files = {}
    if msix:
        for p in sub["applicationPackages"]:
            p["fileStatus"] = "PendingDelete"
        sub["applicationPackages"].append({"fileName": msix.name, "fileStatus": "PendingUpload",
                                           "minimumDirectXVersion": "None", "minimumSystemRam": "None"})
        files[msix.name] = msix
    by_lang = {k.lower(): v for k, v in sub["listings"].items()}

    def base(lang):
        if lang.lower() not in by_lang:
            if lang not in listings or "en-us" not in by_lang:
                sys.exit(f"the submission has no {lang.lower()} listing (pass --listing to add it with its own texts)")
            new = copy.deepcopy(by_lang["en-us"]["baseListing"])
            new["images"] = []
            new.pop("releaseNotes", None)
            sub["listings"][lang.lower()] = by_lang[lang.lower()] = {"baseListing": new, "platformOverrides": {}}
        return by_lang[lang.lower()]["baseListing"]

    for lang in listings:
        base(lang)
    if license_terms is not None:
        for v in by_lang.values():
            v["baseListing"]["licenseTerms"] = license_terms

    for lang, text in notes.items():
        base(lang)["releaseNotes"] = text
    for lang, listing in listings.items():
        base(lang).update(listing)
    for lang, pngs in shots.items():
        images = base(lang).setdefault("images", [])
        for img in images:
            if img.get("imageType") == "Screenshot":
                img["fileStatus"] = "PendingDelete"
        for f in pngs:
            name = f"{lang.lower()}/{f.name}"
            images.append({"fileName": name, "fileStatus": "PendingUpload", "imageType": "Screenshot", "description": ""})
            files[name] = f
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("app", nargs="?", default=f"dist/store-listing/{VERSION}",
                        help="the folder holding msstore/ (default: dist/store-listing/<VERSION>)")
    parser.add_argument("--msix", nargs="?", const="",
                        help="upload the package and the release notes (default: dist/LycanZip-<VERSION>-x64-store.msix)")
    parser.add_argument("--listing", action="store_true",
                        help="update description, features, search terms and the license terms (assets/store/license-terms.txt); "
                             "adds a language the submission does not have yet")
    parser.add_argument("--images", action="store_true", help="replace the desktop screenshots")
    parser.add_argument("--no-commit", action="store_true",
                        help="leave the submission uncommitted (Partner Center does not show the uploaded files until the commit)")
    parser.add_argument("--manual", action="store_true", help="after certification, wait for \"Publish now\" in Partner Center")
    parser.add_argument("--replace-pending", action="store_true", help="delete a pending (unsubmitted) submission first")
    parser.add_argument("--status", action="store_true", help="show the pending submission's status and stop")
    parser.add_argument("--dry-run", action="store_true", help="check the metadata only, no network")
    parser.add_argument("--key", default=str(ROOT / "config/msstore.json"))
    args = parser.parse_args()

    app = (ROOT / args.app).resolve()
    msix = None
    if args.msix is not None:
        msix = Path(args.msix) if args.msix else STORE_MSIX
    ident = identity_name(msix or STORE_MSIX)
    if not (msix or args.listing or args.images or args.status):
        parser.error("nothing to do: pass --msix, --listing, --images and/or --status")

    notes, listings, shots, errors = collect(app, msix is not None, args.listing, args.images)
    license_terms = read(LICENSE_TERMS) if args.listing else None
    if license_terms is not None and len(license_terms) > DESCRIPTION_LIMIT:
        errors.append(f"{LICENSE_TERMS}: {len(license_terms)} > {DESCRIPTION_LIMIT} characters")
    if not args.status:
        print(f"{ident}: msix={msix.name if msix else '-'} notes={sorted(notes)} listings={sorted(listings)} "
              f"license_terms={'-' if license_terms is None else str(len(license_terms)) + ' characters'} "
              f"screenshots={ {l: len(v) for l, v in shots.items()} }")
    if errors:
        sys.exit("\n".join(["errors:"] + errors))
    if args.dry_run:
        return

    import requests

    key = json.loads(Path(args.key).read_text(encoding="utf-8"))
    r = requests.post(f"https://login.microsoftonline.com/{key['tenantId']}/oauth2/token", timeout=30, data={
        "grant_type": "client_credentials", "client_id": key["clientId"], "client_secret": key["clientSecret"],
        "resource": "https://manage.devcenter.microsoft.com"})
    if not r.ok:
        sys.exit(f"sign-in failed: {r.status_code} {r.text}")
    auth = {"Authorization": "Bearer " + r.json()["access_token"]}

    def call(method, path, **kw):
        r = requests.request(method, f"{API}/{path}", headers=auth, timeout=120, **kw)
        if not r.ok:
            sys.exit(f"{method} {path}: {r.status_code} {r.text}")
        return r.json() if r.content else {}

    apps = call("GET", "applications?top=100")["value"]
    found = [a for a in apps if a.get("packageIdentityName") == ident]
    if not found:
        sys.exit(f"no app with the identity {ident} in Partner Center")
    store_app = found[0]
    app_id = store_app["id"]
    pending = store_app.get("pendingApplicationSubmission")

    if args.status:
        if not pending:
            print(f"{app_id}: no pending submission")
            return
        s = call("GET", f"applications/{app_id}/submissions/{pending['id']}/status")
        print(f"{app_id} submission {pending['id']}: {s['status']}")
        print(json.dumps(s.get("statusDetails"), indent=2, ensure_ascii=False))
        return

    if pending:
        if not args.replace_pending:
            sys.exit(f"{app_id} has a pending submission {pending['id']}: submit or delete it in Partner Center, "
                     "or pass --replace-pending to delete it")
        call("DELETE", f"applications/{app_id}/submissions/{pending['id']}")
        print(f"deleted the pending submission {pending['id']}")

    # A new in-progress submission, copied from the last published one; nothing changes in the Store until the commit.
    sub = call("POST", f"applications/{app_id}/submissions")
    sub_id, upload_url = sub["id"], sub["fileUploadUrl"]
    files = apply(sub, msix, notes, listings, shots, license_terms)
    if args.manual:
        sub["targetPublishMode"] = "Manual"
    call("PUT", f"applications/{app_id}/submissions/{sub_id}", json=sub)

    if files:
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
            for name, f in files.items():
                z.write(f, name)
        print(f"uploading {len(files)} files ({buf.tell() // 1024 // 1024} MB)...")
        # A '+' in the SAS signature must stay a '+', not become a space.
        r = requests.put(upload_url.replace("+", "%2B"), data=buf.getvalue(), timeout=1800,
                         headers={"x-ms-blob-type": "BlockBlob"})
        if not r.ok:
            sys.exit(f"upload failed: {r.status_code} {r.text}")

    if args.no_commit:
        print(f"uncommitted submission {sub_id}: Partner Center still shows the old files until the commit; "
              "run again with --replace-pending (once edited in Partner Center the API can no longer change it)")
        return
    call("POST", f"applications/{app_id}/submissions/{sub_id}/commit")
    while True:
        s = call("GET", f"applications/{app_id}/submissions/{sub_id}/status")
        if s["status"] != "CommitStarted":
            break
        time.sleep(10)
    print(f"submission {sub_id}: {s['status']}")
    if s["status"] == "CommitFailed":
        sys.exit(json.dumps(s.get("statusDetails"), indent=2, ensure_ascii=False))


if __name__ == "__main__":
    main()
