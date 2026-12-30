"""Loopback-only web build server with the same isolation headers as production."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit


class GameFiles(SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def send_head(self):
        # Explicit .pack.gz and .wasm.gz responses are opaque binary payloads.
        # Only negotiate representations for the original uncompressed URL.
        path = Path(self.translate_path(self.path))
        if path.is_dir():
            path /= "index.html"
        if path.suffix in (".html", ".js", ".json", ".wasm") and path.is_file():
            weights = {}
            for item in self.headers.get("Accept-Encoding", "").lower().split(","):
                name, _, quality = item.strip().partition(";")
                try:
                    weights[name.strip()] = float(quality.strip().removeprefix("q=") or 1)
                except ValueError:
                    continue
            for encoding in sorted(("br", "gzip"), key=lambda key: -weights.get(key, 0)):
                compressed = Path(str(path) + (".br" if encoding == "br" else ".gz"))
                if weights.get(encoding, 0) <= 0 or not compressed.is_file():
                    continue
                if compressed.stat().st_mtime_ns < path.stat().st_mtime_ns:
                    continue
                self.send_response(200)
                self.send_header("Content-Type", self.guess_type(str(path)))
                self.send_header("Content-Encoding", encoding)
                self.send_header("Content-Length", str(compressed.stat().st_size))
                self.end_headers()
                return compressed.open("rb")
        return super().send_head()

    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        path = urlsplit(self.path).path
        immutable = path.startswith("/assets/") and path.endswith(".pack.gz")
        self.send_header("Vary", "Accept-Encoding")
        policy = "no-store" if path == "/dragon-version.json" else "no-cache"
        self.send_header("Cache-Control", "public, max-age=31536000, immutable" if immutable else policy)
        super().end_headers()

    def list_directory(self, path):
        self.send_error(404)
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--development", action="store_true")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent / ("dist-dev" if args.development else "dist")
    if not (root / "index.html").is_file():
        parser.error("Build the game with web/build.ps1 first.")
    handler = partial(GameFiles, directory=str(root))
    with ThreadingHTTPServer(("127.0.0.1", args.port), handler) as httpd:
        address = f"http://127.0.0.1:{httpd.server_port}/"
        print(f"Play at {address}\nChoose a resource ZIP at {address}?local", flush=True)
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
