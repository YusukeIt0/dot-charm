"""Exercise Sparkle with a temporary key, isolated test app and loopback server."""
import http.server
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import time
import threading
import uuid


def run(*args, **kwargs):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE, timeout=90, **kwargs).stdout


def exercise(work, sparkle):
    app = work / 'Test.app/Contents'
    exe = app / 'MacOS/UpdateCheck'
    exe.parent.mkdir(parents=True)
    run('swiftc', '-parse-as-library', '-swift-version', '5', '-warnings-as-errors',
        '-F', sparkle, '-Xlinker', '-rpath', '-Xlinker', sparkle,
        'Client/MacUpdates.swift', 'tests/UpdateCheck.swift', '-o', exe)
    pub, seed = run(exe, '--fixture-key').splitlines()
    info = plistlib.loads(Path('Info.plist').read_bytes())
    for flag in ['SURequireSignedFeed', 'SURequireFeedBundleIdentifier', 'SUVerifyUpdateBeforeExtraction',
                 'SUEnableAutomaticChecks']:
        assert info[flag]
    for flag in ['SUAllowsPackageUpdates', 'SUAllowsAutomaticUpdates', 'SUAllowsKeyRotationBeforeExtraction',
                 'SUSignedFeedFailureExpirationInterval']:
        assert not info[flag]
    assert info['SUFeedURL'].startswith('https://github.com/YusukeIt0/dot-charm/releases/')
    identity = 'test.charm.updates.' + uuid.uuid4().hex
    info.update(CFBundleName='UpdateCheck', CFBundleDisplayName='UpdateCheck')
    info.update(CFBundleIdentifier=identity, CFBundleVersion='1', CFBundleShortVersionString='1.0',
                CFBundleExecutable=exe.name, SUPublicEDKey=pub.decode())
    feed = work / 'appcast.xml'
    archive = work / 'fixture.dmg'

    def sign(*args):
        return run(sparkle / 'bin/sign_update', '--ed-key-file', '-', *args, input=seed + b'\n').strip()

    class Fixture(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            if case == 'offline':
                self.send_error(503)
                return
            is_feed = self.path.startswith('/appcast.xml')
            payload = feed.read_bytes() if is_feed else archive.read_bytes()
            if not is_feed and case == 'invalid':
                payload = payload + b'!'  # Changes the signed bytes.
            if not is_feed:
                requests.append(self.path)
            self.send_response(200)
            self.send_header('Content-Type', 'application/xml' if is_feed else 'application/octet-stream')
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Content-Length', str(len(payload)))
            self.end_headers()
            self.wfile.write(payload[:5] if not is_feed and case == 'interrupted' else payload)

    with http.server.HTTPServer(('127.0.0.1', 0), Fixture) as server:
        base = 'http://127.0.0.1:' + str(server.server_port)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            for case, result in [('background', 'badge'), ('current', 'current'), ('older', 'current'),
                                 ('cancel', 'cancelled'), ('incompatible', 'incompatible'), ('offline', 'failed'),
                                 ('foreign', 'failed'), ('tampered', 'failed'), ('interrupted', 'confirmed failed'),
                                 ('invalid', 'confirmed failed'), ('upgrade', 'confirmed')]:
                requests = []
                bundle = 'test.other' if case == 'foreign' else identity
                build = {'current': 1, 'older': 0}.get(case, 2)
                minimum = '99.0' if case == 'incompatible' else '14.0'
                info.update(SUFeedURL=f'{base}/appcast.xml?{case}', SUEnableAutomaticChecks=case == 'background')
                (app / 'Info.plist').write_bytes(plistlib.dumps(info))
                if not archive.exists():
                    target = work / 'new/Test.app/Contents'
                    target.parent.mkdir(parents=True)
                    run('ditto', app, target)
                    (target / 'Info.plist').write_bytes(plistlib.dumps(dict(
                        info, CFBundleVersion='2', CFBundleShortVersionString='2.0')))
                    # Only these disposable test bundles use a local ad-hoc resource seal.
                    run('codesign', '--force', '--sign', '-', target.parent)
                    (target.parent.parent / 'Applications').symlink_to('/Applications')
                    run('hdiutil', 'create', '-quiet', '-fs', 'HFS+', '-format', 'UDZO',
                        '-srcfolder', target.parent.parent, archive)
                    signature = sign('-p', archive).decode()
                run('codesign', '--force', '--sign', '-', app.parent, stderr=subprocess.DEVNULL)
                feed.write_text(f'''<?xml version="1.0" encoding="utf-8"?>
<rss version="2.0" xmlns:sparkle="http://www.andymatuschak.org/xml-namespaces/sparkle">
<channel><title>Fixture</title><sparkle:bundleIdentifier>{bundle}</sparkle:bundleIdentifier>
<item><title>Fixture</title><sparkle:version>{build}</sparkle:version>
<sparkle:shortVersionString>2.0</sparkle:shortVersionString>
<sparkle:minimumSystemVersion>{minimum}</sparkle:minimumSystemVersion>
<enclosure url="{base}/fixture.dmg" length="{archive.stat().st_size}" type="application/octet-stream"
sparkle:edSignature="{signature}" /></item></channel></rss>''')
                sign(feed)
                if case == 'tampered':
                    feed.write_bytes(feed.read_bytes().replace(b'Fixture', b'Changed'))
                seen = run(exe, case).decode().strip().split()
                assert seen == result.split(), (case, seen, result)
                assert bool(requests) == result.startswith('confirmed'), case
                if case == 'upgrade':
                    marker = work / 'relaunched'
                    for _ in range(100):
                        if marker.exists():
                            break
                        time.sleep(.1)
                    assert marker.read_bytes() == b'ok'
                    assert plistlib.loads((app / 'Info.plist').read_bytes())['CFBundleVersion'] == '2'
                else:
                    assert plistlib.loads((app / 'Info.plist').read_bytes())['CFBundleVersion'] == '1'
                print('Mac update:', case, *seen, flush=True)
        finally:
            server.shutdown()
            subprocess.run(['defaults', 'delete', identity], stderr=subprocess.DEVNULL)
            for root in ['Caches', 'Application Support', 'HTTPStorages']:
                folder = Path.home() / 'Library' / root / identity
                if folder.is_dir() and not folder.is_symlink():
                    shutil.rmtree(folder)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as temp:
        exercise(Path(temp), Path(sys.argv[1]).resolve())
