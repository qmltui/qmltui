# Security Policy

## Supported Versions

Security fixes are applied to the latest `0.7.x` release series on `main`.

| Version | Supported |
| :--- | :--- |
| `0.7.x` | Yes |
| `< 0.7.0` | No |

## Scope

Security-relevant areas in QmlTui include:

- **Terminal input and escape-sequence decoding (`InputDecoder`)**: Parsing untrusted VT, CSI, OSC, DCS, and APC byte streams without out-of-bounds access or unbounded memory growth.
- **Terminal resource and control-sequence queues (`TerminalEngine`)**: Enforcing bounded per-frame control-sequence (`32 MiB`) and scrollback (`1 MiB` default) budgets and OSC 52 / OSC 11 framing.
- **Headless scenario execution (`qmltui::Runner`)**: Local artifact path containment (including symlink resolution) within `--artifacts`.

Official add-on repositories (such as [`qmltui/image`](https://github.com/qmltui/image) and [`qmltui/ptyview`](https://github.com/qmltui/ptyview)) handle their own security policies and advisories in their respective repositories.

## Reporting a Vulnerability

Please **do not** open a public GitHub issue for suspected security vulnerabilities.

Instead, report vulnerabilities privately through [GitHub Private Vulnerability Reporting](https://github.com/qmltui/qmltui/security/advisories/new) on `qmltui/qmltui`, including:

1. Affected QmlTui commit or version, OS, Qt 6 version, and terminal emulator.
2. A minimal QML/C++ reproduction or raw byte input sequence.
3. Expected vs. observed impact.

You can expect an initial acknowledgment within 7 days and coordinated disclosure once a fix is available.
