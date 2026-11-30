#!/usr/bin/env python3
"""Refresh pristine SQLite sources and generated build inputs at a pinned commit.

Normal CMake builds use the checked-in output and need neither Python nor Tcl.
This maintainer tool needs Python 3 and a GNU-compatible C compiler. It uses
tclsh when available, or the Tcl interpreter distributed with Python/tkinter.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request


REVISION = "891eb44d4dfe8c1afc304d6bf0c17fe7376fd8c1"
GENERATED_FILES = (
    "sqlite3.h", "parse.c", "parse.h", "opcodes.c", "opcodes.h",
    "keywordhash.h", "pragma.h", "ctime.c",
)


def run_tcl_worker(script, arguments):
    # Tcl(), unlike Tk(), does not create a window or need a display server.
    import tkinter

    interpreter = tkinter.Tcl()
    interpreter.call("set", "argv", tuple(arguments))
    interpreter.call("set", "argc", len(arguments))
    interpreter.call("set", "argv0", str(script))
    try:
        interpreter.call("source", str(script))
    except tkinter.TclError:
        print(interpreter.call("set", "errorInfo"), file=sys.stderr)
        return 1
    return 0


def run_tcl(script, arguments, work, tclsh, output=None, input_file=None):
    command = ([tclsh, str(script)] if tclsh else
               [sys.executable, str(Path(__file__).resolve()), "--run-tcl", str(script)])
    # Upstream Tcl scripts use subst on constructed paths. Forward slashes
    # prevent Windows backslashes from being interpreted as Tcl escapes.
    command.extend(argument.as_posix() if isinstance(argument, Path) else str(argument)
                   for argument in arguments)
    with open(output, "wb") if output else open(os.devnull, "wb") as result:
        if input_file:
            with open(input_file, "rb") as source:
                subprocess.run(command, cwd=work, stdin=source,
                               stdout=result if output else None, check=True)
        else:
            subprocess.run(command, cwd=work,
                           stdout=result if output else None, check=True)


def extract_archive(archive, destination):
    with tarfile.open(archive, "r:gz") as source:
        root = destination.resolve()
        for member in source.getmembers():
            target = (root / member.name).resolve()
            if not target.is_relative_to(root) or member.issym() or member.islnk():
                raise RuntimeError("Unsafe path in SQLite source archive")
        source.extractall(destination)
    directories = list(destination.iterdir())
    if len(directories) != 1 or not directories[0].is_dir():
        raise RuntimeError("Unexpected SQLite source archive layout")
    return directories[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--revision", default=REVISION, help="full SQLite Git commit hash")
    parser.add_argument("--cc", default="cc", help="GNU-compatible C compiler executable")
    parser.add_argument("--tclsh", default=None, help="Tcl interpreter executable (optional)")
    arguments = parser.parse_args()
    if not re.fullmatch(r"[0-9a-f]{40}", arguments.revision):
        parser.error("--revision must be a complete lowercase 40-character Git commit hash")
    compiler = shutil.which(arguments.cc)
    if not compiler:
        parser.error("C compiler not found: " + arguments.cc)
    # MinGW's compiler helpers and runtime DLLs may be next to the compiler.
    os.environ["PATH"] = str(Path(compiler).parent) + os.pathsep + os.environ.get("PATH", "")
    tclsh = arguments.tclsh or shutil.which("tclsh")
    if not tclsh:
        try:
            import tkinter
            tkinter.Tcl()
        except Exception as error:
            parser.error("Install tclsh or Python with tkinter/Tcl: " + str(error))

    project = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix="xxsql-sqlite-") as temporary:
        temporary = Path(temporary)
        archive = temporary / "sqlite.tar.gz"
        url = "https://codeload.github.com/sqlite/sqlite/tar.gz/" + arguments.revision
        print("Downloading SQLite " + arguments.revision, flush=True)
        urllib.request.urlretrieve(url, archive)
        source = extract_archive(archive, temporary / "upstream")
        work = temporary / "generated"
        work.mkdir()
        suffix = ".exe" if os.name == "nt" else ""
        for name in ("lemon", "mkkeywordhash", "mksourceid"):
            subprocess.run([compiler, "-O2", str(source / "tool" / (name + ".c")),
                            "-o", str(work / (name + suffix))], check=True)
        shutil.copyfile(source / "src" / "parse.y", work / "parse.y")
        shutil.copyfile(source / "tool" / "lempar.c", work / "lempar.c")
        subprocess.run([str(work / ("lemon" + suffix)), "-S", "parse.y"], cwd=work, check=True)
        with open(work / "keywordhash.h", "wb") as result:
            subprocess.run([str(work / ("mkkeywordhash" + suffix))], cwd=work,
                           stdout=result, check=True)
        with open(work / "opcode-input", "wb") as result:
            result.write((work / "parse.h").read_bytes())
            result.write((source / "src" / "vdbe.c").read_bytes())
        run_tcl(source / "tool" / "mkopcodeh.tcl", [], work, tclsh,
                work / "opcodes.h", work / "opcode-input")
        run_tcl(source / "tool" / "mkopcodec.tcl", [work / "opcodes.h"], work, tclsh,
                work / "opcodes.c")
        run_tcl(source / "tool" / "mkpragmatab.tcl", [work / "pragma.h"], work, tclsh)
        run_tcl(source / "tool" / "mkctimec.tcl", [work / "ctime.c"], work, tclsh)
        run_tcl(source / "tool" / "mksqlite3h.tcl",
                [source, "-o", work / "sqlite3.h"], work, tclsh)

        # Nothing is replaced until every upstream generator has succeeded.
        source_destination = project / "src" / "sqlite"
        generated_destination = project / "generated" / "sqlite"
        source_destination.mkdir(parents=True, exist_ok=True)
        generated_destination.mkdir(parents=True, exist_ok=True)
        upstream_names = {item.name for item in (source / "src").iterdir()}
        stale = [item for item in source_destination.iterdir() if item.name not in upstream_names]
        if stale:
            raise RuntimeError("Unexpected local files in src/sqlite: " +
                               ", ".join(item.name for item in stale))
        for item in (source / "src").iterdir():
            if not item.is_file():
                raise RuntimeError("Unexpected directory in upstream src: " + item.name)
            shutil.copyfile(item, source_destination / item.name)
        for name in GENERATED_FILES:
            shutil.copyfile(work / name, generated_destination / name)
        provenance = {
            "repository": "https://github.com/sqlite/sqlite",
            "revision": arguments.revision,
            "version": (source / "VERSION").read_text().strip(),
            "source_files": {
                item.name: hashlib.sha256(item.read_bytes()).hexdigest()
                for item in sorted(source_destination.iterdir())
            },
            "generated_files": {
                name: hashlib.sha256((generated_destination / name).read_bytes()).hexdigest()
                for name in GENERATED_FILES
            },
        }
        (project / "SQLITE_UPSTREAM.json").write_text(
            json.dumps(provenance, indent=2) + "\n", encoding="utf-8")
        print("Vendored SQLite " + provenance["version"] + ": " +
              str(len(upstream_names)) + " pristine source files and " +
              str(len(GENERATED_FILES)) + " generated files.")


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--run-tcl":
        sys.exit(run_tcl_worker(sys.argv[2], sys.argv[3:]))
    main()
