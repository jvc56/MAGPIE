#!/usr/bin/env python3
"""Show the download page (gui/download/) in a browser, as visitors will see it.

    python3 gui/download/preview.py          serves it at http://localhost:8765/
    python3 gui/download/preview.py --open   and opens it in the browser
    python3 gui/download/preview.py --check  checks the page still has what
                                             this script changes (CI runs it)

The page itself is served unchanged but for two things: the releases come
from samples made up here instead of GitHub's API (no release has MAGPIEdx's
packages yet; the command line's latest is v0.2.0), and a bar along the bottom, which the real page doesn't have,
picks what to show:

  Visitor's system   the computer the page thinks it's on: the page picks the
                     download for it (Auto is this browser's own)
  Releases           a release of both; that and a newer beta; only a beta
                     (the launch); only the command line's v0.2.0 (as now);
                     GitHub unreachable; or GitHub's real releases
  ?beta              the beta testers' address

The sample releases' versions, dates and sizes are made up, and their
download links lead nowhere until a real release has those files.
"""
import argparse
import http.server
import json
import re
import sys
import threading
import webbrowser
from pathlib import Path
from urllib.parse import parse_qs, urlparse

HERE = Path(__file__).resolve().parent
ICON = HERE.parent / "assets" / "icon.png"
RELEASES_LINE = re.compile(r"const RELEASES_URL = `[^`]*`;")
REPO = "jvc56/MAGPIE"

# The page's PACKAGES, with made-up sizes in MB.
PACKAGES = [
    ("windows-x86_64-setup.exe", 52),
    ("windows-aarch64-setup.exe", 50),
    ("macos-universal.dmg", 71),
    ("linux-x86_64.deb", 47),
    ("linux-aarch64.deb", 45),
]
# The command line's files (the page's CLI), with sizes in bytes like v0.2.0's.
CLI_FILES = [
    ("windows-setup.exe", 3_581_726),
    ("windows-x64.exe", 2_490_880),
    ("windows-arm64.exe", 2_221_568),
    ("macos.pkg", 1_911_650),
    ("macos-universal.zip", 1_920_852),
    ("linux-x64.tar.gz", 1_096_236),
    ("linux-arm64.tar.gz", 1_075_179),
]

# Made-up release notes, in the Markdown GitHub's notes use, long enough to
# be cut short with "Show all", and ending with the downloads list the page
# leaves out.
SAMPLE_NOTES = """MAGPIE {version} for Windows, macOS and Linux: sample notes, made up for the preview.

## MAGPIEdx

- **MAGPIEdx**, the desktop app, is new: download it for Windows, macOS or Linux, or use it in the browser at https://magpiedx.birdtest.org.
- Play MAGPIE as at a tournament, with clocks and challenges (#1090).
- Analyze game grades every turn of a GCG, and Share makes a link to a position.

## What's new

### Simulation

- `sim` stops early once one play is clearly best (#1101).
- The census rollout is faster on large racks (#1102, #1103).

### Endgames

- The endgame solver uses less memory with `-ttfraction` below 0.25 (#1104).
- Fixed: a rare crash in the pre-endgame solver (#1105).

### Fixes and other changes

- `data fetch` resumes an interrupted download (#1106).
- The command line's help lists every command with a one-line summary.
- More details in [the README](https://github.com/jvc56/MAGPIE#readme).

**Full Changelog**: https://github.com/jvc56/MAGPIE/compare/v0.2.0...v{version}

## Downloads

| File | For |
| --- | --- |
| magpie-{version}-windows-setup.exe | Windows |
"""

SYSTEMS = {
    "auto": ("Auto (this browser)", None, None),
    "windows": ("Windows (x64)", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                "(KHTML, like Gecko) Chrome/131.0 Safari/537.36", "x86"),
    "windows-arm": ("Windows (ARM)", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                    "(KHTML, like Gecko) Chrome/131.0 Safari/537.36", "arm"),
    "macos": ("macOS", "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 "
              "(KHTML, like Gecko) Version/18.1 Safari/605.1.15", None),
    "linux": ("Linux (x86_64)", "Mozilla/5.0 (X11; Linux x86_64; rv:133.0) Gecko/20100101 "
              "Firefox/133.0", None),
    "linux-arm": ("Linux (ARM)", "Mozilla/5.0 (X11; Linux aarch64; rv:133.0) Gecko/20100101 "
                  "Firefox/133.0", None),
    "phone": ("Phone", "Mozilla/5.0 (iPhone; CPU iPhone OS 18_1 like Mac OS X) AppleWebKit/605.1.15 "
              "(KHTML, like Gecko) Version/18.1 Mobile/15E148 Safari/604.1", None),
    "other": ("Other (ChromeOS)", "Mozilla/5.0 (X11; CrOS x86_64 14541.0.0) AppleWebKit/537.36 "
              "(KHTML, like Gecko) Chrome/131.0 Safari/537.36", None),
}

STATES = {
    "stable": "A release",
    "beta": "A release and a newer beta",
    "launch": "Only a beta (the launch)",
    "none": "Only the command line (now)",
    "offline": "GitHub unreachable",
    "live": "GitHub's real releases",
}


