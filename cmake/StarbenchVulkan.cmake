# SPDX-License-Identifier: GPL-3.0-or-later

# Dependencies of the Vulkan implementation of the GPU backend (engine/src/gpu/vulkan). Included
# from engine/CMakeLists.txt when STARBENCH_WITH_VULKAN is ON; defines the INTERFACE target
# starbench_vulkan_dependencies with
# - the Vulkan headers (StarbenchVulkanHeaders.cmake),
# - volk, which loads the Vulkan loader when the program runs (StarbenchVolk.cmake),
# - glslang, which compiles GLSL compute shaders to SPIR-V (StarbenchGlslang.cmake).
# Each is used when it is installed in a suitable version and is otherwise fetched in a pinned
# release; the options STARBENCH_FETCH_VULKAN_HEADERS, STARBENCH_FETCH_VOLK and
# STARBENCH_FETCH_GLSLANG force the fetch.

include_guard(GLOBAL)

include(StarbenchVulkanHeaders)
include(StarbenchVolk)
include(StarbenchGlslang)

add_library(starbench_vulkan_dependencies INTERFACE)
target_link_libraries(starbench_vulkan_dependencies INTERFACE
    starbench_vulkan_headers starbench_volk starbench_glslang)
