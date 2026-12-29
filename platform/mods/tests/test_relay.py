"""Generate Relay, install it with the actual CLI and compare the player rigs."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

MOD_DIR = Path(__file__).resolve().parents[1]


def main(cli, game, checker, disc):
    with TemporaryDirectory() as tmp:
        root = Path(tmp)

        def run(*cmd):
            return subprocess.check_output(cmd, cwd=root, timeout=60).decode('utf8', 'replace')

        package = root / 'Relay.zip'
        run(sys.executable, MOD_DIR / 'examples/relay/relay.py', package)
        models = ('son.dcm', 'son_ball.dcm')
        with ZipFile(package) as z:
            assert z.testzip() is None
            assert sorted(z.namelist()) == ['disc/player/' + name for name in models] + ['mod.ini']
            run(cli, 'install', package)
            installed, = json.loads(run(cli, 'list-json'))
            assert installed['id'] == 'relay' and not installed['enabled'] and installed['files'] == 2
            player = root / 'mods' / installed['folder'] / 'disc/player'
            for name in models:
                model = (player / name).read_bytes()
                assert model == z.read('disc/player/' + name)
                assert model != (disc / 'player' / name).read_bytes()

        print(run(checker, disc / 'player', player))
        # Keep stage selection independent of the costume, including in the control case.
        run(cli, 'install', MOD_DIR / 'example')
        run(cli, 'enable', 'leaf-storm')
        run(cli, 'enable', 'relay')

        def capture(key, enabled):
            bmp = root / (key + '.bmp')
            log = run(game, '--data', disc, '--headless', '--save', root / 'test.sav',
                      '--trace-mods', '--max-frames', '85', '--screenshot', bmp)
            assert 'player model: ok' in log and 'reached 85 frames cleanly' in log, log
            assert 'stage z11: load 0' in log and 'GL error' not in log, log
            for name in models:
                assert ('mods: file /cd/player/' + name + ' ->' in log) == enabled, log
            return bmp.read_bytes()

        active = capture('relay', True)
        run(cli, 'disable', 'relay')
        assert active != capture('base', False)
        print('PASS Relay ZIP installation, model selection, visible change and disable')


if __name__ == '__main__':
    main(*(Path(p).resolve() for p in sys.argv[1:]))

