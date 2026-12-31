"""A page that says who asks, as this server sees him."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Who(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b"you are %s\n" % self.client_address[0].encode())


ThreadingHTTPServer(("", 80), Who).serve_forever()
