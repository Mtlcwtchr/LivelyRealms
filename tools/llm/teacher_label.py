#!/usr/bin/env python3
"""LR-298: label the talk prompts with a teacher model (tools/llm/README.md).

Reads the prompts of lr_llm_dataset (JSONL: id, lang, draft, messages), asks an
OpenAI-compatible endpoint (a big open model in llama-server / LM Studio on the PC) for
each, keeps only answers that pass the same checks the game makes (JSON object, a line,
intents from the whitelist of content/ai/llm_dialogue.json), and writes SFT rows:
{"messages": [system, user, assistant]}.

  python tools/llm/teacher_label.py --in llm_prompts.jsonl --out llm_sft.jsonl \
      --url http://127.0.0.1:8080 --model teacher [--limit 5000] [--key ...]

Rejected answers go to <out>.rejected.jsonl with the reason, for a look by hand.
"""
import argparse
import json
import re
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CYR = re.compile(r"[А-Яа-яЁё]")
LAT_WORD = re.compile(r"\b[A-Za-z]{4,}\b")


def load_rules():
    r = json.loads((ROOT / "content/ai/llm_dialogue.json").read_text(encoding="utf-8"))
    allowed = {}
    for i in r["intents"]:
        allowed[i["id"]] = set(i.get("acts", []) + i.get("axes", []) + i.get("kinds", []))
    return allowed, r["limits"]


def first_object(text):
    text = re.sub(r"<think>.*?</think>", "", text, flags=re.S)
    start = text.find("{")
    while start != -1:
        depth, in_str, esc = 0, False, False
        for i in range(start, len(text)):
            ch = text[i]
            if in_str:
                esc = (not esc and ch == "\\")
                if ch == '"' and not esc:
                    in_str = False
                continue
            if ch == '"':
                in_str = True
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    try:
                        return json.loads(text[start:i + 1])
                    except json.JSONDecodeError:
                        break
        start = text.find("{", start + 1)
    return None


def check(obj, row, allowed, limits):
    """The reason an answer is no good, or None."""
    if not isinstance(obj, dict):
        return "not_json"
    line = obj.get("line")
    if not isinstance(line, str) or not line.strip():
        return "no_line"
    if len(line) > limits.get("max_line_chars", 260):
        return "too_long"
    if row.get("lang") == "ru" and (not CYR.search(line) or LAT_WORD.search(line)):
        return "language"
    intents = obj.get("intents", [])
    if not isinstance(intents, list) or len(intents) > limits.get("intents_per_turn", 2):
        return "intents_count"
    for it in intents:
        kind = (it.get("kind") or it.get("type")) if isinstance(it, dict) else None
        if kind not in allowed:
            return "intent_kind"
        val = it.get("act") or it.get("axis") or it.get("mem")
        if allowed[kind] and val not in allowed[kind]:
            return "intent_value"
    return None


def ask(url, model, key, messages, timeout):
    # as the game asks (content/ai/llm_dialogue.json extra_body): no thinking, the answer at once
    body = {"messages": messages, "temperature": 0.7, "max_tokens": 300, "response_format": {"type": "json_object"},
            "chat_template_kwargs": {"enable_thinking": False}}
    if model:
        body["model"] = model
    req = urllib.request.Request(url.rstrip("/") + "/v1/chat/completions", data=json.dumps(body).encode(),
                                 headers={"Content-Type": "application/json", **({"Authorization": "Bearer " + key} if key else {})})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read())["choices"][0]["message"]["content"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--in", dest="inp", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--url", default="http://127.0.0.1:8080")
    ap.add_argument("--model", default="")
    ap.add_argument("--key", default="")
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--timeout", type=int, default=120)
    a = ap.parse_args()
    allowed, limits = load_rules()
    ok = bad = 0
    t0 = time.time()
    with open(a.inp, encoding="utf-8") as fin, open(a.out, "w", encoding="utf-8") as fout, \
            open(a.out + ".rejected.jsonl", "w", encoding="utf-8") as frej:
        for n, raw in enumerate(fin):
            if a.limit and n >= a.limit:
                break
            row = json.loads(raw)
            try:
                text = ask(a.url, a.model, a.key, row["messages"], a.timeout)
            except Exception as e:  # noqa: BLE001 - a teacher hiccup skips the row
                frej.write(json.dumps({"id": row["id"], "why": "error: %s" % e}, ensure_ascii=False) + "\n")
                bad += 1
                continue
            obj = first_object(text)
            why = check(obj, row, allowed, limits)
            if why:
                frej.write(json.dumps({"id": row["id"], "why": why, "answer": text}, ensure_ascii=False) + "\n")
                bad += 1
                continue
            answer = json.dumps({"line": obj["line"].strip(), "intents": obj.get("intents", [])}, ensure_ascii=False)
            fout.write(json.dumps({"id": row["id"], "messages": row["messages"] + [{"role": "assistant", "content": answer}]},
                                  ensure_ascii=False) + "\n")
            ok += 1
            if (ok + bad) % 50 == 0:
                print("%d ok, %d rejected, %.1f s/row" % (ok, bad, (time.time() - t0) / (ok + bad)), file=sys.stderr)
    print("%d ok, %d rejected -> %s" % (ok, bad, a.out))


if __name__ == "__main__":
    main()
