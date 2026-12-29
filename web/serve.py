"""Loopback-only web build server with the same isolation headers as production."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit


class GameFiles(SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        path = urlsplit(self.path).path
        immutable = path.startswith("/assets/") and path.endswith(".pack.gz")
        self.send_header("Cache-Control", "public, max-age=31536000, immutable" if immutable else "no-cache")
        super().end_headers()

    def list_directory(self, path):
        self.send_error(404)
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8765)
    args = parser.parse_args()
    root = Path(__file__).resolve().parent / "dist"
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
