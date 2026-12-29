"""Stage immutable boot media in the application bundle."""

import hashlib
import json
from pathlib import Path
import shutil
import tempfile
import subprocess
import zipfile

from paths import ROOT, BUILD

CONFIG = ROOT / "distribution"


def fetch():
    spec = json.loads((CONFIG / "default.json").read_bytes())
    archive = BUILD / "downloads" / (spec["sha256"] + ".zip")
    archive.parent.mkdir(parents=True, exist_ok=True)
    if not archive.exists():
        with tempfile.TemporaryDirectory(dir=archive.parent) as tmp:
            download = Path(tmp) / "media.zip"
            subprocess.run(["curl", "--disable", "--fail", "--silent", "--show-error", "--location",
                            "--proto", "=https", "--max-time", "90", "--retry", "2",
                            "--output", download, spec["url"]], check=True)
            verify(download, spec["sha256"])
            download.replace(archive)
    else:
        verify(archive, spec["sha256"])
    return archive


def verify(path, expected):
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise SystemExit(f"Wrong SHA-256 for {path}. Remove the file and retry.")


def install(source, resources):
    target = resources / "media"
    target.mkdir()
    if source.is_dir():
        manifest = json.loads((source / "manifest.json").read_bytes())
        for field in ("disk", "installer", "labels"):
            if field not in manifest:
                continue
            name = manifest[field]
            if not isinstance(name, str) or not name or any(c in name for c in "/\\:") or name in (".", ".."):
                raise SystemExit(f"Expected a filename for {field}")
            path = source / name
            if path.is_symlink() or not path.is_file():
                raise SystemExit(f"Expected a regular file: {path}")
            dest = {"disk": "hdd.img", "installer": "install.img", "labels": "images.json"}[field]
            shutil.copyfile(path, target / dest)
            manifest[field] = dest
    else:
        spec = json.loads((CONFIG / "default.json").read_bytes())
        manifest = spec["manifest"]
        with zipfile.ZipFile(source) as archive:
            for name in [manifest["disk"], manifest["installer"], *spec["notices"]]:
                archive.extract(name, target)
        shutil.copyfile(CONFIG / "images.json", target / "images.json")
        manifest["labels"] = "images.json"
        shutil.copyfile(CONFIG / "network.json", resources / "network.json")

    if not isinstance(manifest.get("name"), str) or not manifest["name"].strip() or "disk" not in manifest:
        raise SystemExit("Media requires a name and a disk")
    if set(manifest) - {"name", "version", "disk", "installer", "labels", "automation"}:
        raise SystemExit("Unknown media field")
    if not isinstance(manifest.get("version", ""), str):
        raise SystemExit("Expected a version string")
    automation = manifest.get("automation", {})
    if not isinstance(automation, dict) or set(automation) - {"prompt", "shellMask", "boot"}:
        raise SystemExit("Unknown automation setting")
    mask = automation.get("shellMask", 0)
    if type(mask) is not int or not 0 <= mask < 2**31 or automation.get("boot", "ready") not in ("ready", "desktop", "prompt", "frame"):
        raise SystemExit("Invalid boot settings")
    prompt = automation.get("prompt", "")
    if not isinstance(prompt, str) or ("prompt" in automation and not prompt.strip()):
        raise SystemExit("Invalid prompt")
    if "labels" in manifest:
        labels = json.loads((target / manifest["labels"]).read_bytes())
        if not isinstance(labels, dict) or not all(len(k) == 64 and isinstance(v, str) for k, v in labels.items()):
            raise SystemExit("Expected an object mapping SHA-256 to program names")
    for key, limit in (("disk", 128), ("installer", 16)):
        if key in manifest:
            path = target / manifest[key]
            size = path.stat().st_size
            with path.open("rb") as stream:
                if size > limit * 1024**2 or size % 512 or stream.read(4) != b"D2B1":
                    raise SystemExit(f"Expected a bootable D2B1 {key}")
    encoded = json.dumps(manifest, indent=2) + "\n"
    if len(encoded) > 65536 or ("labels" in manifest and (target / manifest["labels"]).stat().st_size > 1024**2):
        raise SystemExit("Media metadata exceeds the runtime limit")
    (target / "manifest.json").write_bytes(encoded.encode("ascii"))
