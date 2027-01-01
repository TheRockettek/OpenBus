"""Checks for paired dashboard captures and opt-in driving responses."""
import math


def require(condition, detail):
    if not condition:
        raise RuntimeError(detail)


def changed_mask(a, b, delta=8):
    from PIL import ImageChops
    channels = ImageChops.difference(a.convert("RGB"), b.convert("RGB")).split()
    largest = ImageChops.lighter(ImageChops.lighter(channels[0], channels[1]), channels[2])
    return largest.point(lambda value: 255 if value > delta else 0)


def check_hud_delta(size, bounds, pixels, covered, visible):
    """The editor adds one centred help strip, clear of all six instruments."""
    w, h = size
    scale = min(w / 1152, h / 675, 3)
    require(visible >= 40000 * scale**2, "No substantial HUD contribution")
    require(bounds and pixels >= 8000 * scale**2, "Missing preview help strip")
    left, top, right, bottom = bounds
    require(abs(left + right - w) <= 4 and right - left <= 374 * scale + 3 and
            bottom - top <= 36 * scale + 3, "Preview changed pixels outside the help strip")
    require(covered == 0, "Preview obscured or changed an instrument")


def hud_difference(output, case, results):
    from PIL import Image, ImageChops
    names = (case["id"], case["active_hud"], case["hidden_hud"])
    require(all(results[name]["tick"] == 0 for name in names), "Initial capture advanced simulation")
    with (Image.open(output / (names[0] + ".png")) as preview,
          Image.open(output / (names[1] + ".png")) as active,
          Image.open(output / (names[2] + ".png")) as hidden):
        delta = changed_mask(preview, active, 0)
        visible = changed_mask(active, hidden, 8)
        return {"size": active.size, "bounds": delta.getbbox(),
                "pixels": delta.histogram()[255], "visible": visible.histogram()[255],
                "covered": ImageChops.darker(delta, visible).histogram()[255]}


def ride_cases(scenarios):
    """Generate controls from the same route, recording and camera."""
    switches = ("--tyre-response", "--suspension-response", "--passenger-balance")
    toggles = ("--junction-grades", "--auto-clearance")
    for case in scenarios:
        target = "--" + case["response"] if "response" in case else None
        require(target in (None, *toggles, *switches), "Unknown driving response")
        for variant, strength in (("vanilla", None), ("off", 0), ("full", 100)):
            extra = []
            if target in toggles and strength is not None:
                extra.append(target if strength else "--no-" + target[2:])
            elif strength is not None:
                for flag in switches:
                    extra.extend((flag, str(strength if target in (None, flag) else 0)))
            yield {**case, "id": case["id"] + "-" + variant, "args": case["args"] + extra,
                   "ride": case["id"], "variant": variant}


def wheel_metrics(case, scene):
    require(scene["tick"] == case["frames"], "Ride capture ended at the wrong tick")
    tables = scene["tables"]
    stats = {key: value for key, value, _ in tables["summary"]["rows"]}
    require(stats["current_load"] >= case["min_riders"], "Expected a populated cabin")
    require(stats["distance"] > 0 and abs(stats["speed"]) > .1, "Vehicle is stationary")
    contacts = tables["wheels"]
    require(not contacts["omitted"] and len(contacts["rows"]) == 2 * case["axles"],
            "Incomplete contact survey")
    travel, load, tail_load = [], [], 0
    for index, row in enumerate(contacts["rows"]):
        patch = dict(zip(contacts["columns"], row, strict=True))
        require(patch["wheel"] == f"{index // 2} {'LR'[index % 2]}" and
                patch["support"] in ("road", "edge", "terrain"), "Unexpected wheel or surface")
        if case.get("require_road"):
            require(patch["support"] == "road", "Wheel left the test road")
        normal = [patch["normal_" + axis] for axis in "xyz"]
        require(normal[1] > 0 and abs(math.hypot(*normal) - 1) < .001, "Invalid ground normal")
        require(abs(patch["travel_m"]) <= .5 and math.isfinite(patch["slip_mps"]) and
                math.isfinite(patch["load_N"]) and patch["load_N"] >= 0,
                "Invalid wheel travel, slip or load")
        travel.append(patch["travel_m"])
        load.append(patch["load_N"])
        if patch["section"] > 0:
            tail_load += patch["load_N"]
    require(sum(load) > 0, "No wheel load")
    tail_riders = 0
    if "min_tail_riders" in case:
        people = tables["people"]
        for row in people["rows"]:
            person = dict(zip(people["columns"], row, strict=True))
            if person["role"] == "passenger" and person["section"] > 0:
                tail_riders += 1
        require(tail_load > 0 and tail_riders >= case["min_tail_riders"],
                "Expected a loaded trailing section")
    if "streetcond" in case:
        require(any(row[:3] == ["local", "streetcond", case["streetcond"]]
                    for row in tables["scripts"]["rows"]), "Wrong scripted road condition")
    extra = {}
    if "max_height_span_m" in case:
        column = contacts["columns"].index("elevation_m")
        heights = [row[column] for row in contacts["rows"]]
        require(all(map(math.isfinite, heights)), "Invalid road elevation")
        extra["height_span_m"] = max(heights) - min(heights)
    return {**extra, "patches": contacts, "travel_m": travel, "load_N": load, "onboard": stats["current_load"],
            "tail_load_N": tail_load, "tail_riders": tail_riders,
            "speed_mps": stats["speed"], "distance_m": stats["distance"]}


