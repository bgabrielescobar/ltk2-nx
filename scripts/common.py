"""Shared paths and checked subprocesses. Never run code from the game."""
from pathlib import Path
import hashlib
import json
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PRIVATE = ROOT / "private"


def digest(path, algorithm="sha256"):
    result = hashlib.new(algorithm)
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def read_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8-sig"))


def write_json(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def run(command, log):
    log = Path(log)
    log.parent.mkdir(parents=True, exist_ok=True)
    with log.open("w", encoding="utf-8") as stream:
        process = subprocess.run([str(x) for x in command], cwd=ROOT, stdout=stream,
                                 stderr=subprocess.STDOUT, check=False)
    if process.returncode:
        raise RuntimeError(f"Command failed ({process.returncode}); see {log}")
    return log.read_text(encoding="utf-8", errors="replace")


def checked_tool(name, lock_name):
    lock = read_json(ROOT / "tools" / lock_name)
    path = ROOT / "tools" / "bin" / name
    if not path.is_file():
        raise RuntimeError(f"Missing tool: {path}")
    if digest(path) != lock["sha256"]:
        raise RuntimeError(f"Tool hash mismatch: {path}")
    return path


def checked_dol():
    path = PRIVATE / "disc" / "sys" / "main.dol"
    if digest(path) != read_json(ROOT / "config" / "game.json")["dol_sha256"]:
        raise RuntimeError("Wrong DOL revision or modified executable")
    return path
