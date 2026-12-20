# Firmware startup readiness

Run `gmake -C tests/sound-init-test test sanitize` from the repository root.
The fixture compiles the production startup, queue geometry and timeout
functions. It models scheduling, MMIO, the allocator, status transport and
shutdown. It checks that a busy allocator prevents startup and that each
admitted attempt releases ownership.

Cases include delayed publication of either queue, a queue that never
becomes ready, malformed headers and timeouts before query admission.
The test checks the budget left for a single query, preserves the original
error during cleanup and rejects a retry after an admitted query returns
`ENODEV`. ARM boot timing requires a separate target measurement.
