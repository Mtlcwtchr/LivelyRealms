#!/usr/bin/env python3
"""LR-298: the talk model checked on held-out prompts (tools/llm/README.md).

Runs prompts through a running llama-server (or any OpenAI-compatible URL) the way the game
does and reports: answers that parse, lines in the right language and length, intents from the
whitelist, names of the draft kept, latency p50/p95. Compare the base model with the tuned one.

  python tools/llm/eval_model.py --in llm_prompts_test.jsonl --url http://127.0.0.1:8777 [--limit 300]
"""
import argparse
import json
import re
import statistics
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # python -I leaves the script's folder out
from teacher_label import ask, check, first_object, load_rules

NAME = re.compile(r"\b[А-ЯЁA-Z][а-яёa-z]{2,}\b")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--in", dest="inp", required=True)
    ap.add_argument("--url", default="http://127.0.0.1:8777")
    ap.add_argument("--model", default="")
    ap.add_argument("--limit", type=int, default=300)
    a = ap.parse_args()
    allowed, limits = load_rules()
    n = ok = names_kept = names_total = 0
    reasons, lat = {}, []
    for raw in open(a.inp, encoding="utf-8"):
        if n >= a.limit:
            break
        row = json.loads(raw)
        n += 1
        t0 = time.time()
        try:
            text = ask(a.url, a.model, "", row["messages"], 60)
        except Exception as e:  # noqa: BLE001
            reasons["error"] = reasons.get("error", 0) + 1
            continue
        lat.append(time.time() - t0)
        obj = first_object(text)
        why = check(obj, row, allowed, limits)
        if why:
            reasons[why] = reasons.get(why, 0) + 1
            continue
        ok += 1
        # names of the draft (not at a sentence start) should survive the re-wording
        for w in set(NAME.findall(row["draft"])[1:]):
            names_total += 1
            names_kept += w[:4] in obj["line"]
    lat.sort()
    print(json.dumps({
        "prompts": n, "ok": ok, "ok_share": round(ok / max(n, 1), 3), "rejected": reasons,
        "names_kept": round(names_kept / max(names_total, 1), 3),
        "latency_p50": round(statistics.median(lat), 2) if lat else None,
        "latency_p95": round(lat[int(len(lat) * 0.95) - 1], 2) if len(lat) >= 20 else None,
    }, ensure_ascii=False, indent=1))


if __name__ == "__main__":
    main()
