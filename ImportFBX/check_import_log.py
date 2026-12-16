#!/usr/bin/env python3
"""Assert raw-mask / fallback health from ImportFBX's fbx_debug.log summaries.

Usage: python check_import_log.py [fbx_debug.log] [--since-line N]

Fails (exit 1) when an import reports:
  - mask_fallback_meshes > 0  (original ByPolygon masks were replaced by
    boolean-island fallback groups)
  - raw_mask_misses > 0 while raw_mask_hits == 0 and sg_faces > 0
    (a mask-carrying import got no raw masks at all)

This is a regression guard for the v2.10 compression / raw-reader bug:
the mask roundtrip must be asserted, not just vertex/normal counts.
"""
import argparse
import os
import re
import sys

AP = argparse.ArgumentParser()
AP.add_argument("log", nargs="?", default=r"D:\Mizuho\fbx_debug.log")
AP.add_argument("--since-line", type=int, default=0)
args = AP.parse_args()

path = args.log
if not os.path.exists(path):
    print("missing log:", path)
    sys.exit(2)

lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
bad = 0
checked = 0
for i, line in enumerate(lines[args.since_line:], start=args.since_line + 1):
    if "imported_nodes=" not in line:
        continue
    checked += 1
    m = re.search(r"raw_mask_hits=(\d+).*?raw_mask_misses=(\d+)(?:.*?mask_fallback_meshes=(\d+))?", line)
    sg = re.search(r"sg_faces=(\d+)", line)
    if not m:
        print("WARN line %d: no raw_mask fields" % i, line[:160])
        continue
    hits, misses = int(m.group(1)), int(m.group(2))
    fb = int(m.group(3)) if m.group(3) is not None else 0
    sgfaces = int(sg.group(1)) if sg else 0
    status = "ok"
    if fb > 0:
        bad += 1
        status = "FAIL fallback_meshes=%d" % fb
    elif misses > 0 and sgfaces > 0:
        # Any ByPolygon mask that needed fallback shows up as raw misses while
        # sg_faces > 0. N-only files (no masks) have misses but sg_faces == 0.
        bad += 1
        status = "FAIL raw_misses=%d hits=%d sg_faces=%d" % (misses, hits, sgfaces)
    print("%-4s line %-6d hits=%-4d misses=%-3d fallback=%-3d %s" % (status, i, hits, misses, fb, line[:110]))

print("checked=%d failures=%d" % (checked, bad))
sys.exit(0 if bad == 0 else 1)
