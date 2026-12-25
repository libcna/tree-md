#!/usr/bin/env python3
"""Writes a database of Tree MD of format 7 anew in format 6, with everything that is in it.

Format 7 was never released. Only versions between 0.5.0 and 0.5.1 that were built from the sources have made it; it gave
wanted notes and kept searches a UUID, and nothing else. This program takes these two columns away in a copy.

usage: tools/format_7_to_6.py <vault>/tree-md.sqlite3 <new file>

Close Tree MD first; it cannot open the vault while this runs. The database is only read. The new file must not be there yet,
nor one of its name with -wal, -shm or -journal at the end. Then, by hand: move tree-md.sqlite3 out of the vault, and also
tree-md.sqlite3-wal, -shm and -journal if they are there, or their old content would get into the new database. Keep them, and
put the new file into the vault as tree-md.sqlite3. The attachments stay where they are.
"""
import contextlib
import filecmp
import os
import pathlib
import shutil
import sqlite3
import sys
import tempfile

APPLICATION = 1416777060  # "TrMd", see Store::APPLICATION
COLUMNS = {"wanted_note": "wanted_note_uuid", "saved_search": "saved_search_uuid"}  # and the index of each


def contents(database, without_uuid):
    """All rows of all tables, but for the columns that go."""
    result = {}
    tables = [row[0] for row in database.execute("SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%' ORDER BY name")]
    for table in tables:
        names = [row[1] for row in database.execute(f'PRAGMA table_info("{table}")')]
        if without_uuid and table in COLUMNS:
            names.remove("uuid")
        columns = ", ".join(f'"{name}"' for name in names)
        result[table] = sorted(repr(row) for row in database.execute(f'SELECT {columns} FROM "{table}"'))
    return result


def one(database, sql):
    return database.execute(sql).fetchone()[0]


def convert(source, target):
    if not source.is_file():
        raise SystemExit(f"{source} is not there.")
    refuse_if_there(target)
    with held(source.parent / "tree-md.lock"):
        convert_held(source, target)


def refuse_if_there(target):
    """Also what SQLite keeps beside a database: it would take the log of an old one for that of the new one and write it in."""
    for end in ("", "-wal", "-shm", "-journal"):
        if os.path.lexists(there := target.with_name(target.name + end)):
            raise SystemExit(f"{there} is there already. Choose another new file. Nothing was written.")


@contextlib.contextmanager
def held(lock):
    """Keeps Tree MD from opening the vault, as its own lock does, until the copy is whole."""
    try:
        file = open(lock, "a")  # Tree MD makes it, too, and leaves it there
    except PermissionError:
        raise SystemExit("The vault is open in Tree MD, or its directory cannot be written. Nothing was written.")
    with file:
        if sys.platform != "win32":  # there Tree MD cannot open the file as long as it is open here
            import fcntl
            try:
                fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                raise SystemExit("The vault is open in Tree MD. Close it first.")
        yield


def copy_whole(source, copy):
    """Copies the database and its logs. They belong together, so nothing may have changed one of them meanwhile."""
    files = [(source.with_name(source.name + end), copy.with_name(copy.name + end)) for end in ("", "-wal", "-journal")]
    for of, to in files:
        if of.exists():
            shutil.copyfile(of, to)
    if any(of.exists() != to.exists() or (of.exists() and not filecmp.cmp(of, to, shallow=False)) for of, to in files):
        raise SystemExit("Another program has changed the database meanwhile. Close it and try again. Nothing was written.")


def put(copy, target):
    """Gives the finished copy its name, all at once, and never the place of a file that somebody made meanwhile."""
    refuse_if_there(target)
    try:
        if sys.platform == "win32":
            copy.rename(target)  # refuses there what exists; elsewhere it would replace it
        else:
            os.link(copy, target)
    except FileExistsError:
        raise SystemExit(f"{target} has been made by another program meanwhile. It was left as it is.")
    except OSError as error:
        raise SystemExit(f"{target} cannot be made there ({error.strerror}). Choose a file on another disk.")


def convert_held(source, target):
    # SQLite would write beside a database that it opens, so it gets a copy, with the changes that are still in the log.
    with tempfile.TemporaryDirectory(dir=target.parent, prefix="format-7-to-6-") as directory:
        copy = pathlib.Path(directory) / "copy.sqlite3"
        copy_whole(source, copy)
        database = sqlite3.connect(copy, isolation_level=None)
        if one(database, "PRAGMA application_id") != APPLICATION or one(database, "PRAGMA user_version") != 7:
            raise SystemExit(f"{source} is not a database of Tree MD of format 7. Nothing was written.")
        before = contents(database, True)
        database.execute("BEGIN IMMEDIATE")
        for table, index in COLUMNS.items():
            database.execute(f"DROP INDEX {index}")
            database.execute(f"ALTER TABLE {table} DROP COLUMN uuid")
        database.execute("PRAGMA user_version = 6")
        database.execute("COMMIT")
        if contents(database, False) != before or one(database, "PRAGMA integrity_check") != "ok" or database.execute("PRAGMA foreign_key_check").fetchone():
            raise SystemExit("The copy is not the same as the database. Nothing was written.")
        database.execute("PRAGMA journal_mode = DELETE")  # all in one file
        database.close()
        put(copy, target)
    print(f"{target} has format 6, with {len(before['note'])} notes, {len(before['wanted_note'])} wanted notes and {len(before['saved_search'])} kept searches. "
          f"{source} is as it was.")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    if sqlite3.sqlite_version_info < (3, 35):
        raise SystemExit("This needs SQLite 3.35 or later.")
    convert(pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]).absolute())
