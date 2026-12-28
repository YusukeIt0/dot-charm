"""Share the existing UTF-8 labels with the watch and the Mac client."""
from functools import lru_cache
import json
import os
from pathlib import Path

from ..protocol import LANGUAGES, Error


def default_language():
    preference = next((os.environ[key] for key in ("LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG")
                       if os.environ.get(key)), "en")
    tag = preference.split(":")[0].split(".")[0].split("@")[0].replace("_", "-")
    code, *parts = tag.lower().split("-")
    if code == "zh":
        if "hant" in parts or ("hans" not in parts and {"tw", "hk", "mo"}.intersection(parts)):
            return "zh-Hant"
        return "zh-Hans"
    return code if code in LANGUAGES else "en"


@lru_cache(maxsize=len(LANGUAGES))
def _labels(resources, language):
    shared = resources / (language + ".lproj") / "Localizable.strings"
    overlay = Path(__file__).with_name(language + ".json")
    labels = {}
    try:
        # The checked-in .strings format is one pair of JSON strings per line.
        for line in shared.read_text(encoding="utf-8").splitlines():
            key, sep, value = line.removesuffix(";").partition(" = ")
            if not sep or not line.endswith(";"):
                raise Error("settings")
            name = json.loads(key)
            if not isinstance(name, str) or name in labels:
                raise Error("settings")
            labels[name] = json.loads(value)
        if not {"resultPending", "resultUnknown", "dotPrompt"} <= labels.keys():
            raise Error("settings")
        labels.update(json.loads(overlay.read_text(encoding="utf-8")))
        if not all(isinstance(value, str) and value for value in labels.values()):
            raise Error("settings")
    except (OSError, ValueError, TypeError) as exc:
        raise Error("settings") from exc
    return labels


def catalog(layout, language):
    resources = layout.resources
    if not resources.is_dir():
        resources = layout.bundle.parent / "mac" / "Resources"
    return _labels(resources, language if language in LANGUAGES else "en").copy()
