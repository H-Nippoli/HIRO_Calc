"""Project-root upload settings, also supported in generated packages."""

import json
from pathlib import Path

DEFAULTS = {
    "s3_baud": 115200,
    "s3_uploader": "auto",
    "esptool_version": "4.5.1",
    "s3_no_stub": False,
}
SUPPORTED_VERSIONS = ("4.5.1", "5.3.1")


def settings_path(root=None):
    if root is None:
        directory = Path(__file__).resolve().parent
        root = directory if (directory / "upload_config.json").is_file() else directory.parent
    return Path(root) / "upload_config.json"


def load_settings(root=None):
    path = settings_path(root)
    values = DEFAULTS.copy()
    if path.is_file():
        supplied = json.loads(path.read_text())
        if not isinstance(supplied, dict) or set(supplied) - (
            set(DEFAULTS) | {"legacy_esptool_version"}
        ):
            raise ValueError("Check keys in upload_config.json")
        # Accept the original key, including a user's 5.3.1 selection.
        if "legacy_esptool_version" in supplied:
            version = supplied.pop("legacy_esptool_version")
            if "esptool_version" in supplied and supplied["esptool_version"] != version:
                raise ValueError(
                    "Conflicting esptool_version / legacy_esptool_version in upload_config.json"
                )
            supplied["esptool_version"] = version
        values.update(supplied)
    if type(values["s3_baud"]) is not int or values["s3_baud"] not in [
        115200,
        230400,
        460800,
        921600,
    ]:
        raise ValueError("Invalid s3_baud in upload_config.json")
    if values["s3_uploader"] not in ["auto", "legacy", "current"]:
        raise ValueError("Invalid s3_uploader in upload_config.json")
    if values["esptool_version"] not in SUPPORTED_VERSIONS:
        raise ValueError("esptool_version must be 4.5.1 or 5.3.1 in upload_config.json")
    if type(values["s3_no_stub"]) is not bool:
        raise ValueError("s3_no_stub must be true or false in upload_config.json")
    return values
