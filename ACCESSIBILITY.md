# Accessibility

Use the [native dashboard](homeassistant/dashboard.yaml) if you prefer Home Assistant's built-in cards. The [entity list](docs/entities.md) and [pin table](hardware/README.md#connector-orientation) give text equivalents for many details in the screen and board images. An empty value or dash represents unavailable data, never a measured zero.

The AA09 summary card uses native buttons with visible focus indicators. Tab moves between available readings. Enter or Space opens Home Assistant details. The text names each state in addition to its colored indicator. A status message explains a missing controller link. Labels adapt to English and German. The plugin tests cover keyboard activation, three viewport widths, both theme fixtures and missing data. They do not establish screen-reader or WCAG conformance.

## Report a barrier

[Open an accessibility issue](https://github.com/ressl/aa09/issues/new?template=accessibility.yml) or email [Robert Ressl](mailto:rr@ressl.ch). Describe the task and where you got stuck. Screenshots and personal information are optional. Please redact device or network identifiers.
