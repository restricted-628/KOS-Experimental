# Kosh, Conio and KUI

Read root `AGENTS.md` and `notes.md` D15 first. Owning lane:
**Kosh addon**, including Conio integration.

## Addon boundaries

Build the console effort around Kosh as an addon. The owner explicitly
anticipates substantial Kosh and Conio modifications; an unchanged wrapper is
not a requirement. Preserve licenses, attribution and source history. Feature
parity does not by itself require proprietary ABI/binary compatibility, a new
mandatory desktop, or changes to kernel startup defaults.

Track supported commands, input events, rendering and shutdown against concrete application use cases. Record missing behavior separately from verified interfaces.

## Entry points and evidence

- `examples/dreamcast/conio/kosh`: current Kosh/Conio consumer and lifecycle.
- Other `examples/dreamcast/conio` consumers: compatibility and packaging leads.
- `addons/libkosh` and `addons/libconio`: editable in-tree source imports.
  Their READMEs pin upstream provenance and local build differences. Public
  headers route through `addons/include/kosh` and `addons/include/conio`.
  Existing Kosh depends on Conio; do not accidentally audit/link a different
  installed kos-ports copy. The owner chose direct sources, not submodules.
- Keep private reference material outside the fork. Use synthetic fixtures and the included applications in published examples.

## Interactive paths

- [KOSH](../../addons/libkosh/README.md) owns command contexts and the
  dropdown. Conio owns the editor, optional output routing, shared canvas
  and atlas render-ticket lifetime.
- [KUI](../../addons/libKUI/README.md) owns window order, input
  capture and widgets. See `addons/include/dc/kui.h`. The optional dialog
  and inspector helpers use caller storage. Keep borrowed texture bindings
  valid through scene completion. Inspectors sample existing subsystems. Keep KUI and KOSH
  independently linkable with Conio. Only the optional `dc/kui_kosh.h`
  includes both interfaces.
- [Timeline](../../addons/libKUI/README.md#timeline) reads a caller-owned
  kernel trace. Check both `gmake KOS_TRACE=1` and the default build when
  changing the scheduler or ASIC probes. Device commands are separately
  registered through [KOSH debug](../../addons/libkosh/include/debug.h).
- [Signal Lab](../../examples/dreamcast/conio/desktop/) owns input routing,
  the command bindings, scene/list boundaries and tracked finish.
- Run `gmake -C tests/console-ui-test test` for host checks. Rebuild the
  affected addons and standalone examples before target tests. Verify
  key translation, held-button handoff, modal capture and resource retirement
  separately from a successful link. Coordinate PVR and Maple changes with
  those owners. Do not introduce a second frame owner or input worker.
