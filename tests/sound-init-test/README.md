# Firmware startup readiness

Run `gmake -C tests/sound-init-test test sanitize` from the repository root.
The fixture compiles the production startup, queue geometry and timeout
functions. It models scheduling, MMIO, the allocator, status transport and
shutdown. It checks that a busy allocator prevents startup and that each
admitted attempt releases ownership.

Cases include delayed publication of either queue, a queue that never
becomes ready, malformed headers and timeouts before query admission.
After the initial 10 ms scheduling delay, the queues and one status query
share 200 ms. The query itself is capped at 100 ms. The test includes queue
publication after 114 ms and a query with just 1 ms left. It checks that
cleanup preserves the error and rejects a retry after an admitted query returns
`ENODEV`. ARM boot timing requires a separate target measurement.