def release(version, date, prerelease, with_app=True):
    tag = f"v{version}"
    base = f"https://github.com/{REPO}/releases/download/{tag}"
    assets = []
    if with_app:
        for suffix, megabytes in PACKAGES:
            name = f"magpiedx-{version}-{suffix}"
            assets.append({"name": name, "size": megabytes * 1_000_000,
                           "browser_download_url": f"{base}/{name}"})
            assets.append({"name": f"{name}.sha256", "size": 100,
                           "browser_download_url": f"{base}/{name}.sha256"})
    for suffix, size in CLI_FILES:
        name = f"magpie-{version}-{suffix}"
        assets.append({"name": name, "size": size, "browser_download_url": f"{base}/{name}"})
    return {"tag_name": tag, "name": tag, "draft": False, "prerelease": prerelease,
            "body": SAMPLE_NOTES.format(version=version),
            "published_at": f"{date}T18:00:00Z", "created_at": f"{date}T17:00:00Z",
            "html_url": f"https://github.com/{REPO}/releases/tag/{tag}", "assets": assets}


def sample_releases(state):
    old_cli = release("0.2.0", "2026-12-08", False, with_app=False)
    if state == "stable":
        return [release("0.3.0", "2027-01-15", False), old_cli]
    if state == "beta":
        return [release("0.3.1", "2027-02-02", True), release("0.3.0", "2027-01-15", False), old_cli]
    if state == "launch":
        return [release("0.3.0", "2027-01-08", True), old_cli]
    return [old_cli]


def preview_bar(system, state, beta):
    def options(labels, chosen):
        return "".join(f'<option value="{key}"{" selected" if key == chosen else ""}>{label}</option>'
                       for key, label in labels.items())
    systems = {key: label for key, (label, _, _) in SYSTEMS.items()}
    return f"""
<div id="preview-bar" style="position:fixed;left:0;right:0;bottom:0;z-index:9999;
  display:flex;flex-wrap:wrap;gap:6px 18px;align-items:center;padding:8px 14px;
  font:13px/1.4 system-ui,sans-serif;background:#2b2140;color:#f3eefc;
  border-top:3px dashed #b493ff">
  <b>Preview only, not on the real page.</b>
  <label>Visitor's system <select id="preview-system">{options(systems, system)}</select></label>
  <label>Releases <select id="preview-state">{options(STATES, state)}</select></label>
  <label><input type="checkbox" id="preview-beta"{" checked" if beta else ""}> ?beta (testers' address)</label>
  <span style="opacity:.75">Sample versions, dates and sizes are made up.</span>
</div>
<div style="height:64px"></div>
<script>
(() => {{
  const go = () => {{
    const params = new URLSearchParams();
    if (document.getElementById("preview-beta").checked) {{ params.set("beta", ""); }}
    params.set("system", document.getElementById("preview-system").value);
    params.set("releases", document.getElementById("preview-state").value);
    location.search = params.toString().replace(/^beta=(&|$)/, "beta$1");
  }};
  for (const id of ["preview-system", "preview-state", "preview-beta"]) {{
    document.getElementById(id).addEventListener("change", go);
  }}
}})();
</script>
"""


def system_override(system):
    _, agent, arch = SYSTEMS[system]
    if not agent:
        return ""
    hints = ("({ getHighEntropyValues: async () => ({ architecture: %s }) })" % json.dumps(arch)
             if arch else "undefined")
    return f"""<script>
Object.defineProperty(navigator, "userAgent", {{ get: () => {json.dumps(agent)} }});
Object.defineProperty(navigator, "userAgentData", {{ get: () => {hints} }});
</script>
"""


def page(query):
    params = parse_qs(query, keep_blank_values=True)
    system = params.get("system", ["auto"])[0]
    state = params.get("releases", ["beta"])[0]
    system = system if system in SYSTEMS else "auto"
    state = state if state in STATES else "beta"
    html = (HERE / "index.html").read_text()
    if state != "live":
        html = RELEASES_LINE.sub(f'const RELEASES_URL = "/sample-releases.json?releases={state}";',
                                 html, count=1)
    html = html.replace("<head>", "<head>\n" + system_override(system), 1)
    html = html.replace("</body>", preview_bar(system, state, "beta" in params) + "</body>", 1)
    return html


class Handler(http.server.BaseHTTPRequestHandler):
    def send(self, status, body, kind):
        data = body if isinstance(body, bytes) else body.encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        url = urlparse(self.path)
        if url.path in ("/", "/index.html"):
            self.send(200, page(url.query), "text/html; charset=utf-8")
        elif url.path == "/sample-releases.json":
            state = parse_qs(url.query).get("releases", ["beta"])[0]
            if state == "offline":
                self.send(503, "{}", "application/json")
            else:
                self.send(200, json.dumps(sample_releases(state)), "application/json")
        elif url.path == "/icon.png":
            self.send(200, ICON.read_bytes(), "image/png")
        else:
            self.send(404, "Not found", "text/plain")

    def log_message(self, *args):
        pass


def check():
    html = (HERE / "index.html").read_text()
    problems = []
    if len(RELEASES_LINE.findall(html)) != 1:
        problems.append("index.html has no single `const RELEASES_URL = `...`;` line")
    for tag in ("<head>", "</body>"):
        if tag not in html:
            problems.append(f"index.html has no {tag}")
    for state in STATES:
        page(f"releases={state}&system=windows-arm&beta")
    if problems:
        sys.exit("preview.py can't show the page: " + "; ".join(problems))
    print("preview.py can show the page")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--open", action="store_true", help="open it in the browser")
    parser.add_argument("--check", action="store_true", help="check, then exit")
    args = parser.parse_args()
    if args.check:
        check()
        return
    server = http.server.ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    address = f"http://localhost:{args.port}/"
    print(f"The download page, with sample releases: {address}  (Ctrl+C stops it)")
    if args.open:
        threading.Timer(0.3, lambda: webbrowser.open(address)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
