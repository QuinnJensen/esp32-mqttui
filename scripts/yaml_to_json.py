#!/usr/bin/env python3
"""Convert woodland mqttui.yaml into compact ESP32 LittleFS config.json."""
import json
import sys
from urllib.parse import urlparse
import yaml

src = sys.argv[1] if len(sys.argv) > 1 else "mqttui.yaml"
dst = sys.argv[2] if len(sys.argv) > 2 else "data/config.json"

with open(src, "r", encoding="utf-8") as f:
    raw = yaml.safe_load(f)

brokers = []
for name, b in raw.get("brokers", {}).items():
    u = urlparse(b["url"])
    brokers.append({
        "name": name,
        "host": u.hostname or b["url"],
        "port": u.port or 1883,
        "subs": b.get("subs", []),
    })

from itertools import zip_longest

cols = [col.get("tiles", []) for col in raw.get("columns", [])]
tiles = []
for row_idx, row in enumerate(zip_longest(*cols)):
    for col_idx, t in enumerate(row):
        if t is None:
            continue
        tiles.append({
            "col": col_idx,
            "topic": t["topic"],
            "center": t.get("center", 0),
            "fields": t.get("fields", []),
        })

out = {
    "autoCycleSec": 0,
    "brokers": brokers,
    "tiles": tiles,
    "thresholds": raw.get("thresholds", {}),
}

with open(dst, "w", encoding="utf-8") as f:
    json.dump(out, f, indent=2)

print(f"Wrote {dst}: {len(brokers)} brokers, {len(tiles)} tiles, {len(out['thresholds'])} thresholds")
