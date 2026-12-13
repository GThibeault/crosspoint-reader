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
               PATH=str(sd / ".mock") + os.pathsep + os.environ["PATH"],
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


def make_book(sd, word):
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
        book.writestr("page.xhtml", f'<html xmlns="http://www.w3.org/1999/xhtml"><body><p>{word}</p></body></html>')


def check_lookup(program, kind, multiple=False):
    with tempfile.TemporaryDirectory() as tmp:
        sd = Path(tmp)
        make_book(sd, "Earth")
        folder = sd / "dictionaries" / "Test"
        folder.mkdir(parents=True)
        # Only the second dictionary's exact-case "planet" entry leads to
        # "world", which is only available in the first dictionary.
        first = b"unlisted" if multiple else b"planet"
        write_dictionary(folder, "00-test", kind, [
            (b"Earth", first), (b"planet", b"unlisted"), (b"world", b"Earth"),
        ])
        if multiple:
            write_dictionary(folder, "10-wikipedia", kind, [
                (b"earth", b"planet"), (b"Planet", b"unlisted"), (b"planet", b"world"),
            ])
        mock = sd / ".mock"
        mock.mkdir()
        (mock / "html").write_text("<html><body><p>world</p></body></html>")
        actions = ["900:TAP:46,38,800"]  # Book -> definition
        if multiple:
            actions.extend(["2100:ENTER", "2500:DOWN", "2900:ENTER"])
        actions.append("3400:TAP:50,149,800")  # planet in the current dictionary
        if multiple:
            actions.extend(["4700:TAP:50,149,800", "6000:HOME"])  # world in the other one
        if multiple:
            # The picker starts on the second of three hits. Two steps
            # reach Wikipedia only if selection and list order both survived.
            actions.extend(["6600:ENTER", "7100:DOWN", "7600:DOWN", "8100:ENTER"])
        else:
            actions.extend(["6500:HOME", "7000:ENTER"])
        actions.extend(["9300:ENTER", "10400:HOME", "11000:QUIT"])
        log = run(program, sd, actions, {"shortHomePress": 1, "dictionaryName": "Test"})
        lookup = ["DictionaryWordSelect", "DictionaryDefinition"]
        picker = ["DictionaryMatches"] if multiple else []
        check_screens(log, ["Boot", "EpubReader", *lookup, *picker, *lookup,
                            *(lookup if multiple else []), *picker, "Wikipedia", "WifiSelection", "EpubReader"])
        assert log.count("[WIKI] Downloaded") == 1
        assert not list((sd / ".crosspoint").glob("article.*.tmp"))


def check_online_lookup(program):
    with tempfile.TemporaryDirectory() as tmp:
        sd = Path(tmp)
        make_book(sd, "Alexander")
        folder = sd / "dictionaries" / "Test"
        folder.mkdir(parents=True)
        write_dictionary(folder, "00-wiktionary", "m", [
            (b"Alexander", b"king"), (b"Alexander the Great", b"king"), (b"Persia", b"empire"),
        ])
        # The simulator's basename mock sees only "html" for every article.
        # Supply a local curl stand-in to distinguish titles and return a 404.
        mock = sd / ".mock"
        mock.mkdir()
        curl = mock / "curl"
        curl.write_text("""#!/usr/bin/env python3
from pathlib import Path
import sys
url = sys.argv[-1]
with open("requests.txt", "a") as out:
    print(url, file=out)
title = url.split("/")[-2]
body = {"Alexander": "<p>Alexander the Great.</p>",
        "Alexander_the_Great": "<p>Indus</p>" + "<p>Persia</p>" * 200,
        "Indus": "<p>River</p>"}.get(title)
if body:
    Path(sys.argv[sys.argv.index("-o") + 1]).write_text("<html><body>" + body + "</body></html>")
print(200 if body else 404)
""")
        curl.chmod(0o755)
        actions = [
            "900:TAP:46,38,800", "2200:ENTER", "3300:ENTER",  # Enter Wikipedia
            # The script emits down/up only. Overlap the two contacts to
            # sample the last word while the initial selection is held.
            "4300:TAP:54,121,1100", "5100:TAP:390,121,200",
            "6500:ENTER",  # Wi-Fi for Alexander the Great
            "7600:DOWN", "8100:ENTER", "8600:ENTER", "9700:ENTER",  # Button lookup, 404
            "10800:HOME",  # Close local definition, restore the previous article
            "11400:TAP:54,121,800", "12800:HOME",  # Cancel the next Wi-Fi prompt
            "13400:UP", "13900:TAP:54,121,800", "15500:ENTER",  # Indus has no StarDict entry
            "16600:HOME", "17200:QUIT",
        ]
        log = run(program, sd, actions, {"shortHomePress": 1, "dictionaryName": "Test"})
        lookup = ["DictionaryWordSelect", "DictionaryDefinition"]
        online = ["DictionaryWordSelect", "WifiSelection"]
        check_screens(log, ["Boot", "EpubReader", *lookup, "Wikipedia", "WifiSelection",
                            *online, *online, *lookup, *online, *online, "EpubReader"])
        requested = (sd / "requests.txt").read_text().splitlines()
        assert requested == [f"https://en.wikipedia.org/w/rest.php/v1/page/{title}/html"
                             for title in ("Alexander", "Alexander_the_Great", "Persia", "Indus")], requested
        assert log.count("[WIKI] Downloaded") == 3, log
        assert not list((sd / ".crosspoint").glob("article.*.tmp"))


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
        check_lookup(binary, entry_type, multiple=True)
        print(f"Dictionary preference, case variants and fallback passed ({entry_type})")
    check_online_lookup(binary)
    print("Online phrase lookup, offline fallback and cancellation passed")
