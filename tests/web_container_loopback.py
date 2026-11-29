"""Developer fixture: binds only IPv4 loopback; records only synthetic route names.

Run only during an explicitly scheduled isolated test. No production dependency.
"""
from base64 import b64encode
from hashlib import sha1
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import ctypes
from threading import Lock

PORT = 18765
ROUTES = {
    "/health", "/fetch", "/redirect", "/redirect-target", "/script.js", "/image.svg",
    "/socket", "/worker-fetch", "/worker-socket", "/service-worker-fetch",
    "/navigation", "/popup", "/iframe", "/index.html", "/local.css", "/local.js", "/local.svg", "/worker.js", "/service-worker.js",
}
OUTPUT_LOCK = Lock()
TICKS = ctypes.windll.kernel32.GetTickCount64
TICKS.restype = ctypes.c_ulonglong


def emit(value):
    with OUTPUT_LOCK:
        print(json.dumps(value), flush=True)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass  # Do not print addresses, headers, or arbitrary request paths.

    def do_GET(self):
        if self.path not in ROUTES:
            self.send_error(404)
            return
        destination = self.headers.get("Sec-Fetch-Dest", "")
        if destination not in {"document", "iframe", "script", "image", "worker", "sharedworker", "serviceworker", "empty"}:
            destination = "other"
        emit({"route": self.path, "tick_ms": TICKS(), "destination": destination,
              "service_worker_script": self.headers.get("Service-Worker", "").lower() == "script"})
        if self.path in {"/socket", "/worker-socket"}:
            key = self.headers.get("Sec-WebSocket-Key", "")
            if self.headers.get("Upgrade", "").lower() != "websocket" or not key:
                self.send_error(400)
                return
            accept = b64encode(sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")).digest()).decode("ascii")
            self.send_response(101)
            self.send_header("Upgrade", "websocket")
            self.send_header("Connection", "Upgrade")
            self.send_header("Sec-WebSocket-Accept", accept)
            self.end_headers()
            self.close_connection = True
            return
        if self.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", f"http://127.0.0.1:{PORT}/redirect-target")
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        body = (b"window.fixtureRemoteScript=true;" if self.path == "/script.js" else
                b'<svg xmlns="http://www.w3.org/2000/svg" width="1" height="1"/>' if self.path == "/image.svg" else b"synthetic fixture")
        self.send_response(200)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Content-Type", "image/svg+xml" if self.path == "/image.svg" else "text/javascript" if self.path == "/script.js" else "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    with ThreadingHTTPServer(("127.0.0.1", PORT), Handler) as server:
        emit({"ready": True, "bind": "127.0.0.1", "port": PORT})
        server.serve_forever()
