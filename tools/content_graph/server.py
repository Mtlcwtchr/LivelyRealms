# -*- coding: utf-8 -*-
"""HTTP-сервер граф-редактора контента (LR-264). Только 127.0.0.1, только stdlib.

GET  /api/graph                         граф (коллекции, записи, рёбра, ошибки разбора)
GET  /api/record?n=<индекс записи>      исходный текст записи, значение, локализация, mtime файла
GET  /api/file?file=<rel>               исходный текст файла и mtime
POST /api/set     {file, path, value, mtime}     поставить значение по пути (точечно)
POST /api/delete  {file, path, mtime}            удалить по пути
POST /api/write   {file, text, mtime}            записать файл целиком (текст обязан парситься)
POST /api/create  {file, text}                   новый файл
POST /api/undo                                    откатить последнюю запись этой сессии
GET  /api/validate                               прогнать validate_content.py
Каждая запись: проверка mtime (файл не правили снаружи), JSON обязан парситься, затем
validate_content.py; ответ несёт его итог.
"""
import json
import mimetypes
import os
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

import index
import jsonedit

HERE = Path(__file__).resolve().parent
STATIC = HERE / "static"
VALIDATOR = HERE.parent / "validate_content.py"


class App:
    def __init__(self, root, validate=True):
        self.root = Path(root).resolve()
        self.lock = threading.Lock()
        self.graph = index.Graph(self.root)
        self.undo = []          # [(rel, старый текст | None если файла не было)]
        self.validate_on_write = validate

    # ---------------------------------------------------------------- файлы
    def read(self, rel):
        p = self.graph.abspath(rel)
        with open(p, encoding="utf-8", newline="") as f:
            return f.read(), str(p.stat().st_mtime_ns)      # строкой: в JS число ns теряет точность

    def write(self, rel, text, expect_mtime):
        p = self.graph.abspath(rel)
        if p.exists():
            old, mt = self.read(rel)
            if expect_mtime is not None and str(expect_mtime) != mt:
                raise Conflict("файл %s изменён снаружи после загрузки: обнови запись" % rel)
        else:
            old = None
        jsonedit.parse(text)                         # не пишем битый JSON
        if old == text:
            return self.result(rel, changed=False)
        self.undo.append((rel, old))
        del self.undo[:-200]
        tmp = p.with_suffix(p.suffix + ".tmp~")
        with open(tmp, "w", encoding="utf-8", newline="") as f:
            f.write(text)
        os.replace(tmp, p)
        return self.result(rel, changed=True)

    def result(self, rel, changed):
        self.graph.build()
        out = {"ok": True, "changed": changed, "file": rel, "undo": len(self.undo)}
        p = self.graph.abspath(rel)
        if p.exists():
            out["mtime"] = str(p.stat().st_mtime_ns)
        if changed and self.validate_on_write:
            out["validate"] = self.validate()
        return out

    def validate(self):
        if not VALIDATOR.exists():
            return {"code": -1, "out": "нет tools/validate_content.py"}
        log = Path(tempfile.gettempdir()) / "lr_content_graph_validate.log"
        try:
            r = subprocess.run([sys.executable, str(VALIDATOR), "--root", str(self.root), "--log", str(log)],
                               capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=180,
                               cwd=str(self.root.parent))
            out = (r.stdout + r.stderr).strip()
            return {"code": r.returncode, "out": out[-6000:]}
        except Exception as e:
            return {"code": -1, "out": "валидатор не запустился: %s" % e}

    # ---------------------------------------------------------------- API
    def api_record(self, n):
        g = self.graph
        r = g.recs[int(n)]
        text, mt = self.read(r.coll.file)
        src, _v = jsonedit.slice_of(text, r.path)
        indent = jsonedit.Style(text).line_indent(jsonedit.find(jsonedit.parse(text), r.path).start)
        return {"n": r.idx, "id": r.id, "coll": r.coll.idx, "file": r.coll.file, "path": r.path,
                "text": _dedent(src, indent), "value": r.value, "mtime": mt, "loc": g.loc_for(r)}

    def api_set(self, b):
        text, _mt = self.read(b["file"])
        new = jsonedit.set_at(text, b["path"], b["value"])
        return self.write(b["file"], new, b.get("mtime"))

    def api_delete(self, b):
        text, _mt = self.read(b["file"])
        new = jsonedit.delete_at(text, b["path"])
        return self.write(b["file"], new, b.get("mtime"))

    def api_undo(self):
        if not self.undo:
            raise Conflict("откатывать нечего")
        rel, old = self.undo.pop()
        p = self.graph.abspath(rel)
        if old is None:
            p.unlink(missing_ok=True)
        else:
            with open(p, "w", encoding="utf-8", newline="") as f:
                f.write(old)
        out = self.result(rel, changed=False)
        out["changed"] = True
        out["validate"] = self.validate() if self.validate_on_write else None
        out["undo"] = len(self.undo)
        return out


