#!/usr/bin/env python3
"""Run the companion app shell locally or drill its frames through the head."""
import argparse
import ctypes as c
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from time import monotonic
from urllib.parse import parse_qs, urlsplit

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'hardware/xiao-kiss'
STATE = c.c_uint32 * 4
FRAME = c.c_uint8 * 5120


def compile_apps(tmp):
    so = tmp / 'apps.so'
    subprocess.run(['cc', '-std=c11', '-O2', '-shared', '-fPIC', '-DAPP_PREVIEW',
                    'test_apps.c', 'main/apps.c', '-o', str(so)], cwd=SRC, check=True)
    preview = c.CDLL(str(so)).preview
    preview.argtypes = [FRAME, STATE, c.c_uint, c.c_uint, c.c_uint, c.c_uint32]
    preview.restype = None
    return preview


def serve(preview, port):
    started = monotonic()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            url = urlsplit(self.path)
            if url.path in ('/', '/apps'):
                data = (SRC / 'main/apps.html').read_bytes()
                self.send_response(200)
                self.send_header('Content-Type', 'text/html; charset=utf-8')
            elif url.path == '/api/apps':
                params = parse_qs(url.query)
                try:
                    a, cursor, detail, newest, k, x, y = (int(params.get(key, ['0'])[0]) for key in 'acdnkxy')
                except ValueError:
                    return self.send_error(400)
                state, data = STATE(a, cursor, detail, newest), FRAME()
                preview(data, state, k, x, y, int((monotonic() - started) * 1000))
                self.send_response(200)
                self.send_header('Content-Type', 'application/octet-stream')
                self.send_header('X-App-State', ','.join(map(str, state)))
                self.send_header('X-App-Source', 'Simulation')
            else:
                return self.send_error(404)
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Content-Length', str(len(data)))
            self.end_headers()
            self.wfile.write(bytes(data))

        def log_message(self, *args):
            pass

    with HTTPServer(('127.0.0.1', port), Handler) as server:
        print(f'Companion simulator http://127.0.0.1:{server.server_port}/apps', flush=True)
        server.serve_forever()


def link_screens(tmp):
    """Collect the concrete MAIN sends used by the duplex host test."""
    test, trace = tmp / 'test_app_link', tmp / 'app.trace'
    subprocess.run(['cc', '-std=c11', '-O1', '-DFBZ_FRAME=128', '-DPARSER_MAX=138',
                    'test_app_link.c', 'main/apps.c', 'main/app_link.c', '../../target/ui/fbz.c',
                    '-o', str(test)], cwd=SRC, check=True)
    subprocess.run([test, trace], check=True)
    with trace.open('rb') as source:
        for name in ('boot', 'next', 'open', 'previous'):
            frames = []
            while True:
                record = source.read(3)
                if len(record) != 3:
                    raise ValueError('incomplete frame trace')
                offset = int.from_bytes(record[:2], 'big')
                if not offset:
                    frame = source.read(5120)
                    if len(frame) != 5120:
                        raise ValueError('incomplete reference screen')
                    yield name, frames, frame
                    break
                frames.append((offset, source.read(record[2])))
        if source.read():
            raise ValueError('unexpected trailing frames')


def drill(preview, tmp, output):
    import fb_drill as fb
    output.mkdir(parents=True, exist_ok=True)
    pairs = []
    old = bytes(5120)
    for name, app, event in [('launcher', 0, 0), ('packets', 1, 0), ('detail', 1, 3),
                             ('traffic', 2, 0), ('link', 3, 0), ('timer', 4, 0)]:
        frame = FRAME()
        preview(frame, STATE(app, 0, 0), event, 0, 0, 3200)
        new = bytes(frame)
        pairs.append((name, old, new))
        fb.to_png(new, output / (name+'.png'))
        old = new
    image, entry, _ = fb.fb_image((ROOT/'work/images/F_app.bin').read_bytes(), tmp)
    writes, worst, report = fb.run(image, entry, fb.fbz_library(tmp), output, pairs)
    print(', '.join(report))
    _, cost, concrete = fb.run(image, entry, None, None, link_screens(tmp))
    print('Wire to head:', ', '.join(concrete), 'worst cost', cost)
    print(f'Head framebuffer matched, worst decoder cost {worst}, {writes} LCD writes, stock restored')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=5100)
    parser.add_argument('--drill', type=Path, metavar='OUTPUT_DIR')
    args = parser.parse_args()
    with TemporaryDirectory() as directory:
        temp = Path(directory)
        apps = compile_apps(temp)
        if args.drill:
            drill(apps, temp, args.drill)
        else:
            serve(apps, args.port)
