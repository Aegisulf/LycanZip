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
print("ok")
