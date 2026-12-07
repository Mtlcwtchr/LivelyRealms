#!/usr/bin/env python3
"""LR-238: digests of the reference history generator for the C++ port's test.

  python tools/history_proto/make_expected.py   # writes tests/data/history/expected.json

Every case is a (seed, preset) world of 200 years; the C++ test (tests/test_lr_sim_history.cpp)
runs the same inputs and must give the same digest, population and event count.
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import histgen  # noqa: E402

CASES = [(1234, None), (1, None), (2, None), (3, None), (4, None), (5, None),
         (1, "hungry"), (1, "border"), (1, "peaceful")]

def main():
    out = []
    for seed, preset in CASES:
        a = argparse.Namespace(preset=preset, volatility=None, seed=seed, years=200)
        h, snap, errs, warns = histgen.generate(a, seed=seed, years=200)
        last = h.stats[-1]
        out.append({"seed": seed, "preset": preset, "years": 200, "digest": snap["digest"], "pop": last["pop"],
                    "settlements": last["settlements"], "events": len(h.events), "errors": len(errs)})
        print(out[-1])
    path = os.path.join(histgen.DATA, "expected.json")
    with open(path, "w", encoding="utf-8") as f:
        json.dump({"_doc": "LR-238: digests of tools/history_proto/histgen.py (make_expected.py); the C++ port must match.",
                   "cases": out}, f, ensure_ascii=False, indent=1)
    print("->", path)

if __name__ == "__main__":
    main()
