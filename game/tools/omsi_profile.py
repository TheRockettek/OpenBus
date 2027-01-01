"""Build a local play profile for OMSI 2, cloning content from Steam."""

from dataclasses import dataclass
import errno
import fcntl
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import stat
import tempfile

# The 4 colour channels, power, 3 specular and 3 emissive channels of an X
# Material are floats. Wine's d3dxof rejects an integer token in these slots.
# Restrict changes to the 11 fields of this exact structure in text X files.
_VALUE = rb'[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[Ee][+-]?\d+)?'
_FLOAT = _VALUE + rb'\s*;\s*'
_MATERIAL = re.compile(
    rb'\bMaterial\s+(?:[a-zA-Z0-9_.-]+\s*)?\{\s*'
    rb'(?P<values>(?:' + _FLOAT + rb'){4};\s*' + _FLOAT +
    rb'(?:' + _FLOAT + rb'){3};\s*(?:' + _FLOAT + rb'){3};)'
)
_INTEGER = re.compile(rb'(?<![\w.+-])[+-]?\d+(?=\s*;)')
_TEXT_X = {b'xof 0303txt 0032', b'xof 0302txt 0032', b'xof 0303txt 0064', b'xof 0302txt 0064'}
_MARKER = 'omsi-profile.json'


def material_floats(data):
    """Spell integer-valued floats with a decimal point. Preserve all other bytes."""
    if data[:16] not in _TEXT_X:
        return data

    def convert(match):
        prefix = match[0][:match.start('values') - match.start()]
        return prefix + _INTEGER.sub(lambda n: n[0] + b'.0', match['values'])

    return _MATERIAL.sub(convert, data)


# Linux _IOW(0x94, 9, int), exposed directly by Python 3.12 and newer.
_FICLONE = getattr(fcntl, 'FICLONE', 0x40049409)
_COPY_ERRORS = {errno.EINVAL, errno.EXDEV, errno.ENOTTY, errno.EOPNOTSUPP, errno.ENOSYS}


class GameCopy:
    """Give the game distinct inodes even for scenery, vehicle and map caches."""

    def __init__(self, source, target, fix_meshes):
        self.source = source
        self.target = target
        self.fix_meshes = fix_meshes
        self.adjusted = []
        self.cloned = self.copied = self.copied_bytes = 0
        self.copy_available = None

    def copy_file(self, src, dst):
        if src.is_symlink() or not src.is_file():
            raise ValueError(f'Expected an ordinary file in the Steam library, got {src}')
        with src.open('rb') as original, dst.open('xb') as out:
            try:
                fcntl.ioctl(out.fileno(), _FICLONE, original.fileno())
                self.cloned += 1
            except OSError as error:
                if error.errno not in _COPY_ERRORS:
                    raise
                if self.copy_available is None:
                    self.copy_available = shutil.disk_usage(self.target).free
                    # A non-cloning filesystem needs enough space for the game
                    # and prefix. Check before copying large content trees.
                    if self.cloned == 0:
                        needed = sum(os.stat(os.path.join(root, name), follow_symlinks=False).st_size
                                     for root, _, files in os.walk(self.source) for name in files)
                        if needed > self.copy_available:
                            raise ValueError('This profile location cannot clone the game and lacks space '
                                             'for a private copy. Choose a --profile on the same copy-on-write '
                                             'filesystem as the Steam game, or a location with more space.')
                size = os.fstat(original.fileno()).st_size
                if self.copied_bytes + size > self.copy_available:
                    raise ValueError('Not enough free space for private game files.')
                shutil.copyfileobj(original, out, 1024 * 1024)
                self.copied += 1
                self.copied_bytes += size
        if (self.fix_meshes and src.suffix.lower() == '.x'
                and src.is_relative_to(self.source / 'Sceneryobjects')
                and src.stat().st_size <= 64 * 1024 * 1024):
            data = dst.read_bytes()
            converted = material_floats(data)
            if converted != data:
                dst.write_bytes(converted)
                self.adjusted.append(str(src.relative_to(self.source)))
        shutil.copystat(src, dst)
        if not dst.stat().st_mode & stat.S_IWUSR:
            dst.chmod(dst.stat().st_mode | stat.S_IWUSR)

    def tree(self, src, dst):
        if src.is_symlink():
            raise ValueError(f'Linked content directory cannot be copied safely: {src}')
        dst.mkdir()
        with os.scandir(src) as entries:
            for entry in entries:
                item = Path(entry.path)
                if entry.is_dir(follow_symlinks=False):
                    self.tree(item, dst / entry.name)
                else:
                    self.copy_file(item, dst / entry.name)


