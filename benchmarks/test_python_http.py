"""Exercise the Python HTTP workload with and without optimized execution."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import subprocess
import sys
import threading
import unittest


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    wbufsize = 4096  # Flush the short headers and body together.

    def do_GET(self):
        n = int(self.path[1:])
        # Even a failed request has the expected numeric body. Checking the
        # final sum alone cannot detect this failure.
        body = str(n * 3 + 7).encode('ascii')
        if n == self.server.failed_request:
            self.send_response(503)
            # The client may stop reading as soon as it receives the status.
            self.send_header('Connection', 'close')
        else:
            self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class PythonHTTP(unittest.TestCase):
    def test_status(self):
        script = Path(__file__).resolve().parent / 'python/workloads.py'
        with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
            url = f'http://127.0.0.1:{server.server_port}'
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                for optimize in ('0', '1'):
                    for failure in (None, 499):
                        with self.subTest(optimize=optimize, failure=failure):
                            server.failed_request = failure
                            p = subprocess.run([sys.executable, script, 'http', url],
                                               env=dict(os.environ, PYTHONOPTIMIZE=optimize),
                                               capture_output=True, timeout=30)
                            if failure is None:
                                self.assertEqual(p.returncode, 0, p.stderr)
                                self.assertEqual(p.stdout, b'377750\n')
                            else:
                                self.assertNotEqual(p.returncode, 0)
                                self.assertIn(b'HTTP 503', p.stderr)
                                self.assertEqual(p.stdout, b'')
            finally:
                server.shutdown()
                thread.join()


if __name__ == '__main__':
    unittest.main()
