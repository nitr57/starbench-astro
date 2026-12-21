// SPDX-License-Identifier: GPL-3.0-or-later

// The Vulkan side of the GPU backend that comes before a device is opened: loading the Vulkan
// loader, checking results, Vulkan instances with optional validation, and the physical devices.
//
// Every Vulkan function is called through function pointers that volk loads. Global functions
// (instance creation, layer and extension queries) use volk's global pointers. Each instance and
// each device has its own table (VolkInstanceTable, VolkDeviceTable), because function pointers
// obtained for one instance or device are only valid for it (Vulkan specification, "Command
// Function Pointers"), and several devices of different instances may be open at the same time.

#pragma once

#include <starbench/gpu.h>

#include <volk.h>

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail::vulkan {

/// A Vulkan version number as VK_MAKE_API_VERSION builds it with variant 0.
[[nodiscard]] constexpr std::uint32_t make_version(std::uint32_t major, std::uint32_t minor,
                                                   std::uint32_t patch = 0) noexcept {
    return (major << 22U) | (minor << 12U) | patch;
}

/// The lowest Vulkan version a device must support, and the loader too.
inline constexpr std::uint32_t minimum_api_version = make_version(1, 2);

/// The version the instance is created for: the newest version whose additions the backend uses
/// when a device supports it (the largest buffer size of Vulkan 1.3).
inline constexpr std::uint32_t requested_api_version = make_version(1, 3);

/// A version as text, such as "1.4.335".
[[nodiscard]] std::string version_text(std::uint32_t version);

/// Loads the Vulkan loader the first time it is called and returns the outcome of that first
/// call: an empty string if the loader is usable, otherwise the problem as a sentence for the user.
/// Thread-safe.
[[nodiscard]] std::string load_loader();

/// The name of a result code, such as "VK_ERROR_OUT_OF_DEVICE_MEMORY".
[[nodiscard]] std::string result_name(VkResult result);

/// Throws GpuError unless result is VK_SUCCESS. The message is "<owner>: <operation> failed
/// (<result name>)"; for VK_ERROR_DEVICE_LOST it explains that the device stopped working, and
/// for VK_ERROR_OUT_OF_DEVICE_MEMORY it is a GpuMemoryError that says so.
void check(VkResult result, std::string_view operation, std::string_view owner);

/// Validation messages of one device. Thread-safe; the handler is called while the log is
/// locked, so calls never overlap.
class MessageLog {
  public:
    explicit MessageLog(std::function<void(const std::string&)> handler);

    void add(std::string message);
    [[nodiscard]] std::vector<std::string> messages() const;

  private:
    mutable std::mutex mutex_;
    std::vector<std::string> messages_;
    std::function<void(const std::string&)> handler_;
};

/// A Vulkan instance, with the validation layer if asked for and installed.
class Instance {
  public:
    /// Creates the instance. With validation other than off, enables the Khronos validation layer
    /// with synchronisation validation if it is installed, and records its messages in log, which
    /// must then outlive the instance. Throws GpuError if Vulkan cannot be used or validation is
    /// required but not available.
    Instance(GpuValidation validation, MessageLog* log);
    ~Instance();
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    Instance(Instance&&) = delete;
    Instance& operator=(Instance&&) = delete;

    [[nodiscard]] VkInstance handle() const noexcept { return instance_; }
    [[nodiscard]] const VolkInstanceTable& functions() const noexcept { return functions_; }
    [[nodiscard]] bool validation_enabled() const noexcept { return validation_; }

    /// Loads the functions of a device created from this instance into table.
    void load_device_functions(VkDevice device, VolkDeviceTable& table) const;

  private:
    VkInstance instance_ = VK_NULL_HANDLE;
    VolkInstanceTable functions_{};
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    bool validation_ = false;
};

/// A physical device and what the backend needs to know about it.
struct PhysicalDevice {
    VkPhysicalDevice handle = VK_NULL_HANDLE;
    /// For a usable device, info.index is its position among the usable devices.
    GpuDeviceInfo info;
    /// Why the device does not meet the requirements; empty for a usable device.
    std::string unusable_reason;
    /// The queue family used for transfers and computation.
    std::uint32_t queue_family = 0;
    VkPhysicalDeviceLimits limits{};
    VkPhysicalDeviceMemoryProperties memory{};
    /// Whether the driver reports what is free on each heap (VK_EXT_memory_budget).
    bool memory_budget = false;
    /// The device and its driver, as the identifiers and the driver's version tell them apart
    /// from every other (deviceUUID, driverUUID, driverVersion, driverInfo), for what is kept
    /// about a device for the rest of the process.
    std::string identity;
};

/// The features structure of VK_KHR_shader_fma, and its structure type, also with Vulkan headers
/// older than the extension.
#ifdef VK_KHR_shader_fma
using ShaderFmaFeatures = VkPhysicalDeviceShaderFmaFeaturesKHR;
inline constexpr VkStructureType shader_fma_features_type =
    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FMA_FEATURES_KHR;
#else
struct ShaderFmaFeatures {
    VkStructureType sType;
    void* pNext;
    VkBool32 shaderFmaFloat16;
    VkBool32 shaderFmaFloat32;
    VkBool32 shaderFmaFloat64;
};
inline constexpr auto shader_fma_features_type = static_cast<VkStructureType>(1000579000);
#endif
inline constexpr const char* shader_fma_extension = "VK_KHR_shader_fma";

/// The extension by which the driver reports what is free on each memory heap.
inline constexpr const char* memory_budget_extension = "VK_EXT_memory_budget";

/// The physical devices of an instance, usable or not, in the order the loader reports them.
[[nodiscard]] std::vector<PhysicalDevice> physical_devices(const Instance& instance);

} // namespace starbench::detail::vulkan