def first_options(data, map_name="Grundorf"):
    """Set play defaults in a new profile without transcoding options.cfg."""
    nl = b'\r\n' if b'\r\n' in data else b'\n'
    key = b'[last_map]'
    selected = f'maps\\{map_name}\\global.cfg'.encode('cp1252')
    if re.search(rb'(?im)^\[last_map\][ \t]*\r?\n[^\r\n]*', data):
        data = re.sub(rb'(?im)^\[last_map\][ \t]*\r?\n[^\r\n]*', lambda _: key + nl + selected, data, count=1)
    else:
        data += nl + key + nl + selected + nl
    if b'[sound_noreverb]' not in data.lower():
        data += nl + b'[sound_noreverb]' + nl
    return data


def file_hash(path):
    with path.open('rb') as f:
        digest = sha256()
        for block in iter(lambda: f.read(1024*1024), b''):
            digest.update(block)
    return digest.hexdigest()


@dataclass(frozen=True)
class Install:
    steam: Path
    game: Path
    proton: Path
    runtime: Path

    def check(self):
        for root, name in [(self.game, 'Omsi.exe'), (self.game, 'steam_api.dll'),
                           (self.game, 'maps/Grundorf/global.cfg'), (self.game, 'helper/path.sli'),
                           (self.proton, 'proton'), (self.runtime, 'run')]:
            if not (root / name).is_file():
                raise ValueError(f'Missing {root / name}')


def libraries(steam):
    yield steam
    manifest = steam / 'steamapps/libraryfolders.vdf'
    if manifest.is_file():
        for raw in re.findall(r'"path"\s*"([^"]+)"', manifest.read_text(encoding='utf-8', errors='replace')):
            path = Path(raw.replace('\\\\', '\\'))
            if path.is_absolute() and path.is_dir() and path.resolve() != steam:
                yield path.resolve()


def find_install(steam=None, game=None, proton=None, runtime=None):
    if not steam:
        roots = [Path.home() / p for p in ('.steam/root', '.local/share/Steam', '.steam/steam')]
        steam = next((p for p in roots if (p / 'steamapps').is_dir()), roots[0])
    steam = Path(steam).expanduser().resolve()
    if not (steam / 'steamapps').is_dir():
        raise ValueError('Cannot find Steam. Supply --steam-root with its installation directory.')
    libraries_list = list(libraries(steam))

    def locate(path, default):
        if path:
            return Path(path).expanduser().resolve()
        for library in libraries_list:
            candidate = library / 'steamapps/common' / default
            if candidate.is_dir():
                return candidate.resolve()
        return steam / 'steamapps/common' / default

    proton_path = locate(proton, 'Proton - Experimental')
    name = 'SteamLinuxRuntime_4'
    tool_manifest = proton_path / 'toolmanifest.vdf'
    if not runtime and tool_manifest.is_file():
        need = re.search(r'"require_tool_appid"\s*"(\d+)"', tool_manifest.read_text())
        if need:
            for lib in libraries_list:
                mf = lib / 'steamapps' / ('appmanifest_' + need[1] + '.acf')
                if mf.is_file():
                    directory = re.search(r'"installdir"\s*"(SteamLinuxRuntime[\w-]*)"', mf.read_text())
                    if directory:
                        name = directory[1]
                        break
    install = Install(steam, locate(game or os.getenv('OPENBUS_DIR'), 'OMSI 2'),
                      proton_path, locate(runtime, name))
    install.check()
    return install


