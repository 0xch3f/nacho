import json
import os

HOME = os.environ.get("NACHO_HOME") or os.path.expanduser("~/.nacho")
SOCK = os.path.join(HOME, "bridge.sock")
FILE = os.path.join(HOME, "config.json")


def ensure_home():
    os.makedirs(HOME, mode=0o700, exist_ok=True)
    os.chmod(HOME, 0o700)


def load():
    try:
        with open(FILE) as f:
            return json.load(f)
    except FileNotFoundError:
        return {}


def save(cfg):
    ensure_home()
    fd = os.open(FILE + ".tmp", os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(cfg, f, indent=2)
    os.replace(FILE + ".tmp", FILE)
