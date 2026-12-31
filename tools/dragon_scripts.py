"""Shared DOS event record formats and read-only-by-default repair CLI."""
from argparse import ArgumentParser
from pathlib import Path
from struct import Struct


class UnknownScripts(ValueError):
    """The event data does not match this edition of Dragon."""


OFFSET = Struct("<I")
WRITE = Struct("<14h")  # Opcode 3 and its thirteen operands.


def repair_parser(description: str, backup_kind: str) -> ArgumentParser:
    parser = ArgumentParser(description=description)
    parser.add_argument("game", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--dry-run", action="store_true", help="Check only, without writing any files (default)")
    mode.add_argument("--backup", type=Path, metavar=backup_kind.upper(),
                      help=f"Apply changes and save originals in a new {backup_kind} outside the game")
    return parser