@dataclass(frozen=True)
class Situation:
    file: Path
    weather: Path
    map_name: str


def situation_files(game):
    folder = game / "Situations"
    if not folder.is_dir():
        return []
    return sorted((path for path in folder.iterdir() if path.suffix.lower() == ".osn" and path.is_file()),
                  key=lambda p: p.stem.casefold())


def find_situation(game, name):
    """Resolve an installed situation without interpreting its map reference as an open path."""
    candidates = [p for p in situation_files(game) if name.casefold() in (p.stem.casefold(), p.name.casefold())]
    if len(candidates) != 1:
        raise ValueError(f'Expected one installed situation named {name!r}. Check --list-situations.')
    path = candidates[0]
    weather = path.with_suffix(path.suffix + ".owt")
    if not weather.is_file():
        raise ValueError(f'Missing weather file {weather}')
    raw = path.read_bytes()
    encoding = 'utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig' if raw.startswith(b'\xef\xbb\xbf') else 'cp1252'
    lines = raw.decode(encoding, errors='replace').splitlines()
    for i, line in enumerate(lines[:-1]):
        if line.strip().lower() != '[map]':
            continue
        match = re.fullmatch(r'maps[\\/]([^\\/:]+)[\\/]global\.cfg', lines[i+1].strip(), re.IGNORECASE)
        if match:
            maps = [m for m in (game / 'maps').iterdir() if m.name.casefold() == match[1].casefold()
                    and (m / 'global.cfg').is_file()]
            if len(maps) == 1:
                return Situation(path, weather, maps[0].name)
        break
    raise ValueError(f'No matching installed map for {path.name}')


def driver_view(data):
    """Start the private copy in the cab if the situation includes a player vehicle."""
    # The situation reader at 006435d7 consumes [view] as an integer. Edit
    # just that digit, without transcoding surrounding localized save data.
    encoding = 'utf-16le' if data.startswith(b'\xff\xfe') else 'utf-16be' if data.startswith(b'\xfe\xff') else 'ascii'
    if '[vehicle]'.encode(encoding) not in data:
        return data
    for nl in ('\r\n', '\n'):
        prefix = ('[view]' + nl).encode(encoding)
        i = data.rfind(prefix)
        if i < 0:
            continue
        p = i + len(prefix)
        for mode in ('1', '2', '3'):
            value = mode.encode(encoding)
            if data[p:p+len(value)] != value:
                continue
            end = p + len(value)
            if end == len(data) or data.startswith(nl.encode(encoding), end):
                return data[:p] + '0'.encode(encoding) + data[end:]
    return data


def create_game(source, target, fix_meshes, situation=None):
    target.mkdir()
    files = GameCopy(source, target, fix_meshes)
    for f in source.iterdir():
        if f.is_file() and (f.suffix.lower() in {'.dll', '.cfg', '.osn', '.owt'}
                            or f.name in {'Omsi.exe', 'addons.ini'}):
            files.copy_file(f, target / f.name)
    for name in ['Drivers', 'Inputs', 'Situations', 'Weather', 'option_presets', 'program',
                 'GUI', 'Languages', 'Money', 'Fonts', 'Humans', 'Scripts', 'Sounds', 'Splines',
                 'Texture', 'TicketPacks', 'Trains', 'Tutorials', 'Vehicles', 'helper', 'template',
                 'Sceneryobjects', 'maps']:
        if (source / name).is_dir():
            files.tree(source / name, target / name)
    if situation:
        dest = target / 'maps' / situation.map_name
        (dest / 'laststn.osn').write_bytes(driver_view(situation.file.read_bytes()))
        shutil.copy2(situation.weather, dest / 'laststn.osn.owt')
    for name in ['Addons', 'Screenshots', 'plugins']:
        (target / name).mkdir()
    options = target / 'options.cfg'
    options.write_bytes(first_options(options.read_bytes() if options.exists() else b'',
                                      situation.map_name if situation else "Grundorf"))
    return dict(adjusted=sorted(files.adjusted), cloned=files.cloned,
                copied=files.copied, copied_bytes=files.copied_bytes)


