"""Loopback-only React frontend. Build inputs are set at process startup."""
import json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Lock, Thread

DIST = Path(__file__).parent / "ui/dist"
ASSETS = {"/": ("index.html", "text/html"), "/app.js": ("app.js", "text/javascript"),
          "/app.css": ("app.css", "text/css")}


class Panel(ThreadingHTTPServer):
    def __init__(self, builder, port):
        super().__init__(("127.0.0.1", port), Handler)
        self.builder = builder
        self.lock = Lock()
        self.busy = False
        self.error = None

    def generate(self, flow, viewer):
        error = None
        try:
            self.builder.build((flow,), viewer)
        except Exception as failure:
            error = str(failure)
        finally:
            with self.lock:
                self.busy = False
                self.error = error


class Handler(BaseHTTPRequestHandler):
    def reply(self, status, data, mime="application/json"):
        body = data if isinstance(data, bytes) else json.dumps(data).encode()
        self.send_response(status)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Security-Policy", "default-src 'self'; frame-ancestors 'none'; object-src 'none'")
        self.end_headers()
        self.wfile.write(body)

    def local(self):
        host = self.headers.get("Host")
        return host in (f"127.0.0.1:{self.server.server_port}", f"localhost:{self.server.server_port}") and (
            self.headers.get("Origin", f"http://{host}") == f"http://{host}")

    def do_GET(self):
        if not self.local():
            return self.reply(403, {})
        if self.path in ASSETS:
            name, mime = ASSETS[self.path]
            return self.reply(200, (DIST / name).read_bytes(), mime)
        if self.path != "/api/status":
            return self.reply(404, {})
        with self.server.lock:
            state = self.server.builder.status()
            state.update(busy=self.server.busy, error=self.server.error)
        self.reply(200, state)

    def do_POST(self):
        if not self.local():
            return self.reply(403, {})
        if self.path != "/api/build":
            return self.reply(404, {})
        try:
            size = int(self.headers.get("Content-Length", 0))
            if not 0 < size <= 256 or self.headers.get_content_type() != "application/json":
                raise ValueError
            body = json.loads(self.rfile.read(size))
            if not isinstance(body, dict) or body.keys() != {"flow", "viewer"}:
                raise ValueError
            flow, viewer = body["flow"], body["viewer"]
            if type(flow) is not int or flow not in (25, 33, 50) or type(viewer) is not bool or (viewer and flow != 33):
                raise ValueError
        except ValueError:
            return self.reply(400, {"error": "Perfil inválido."})
        with self.server.lock:
            if self.server.busy:
                return self.reply(409, {"error": "Já existe uma compilação em andamento."})
            self.server.busy = True
            self.server.error = None
            Thread(target=self.server.generate, args=(flow, viewer), daemon=False).start()
        self.reply(202, {"busy": True})


def serve(builder, port):
    if not all((DIST / name).is_file() for name, _ in ASSETS.values()):
        raise ValueError("Run npm ci and npm run build in tools/openframe/ui first")
    with Panel(builder, port) as server:
        print(f"http://127.0.0.1:{server.server_port}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
