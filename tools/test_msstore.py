"""Offline check of tools/msstore.py's submission changes: python tools/test_msstore.py"""

from pathlib import Path

from msstore import apply

sub = {
    "applicationPackages": [{"fileName": "old.msix", "fileStatus": "Uploaded"}],
    "listings": {"en-us": {"baseListing": {"description": "old", "images": [
        {"fileName": "a.png", "fileStatus": "Uploaded", "imageType": "Screenshot"},
        {"fileName": "logo.png", "fileStatus": "Uploaded", "imageType": "StoreLogoSquare"}]}}},
}
files = apply(sub, Path("build/app.msix"), {"en-US": "notes"}, {"en-US": {"description": "new", "features": ["f"]}},
              {"en-US": [Path("shots/01-today.png")]})
packages = sub["applicationPackages"]
assert [p["fileStatus"] for p in packages] == ["PendingDelete", "PendingUpload"] and packages[1]["fileName"] == "app.msix"
base = sub["listings"]["en-us"]["baseListing"]
assert base["description"] == "new" and base["features"] == ["f"] and base["releaseNotes"] == "notes"
assert [i["fileStatus"] for i in base["images"]] == ["PendingDelete", "Uploaded", "PendingUpload"]
assert base["images"][2]["fileName"] == "en-us/01-today.png"
assert set(files) == {"app.msix", "en-us/01-today.png"}

# A new language is a copy of en-us without images or notes; the license terms go into every listing
sub = {"applicationPackages": [], "listings": {"en-us": {"baseListing": {"title": "T", "description": "en", "releaseNotes": "n",
       "images": [{"fileName": "a.png", "fileStatus": "Uploaded", "imageType": "Screenshot"}]}}}}
files = apply(sub, None, {"pt-BR": "notas"}, {"pt-BR": {"description": "pt"}}, {"pt-BR": [Path("shots/1.png")]}, "MIT")
pt = sub["listings"]["pt-br"]["baseListing"]
assert pt["title"] == "T" and pt["description"] == "pt" and pt["releaseNotes"] == "notas" and pt["licenseTerms"] == "MIT"
assert [i["fileName"] for i in pt["images"]] == ["pt-br/1.png"]
assert sub["listings"]["en-us"]["baseListing"]["licenseTerms"] == "MIT" and len(sub["listings"]["en-us"]["baseListing"]["images"]) == 1
print("ok")
