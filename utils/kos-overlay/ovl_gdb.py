"""Source once in SH GDB after opening the resident ELF."""
import hashlib
import json
from pathlib import Path

import gdb


_members = {}
_active = {}


def _ovl_switch(base, digest, loaded):
    previous = _active.get(base)
    if previous:
        gdb.execute('remove-symbol-file "' + previous + '"', to_string=True)
        del _active[base]
    if loaded:
        path = _members.get((base, digest))
        if path:
            # Members are already linked at their execution addresses.
            gdb.execute('add-symbol-file "' + path + '" -o 0', to_string=True)
            _active[base] = path


def _ovl_event():
    def arg(reg):
        return int(gdb.parse_and_eval(reg)) & 0xffffffff

    digest = bytes(gdb.selected_inferior().read_memory(arg("$r5"), 32)).hex()
    _ovl_switch(arg("$r4"), digest, arg("$r6"))


class RegisterOverlay(gdb.Command):
    """ovl-register ELF MANIFEST — register one fixed-linked member."""

    def __init__(self):
        super().__init__("ovl-register", gdb.COMMAND_FILES, gdb.COMPLETE_FILENAME)

    def invoke(self, args, from_tty):
        paths = gdb.string_to_argv(args)
        if len(paths) != 2:
            raise gdb.GdbError("Usage: ovl-register ELF MANIFEST")
        elf, manifest = (Path(p).expanduser().resolve() for p in paths)
        path = str(elf)
        if any(c in path for c in '\\"\r\n'):
            raise gdb.GdbError("Unsupported path character")
        data = json.loads(manifest.read_text())
        if (data.get("schema") != "kos-overlay-package" or
                data.get("elf_sha256") != hashlib.sha256(elf.read_bytes()).hexdigest()):
            raise gdb.GdbError("Member ELF does not match manifest")
        digest = bytes.fromhex(data["package_sha256"])
        if len(digest) != 32:
            raise gdb.GdbError("Bad package identity")
        _members[data["execution_base"], digest.hex()] = path


RegisterOverlay()
_ovl_break = gdb.Breakpoint("*ovl_debug_event", internal=True)
_ovl_break.commands = "silent\npython _ovl_event()\ncontinue"
