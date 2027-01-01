"""Filter an explicit station CSV against the NOAA stations directory listing."""
import argparse
import calendar
import csv
import datetime as dt
import json
from pathlib import Path
import re


def catalogue(rows, listing, now):
    recent = set()
    for code, day, month, year, hour, minute in re.findall(
        r'href="([A-Z0-9]{4})\.TXT".*?>(\d{2})-(\w{3})-(\d{4}) (\d\d):(\d\d)', listing
    ):
        stamp = dt.datetime(int(year), list(calendar.month_abbr).index(month),
                            int(day), int(hour), int(minute), tzinfo=dt.UTC)
        if now - dt.timedelta(days=30) <= stamp <= now:
            recent.add(code)
    for row in sorted(rows, key=lambda item: item["code"]):
        if row["code"] in recent:
            lat, lon = float(row["latitude"]), float(row["longitude"])
            if -90 <= lat <= 90 and -180 <= lon <= 180:
                name = json.dumps(row["name"], ensure_ascii=False)
                yield f'{{"{row["code"]}",{name},{lat},{lon}}},\n'


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("csv", type=Path)
    parser.add_argument("index", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with args.csv.open(encoding="utf-8-sig", newline="") as stream:
        now = dt.datetime.now(dt.UTC)
        entries = list(catalogue(csv.DictReader(stream), args.index.read_text(), now))
    if not entries:
        parser.error("No recent stations in listing")
    print(len(entries), now)
    args.output.write_text(f"// NOAA updates within 30 days of {now.date()} UTC. See tools/metar_stations.py.\n"
                           + "".join(entries), encoding="utf8", newline="\n")
