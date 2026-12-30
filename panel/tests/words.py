"""The English text of a message from the panel, for the tests."""
import json
import pathlib

TEXTS = json.loads((pathlib.Path(__file__).parent.parent / "system" / "languages" / "en.json").read_text())


def english(message):
    return TEXTS[message["key"]].format(**message)
