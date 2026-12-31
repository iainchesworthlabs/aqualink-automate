"""Tracy is only for a test system, and the programs operate the same without it."""
import pathlib
import subprocess
import sys

PANEL = pathlib.Path(__file__).parent.parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(PANEL / "system"))
import tracing  # noqa: E402


def test_without_the_client_nothing_happens():
    assert tracing.tracy is None and tracing.load("/no/such/file") is None
    with tracing.zone("test"):
        tracing.plot("plot", 1)
        tracing.say("words")
        tracing.thread("thread")
        tracing.frame()
        tracing.start("browser")


def test_only_the_events_of_the_page_count():
    page = tracing.Page()
    assert page.message({"trace": {"kind": "page: touch", "name": "touch"}})
    assert not any(page.message(data) for data in ({"pairing": None}, {"trace": 1}, [], "trace"))
    assert not page.kinds


def test_the_load_of_this_program_is_visible():
    cpu, memory, _ = tracing.processes()[pathlib.Path("/proc/self/comm").read_text().strip()]
    assert cpu >= 0 and memory > 1


def test_only_a_test_system_gets_the_client():
    build = (PANEL / "build.sh").read_text(encoding="utf-8")
    before = build[:build.index("tracy/build.sh")].splitlines()
    assert before[-2] == 'if [ "$kind" = test ]; then'
    names = subprocess.run(["grep", "-rl", "tracy/build.sh", str(PANEL.parent / ".github"), str(PANEL)], capture_output=True, text=True).stdout
    assert ".github" not in names