def prepare(install, profile, fix_meshes=True, situation=None):
    source = install.game.resolve()
    profile = profile.expanduser().resolve()
    if profile.is_relative_to(source) or source.is_relative_to(profile):
        raise ValueError('Choose a dedicated profile outside the Steam game directory.')
    marker = profile / _MARKER
    expected = {'source': str(source), 'sha256': file_hash(source / 'Omsi.exe'),
                'mesh_fix': fix_meshes, 'format': 2}
    if situation:
        expected['situation'] = situation.file.name
    if marker.is_file():
        state = json.loads(marker.read_text())
        if any(state.get(k) != v for k, v in expected.items()) or state.get('situation') != expected.get('situation'):
            raise ValueError('Profile source, game version, situation or mesh preference changed. Choose a new --profile.')
        exe = profile / 'game/Omsi.exe'
        if not exe.is_file() or file_hash(exe) != expected['sha256']:
            raise ValueError('Profile executable changed. Choose a new --profile.')
        return state
    if profile.exists() and (not profile.is_dir() or any(profile.iterdir())):
        raise ValueError('Existing nonempty directory is not a play profile. Choose a new --profile.')
    profile.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.omsi-new-', dir=profile.parent) as d:
        root = Path(d) / 'profile'
        root.mkdir(mode=0o700)
        for part in ('compat', 'shader'):
            (root / part).mkdir()
        stats = create_game(source, root / 'game', fix_meshes, situation)
        state = dict(expected, **stats)
        (root / _MARKER).write_text(json.dumps(state, indent=2) + '\n')
        root.rename(profile)
    return state


def environment(install, profile, dxvk):
    env = os.environ.copy()
    library_paths = [str(p / 'steamapps') for p in libraries(install.steam)]
    writable = env.get('PRESSURE_VESSEL_FILESYSTEMS_RW', '')
    env.update(
        STEAM_COMPAT_CLIENT_INSTALL_PATH=str(install.steam),
        STEAM_COMPAT_DATA_PATH=str(profile / 'compat'),
        STEAM_COMPAT_INSTALL_PATH=str(profile / 'game'),
        STEAM_COMPAT_SHADER_PATH=str(profile / 'shader'),
        STEAM_COMPAT_APP_ID='252530', SteamAppId='252530', SteamGameId='252530',
        STEAM_COMPAT_LIBRARY_PATHS=':'.join(library_paths),
        STEAM_COMPAT_TOOL_PATHS=str(install.proton),
        WINEPREFIX=str(profile / 'compat/pfx'),
        MESA_SHADER_CACHE_DIR=str(profile / 'shader'),
        PRESSURE_VESSEL_VARIABLE_DIR=str(profile / 'steam-runtime'),
        PRESSURE_VESSEL_FILESYSTEMS_RW=':'.join(filter(None, [writable, str(profile)])),
        PROTON_USE_WINED3D='0' if dxvk else '1',
        PROTON_USE_XALIA='0',
        PYTHONDONTWRITEBYTECODE='1')
    return env


def command(install, profile):
    return [str(install.runtime / 'run'), '--', str(install.proton / 'proton'),
            'run', str(profile / 'game/Omsi.exe'), '-windowed']


def steam_running():
    """Avoid launching into an uninitialized Steam session."""
    for proc in Path('/proc').iterdir():
        if not proc.name.isdigit():
            continue
        try:
            if proc.stat().st_uid == os.getuid() and (proc / 'comm').read_text().strip() == 'steam':
                return True
        except OSError:
            continue
    return False
