"""Compare renderer work counters per display copy, never extrapolate host FPS."""
import argparse
import json
from pathlib import Path
import re


def read(path):
    text = Path(path).read_text(encoding="utf-8")
    if "CAPTURE_END" not in text or any(x in text for x in ("CAPTURE_REJECTED", "fatal:", "no model")):
        raise ValueError("Capture did not complete: " + str(path))
    samples = []
    for line in text.splitlines():
        if line.startswith("RENDER_METRICS "):
            sample = {key: int(value) for key, value in re.findall(r"([a-z_]+)=(\d+)", line)}
            if sample.get("dropped") or sample.get("unready"):
                raise ValueError("Draws were skipped")
            samples.append(sample)
    if len(samples) < 2:
        raise ValueError("Need at least two work-counter snapshots")
    old, new = samples[-2:]
    count = new["copy"] - old["copy"]
    if count <= 0:
        raise ValueError("Nonmonotonic copy count")
    return {"copies": count, "interval": [old["copy"], new["copy"]],
        **{key + "_per_copy": (new[key] - old[key]) / count for key in
           ("logical_draws", "submissions", "texture_validations", "hash_bytes")},
        "skipped_draws": 0}


def compare(strict, frame):
    old, new = read(strict), read(frame)
    return {"scope": "Last measured host menu interval; scenes/timing are not guaranteed identical. Work counts, not Switch FPS.",
        "strict": old, "per_frame": new,
        "hash_bytes_reduction_percent": 100 * (1 - new["hash_bytes_per_copy"] / old["hash_bytes_per_copy"]),
        "submission_reduction_percent": 100 * (1 - new["submissions_per_copy"] / old["submissions_per_copy"]),
        "switch_performance_verified": False,
        "remaining_risk": "Dynamic texture rewrites within one frame require further gameplay validation; strict flag restores every-use checks."}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("strict")
    parser.add_argument("frame")
    parser.add_argument("--output", required=True)
    args = parser.parse_args()
    result = compare(args.strict, args.frame)
    path = Path(args.output)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
