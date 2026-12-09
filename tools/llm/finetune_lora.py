#!/usr/bin/env python3
"""LR-298: LoRA fine-tune of the talk model on the labelled rows (tools/llm/README.md).

  python tools/llm/finetune_lora.py --data llm_sft.jsonl --base Qwen/Qwen3.5-4B --out out/lr-npc \
      [--epochs 2] [--rank 16] [--gguf q4_k_m]

Unsloth (Apache-2.0) on one consumer GPU (8+ GB VRAM for 4B in 4-bit). Writes the LoRA
adapter, the merged model and, with --gguf, out/lr-npc-<quant>.gguf for llama-server.
The weights never go to git (LFS is full): they stay in the game's llm/ folder.
"""
import argparse
import json


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    ap.add_argument("--base", default="Qwen/Qwen3.5-4B")
    ap.add_argument("--out", default="out/lr-npc")
    ap.add_argument("--epochs", type=float, default=2.0)
    ap.add_argument("--rank", type=int, default=16)
    ap.add_argument("--lr", type=float, default=2e-4)
    ap.add_argument("--max-len", type=int, default=3072)
    ap.add_argument("--gguf", default="q4_k_m")
    a = ap.parse_args()

    from unsloth import FastLanguageModel  # imported late: --help works without a GPU
    from unsloth.chat_templates import train_on_responses_only
    from datasets import Dataset
    from trl import SFTConfig, SFTTrainer

    model, tok = FastLanguageModel.from_pretrained(a.base, max_seq_length=a.max_len, load_in_4bit=True)
    model = FastLanguageModel.get_peft_model(
        model, r=a.rank, lora_alpha=a.rank, lora_dropout=0.0,
        target_modules=["q_proj", "k_proj", "v_proj", "o_proj", "gate_proj", "up_proj", "down_proj"],
        use_gradient_checkpointing="unsloth")

    rows = [json.loads(l) for l in open(a.data, encoding="utf-8")]
    # no thinking: the game asks for the answer at once (chat_template_kwargs enable_thinking=false)
    texts = [tok.apply_chat_template(r["messages"], tokenize=False, enable_thinking=False) for r in rows]
    ds = Dataset.from_dict({"text": texts}).train_test_split(test_size=0.03, seed=7)

    trainer = SFTTrainer(
        model=model, tokenizer=tok, train_dataset=ds["train"], eval_dataset=ds["test"],
        args=SFTConfig(output_dir=a.out, num_train_epochs=a.epochs, learning_rate=a.lr,
                       per_device_train_batch_size=2, gradient_accumulation_steps=8, warmup_ratio=0.03,
                       lr_scheduler_type="cosine", logging_steps=10, eval_strategy="steps", eval_steps=200,
                       save_steps=400, bf16=True, max_seq_length=a.max_len, dataset_text_field="text", seed=7))
    # the loss on the answers only, not on the long context
    trainer = train_on_responses_only(trainer, instruction_part="<|im_start|>user\n",
                                      response_part="<|im_start|>assistant\n")
    trainer.train()
    model.save_pretrained(a.out + "/lora")
    tok.save_pretrained(a.out + "/lora")
    if a.gguf:
        model.save_pretrained_gguf(a.out, tok, quantization_method=a.gguf)
    print("done:", a.out)


if __name__ == "__main__":
    main()
