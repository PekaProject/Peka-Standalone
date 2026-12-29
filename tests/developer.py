"""Exercise the installed command line with no audio or display driver."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def session(folder, *args, requests):
    lines = "".join(json.dumps(dict(item, id=i), ensure_ascii=False) + "\n"
                    for i, item in enumerate(requests))
    env = dict(os.environ, SDL_VIDEO_DRIVER="none", SDL_AUDIO_DRIVER="none")
    run = subprocess.run([sys.argv[1], *args, "--stdio"], cwd=folder, env=env, input=lines,
                         stdout=subprocess.PIPE, encoding="utf-8", timeout=45, check=True)
    replies = [json.loads(line) for line in run.stdout.splitlines()]
    assert [r.get("id") for r in replies] == list(range(len(requests))), replies
    return replies


def debugger(folder):
    image = Path(__file__).resolve().parents[1] / "computer/tests/fixtures/boot.d2"
    replies = session(folder, "debug", image, "--dump-on-fault=report", requests=[
        {"cmd": "info"}, {"cmd": "break", "where": "1:2"}, {"cmd": "continue"},
        {"cmd": "step"}, {"cmd": "clear"}, {"cmd": "wait", "frames": 1},
        {"cmd": "profile", "mode": "exact"}, {"cmd": "run", "limit": 1024},
        {"cmd": "report"}, {"cmd": "read", "address": -1},
        {"cmd": "read", "address": 0, "size": 4}, {"cmd": "quit"},
    ])
    assert [i for i, r in enumerate(replies) if not r["ok"]] == [7, 9], replies
    data = [r.get("result") for r in replies]
    assert data[0]["protocol"] == 1 and data[0]["direct"]
    assert data[2]["state"] == "break" and data[2]["where"]["pc"] == 2
    assert data[3]["serial"] == "D" and data[3]["steps"] == 2
    assert data[5]["frames"] == 1 and data[5]["serial"] == "D2\n"
    assert data[7]["state"] == "limit" and data[8]["steps"] == 1024
    report = folder / "report"
    info = json.loads((report / "report.json").read_text(encoding="utf-8"))
    assert info["status"]["where"] == data[7]["where"] and info["devices"]["recent"]
    assert (report / "screen.png").read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
    assert (report / "ram.bin").read_bytes()[:4].hex() == data[10]["hex"]


def pekos(folder):
    name = "Тест 01.peka"
    start, saved = session(folder, "boot", requests=[
        {"cmd": "exec", "text": "echo Привет > C:/home/documents/test.txt"},
        {"cmd": "save", "path": name},
    ])
    assert start["ok"] and saved["ok"], (start, saved)
    before, after = session(folder, "boot", name, "--resume", requests=[
        {"cmd": "status"}, {"cmd": "exec", "text": "type C:/home/documents/test.txt"},
    ])
    assert before["result"]["where"] == start["result"]["where"], before
    assert after["ok"] and "Привет" in after["result"]["console"], after
    assert (folder / name / "sleep.d2h").is_file()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        debugger(Path(work))
        if "--default" in sys.argv:
            pekos(Path(work))
    print("Standalone: D2 debugger, crash report OK")
