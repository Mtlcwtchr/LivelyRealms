# -*- coding: utf-8 -*-
"""Граф-редактор data-driven контента (LR-264).

  python tools/content_graph [--root content] [--port 8765] [--no-browser] [--no-validate]

Поднимает локальный сервер и открывает 3D-граф: записи content/**.json с id = ноды, ссылки = рёбра.
Корень по умолчанию: content/ рядом с tools/ (та рабочая копия или worktree, откуда запущено).
"""
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import server  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", default=str(HERE.parent.parent / "content"))
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-browser", action="store_true")
    ap.add_argument("--no-validate", action="store_true", help="не гонять validate_content.py после записи")
    a = ap.parse_args()
    if not Path(a.root).is_dir():
        sys.exit("нет каталога content: %s" % a.root)
    server.serve(a.root, a.port, open_browser=not a.no_browser, validate=not a.no_validate)


if __name__ == "__main__":
    main()
