import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

session, library = sys.argv[1:]
with tempfile.TemporaryDirectory() as directory:
    log = pathlib.Path(directory) / 'steam.log'
    env = os.environ.copy()
    env.update(OPENBUS_STEAM_API_PATH=library, OPENBUS_STEAM_TEST_LOG=str(log),
               OPENBUS_STEAM_TEST_RESULT='success', SteamAppId='1', SteamGameId='1')
    subprocess.run([session], env=env, check=True)
    if log.read_text() != 'init 252530 252530\nshutdown\n':
        raise RuntimeError('successful Steam lifecycle or app ID mismatch')
    log.unlink()
    env['OPENBUS_STEAM_TEST_RESULT'] = 'failure'
    result = subprocess.run([session], env=env, check=True, capture_output=True, text=True)
    if 'synthetic Steam failure' not in result.stderr:
        raise RuntimeError('Steam initialization error detail missing')
    if log.read_text() != 'init 252530 252530\n':
        raise RuntimeError('failed Steam initialization called shutdown')
    env['OPENBUS_STEAM_API_PATH'] = str(pathlib.Path(directory) / 'missing')
    result = subprocess.run([session], env=env, check=True, capture_output=True, text=True)
    if 'Steam library unavailable' not in result.stderr:
        raise RuntimeError('missing Steam library diagnostic')

    if os.name == 'nt':
        root = pathlib.Path(directory)
        executable = root / 'OpenBus' / 'build' / 'windows-desktop' / 'steam-session-test.exe'
        executable.parent.mkdir(parents=True)
        shutil.copy2(session, executable)
        redistributable = pathlib.Path('third_party/steamworks/redistributable_bin/win64/steam_api64.dll')
        sibling = root / 'OpenBusTest' / redistributable
        sibling.parent.mkdir(parents=True)
        shutil.copy2(library, sibling)
        log.unlink()
        env['OPENBUS_STEAM_TEST_RESULT'] = 'success'
        # An explicit invalid override must never silently use another library.
        subprocess.run([executable], cwd=directory, env=env, check=True)
        if log.exists():
            raise RuntimeError('invalid Steam override unexpectedly used the SDK fallback')
        del env['OPENBUS_STEAM_API_PATH']
        subprocess.run([executable], cwd=directory, env=env, check=True)
        if log.read_text() != 'init 252530 252530\nshutdown\n':
            raise RuntimeError('Windows adjacent SDK discovery failed')
        log.unlink()
        local = root / 'OpenBus' / redistributable
        local.parent.mkdir(parents=True)
        sibling.rename(local)
        subprocess.run([executable], cwd=directory, env=env, check=True)
        if log.read_text() != 'init 252530 252530\nshutdown\n':
            raise RuntimeError('Windows local SDK discovery failed')
        log.unlink()
        unicode_library = root / 'steam-測試' / 'steam_api64.dll'
        unicode_library.parent.mkdir()
        shutil.copy2(library, unicode_library)
        env['OPENBUS_STEAM_API_PATH'] = str(unicode_library)
        subprocess.run([executable], cwd=directory, env=env, check=True)
        if log.read_text() != 'init 252530 252530\nshutdown\n':
            raise RuntimeError('Windows Unicode Steam override failed')