def front_shift(vanilla, full):
    """Project the front axle's change of position onto its original leftward axis."""
    def front(data):
        table = data["patches"]
        x, z = (table["columns"].index(axis) for axis in ("x", "z"))
        left, right = table["rows"][:2]
        return left[x], left[z], right[x], right[z]

    lx, lz, rx, rz = front(vanilla)
    nx, nz, mx, mz = front(full)
    dx, dz = lx - rx, lz - rz
    track = math.hypot(dx, dz)
    require(track > .1, "Degenerate front axle")
    shift_x, shift_z = (nx + mx - lx - rx) * .5, (nz + mz - lz - rz) * .5
    return (shift_x * dx + shift_z * dz) / track


def response_change(case, vanilla, full):
    """Check the actuator selected by each scenario, independently of pixels."""
    shifts = [abs(a - b) for a, b in zip(vanilla["load_N"], full["load_N"], strict=True)]
    name = case["ride"]
    require(max(shifts) > .01, f"{name}: enabling the responses had no measurable effect")
    speed_change = full["speed_mps"] - vanilla["speed_mps"]
    tail_change = full["tail_load_N"] - vanilla["tail_load_N"]
    extra = {}
    if "min_left_shift_m" in case:
        shift = front_shift(vanilla, full)
        require(case["min_left_shift_m"] <= shift < .6 and abs(speed_change) < .15
                and abs(full["distance_m"] - vanilla["distance_m"]) < .1
                and vanilla["onboard"] == full["onboard"] and min(full["load_N"]) > 0,
                f"{name}: expected a small left shift at the same point, speed and passenger load")
        extra["left_shift_m"] = shift
    if "min_speed_change_mps" in case:
        require(speed_change >= case["min_speed_change_mps"], f"{name}: expected less braking grip")
    if "min_tail_load_change_N" in case:
        require(tail_change >= case["min_tail_load_change_N"], f"{name}: rear load did not increase")
        require(vanilla["onboard"] == full["onboard"] and vanilla["tail_riders"] == full["tail_riders"],
                f"{name}: rider placement changed across variants")
    if "max_height_span_m" in case:
        require(vanilla["height_span_m"] >= case["min_vanilla_height_span_m"],
                f"{name}: the capture missed the original step")
        require(full["height_span_m"] <= case["max_height_span_m"] and min(full["load_N"]) > 0,
                f"{name}: the enabled run still has a step or an unloaded wheel")
    return {**extra, "max_load_change_N": max(shifts), "speed_change_mps": speed_change,
            "tail_load_change_N": tail_change}


def compare_ride(output, case, results):
    from PIL import Image
    name = case["ride"]
    vanilla, off, full = [results[name + "-" + variant] for variant in ("vanilla", "off", "full")]
    require(vanilla["wheels"] == off["wheels"] and vanilla["workload"] == off["workload"],
            f"{name}: explicit zero changed the simulation or rendering workload")
    with (Image.open(output / (name + "-vanilla.png")) as original,
          Image.open(output / (name + "-off.png")) as disabled,
          Image.open(output / (name + "-full.png")) as enabled):
        require(changed_mask(original, disabled, 0).getbbox() is None,
                f"{name}: explicit zero changed the Vanilla image")
        delta = changed_mask(original, enabled, 0).histogram()[255]
    changes = response_change(case, vanilla["wheels"], full["wheels"])
    # A changed pose is intentional. Only compare that variant to its own
    # preserved image for parity, and retain the difference for inspection.
    return {"vanilla_and_off_identical": True, "enabled_changed_pixels": delta,
            **changes, "vanilla": vanilla["wheels"], "full": full["wheels"]}
