#!/usr/bin/env python3
"""Real HTTPS server for TLS test: python http.server wrapped in ssl
with the self-signed cert given on argv. Prints READY <port>."""
import http.server, ssl, sys
port = int(sys.argv[1]); cert = sys.argv[2]; key = sys.argv[3]; webroot = sys.argv[4]
handler = lambda *a, **kw: http.server.SimpleHTTPRequestHandler(*a, directory=webroot, **kw)
httpd = http.server.HTTPServer(("127.0.0.1", port), handler)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(cert, key)
httpd.socket = ctx.wrap_socket(httpd.socket, server_side=True)
print(f"READY {port}", flush=True)
httpd.serve_forever()
