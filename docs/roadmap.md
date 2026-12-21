<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Roadmap

This page holds text moved from the former documentation and is not rewritten yet.

## Planned

<!-- MOVED FROM README.md 60-62 segment 2 -->

An open interface for ONNX models is planned.

## Planned: AI inference

<!-- MOVED FROM docs/architecture.md 10949-10955 -->

### AI inference

- One ONNX Runtime core with the CPU provider is always present.
- Vendor-specific providers are optional downloads and run in the inference helper process.
- Starbench loads any ONNX model that comes with a small description file stating input format, tile
  size and licence. The model's licence is shown to the user.
- No third-party model and no vendor runtime is bundled.

## MCP server

<!-- MOVED FROM docs/architecture.md 15047-15052 segment 2 -->

Offering the extension would take: its
announcement in `server/discover`, a `CreateTaskResult` for a client that declares the extension
in its request's `_meta`, the methods `tasks/get` and `tasks/cancel` in the protocol core, and a
store of tasks by id beside the kept answers, whose results the core would give out; the session
revisions would need the older form besides.
