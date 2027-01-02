"""Check the native driver transport against a disposable local HTTP relay."""
from http.server import BaseHTTPRequestHandler, HTTPServer
import os
import subprocess
import sys
from threading import Thread


class Relay(BaseHTTPRequestHandler):
    def do_POST(self):
        self.rfile.read(int(self.headers["Content-Length"]))
        if (self.path != "/api/v1/drive" or self.headers.get("X-OpenBus-Session") != "test-secret"
                or self.headers.get("X-OpenBus-Timing") != "1"):
            self.send_error(400)
            return
        self.send_response(self.server.status)
        self.end_headers()


with HTTPServer(("127.0.0.1", 0), Relay) as server:
    port = str(server.server_port)
    for status in (410, 502):
        server.status = status
        server.timeout = 5
        thread = Thread(target=server.handle_request, daemon=True)
        thread.start()
        result = subprocess.run([sys.argv[1], "--presence-test", port],
                                capture_output=True, text=True, timeout=10,
                                env=dict(os.environ, no_proxy="127.0.0.1"))
        thread.join()
        if status == 410 and result.returncode != 0:
            raise RuntimeError("expired session should reset")
        if status == 502 and (result.returncode == 0 or "HTTP 502" not in result.stderr
                              or f"http://127.0.0.1:{port}/api/v1/drive" not in result.stderr
                              or "test-secret" in result.stderr or "Test Bus" in result.stderr):
            raise RuntimeError("expected endpoint and HTTP status without private data")
