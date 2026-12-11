# tools/llm: дообучение модели живых диалогов (LR-298)

Дизайн: doc/design/LLM_DIALOGUE.md. Веса и бинарники в git **не кладём** (LFS исчерпан): всё ниже живёт в `..\llm\` (рядом с папкой репозитория) и в папке `llm\` рядом с exe билда.

## Заход на ПК (один раз)

1. Окружение: Python 3.11, CUDA-драйвер; `pip install unsloth trl datasets` (Unsloth ставит torch под CUDA).
2. Сервер: свежий релиз llama.cpp для Windows (CUDA) с github.com/ggml-org/llama.cpp/releases, `llama-server.exe` и DLL в `llm\`.
3. База: `Qwen/Qwen3.5-4B` (Apache-2.0) с Hugging Face; для сравнения готовые GGUF Q4_K_M базовой Qwen3.5-4B и Gemma 4 E4B.
4. Учитель: GGUF Qwen3.5-27B (или 35B-A3B, если VRAM мало) в llama-server на порту 8080.
5. Промпты: `cmake-build-sim\lr_llm_dataset.exe --days 56 --seeds 1,2,3,4,5,6,7,8 --lang ru --out llm\prompts_ru.jsonl` (и `--lang en`); 5% строк отложить в `prompts_test.jsonl`.
6. Разметка: `python tools\llm\teacher_label.py --in llm\prompts_ru.jsonl --out llm\sft_ru.jsonl --url http://127.0.0.1:8080`; посмотреть `sft_ru.jsonl.rejected.jsonl` и выборку ответов глазами.
7. Дообучение: `python tools\llm\finetune_lora.py --data llm\sft_all.jsonl --base Qwen/Qwen3.5-4B --out llm\out\lr-npc --gguf q4_k_m`.
8. Оценка: поднять `llama-server -m <gguf> --port 8777 --alias lr-npc`, затем `python tools\llm\eval_model.py --in llm\prompts_test.jsonl --url http://127.0.0.1:8777` для базы и для дообученной.
9. В билд: `llm\llama-server.exe` + `llm\lr-npc-q4_k_m.gguf` рядом с `lr_game_2d.exe` (путь в content/ai/llm_dialogue.json, providers.local.server). В игре: Настройки → «Живые диалоги» → вкл.

## Проверка без модели

`lr_sim_tests llm` в облаке и на ПК: запросы и ответы провайдеров (local/OpenAI/Anthropic), разбор хода, белый список намерений и лимиты, брокер, окно разговора с мок-моделью, свободная речь.

## Прогон разговоров без окна (LR-340, облако и ПК)

`lr_llm_talk` играет разговоры игрока с NPC из `tools/llm/talk_scenarios.json` тем же путём, что окно: свои слова игрока (`llmSayFree` + `freeOptionsFor`), озвучка реплик NPC (`talkJson`), применение ответов (`llmApplyDone`). Транспорт curl, ключ только из переменной `LR_LLM_API_KEY` (в лог и вывод не попадает).

```
cmake --preset sim-linux && cmake --build --preset sim-linux --target lr_llm_talk
cmake-build-sim/lr_llm_talk --out /tmp/talk                       # все сценарии, Haiku из llm_dialogue.json
cmake-build-sim/lr_llm_talk --scenario free,group --seed 3 --out /tmp/talk
cmake-build-sim/lr_llm_talk --dry --out /tmp/talk_dry              # без сети и ключа: проверка самого прогона
```

Выход: `<out>.md` (стенограмма: кто что сказал, `[шаблон]` = реплика осталась без модели, как ИИ понял слова игрока и что было на выбор) и `<out>.jsonl` (каждый вызов: промпт, контекст, ответ, мс, токены). Сценарии (свободные реплики, просьбы, найм, заказ, ученичество, круг беседы) правятся в JSON без пересборки; `npc` выбирает собеседника, у которого сейчас есть нужное предложение (`hireable`, `orderable`, `bonds`). Опции: `--model`, `--provider`, `--lang`, `--scenarios FILE`.

20 РП-отыгрышей (LR-349): `tools/llm/talk_playthroughs.json` — у каждой персоны архетип и реплики в его манере, свой `seed` мира, собеседник `npc: "skill:<id>"` (лучший по навыку). `--after N` — тиков мира после каждой реплики (по умолчанию 1; реакция на действие видна при 6). В конце каждого разговора строка «итог для мира»: сдвиг отношения собеседника к игроку и брак игрока.

```
cmake-build-sim/lr_llm_talk --scenarios tools/llm/talk_playthroughs.json --after 6 --out /tmp/pt   # ~4 мин, ≈$0,09
```
