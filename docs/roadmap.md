<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Roadmap

What is planned, and what the documentation names as possible next steps. The section Planned holds
the plans; the later ones say what a step would need, without saying that it will be taken. No
entry has a date, and none is a promise.

## Planned

An open interface for ONNX models is planned. None of it is built yet; the list says how it is meant
to be.

### AI inference

- One ONNX Runtime core with the CPU provider is always present.
- Vendor-specific providers are optional downloads and run in the inference helper process.
- Starbench loads any ONNX model that comes with a small description file stating input format, tile
  size and licence. The model's licence is shown to the user.
- No third-party model and no vendor runtime is bundled.

## Tasks in the MCP server

The Model Context Protocol has an extension for long requests, `io.modelcontextprotocol/tasks`
(see [MCP server](developer/mcp-server.md)). Offering the extension would take: its announcement in
`server/discover`, a `CreateTaskResult` for a client that declares the extension in its request's
`_meta`, the methods `tasks/get` and `tasks/cancel` in the protocol core, and a store of tasks by id
beside the kept answers, whose results the core would give out; the session revisions would need
the older form besides.

## Geometric transforms on the GPU

A GPU path would need a gather kernel reading the whole source image (or a tile of its footprint
computed per output tile on the CPU) with the precomputed taps of each row and column, and a
tolerance analysis for the kernel sums. The method is on
[Geometric transforms](methods/geometric-transforms.md).

## Computed dispersion for channel alignment

The dispersion's own direction and size could be computed from the time, the place and the object
instead of measured, but would then miss the lateral colour and need the observing site; the
per-channel shifts are measured where the stars are. The method is on
[Channel alignment](methods/channel-alignment.md).

## A sky background for Match Fields

The catalogue gives gains only: a sky background from star catalogues is not possible (they hold
the light of the stars, not the surface brightness between them; that would need a survey image of
the sky, as a gradient reference does, which is not built here). See
[Match Fields](processes/field_match.md).

## Halo shapes kept per optical setup

Shapes are not kept per optical setup: that would need a store of shapes keyed by the instrument, a
way to tell when it applies (focal length, aperture, filter) and a measured spread of the shape
between nights. See [Halo Removal](processes/halo_removal.md).

## Further uses of the flux calibration

Match Fields could start each field's gain from the ratio of two images' factors (a `FieldAnchor`
from the logarithm of that ratio, with the zero points' errors), so that fields no overlap ties
share one scale without asking the catalogue again. Linear Fit and integration could normalise
frames by the ratio of their factors, which also takes out transparency, instead of fitting levels.
See [Flux Calibration](processes/flux_calibration.md).
