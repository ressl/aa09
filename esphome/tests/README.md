# AA09 regression tests

See [the local commands](../../CONTRIBUTING.md#local-checks). The C++17 suite includes the production parser and hub with a fake clock, ESPHome entities and bus worker. The Python tests exercise the real ESPHome configuration validators.

## Checks that require isolated hardware

Use a simulated controller on an isolated bus. Host tests do not exercise ESP-IDF, the physical pull-ups, GPIO interrupts or the I2C0 FIFO.

- When the normal queue fills, verify that stop requests take priority and older queued ON requests cannot follow a stop.
- If ISR registration fails, check that setup reports failure unless another receiver is operational.
- If SCL remains low during STOP, a failed frame must not count as sent. Confirm one-shot commands are not replayed.
- Verify passive mode produces neither START nor ACK. After leaving bench mode, missing acknowledgments should interrupt even queued jobs.
- Feed two frames into a single receive buffer. Confirm truncated or overflowing second frames invalidate the entire sample.
- Interrupt a grouped update and verify that remaining writes in the group stop. Check readback mismatch reporting and single-register fallback for missing holiday batch replies.
