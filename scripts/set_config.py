"""Change #define values in a generated slc config header.

slc writes every configuration option as `#define NAME VALUE` in a config
header. This rewrites the value of each NAME given, and fails if a NAME is
not defined in FILE (so a typo or an SDK change can't be silently ignored).

Usage: set_config.py CONFIG_HEADER NAME=VALUE...

AI-assisted: written with Claude Code.
"""
import re
import sys


def set_config(path: str, values: dict[str, str]) -> None:
    text = open(path).read()
    for name, value in values.items():
        pattern = re.compile(rf"^(#define\s+{re.escape(name)}\s+).*$", re.M)
        text, n = pattern.subn(lambda m: m.group(1) + value, text)
        if n == 0:
            raise SystemExit(f"{path}: {name} is not defined")
    open(path, "w").write(text)


if __name__ == "__main__":
    path, *pairs = sys.argv[1:]
    set_config(path, dict(p.split("=", 1) for p in pairs))
