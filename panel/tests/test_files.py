"""Check that the programs that the scripts name are in the system."""
import pathlib
import re

SYSTEM = pathlib.Path(__file__).parent.parent / "system"


def test_each_program_of_the_panel_is_installed():
    install = (SYSTEM / "finish-root.sh").read_text()
    # These come from the arguments of finish-root.sh, or a command writes them.
    made = {"version", "start.png", "test", "web", "modules", "update.pub", "libpaneltracy.so"}
    for source in filter(pathlib.Path.is_file, SYSTEM.iterdir()):
        for name in re.findall(r"/opt/panel/([\w.-]+)", source.read_text()):
            name = name.rstrip(".")
            assert name in made or (name in install and (SYSTEM / name).exists()), "%s names %s" % (source.name, name)
