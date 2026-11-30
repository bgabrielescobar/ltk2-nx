"""Compare CPU-side copy-call costs; host numbers are never Switch FPS."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def read(folder):
    folder = Path(folder)
    text = (folder / "result.log").read_text(encoding="utf-8")
    if "CAPTURE_END" not in text or any(s in text for s in ("REJECTED", "fatal:", "no model")):
        raise ValueError("Incomplete capture: " + str(folder))
    if re.search(r"(?:dropped|unready)=[1-9]", text):
        raise ValueError("Skipped draws in " + str(folder))
    samples = []
    for line in text.splitlines():
        if line.startswith("COPY_METRICS "):
            samples.append({k: int(v) for k, v in re.findall(r"([a-z_]+)=(\d+)", line)})
    if len(samples) < 2:
        raise ValueError("Need two copy-counter snapshots")
    a, b = samples[-2:]
    copies = b["copy"] - a["copy"]
    return {"interval": [a["copy"], b["copy"]],
            "texture_api_us_per_copy": (b["texture_api_us"] - a["texture_api_us"]) / copies,
            "coherence_us_per_copy": (b["coherence_us"] - a["coherence_us"]) / copies,
            "materialized_total": b["materialized"], "skipped_draws": 0}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sync", type=Path)
    parser.add_argument("resident", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    old, new = read(args.sync), read(args.resident)
    matching = []
    for image in (args.sync / "captures").glob("*.ppm"):
        other = args.resident / "captures" / image.name
        if other.exists() and hashlib.sha256(image.read_bytes()).digest() == hashlib.sha256(other.read_bytes()).digest():
            matching.append(image.name)
    result = {"scope": "Last host interval; wall-clock input timing can differ. CPU call costs include driver waits.",
              "sync": old, "resident": new,
              "texture_api_cost_reduction_percent": 100 * (1 - new["texture_api_us_per_copy"] / old["texture_api_us_per_copy"]),
              "byte_identical_captures": sorted(matching),
              "switch_performance_verified": False}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
