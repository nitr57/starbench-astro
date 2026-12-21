// SPDX-License-Identifier: GPL-3.0-or-later

// The prelude of every tile kernel (see engine/src/gpu/tiled_kernel.h), inserted after the
// #version line. STARBENCH_TILE_HEADER is the start of the kernel's push constant block, followed
// by the kernel's own parameters:
//
//     layout(push_constant) uniform Parameters { STARBENCH_TILE_HEADER float gain; } p;
//
// The members match detail::TileHeader in tiled_kernel.h:
// - tile_width, tile_height, tile_channels: size of the padded tile in the input buffer;
// - tile_x, tile_y: position of the padded tile in the image;
// - core_x, core_y: position of the core in the padded tile;
// - core_width, core_height: size of the core, which is the size of the output tile;
// - image_width, image_height: size of the image;
// - dispatch_x, dispatch_y, dispatch_channel: the core pixel (in a pass before the last: the
//   padded tile's pixel) and channel of the invocation with gl_GlobalInvocationID (0, 0, 0) in
//   this run;
// - pass: the number of the pass, from 0, for kernels that run in several passes over a tile.
#define STARBENCH_TILE_HEADER \
    uint tile_width; \
    uint tile_height; \
    uint tile_channels; \
    uint tile_x; \
    uint tile_y; \
    uint core_x; \
    uint core_y; \
    uint core_width; \
    uint core_height; \
    uint image_width; \
    uint image_height; \
    uint dispatch_x; \
    uint dispatch_y; \
    uint dispatch_channel; \
    uint pass;
