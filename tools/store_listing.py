"""Makes the folder to import into the Microsoft Store listing (Partner Center: Store listings > Import listings).

Input: a CSV exported from Partner Center (Store listings > Export listings), so every field we do not touch keeps its current value
(product features, search terms, logos, the hero image ...). We fill in, for every language column:
  ReleaseNotes            "What's new in this version": the "whats_new" list of assets/store/texts.json, one line per item
  DesktopScreenshot1..N   the Store images made by assets/design/tools/gen_store_art.py (without the hero image), copied next to the CSV
                          (an emptied image cell keeps the old image: remove one in Partner Center)
and remove the spaces around search terms. Run gen_store_art.py first. Output: dist/store-listing/<VERSION>/ (CSV + images, flat); import it with Import listings > Import folder.

    python tools/store_listing.py <exported.csv>

Without a CSV it writes the folder for tools/msstore.py (the submission API) instead: dist/store-listing/<VERSION>/msstore/
release-notes/<lang>.txt and listings/<lang>/images/screenshots/<n>-<name>.png, from the same texts and images; for the
languages of FIRST_LISTING also listings/<lang>/description.txt, features.txt and keywords.txt from docs/STORE-LISTING.md.
"""
import csv
import io
import json
import os
import re
import shutil
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, os.path.join(ROOT, "assets", "design", "tools"))
import gen_store_art as art   # noqa: E402  (the order and names of the images)

# Languages that have no listing in Partner Center yet: msstore.py --listing adds them with these texts. Empty it once they are in.
FIRST_LISTING = {"pt-BR", "ru-RU"}


def listing_texts(key):
    """(description, features, search terms) of a language in docs/STORE-LISTING.md: its "## ... (xx-yy)" section,
    whose bold headings come in the order product name, description, what's new, features, search terms."""
    doc = open(os.path.join(ROOT, "docs", "STORE-LISTING.md"), encoding="utf-8").read()
    m = re.search(r"^## .*\(%s\)\n(.*?)(?=^---$|^## |\Z)" % re.escape(key.lower()), doc, re.M | re.S)
    if not m:
        sys.exit("no section (%s) in docs/STORE-LISTING.md" % key.lower())
    parts = [p.strip() for p in re.split(r"^\*\*.*\*\*.*$", m.group(1), flags=re.M)[1:]]
    if len(parts) != 5:
        sys.exit("the section (%s) of docs/STORE-LISTING.md does not have five headings" % key.lower())
    features = [re.sub(r"^\d+\.\s*", "", l) for l in parts[3].splitlines() if l.strip()]
    terms = [t.strip() for t in parts[4].split(",") if t.strip()]
    return parts[1], features, terms


def notes_of(key, texts):
    notes = "\n".join("• " + s for s in texts[key]["whats_new"])
    if len(notes) > 1500:
        sys.exit("what's new of %s is longer than 1,500 characters" % key)
    return notes


def images_of(key, texts):
    """[(name, png)] of the Store images of a language in listing order, without the hero image."""
    suffix = "" if key == "en-US" else "-" + key
    out = []
    for name, _ in art.pages(key, texts[key]):
        if name == "hero":
            continue
        src = os.path.join(art.OUT, "%s-%s%s-store.png" % (art.SHOTS_VERSION, name, suffix))
        if not os.path.exists(src):
            sys.exit("missing %s (run gen_store_art.py first)" % src)
        out.append((name, src))
    return out


def write_msstore(texts, out):
    store = os.path.join(out, "msstore")
    os.makedirs(os.path.join(store, "release-notes"))
    for key in texts:
        if key.startswith("_"):
            continue
        open(os.path.join(store, "release-notes", key + ".txt"), "w", encoding="utf-8").write(notes_of(key, texts))
        shots = os.path.join(store, "listings", key, "images", "screenshots")
        os.makedirs(shots)
        if key in FIRST_LISTING:
            description, features, terms = listing_texts(key)
            folder = os.path.join(store, "listings", key)
            open(os.path.join(folder, "description.txt"), "w", encoding="utf-8").write(description)
            open(os.path.join(folder, "features.txt"), "w", encoding="utf-8").write("\n".join(features))
            open(os.path.join(folder, "keywords.txt"), "w", encoding="utf-8").write("\n".join(terms))
        for i, (name, src) in enumerate(images_of(key, texts), 1):
            shutil.copyfile(src, os.path.join(shots, "%02d-%s.png" % (i, name)))
    print(store)


def main():
    if len(sys.argv) > 2:
        sys.exit(__doc__)
    texts = json.load(open(os.path.join(ROOT, "assets", "store", "texts.json"), encoding="utf-8"))
    langs = {k.lower(): k for k in texts if not k.startswith("_")}
    version = open(os.path.join(ROOT, "VERSION"), encoding="utf-8").read().strip()
    out = os.path.join(ROOT, "dist", "store-listing", version)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    if len(sys.argv) == 1:
        return write_msstore(texts, out)

    rows = list(csv.reader(open(sys.argv[1], encoding="utf-8-sig", newline="")))
    head, by_field = rows[0], {r[0]: r for r in rows[1:]}
    for col, code in enumerate(head):
        if col < 4:   # Field, ID, Type, default
            continue
        if code not in langs:
            sys.exit("no entry in texts.json for the listing language " + code)
        key = langs[code]
        by_field["ReleaseNotes"][col] = notes_of(key, texts)
        for i, (name, src) in enumerate(images_of(key, texts), 1):
            dst = "%s-%d-%s.png" % (code, i, name)
            shutil.copyfile(src, os.path.join(out, dst))
            by_field["DesktopScreenshot%d" % i][col] = version + "/" + dst   # Partner Center wants the path from the imported folder's name
        for f, r in by_field.items():
            if f.startswith("SearchTerm"):
                r[col] = r[col].strip()

    buf = io.StringIO(newline="")
    csv.writer(buf).writerows(rows)
    with open(os.path.join(out, "listing.csv"), "w", encoding="utf-8-sig", newline="") as f:
        f.write(buf.getvalue().removesuffix("\r\n"))   # no line break after the last row, like the export
    print(out)


if __name__ == "__main__":
    main()
