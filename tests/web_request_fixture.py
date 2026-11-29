"""Run native transport checks against an isolated loopback server."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json, subprocess, sys, threading, time

class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        request = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        assert request['stream'] is False and request['model'] == 'fixture'
        if self.path.endswith('/redirect'):
            self.send_response(302)
            self.send_header('Location', 'http://127.0.0.1/never-follow')
            self.end_headers()
            return
        if self.path.endswith('/slow'):
            time.sleep(4)
        data = json.dumps({'choices': [{'message': {'content': 'fixture translation'}, 'finish_reason': 'stop'}]}).encode()
        self.send_response(200)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        try:
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *args):
        pass

with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
    threading.Thread(target=server.serve_forever, daemon=True).start()
    result = subprocess.run([sys.argv[1], f'http://127.0.0.1:{server.server_port}/v1/chat/completions'])
    server.shutdown()
    sys.exit(result.returncode)
