"""Fixed installed-content view matrix and matched layer-off controls."""
import math


STATIC = ["--no-ui", "--no-traffic", "--no-mirrors", "--no-shadows",
          "--time", "12:00", "--cloud", "0", "--rain", "0"]


def orbit(space, target, distance, azimuth, elevation=12, fov=55):
    angle, tilt = math.radians(azimuth), math.radians(elevation)
    radius = distance * math.cos(tilt)
    offset = (radius * math.sin(angle), distance * math.sin(tilt), radius * math.cos(angle))
    eye = [a + b for a, b in zip(target, offset)]
    return ["--look-at", *space, *(f"{v:.5f}" for v in (*eye, *target)), str(fov)]


def view_cases():
    cases = []

    def pair(name, args, camera, layer, purpose, minimum=.0003, body=None, context=False):
        hidden = "contacts"
        if layer == "player":
            off = "player,drivers,passengers,fare"
            if not context:
                hidden += ",scenery,parked"
        else:
            off = layer
            hidden += ",player,drivers,passengers,fare"
        common = [*STATIC, *args, *camera, "--hide", hidden]
        info = {"id": name, "args": common, "frames": 2, "purpose": purpose,
                "layer": layer, "control": name + "-control", "min_effect": minimum,
                "expected_body": body}
        cases.append(info)
        cases.append({"id": info["control"], "args": [*common, "--hide", off],
                      "frames": 2, "purpose": "Matched layer-off control", "control_for": name,
                      "layer": layer, "expected_body": body})

    # Stock double decker: all azimuths at four distances, including tiny distant details.
    for distance in (12, 25, 60, 120):
        for azimuth in range(0, 360, 45):
            pair(f"d92-d{distance}-a{azimuth:03}", [],
                 orbit(["bus"], (0, 2, 0), distance, azimuth, 18), "player",
                 "Double decker body, glass, labels, wheels and depth across viewing angle and distance",
                 minimum=.00025 if distance >= 60 else .005, body="complete")

    # Different authored material lists and articulated instances.
    for name, bus, target, body in (
        ("en92", "MAN_NL_NG/MAN_EN92_main.bus", (0, 1.5, 0), "generated"),
        ("gn92", "MAN_NL_NG/MAN_GN92_main.bus", (0, 1.5, -3), "generated"),
        ("d86", "MAN_SD202/MAN_D86.bus", (0, 2, 0), "complete"),
        ("sd85", "MAN_SD200/MAN_SD85.bus", (0, 2, 0), "partial"),
    ):
        for distance in (20, 60):
            for azimuth in (0, 90, 180, 270):
                pair(f"{name}-d{distance}-a{azimuth:03}", ["--bus", bus],
                     orbit(["bus"], target, distance, azimuth, 18), "player",
                     "Vehicle variant and material order; expected body source is checked", body=body)

    # Rotate the actual vehicle in world coordinates as well as orbiting the camera.
    for heading in (0, 90, 180, 270):
        pair(f"d92-heading-{heading:03}", ["--place", "1", "2", "202", "136", str(heading)],
             orbit(["bus"], (0, 2, 0), 22, 45, 18), "player",
             "World transform rotation with a constant body-relative camera", minimum=.005, body="complete")

    # Ground-level wheels, elevated roofs, grazing angles and magnified far views.
    for azimuth in (0, 90, 180, 270):
        for name, distance, pitch, fov in (("low", 12, 1, 55), ("high", 20, 65, 55),
                                           ("tele", 120, 18, 15)):
            pair(f"d92-{name}-a{azimuth:03}", [],
                 orbit(["bus"], (0, 2, 0), distance, azimuth, pitch, fov), "player",
                 "Ground-level, roof or telephoto view of the same authored asset", body="complete")

    # Keep deliberate foliage/vehicle occlusion cases separate from the
    # unobstructed orbit: the real scenery should correctly hide parts of a bus.
    for azimuth in range(0, 360, 45):
        pair(f"d92-context-a{azimuth:03}", [], orbit(["bus"], (0, 2, 0), 12, azimuth, 18),
             "player", "Vehicle behind foliage and scenery in the complete map", body="complete", context=True)

    # Fixed coordinates in Grundorf and Spandau. Each control isolates the
    # named layer, and camera elevations keep the target above the terrain.
    scenes = (
        ("grundorf-shelter", [], ["world"], (176.5, 11, 132), "scenery", (12, 35), (0, 90, 180, 270)),
        ("grundorf-sign", [], ["world"], (183.6, 11, 129.7), "scenery", (8, 24), (45, 135, 225, 315)),
        ("grundorf-road", [], ["world"], (194.6, 8.1, 80), "roads", (18, 45), (45, 135, 225, 315)),
        ("spandau-depot", ["--map", "Berlin-Spandau", "--spawn", "18"], ["world"],
         (348, 35.5, 82), "scenery", (18, 45), (0, 90, 180, 270)),
        ("spandau-street", ["--map", "Berlin-Spandau", "--spawn", "0"], ["world"],
         (60, 35, 312), "scenery", (22, 60), (45, 135, 225, 315)),
    )
    for name, args, space, target, layer, distances, angles in scenes:
        for distance in distances:
            for azimuth in angles:
                pair(f"{name}-d{distance}-a{azimuth:03}", args,
                     orbit(space, target, distance, azimuth, 28), layer,
                     "Installed shelter, sign, foliage, parked static buses, buildings or road layer",
                     minimum=.0005)
    return cases
