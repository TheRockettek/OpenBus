import os
import pathlib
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
    subprocess.run([session], env=env, check=True)