def _dedent(src, indent):
    if not indent:
        return src
    lines = src.split("\n")
    return "\n".join([lines[0]] + [l[len(indent):] if l.startswith(indent) else l for l in lines[1:]])


class Conflict(Exception):
    pass


def make_handler(app):
    class H(BaseHTTPRequestHandler):
        server_version = "lr-content-graph"

        def log_message(self, fmt, *args):
            pass

        def _host_ok(self):
            host = (self.headers.get("Host") or "").split(":")[0]
            return host in ("127.0.0.1", "localhost", "[::1]")

        def _send(self, code, body, ctype="application/json; charset=utf-8"):
            if not isinstance(body, (bytes, bytearray)):
                body = json.dumps(body, ensure_ascii=False).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _err(self, e):
            code = 409 if isinstance(e, (Conflict, KeyError, ValueError)) else 500
            self._send(code, {"ok": False, "error": str(e)})

        def do_GET(self):
            if not self._host_ok():
                return self._send(403, {"ok": False, "error": "host"})
            u = urlparse(self.path)
            q = {k: v[0] for k, v in parse_qs(u.query).items()}
            try:
                with app.lock:
                    if u.path == "/api/graph":
                        return self._send(200, app.graph.to_json())
                    if u.path == "/api/record":
                        return self._send(200, app.api_record(q["n"]))
                    if u.path == "/api/file":
                        text, mt = app.read(q["file"])
                        return self._send(200, {"file": q["file"], "text": text, "mtime": mt})
                    if u.path == "/api/validate":
                        return self._send(200, app.validate())
                    if u.path == "/api/reload":
                        app.graph.build()
                        return self._send(200, {"ok": True})
            except Exception as e:
                return self._err(e)
            path = u.path if u.path != "/" else "/index.html"
            f = (STATIC / path.lstrip("/")).resolve()
            if STATIC not in f.parents or not f.is_file():
                return self._send(404, {"ok": False, "error": "нет " + path})
            ctype = mimetypes.guess_type(str(f))[0] or "application/octet-stream"
            if f.suffix in (".js", ".mjs"):
                ctype = "text/javascript"
            self._send(200, f.read_bytes(), ctype + ("; charset=utf-8" if ctype.startswith("text") else ""))

        def do_POST(self):
            if not self._host_ok() or self.headers.get("Origin", "").split("//")[-1].split(":")[0] not in (
                    "", "127.0.0.1", "localhost"):
                return self._send(403, {"ok": False, "error": "origin"})
            try:
                n = int(self.headers.get("Content-Length") or 0)
                b = json.loads(self.rfile.read(n).decode("utf-8") or "{}")
                with app.lock:
                    p = urlparse(self.path).path
                    if p == "/api/set":
                        return self._send(200, app.api_set(b))
                    if p == "/api/delete":
                        return self._send(200, app.api_delete(b))
                    if p == "/api/write":
                        return self._send(200, app.write(b["file"], b["text"], b.get("mtime")))
                    if p == "/api/create":
                        if app.graph.abspath(b["file"]).exists():
                            raise Conflict("файл уже есть")
                        app.graph.abspath(b["file"]).parent.mkdir(parents=True, exist_ok=True)
                        return self._send(200, app.write(b["file"], b["text"], None))
                    if p == "/api/undo":
                        return self._send(200, app.api_undo())
                return self._send(404, {"ok": False, "error": "нет метода"})
            except Exception as e:
                return self._err(e)

    return H


def serve(root, port, open_browser=True, validate=True):
    app = App(root, validate=validate)
    httpd = ThreadingHTTPServer(("127.0.0.1", port), make_handler(app))
    url = "http://127.0.0.1:%d/" % httpd.server_address[1]
    g = app.graph
    print("content: %s\nзаписей %d, коллекций %d, связей %d\n%s  (Ctrl+C — выход)"
          % (g.root, len(g.recs), len(g.colls), len(g.edges), url))
    if open_browser:
        import webbrowser
        threading.Timer(0.4, lambda: webbrowser.open(url)).start()
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    return app
