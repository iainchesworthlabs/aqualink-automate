#!/usr/bin/python3
"""Serve the web interface with example data to this device only. Results of the timing run go to stdout."""
import functools
import http.server
import sys


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_POST(self):
        print(self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8", "replace"), flush=True)
        self.send_response(204)
        self.end_headers()

    def log_message(self, *arguments):
        pass


class Server(http.server.ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        # The browser drops its open connections when it stops or leaves a page. That is not an error.
        if not isinstance(sys.exception(), ConnectionError):
            super().handle_error(request, client_address)


if __name__ == "__main__":
    handler = functools.partial(Handler, directory="/opt/panel/web")
    Server(("127.0.0.1", 9004), handler).serve_forever()
