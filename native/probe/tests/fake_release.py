#!/usr/bin/env python3
"""A fake MKWMP release list for the tests of the mod's update check (tests/test_update.c). Nothing here talks to GitHub
or to a real server.

    fake_release.py serve <port file>   a release list and a seat status on 127.0.0.1:
        GET /<scenario>/repos/InfinityMP/MKWRecompMP/releases   the list of that scenario (SCENARIOS)
        GET /min/<version>/seat/v1/status             a seat status with minModVersion (version "none": without)
        GET /hits                                     how many lists were asked for
"""
import json
import pathlib
import sys

# ---- the release list
def _release(tag, body="", assets=(), draft=False, prerelease=False):
    return {"tag_name": tag, "draft": draft, "prerelease": prerelease, "body": body,
            "assets": [{"name": a, "browser_download_url": f"https://example.invalid/{tag}/{a}"} for a in assets]}


def _package(version):
    return [f"mkwmp-mod-{version}.zip", f"mkwmp-{version}-windows-x64.zip", "SHA256SUMS", "SHA256SUMS.sig"]


NOTES = "## What is new\r\n- Faster friends list\r\n- A fix for \"quotes\" and \\ slashes\r\n\r\n---\r\n\r\n## 1.0.5\r\nold notes"
SCENARIOS = {
    # a newer stable release with the mod's package, among everything that must not win
    "newer": [
        _release("v1.0.0", "the first", _package("1.0.0")),
        _release("v1.0.5", "older than the newest", _package("1.0.5")),
        _release("v1.1.0", NOTES, _package("1.1.0")),
        _release("alpha-v1.2.0-rc.1", "a test version", _package("1.2.0-rc.1"), prerelease=True),
        _release("v9.0.0", "a draft", _package("9.0.0"), draft=True),
        _release("v8.0.0", "flagged as a pre-release", _package("8.0.0"), prerelease=True),
        _release("v7.0.0-beta.1", "in no channel", _package("7.0.0-beta.1"), prerelease=True),
        _release("alpha-v6.0.0", "that prefix is for release candidates only", _package("6.0.0")),
        _release("v5.0.0 --source https://example.invalid", "not a version", _package("5.0.0")),
        _release("nightly", "not a version"),
    ],
    "current": [_release("v1.0.0", "the first", _package("1.0.0")), _release("v0.9.0", "older", _package("0.9.0"))],
    # the launcher's releases of today: no package of the mod's own
    "nopackage": [_release("v1.3.0", "launcher only", ["mkwmp-1.3.0-windows-x64.zip", "SHA256SUMS", "SHA256SUMS.sig"])],
    "garbage": {"message": "API rate limit exceeded"},
}


def serve(port_file):
    import http.server

    hits = [0]

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def answer(self, status, body):
            data = json.dumps(body).encode()
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            path = self.path.split("?")[0]
            parts = path.strip("/").split("/")
            if path == "/hits":
                return self.answer(200, {"hits": hits[0]})
            if path.endswith("/repos/InfinityMP/MKWRecompMP/releases") and len(parts) == 5:
                hits[0] += 1
                if parts[0] == "broken":
                    return self.answer(500, {"message": "down"})
                if parts[0] in SCENARIOS:
                    return self.answer(200, SCENARIOS[parts[0]])
            if len(parts) == 5 and parts[0] == "min" and parts[2:] == ["seat", "v1", "status"]:
                status = {"bootId": "b", "name": "Fake", "lobbyEndpoint": "127.0.0.1:1", "voicePort": 0, "seatsTotal": 24,
                          "seated": 0, "queued": 0, "lobbies": {}, "lobbyCa": "x" * 9000}
                if parts[1] != "none":
                    status["minModVersion"] = parts[1]
                return self.answer(200, status)
            self.answer(404, {"message": "Not Found"})

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    pathlib.Path(port_file).write_text(str(server.server_address[1]))
    server.serve_forever()


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "serve":
        serve(sys.argv[2])
    else:
        sys.exit(__doc__)
