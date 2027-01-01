"""Isolated ChromeDriver session for the optional offline document tests."""
from contextlib import contextmanager
import json
import re
import shutil
import subprocess
import tempfile
import time
import urllib.request


def check(value, message):
    if not value:
        raise RuntimeError(message)


@contextmanager
def browser():
    driver = shutil.which("chromedriver")
    chrome = shutil.which("chromium") or shutil.which("google-chrome")
    if not (driver and chrome):
        raise RuntimeError("Install matching Chromium and chromedriver to run the browser smoke test")
    with tempfile.TemporaryDirectory(prefix="omsi-browser-") as tmp:
        server = subprocess.Popen([driver, "--port=0"], stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True)
        session = ""
        try:
            for line in server.stdout:
                match = re.search(r"started successfully on port (\d+)", line)
                if match:
                    break
            else:
                raise RuntimeError("Could not start ChromeDriver")
            base = "http://127.0.0.1:" + match[1]
            client = urllib.request.build_opener(urllib.request.ProxyHandler({}))

            def call(path, args=None, method="POST"):
                data = None if args is None else json.dumps(args).encode("utf8")
                request = urllib.request.Request(base + path, data=data,
                        headers={"Content-Type": "application/json"}, method=method)
                with client.open(request, timeout=30) as response:
                    return json.load(response)["value"]

            caps = {"browserName": "chrome", "goog:chromeOptions": {"binary": chrome, "args": [
                "--user-data-dir=" + tmp, "--headless", "--disable-gpu", "--no-first-run",
                "--disable-background-networking", "--disable-sync", "--window-size=1440,960"]}}
            session = "/session/" + call("/session", {"capabilities": {"alwaysMatch": caps}})["sessionId"]

            def script(js):
                return call(session + "/execute/sync", {"script": js, "args": []})

            def until(expr):
                for _ in range(120):
                    if script("return !!(" + expr + ")"):
                        return
                    time.sleep(0.1)
                raise RuntimeError(f"Browser assertion failed: {expr}")

            yield script, until, lambda path, *args, **kwargs: call(session + path, *args, **kwargs)
        finally:
            try:
                if session:
                    call(session, method="DELETE")
            finally:
                server.terminate()
                server.wait(timeout=10)


