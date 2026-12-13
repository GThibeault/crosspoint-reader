"""Run with python3 test/simulator/reader_controls.py .pio/build/simulator_x4_pro/program."""

import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import zipfile


def run(program, sd, actions, settings):
    state = sd / ".crosspoint"
    state.mkdir(exist_ok=True)
    (state / "settings.json").write_text(json.dumps(settings))
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", CROSSPOINT_SIM_SD=str(sd),
               CROSSPOINT_SIM_INPUT_SCRIPT=";".join(actions), CROSSPOINT_SIM_SCREENSHOTS="",
               CROSSPOINT_SIM_HTTP_MOCK_ROOT=str(sd / ".mock"))
    process = subprocess.run([program], cwd=sd, env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, timeout=25, text=True, errors="replace")
    if process.returncode:
        raise RuntimeError(process.stdout)
    return process.stdout


def check_screens(log, expected):
    actual = re.findall(r"Entering activity: (\w+)", log)
    if actual != expected:
        raise AssertionError(f"Expected {expected}, got {actual}\n{log}")


def check_folders(program, back):
    with tempfile.TemporaryDirectory() as tmp:
        sd = Path(tmp)
        # Re-entering the same folder requires restoring the second row in Books.
        (sd / "Books" / "Archive").mkdir(parents=True)
        series = sd / "Books" / "Series"
        series.mkdir()
        (series / "chapter.txt").write_text("The first chapter.")
        log = run(program, sd, [
            "900:ENTER", "1300:ENTER", "1700:DOWN", "2100:ENTER",
            f"2500:{back}", "2900:ENTER", "3300:ENTER",
            "3900:HOME", "4400:QUIT",
        ], {"shortHomePress": 1})
        check_screens(log, ["Boot", "Home", "FileBrowser", "TxtReader", "Home"])
        assert "Loaded TXT file: /Books/Series/chapter.txt" in log


def check_root(program, actions, exit_after, short_home=1):
    with tempfile.TemporaryDirectory() as tmp:
        sd = Path(tmp)
        (sd / "Books" / "Series").mkdir(parents=True)
        log = run(program, sd, [
            "900:ENTER", "1300:ENTER", "1700:ENTER",
            *actions, f"{exit_after + 500}:QUIT",
        ], {"shortHomePress": short_home})
        check_screens(log, ["Boot", "Home", "FileBrowser", "Home"])
        exit_time = re.search(r"\[(\d+)\] .*Exiting activity: FileBrowser", log)
        assert exit_time and int(exit_time[1]) >= exit_after, log


def write_dictionary(folder, name, kind, entries):
    data, index = bytearray(), bytearray()
    for word, definition in entries:
        if kind == "h":
            definition = b"<p>" + definition + b"</p>"
        index.extend(word + b"\0" + struct.pack(">II", len(data), len(definition)))
        data.extend(definition)
    (folder / f"{name}.dict").write_bytes(data)
    (folder / f"{name}.idx").write_bytes(index)
    (folder / f"{name}.ifo").write_text("StarDict's dict ifo file\nversion=2.4.2\n"
                                        f"bookname={name}\nwordcount={len(entries)}\n"
                                        f"idxfilesize={len(index)}\nsametypesequence={kind}\n")


def check_lookup(program, kind, multiple=False):
    with tempfile.TemporaryDirectory() as tmp:
        sd = Path(tmp)
        state = sd / ".crosspoint"
        state.mkdir()
        (state / "state.json").write_text(json.dumps({"openEpubPath": "/book.epub", "lastSleepFromReader": True}))
        with zipfile.ZipFile(sd / "book.epub", "w") as book:
            book.writestr("mimetype", "application/epub+zip")
            book.writestr("META-INF/container.xml", '<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
                          '<rootfiles><rootfile full-path="package.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
            book.writestr("package.opf", '<package version="2.0" xmlns="http://www.idpf.org/2007/opf" unique-identifier="id">'
                          '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">test</dc:identifier>'
                          '<dc:title>Test</dc:title><dc:language>en</dc:language></metadata><manifest>'
                          '<item id="doc" href="page.xhtml" media-type="application/xhtml+xml"/></manifest>'
                          '<spine><itemref idref="doc"/></spine></package>')
            book.writestr("page.xhtml", '<html xmlns="http://www.w3.org/1999/xhtml"><body><p>Earth</p></body></html>')

        folder = sd / "dictionaries" / "Test"
        folder.mkdir(parents=True)
        # The second source has the lowercase hit. Only its definition can
        # produce a nested match, so the test detects a lost selection.
        first = b"unlisted" if multiple else b"planet"
        write_dictionary(folder, "00-test", kind, [(b"Earth", first), (b"planet", b"world"), (b"world", b"Earth")])
        if multiple:
            write_dictionary(folder, "10-extra", kind, [(b"earth", b"planet")])
        mock = sd / ".mock"
        mock.mkdir()
        (mock / "html").write_text("<html><body>" + "<p>world</p>" * 200 + "</body></html>")
        actions = ["900:TAP:46,38,800"]  # Book -> definition
        if multiple:
            actions.extend(["2100:ENTER", "2500:DOWN", "2900:ENTER"])
        actions.extend(["3400:TAP:50,149,800", "4700:HOME", "5200:ENTER"])
        if multiple:
            actions.extend(["5600:DOWN", "6000:ENTER"])  # Last row is Wikipedia.
        actions.extend([
            "7100:ENTER",                        # Simulator Wi-Fi
            "8100:TAP:54,121,800", "9400:HOME",  # Article -> definition -> article
            "9900:DOWN", "10400:ENTER", "10900:ENTER",  # Button lookup on the next page
            "11500:HOME", "12000:HOME", "12500:HOME", "13100:QUIT",
        ])
        log = run(program, sd, actions, {"shortHomePress": 1, "dictionaryName": "Test"})
        lookup = ["DictionaryWordSelect", "DictionaryDefinition"]
        picker = ["DictionaryMatches"] if multiple else []
        check_screens(log, ["Boot", "EpubReader", *lookup, *picker, *lookup, *picker,
                            "Wikipedia", "WifiSelection", *lookup, *lookup, "EpubReader"])
        assert log.count("[WIKI] Downloaded") == 1
        assert not list(state.glob("article.*.tmp"))


if __name__ == "__main__":
    binary = Path(sys.argv[1]).resolve(strict=True)
    for button in ("HOME", "BACK", "SWIPE:3,380,245,380,200"):
        check_folders(binary, button)
        print(f"Folder navigation passed ({button})")
    check_root(binary, ["2100:HOME", "2500:HOME", "2900:HOME"], 2900)
    check_root(binary, ["2100:BACK:1200", "3700:HOME"], 3700)
    check_root(binary, ["2100:HOME"], 2100, short_home=0)
    print("Root, held Back and default Home passed")
    for entry_type in ("h", "m"):
        check_lookup(binary, entry_type)
        print(f"Reader lookup passed ({entry_type})")
    check_lookup(binary, "h", multiple=True)
    print("Case variants and multiple dictionaries passed")
