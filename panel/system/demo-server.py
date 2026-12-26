#!/usr/bin/python3
"""Serve the web interface with example data to this device only. Results of the timing run go to stdout."""
import functools
import http.server


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_POST(self):
        print(self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8", "replace"), flush=True)
        self.send_response(204)
        self.end_headers()

    def log_message(self, *arguments):
        pass


handler = functools.partial(Handler, directory="/opt/panel/web")
http.server.ThreadingHTTPServer(("127.0.0.1", 9004), handler).serve_forever()
