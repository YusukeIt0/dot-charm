"""Compile IANA offsets for the 32-bit time_t range of the target SDK."""
from datetime import datetime, timezone
from pathlib import Path
from zoneinfo import ZoneInfo
import json

import tzdata
from babel import Locale
from babel.dates import get_timezone_location

START = 1735689600  # 2025-01-01
END = 2147483647
SOURCE = Path(tzdata.__file__).parent


def transitions(name):
    with (SOURCE / "zoneinfo" / name).open("rb") as stream:
        zone = ZoneInfo.from_file(stream)

    def offset(epoch):
        return int(datetime.fromtimestamp(epoch, timezone.utc).astimezone(zone)
                   .utcoffset().total_seconds() // 60)

    start = START
    result = [(start, offset(start))]
    while start < END:
        end = min(start + 4 * 86400, END)
        value = offset(end)
        if value != result[-1][1]:
            low, high = start, end
            while high - low > 1:
                mid = (low + high) // 2
                if offset(mid) == value:
                    high = mid
                else:
                    low = mid
            result.append((high, value))
        start = end
    return tuple(result)


def write_zones(target, locales, characters):
    names = sorted((SOURCE / "zones").read_text().splitlines())
    entries = []
    runs = {}
    records = []
    for name in names:
        changes = transitions(name)
        if changes not in runs:
            runs[changes] = len(entries)
            entries.extend(changes)
        records.append(f"{{{json.dumps(name)},{runs[changes]},{len(changes)}}}")
    groups = {"*": ["Asia/Bangkok", "Asia/Tokyo", "Asia/Singapore"]}
    for line in (SOURCE / "zoneinfo/zone.tab").read_text().splitlines():
        if line and not line.startswith("#"):
            name = line.split("\t")[2]
            groups.setdefault(name.split("/")[0], []).append(name)
    rows, indices = [], []
    for title in ["*"] + sorted(set(groups) - {"*"}):
        places = groups[title]
        rows.append(f"{{{json.dumps(title)},{len(indices)},{len(places)}}}")
        indices.extend(names.index(x) for x in sorted(places) if title != "*")
        if title == "*":
            indices.extend(names.index(x) for x in places)

    def table(kind, name, values):
        return f"static const {kind} {name}[] = {{\n" + ",\n".join(values) + "\n};\n"

    # Resolve city names once at build time. Keep the IANA ID for storage and offsets.
    city_names = []
    for language in locales:
        locale = Locale.parse(language, sep="-")
        localized = []
        for name in names:
            if name in ("Etc/UTC", "UTC", "Etc/GMT", "GMT"):
                city = "UTC"
            elif "/" not in name or name.startswith("Etc/"):
                city = name.split("/")[-1]
            else:
                city = get_timezone_location(name, locale=locale, return_city=True)
            if any(ord(ch) not in characters for ch in city):
                city = name.rsplit("/", 1)[-1].replace("_", " ")
            localized.append(json.dumps(city, ensure_ascii=False))
        city_names.append("{" + ",".join(localized) + "}")

    target.write_text(
        "#pragma once\n#include <stdint.h>\nnamespace charm {\n"
        "struct Change { uint32_t utc; int16_t minutes; };\n"
        "struct Zone { const char* name; uint16_t start, count; };\n"
        + table("Change", "changes", [f"{{{t},{minutes}}}" for t, minutes in entries])
        + table("Zone", "zones", records)
        + table("Zone", "regions", rows)
        + table("uint16_t", "cities", list(map(str, indices)))
        + f"static const char *const cityNames[][{len(names)}] = {{\n"
        + ",\n".join(city_names) + "\n};\n}\n"
    )
    print(f"IANA {tzdata.IANA_VERSION}, {len(records)} zone names, {len(indices)} city choices")
