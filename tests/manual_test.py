#!/usr/bin/env python3
"""Check the offline book and its source viewer with headless Chromium."""
import argparse
import base64
from pathlib import Path

from local_browser import browser, check


def test(path, output=None):
    with browser() as (script, until, call):
        def capture(name):
            if output:
                output.mkdir(parents=True, exist_ok=True)
                png = base64.b64decode(call("/screenshot", method="GET"))
                (output / f"manual-{name}.png").write_bytes(png)

        def query(text):
            script(f"const q=document.getElementById('query');q.value='{text}';q.dispatchEvent(new Event('input'))")

        def check_width():
            until("document.documentElement.scrollWidth <= window.innerWidth + 1")

        call("/url", {"url": path.resolve().as_uri()})
        until("document.querySelector('#nav a[aria-current]')?.hash==='#overview'")
        check(script("return document.querySelectorAll('article:not([hidden])').length===1"), "missing overview")
        check_width()
        capture("desktop")
        script("document.dispatchEvent(new KeyboardEvent('keydown',{key:'/'}))")
        until("document.querySelector('#searchbox').open")
        query("Diligent engine migration")
        until("document.querySelector('.result')?.hash==='#rendering--diligent-engine-migration-plan'")
        capture("search")
        script("document.querySelector('.result').click()")
        until("!document.querySelector('#searchbox').open && location.hash.startsWith('#rendering--')")
        until("document.querySelector('#toc a[aria-current]')?.hash===location.hash")
        script("document.querySelector('#open-search').click();document.querySelector('#code').click()")
        query("Journey::restore")
        until("document.querySelector('.result')?.hash.startsWith('#src/native/app/journey.cpp:L')")
        script("document.querySelector('.result').click()")
        until("document.querySelector('#file .selected')?.textContent.includes('Journey::restore')")
        capture("source")
        script("document.querySelector('#file a').click()")
        until("document.querySelector('#file .selected')?.id==='line-1'")
        script("document.querySelector('#crumbs a[href=\"#src/native/app/\"]').click()")
        until("document.querySelector('.tree a[href=\"#src/native/app/journey.cpp\"]')")
        script("location.hash='recovery'")
        until("document.querySelector('#recovery')?.offsetHeight")
        script("document.querySelector('article:not([hidden]) .private').click()")
        until("document.querySelector('#local').open && document.querySelector('#local code').textContent.startsWith('../recovered/')")
        script("document.querySelector('#local button').click();document.querySelector('#theme').click()")
        capture("night")
        call("/goog/cdp/execute", {"cmd": "Emulation.setDeviceMetricsOverride",
                                 "params": {"mobile": True, "width": 390, "height": 844, "deviceScaleFactor": 1}})
        until("window.innerWidth===390")
        script("document.querySelector('#drawer').click()")
        until("document.querySelector('body.menu #nav')?.offsetWidth")
        script("document.querySelector('#nav a[href=\"#native\"]').click()")
        until("document.querySelector('#native')?.offsetHeight && !document.body.classList.contains('menu')")
        check_width()
        capture("mobile")
        for page in script("return Array.from(document.querySelectorAll('article[data-page]'),e=>e.dataset.page)"):
            script(f"location.hash='{page}'")
            until(f"document.getElementById('{page}').offsetHeight > 0")
            check_width()
        script("location.hash='src/native/app/desktop.cpp:L35'")
        until("document.querySelector('#file .selected')?.id==='line-35'")
        check_width()
        until("window.performance.getEntriesByType('resource').every(r=>r.name.startsWith('file:'))")
        print("Offline manual passed chapter links, manual and code search, source navigation, local outputs, mobile widths and offline loading")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, default=Path("docs/index.html"), nargs="?")
    parser.add_argument("--screenshots", type=Path)
    args = parser.parse_args()
    test(args.path, args.screenshots)
