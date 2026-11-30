"""Export only authored source, rules and profiles; never includes game-derived data."""
from pathlib import Path
import hashlib
import json
import zipfile

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "private/porting-kit/gamecube-switch-porting-kit-v1.zip"
DIRECTORIES = ("porting-kit", "full-runtime", "switch-runtime", "runtime", "scripts", "tests", "tools",
               "config", "docs", "bootstrap-probe", "native-smoke", "hardware-trace")
FILES = ("AGENTS.md", "README.md", "THIRD_PARTY.md", ".gitignore", ".gitattributes")
EXTENSIONS = {".py", ".ps1", ".sh", ".c", ".cpp", ".h", ".hpp", ".S", ".md", ".txt", ".json", ".cfg", ".yml"}


def main():
    paths = [ROOT / name for name in FILES]
    for name in DIRECTORIES:
        paths += [p for p in (ROOT / name).rglob("*") if p.is_file() and
            p.suffix in EXTENSIONS and not any(part in {"__pycache__", "bin", "compiler-build", "cache"} for part in p.relative_to(ROOT).parts)]
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    records = []
    with zipfile.ZipFile(OUTPUT, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(set(paths)):
            if not path.is_file():
                continue
            data = path.read_bytes()
            relative = path.relative_to(ROOT).as_posix()
            archive.writestr(relative, data)
            records.append({"path": relative, "sha256": hashlib.sha256(data).hexdigest()})
        archive.writestr("SOURCE-MANIFEST.json", json.dumps({"schema": 1, "scope": "Authored toolkit/template source; no ROM, translated game C, private outputs or upstream checkout",
            "files": records}, indent=2) + "\n")
    print(json.dumps({"archive": str(OUTPUT), "source_files": len(records), "sha256": hashlib.sha256(OUTPUT.read_bytes()).hexdigest()}, indent=2))


if __name__ == "__main__":
    main()
