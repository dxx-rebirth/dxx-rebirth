"""Compare effective SCons configuration and summarize the results."""

import json
import os
import re
import sys
from pathlib import Path

DEFINE = re.compile(
    r"^#define[ \t]+(DXX_(?:HAVE|USE)_[A-Za-z0-9_]+|DXX_PRI_size_type|dxx_compiler_attribute_[a-z0-9_]+)"
    r"(?:\([^\n)]*\))?[ \t]*([^\n]*)", re.MULTILINE
)
PLATFORMS = {"LINUX": "Linux / GCC", "MACOS": "macOS / Apple Clang", "WINDOWS": "Windows / UCRT64"}


def configuration(path):
    features = {}
    for name, value in DEFINE.findall(Path(path).read_text(encoding="utf-8")):
        value = re.sub(r"/\*.*?\*/", "", value).strip()
        if name == "DXX_PRI_size_type":
            value = value.strip('"')
            if not re.fullmatch(r"[A-Za-z0-9]{1,12}", value):
                raise ValueError("Invalid size_t format")
        elif name.startswith("dxx_compiler_attribute_"):
            value = "enabled" if value else "disabled"
        else:
            value = "disabled" if value == "0" else "enabled"
        features[name] = value
    if not features:
        raise ValueError(f"No configure definitions in {path}")
    return features


def compare(before_path, after_path):
    before, after = map(configuration, (before_path, after_path))
    changes = []
    for name in sorted(before.keys() | after.keys()):
        default = "unset" if name == "DXX_PRI_size_type" else "disabled"
        old, new = before.get(name, default), after.get(name, default)
        if old != new:
            changes.append(f"- `{name}`: {old} → {new}")
    Path(os.environ["GITHUB_OUTPUT"]).write_text("changes=" + json.dumps(changes) + "\n", encoding="utf-8")


def summarize():
    summary = ["## Configure changes", ""]
    changed = []
    for variable, platform in PLATFORMS.items():
        result = os.environ.get(variable)
        differences = json.loads(result) if result else []
        status = "No changes." if result else "Comparison unavailable."
        summary.extend((f"### {platform}", "", *(differences or [status]), ""))
        if differences:
            changed.extend((f"**{platform}**", "", *differences, ""))
    Path(os.environ["GITHUB_STEP_SUMMARY"]).write_text("\n".join(summary), encoding="utf-8")
    if changed and os.environ["GITHUB_EVENT_NAME"] == "pull_request":
        print("::warning title=Configure changed::Baseline and current settings differ. See the run summary.")
    if changed and os.environ["GITHUB_EVENT_NAME"] == "push" and os.environ["GITHUB_REF"] == "refs/heads/master":
        link = "{GITHUB_SERVER_URL}/{GITHUB_REPOSITORY}/actions/runs/{GITHUB_RUN_ID}".format_map(os.environ)
        body = "\n".join(["<!-- dxx-configure-advisory -->", "**Configure changes (advisory)**", "", *changed, f"[CI run]({link})"])
        Path(os.environ["GITHUB_OUTPUT"]).write_text("comment=" + json.dumps({"body": body}) + "\n", encoding="utf-8")


if __name__ == "__main__":
    compare(*sys.argv[1:]) if sys.argv[1:] else summarize()
