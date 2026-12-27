#!/usr/bin/python3
"""Show the logs of this start as one text page on port 8080. It takes no input and shows no other files."""
import glob
import http.server
import os


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        parts = []
        for name in sorted(glob.glob("/run/panel/*.txt"), key=lambda path: "kernel" in path):
            with open(name, errors="replace") as file:
                parts.append("===== %s\n%s\n" % (os.path.basename(name), file.read()))
        body = "".join(parts).encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


http.server.ThreadingHTTPServer(("", 8080), Page).serve_forever()
