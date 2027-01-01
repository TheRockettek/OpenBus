"""Independent map-to-scene checks for the two London route 201 starts.

The lists identify fixed, level placements in this edition of the map. Read
their coordinates from the installation, never from the native scene loader.
"""
import json
import math
from pathlib import Path
import struct


# Stop, lower bound on displayed people, then tile and allowed object IDs.
STOPS = {
    "herne": (673, 8, {(3, -11): {741, 753, 53876, 53877, 66018}, (2, -11): {742}}),
    "streatham": (118309, 20, {(-4, -21): {118088, 119075, 119076}}),
}


def cases(game):
    if not (game/"maps/London/TTData/201.ttl").is_file():
        return {}
    common = "--map London --schedule 201.ttl --tour 0 --match-trip --frames 12 --no-ui --time 12:00".split()
    return {
        "herne": ((960, 540), common + "--trip 1 --look-at tile 3 -11 15 7.4 211 20.8 5 220.4 31".split()),
        "streatham": ((960, 540), common + ["--trip", "2", "--hide", "player,contacts"] +
                      "--look-at tile -4 -21 231 15.8 163 236 8 181.4 38".split()),
    }


def lines(path):
    data = path.read_bytes()
    return data.decode("utf-16" if data.startswith(b"\xff\xfe") else "cp1252").splitlines()


def reference(game, name):
    stop_id, _, tiles = STOPS[name]
    start_x, start_z = next(iter(tiles))
    stop, points = None, []
    root = game.resolve()

    def local(folder, filename):
        path = (folder / filename.replace("\\", "/")).resolve(strict=True)
        path.relative_to(root)
        return path

    for (tx, tz), expected in tiles.items():
        filename = f"tile_{tx}_{tz}.map"
        data = lines(local(root/"maps/London", filename))
        side, *grid = struct.unpack("<I3721f", local(root/"maps/London", filename+".terrain").read_bytes())
        if side != 60:
            raise ValueError(f"unexpected London terrain format for {filename}")
        found = set()
        for i, tag in enumerate(data):
            if tag != "[object]":
                continue
            ident = int(data[i+3])
            if ident not in expected and ident != stop_id:
                continue
            x, z, y, angle, pitch, roll = map(float, data[i+4:i+10])
            if pitch or roll:
                raise ValueError(f"unexpectedly inclined object {ident}")
            # The two fixed camera cases have a 300 m grid and use
            # terrain-relative object height. Interpolate the diagonal.
            u, v = x/5, z/5
            col, row = int(u), int(v)
            a, b = u-col, v-row
            j = row*61 + col
            y += ((1-max(a, b))*grid[j] + min(a, b)*grid[j+62] +
                  max(0, a-b)*grid[j+1] + max(0, b-a)*grid[j+61])
            x += (tx-start_x)*300
            z += (tz-start_z)*300
            c, s = math.cos(math.radians(angle)), math.sin(math.radians(angle))
            if ident == stop_id:
                stop = (x, z, c, s)
                continue
            found.add(ident)
            sco = local(root, data[i+2])
            config = lines(sco)
            cabin = lines(local(sco.parent, config[config.index("[passengercabin]")+1]))
            for k, word in enumerate(cabin):
                if word == "[passpos]":
                    dx, dz, dy, height = map(float, cabin[k+1:k+5])
                    points.append(((x+c*dx+s*dz, y+dy, z-s*dx+c*dz), height > 0, tx != start_x))
        if found != expected:
            raise ValueError(f"London fixture changed on {filename}, missing {expected-found}")
    if stop is None or not points:
        raise ValueError(f"missing London stop {stop_id} or its waiting positions")
    return stop, points


def check(game, name, report):
    scene = json.loads(Path(report).read_text(encoding="utf-8"))
    if scene["tick"] != 12:
        raise ValueError("waiting checks require the initial closed-door scene at tick 12")
    table = scene["tables"]["people"]
    people = [dict(zip(table["columns"], row)) for row in table["rows"] if row[0] == "outside"]
    (x, z, c, s), points = reference(game, name)
    seated = placed = across = wrong_side = 0
    occupied = set()
    errors = []
    for person in people:
        p = tuple(person[axis] for axis in "xyz")
        if (p[0]-x)*c - (p[2]-z)*s >= 0:
            wrong_side += 1
        match = min(range(len(points)), key=lambda i: math.dist(points[i][0], p))
        target, bench, other_tile = points[match]
        error = math.dist(target, p)
        errors.append(error)
        if error <= .001 and person["motion"] == ("seated" if bench else "standing"):
            occupied.add(match)
            placed += 1
            seated += bench
            across += other_tile
    n = len(people)
    # No rider can count twice. The first view exercises the tile seam,
    # and the second must not overflow into the next marker beyond 10 m.
    ok = (STOPS[name][1] <= n == placed == len(occupied) and 0 < seated < n and
          not wrong_side and not table["omitted"] and (name != "herne" or across > 0))
    return {"pass": ok, "people": n, "at_authored_position": placed, "wrong_side": wrong_side,
            "seated_matches": seated, "other_tile": across, "positions_in_area": len(points),
            "max_error_mm": round(max(errors, default=0)*1000, 3)}
