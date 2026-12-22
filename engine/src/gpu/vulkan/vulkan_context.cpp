// SPDX-License-Identifier: GPL-3.0-or-later

#include "gpu/vulkan/vulkan_context.h"

#include "gpu/gpu_common.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <limits>
#include <utility>

namespace starbench::detail::vulkan {

namespace {

constexpr const char* validation_layer = "VK_LAYER_KHRONOS_validation";

#if defined(_WIN32)
constexpr std::string_view loader_file = "vulkan-1.dll";
#elif defined(__APPLE__)
constexpr std::string_view loader_file = "libvulkan.dylib";
#else
constexpr std::string_view loader_file = "libvulkan.so.1";
#endif

/// volk writes a global function pointer while it fills an instance table (see
/// Instance::load_device_functions), so table loading is serialised.
std::mutex& function_loading_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<VkLayerProperties> instance_layers() {
    for (;;) {
        std::uint32_t count = 0;
        check(vkEnumerateInstanceLayerProperties(&count, nullptr),
              "vkEnumerateInstanceLayerProperties", "Vulkan");
        std::vector<VkLayerProperties> layers(count);
        const VkResult result = vkEnumerateInstanceLayerProperties(&count, layers.data());
        if (result != VK_INCOMPLETE) {
            check(result, "vkEnumerateInstanceLayerProperties", "Vulkan");
            layers.resize(count);
            return layers;
        }
    }
}

/// The instance extensions of a layer, or of the loader and drivers if layer is null.
std::vector<std::string> instance_extensions(const char* layer) {
    for (;;) {
        std::uint32_t count = 0;
        check(vkEnumerateInstanceExtensionProperties(layer, &count, nullptr),
              "vkEnumerateInstanceExtensionProperties", "Vulkan");
        std::vector<VkExtensionProperties> properties(count);
        const VkResult result =
            vkEnumerateInstanceExtensionProperties(layer, &count, properties.data());
        if (result != VK_INCOMPLETE) {
            check(result, "vkEnumerateInstanceExtensionProperties", "Vulkan");
            std::vector<std::string> names;
            for (std::uint32_t i = 0; i < count; ++i) {
                names.emplace_back(properties[i].extensionName);
            }
            return names;
        }
    }
}

bool contains(const std::vector<std::string>& names, std::string_view name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

/// Receives the messages of the validation layer. It is called by the layer, from whatever thread
/// made the Vulkan call, so it must not throw.
VKAPI_ATTR VkBool32 VKAPI_CALL receive_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                               VkDebugUtilsMessageTypeFlagsEXT /*types*/,
                                               const VkDebugUtilsMessengerCallbackDataEXT* data,
                                               void* user_data) {
    try {
        std::string message = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0
                                  ? "error: "
                                  : "warning: ";
        message += data != nullptr && data->pMessage != nullptr ? data->pMessage : "(no text)";
        static_cast<MessageLog*>(user_data)->add(std::move(message));
    } catch (...) {
        // A message that cannot be recorded (no memory, a handler that throws) is lost.
    }
    // VK_FALSE: the Vulkan call that caused the message goes ahead (specification, "Debug
    // Messengers").
    return VK_FALSE;
}

VkDebugUtilsMessengerCreateInfoEXT messenger_info(MessageLog* log) {
    VkDebugUtilsMessengerCreateInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    info.pfnUserCallback = &receive_message;
    info.pUserData = log;
    return info;
}

GpuDeviceKind device_kind(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return GpuDeviceKind::discrete;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return GpuDeviceKind::integrated;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return GpuDeviceKind::virtual_gpu;
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        return GpuDeviceKind::software;
    default:
        return GpuDeviceKind::other;
    }
}

/// The driver version from the version number, for drivers that do not describe it as text.
/// NVIDIA packs it as 10.8.8.6 bits; everyone else follows the Vulkan version layout.
std::string driver_version_text(std::uint32_t vendor, std::uint32_t version) {
    constexpr std::uint32_t nvidia = 0x10DE;
    if (vendor == nvidia) {
        return std::to_string(version >> 22U) + "." + std::to_string((version >> 14U) & 0xFFU) +
               "." + std::to_string((version >> 6U) & 0xFFU) + "." +
               std::to_string(version & 0x3FU);
    }
    return version_text(version);
}

/// Whether the device offers an extension.
bool device_extension_offered(const Instance& instance, VkPhysicalDevice device,
                              std::string_view name) {
    const VolkInstanceTable& vk = instance.functions();
    std::uint32_t count = 0;
    if (vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr) != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(count);
    if (vk.vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data()) !=
        VK_SUCCESS) {
        return false;
    }
    extensions.resize(count);
    return std::any_of(extensions.begin(), extensions.end(), [&](const auto& extension) {
        return std::string_view(extension.extensionName) == name;
    });
}

/// Fills in what a device of at least the minimum version offers, or the reason it is unusable.
void describe_usable_device(const Instance& instance, const VkPhysicalDeviceProperties& basic,
                            PhysicalDevice& device) {
    const VolkInstanceTable& vk = instance.functions();

    VkPhysicalDeviceVulkan13Properties properties13{};
    properties13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES;
    VkPhysicalDeviceVulkan12Properties properties12{};
    properties12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
    VkPhysicalDeviceVulkan11Properties properties11{};
    properties11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES;
    properties11.pNext = &properties12;
    // The structure of a version may only be chained if the device supports that version.
    const bool version13 = basic.apiVersion >= make_version(1, 3);
    if (version13) {
        properties12.pNext = &properties13;
    }
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &properties11;
    vk.vkGetPhysicalDeviceProperties2(device.handle, &properties);

    device.info.driver_name = properties12.driverName;
    device.info.driver_version = properties12.driverInfo;
    if (device.info.driver_version.empty()) {
        device.info.driver_version = driver_version_text(basic.vendorID, basic.driverVersion);
    }
    // 64-bit floats in kernels, and rounding to nearest for them (the execution mode
    // RoundingModeRTE of SPV_KHR_float_controls, core in Vulkan 1.2), without which the rounding
    // of their operations is the implementation's choice.
    VkPhysicalDeviceFeatures features{};
    vk.vkGetPhysicalDeviceFeatures(device.handle, &features);
    device.info.float64 =
        features.shaderFloat64 == VK_TRUE && properties12.shaderRoundingModeRTEFloat64 == VK_TRUE;
    // The rest of the float controls for 32 and 64 bits, which the native way of the exact
    // kernels sets alike for both widths (allowed whatever denormBehaviorIndependence and
    // roundingModeIndependence say), and the fused multiply-add of 64-bit floats.
    device.info.float64_float_controls =
        device.info.float64 && properties12.shaderRoundingModeRTEFloat32 == VK_TRUE &&
        properties12.shaderDenormPreserveFloat32 == VK_TRUE &&
        properties12.shaderDenormPreserveFloat64 == VK_TRUE &&
        properties12.shaderSignedZeroInfNanPreserveFloat32 == VK_TRUE &&
        properties12.shaderSignedZeroInfNanPreserveFloat64 == VK_TRUE;
    if (device.info.float64 &&
        device_extension_offered(instance, device.handle, shader_fma_extension)) {
        ShaderFmaFeatures fma{};
        fma.sType = shader_fma_features_type;
        VkPhysicalDeviceFeatures2 features2{};
        features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features2.pNext = &fma;
        vk.vkGetPhysicalDeviceFeatures2(device.handle, &features2);
        device.info.float64_fma = fma.shaderFmaFloat64 == VK_TRUE;
    }
    device.identity =
        std::string(reinterpret_cast<const char*>(properties11.deviceUUID), VK_UUID_SIZE) +
        std::string(reinterpret_cast<const char*>(properties11.driverUUID), VK_UUID_SIZE) +
        std::to_string(basic.driverVersion) + '\n' + properties12.driverName + '\n' +
        properties12.driverInfo;
    device.limits = basic.limits;
    for (std::size_t i = 0; i < 3; ++i) {
        device.info.max_work_groups[i] = basic.limits.maxComputeWorkGroupCount[i];
    }
    device.info.max_shared_memory = basic.limits.maxComputeSharedMemorySize;
    device.info.max_group_invocations = std::min(basic.limits.maxComputeWorkGroupInvocations,
                                                 basic.limits.maxComputeWorkGroupSize[0]);

    vk.vkGetPhysicalDeviceMemoryProperties(device.handle, &device.memory);
    // What is free on the heaps, asked whenever a process decides (gpu_memory_allowance).
    device.memory_budget =
        device_extension_offered(instance, device.handle, memory_budget_extension);
    std::uint64_t largest_heap = 0;
    for (std::uint32_t i = 0; i < device.memory.memoryHeapCount; ++i) {
        const VkMemoryHeap& heap = device.memory.memoryHeaps[i];
        if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
            device.info.device_local_memory += heap.size;
            largest_heap = std::max<std::uint64_t>(largest_heap, heap.size);
        }
    }
    // A buffer is bound whole as one storage buffer, so it is limited by the range of a storage
    // buffer descriptor, by the size of one allocation and of one heap, and from Vulkan 1.3 on by
    // the largest buffer size.
    std::uint64_t largest = std::min<std::uint64_t>(basic.limits.maxStorageBufferRange,
                                                    properties11.maxMemoryAllocationSize);
    largest = std::min(largest, largest_heap);
    if (version13) {
        largest = std::min<std::uint64_t>(largest, properties13.maxBufferSize);
    }
    device.info.max_buffer_size = largest - largest % sizeof(float);

    std::uint32_t family_count = 0;
    vk.vkGetPhysicalDeviceQueueFamilyProperties(device.handle, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vk.vkGetPhysicalDeviceQueueFamilyProperties(device.handle, &family_count, families.data());
    families.resize(family_count);
    const auto compute =
        std::find_if(families.begin(), families.end(), [](const VkQueueFamilyProperties& family) {
            return (family.queueFlags & VK_QUEUE_COMPUTE_BIT) != 0 && family.queueCount > 0;
        });
    if (compute == families.end()) {
        device.unusable_reason = "it has no queue for computation";
        return;
    }
    device.queue_family = static_cast<std::uint32_t>(compute - families.begin());
}

} // namespace

std::string version_text(std::uint32_t version) {
    return std::to_string((version >> 22U) & 0x7FU) + "." +
           std::to_string((version >> 12U) & 0x3FFU) + "." + std::to_string(version & 0xFFFU);
}

std::string load_loader() {
    static const std::string problem = []() -> std::string {
        if (volkInitialize() != VK_SUCCESS) {
            return "No Vulkan loader was found (" + std::string(loader_file) +
                   "); GPU support needs the Vulkan driver of the graphics card.";
        }
        const std::uint32_t version = volkGetInstanceVersion();
        if (version < minimum_api_version) {
            return "The Vulkan loader supports Vulkan " + version_text(version) +
                   " only; GPU support needs " + version_text(minimum_api_version) + " or newer.";
        }
        return {};
    }();
    return problem;
}

std::string result_name(VkResult result) {
    switch (result) {
    case VK_SUCCESS:
        return "VK_SUCCESS";
    case VK_NOT_READY:
        return "VK_NOT_READY";
    case VK_TIMEOUT:
        return "VK_TIMEOUT";
    case VK_INCOMPLETE:
        return "VK_INCOMPLETE";
    case VK_ERROR_OUT_OF_HOST_MEMORY:
        return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED:
        return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST:
        return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_MEMORY_MAP_FAILED:
        return "VK_ERROR_MEMORY_MAP_FAILED";
    case VK_ERROR_LAYER_NOT_PRESENT:
        return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT:
        return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT:
        return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER:
        return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_TOO_MANY_OBJECTS:
        return "VK_ERROR_TOO_MANY_OBJECTS";
    case VK_ERROR_FORMAT_NOT_SUPPORTED:
        return "VK_ERROR_FORMAT_NOT_SUPPORTED";
    case VK_ERROR_FRAGMENTED_POOL:
        return "VK_ERROR_FRAGMENTED_POOL";
    case VK_ERROR_OUT_OF_POOL_MEMORY:
        return "VK_ERROR_OUT_OF_POOL_MEMORY";
    case VK_ERROR_FRAGMENTATION:
        return "VK_ERROR_FRAGMENTATION";
    case VK_ERROR_INVALID_SHADER_NV:
        return "VK_ERROR_INVALID_SHADER_NV";
    case VK_ERROR_UNKNOWN:
        return "VK_ERROR_UNKNOWN";
    default:
        return "VkResult " + std::to_string(static_cast<long long>(result));
    }
}

void check(VkResult result, std::string_view operation, std::string_view owner) {
    if (result == VK_SUCCESS) {
        return;
    }
    if (result == VK_ERROR_DEVICE_LOST) {
        throw GpuError(std::string(owner) +
                       ": the device stopped working (Vulkan reported it as lost during " +
                       std::string(operation) +
                       "); the driver may have reset it after an error or a hang. Open the "
                       "device again; if this repeats, the driver or the card has a problem.");
    }
    if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
        throw GpuMemoryError(std::string(owner) + ": not enough device memory for " +
                             std::string(operation) + " (" + result_name(result) + ")");
    }
    if (result == VK_ERROR_OUT_OF_HOST_MEMORY) {
        throw GpuError(std::string(owner) + ": not enough main memory for " +
                       std::string(operation) + " (" + result_name(result) + ")");
    }
    throw GpuError(std::string(owner) + ": " + std::string(operation) + " failed (" +
                   result_name(result) + ")");
}

MessageLog::MessageLog(std::function<void(const std::string&)> handler)
    : handler_(std::move(handler)) {}

void MessageLog::add(std::string message) {
    const std::lock_guard lock(mutex_);
    messages_.push_back(std::move(message));
    if (handler_) {
        handler_(messages_.back());
    }
}

std::vector<std::string> MessageLog::messages() const {
    const std::lock_guard lock(mutex_);
    return messages_;
}

Instance::Instance(GpuValidation validation, MessageLog* log) {
    if (const std::string problem = load_loader(); !problem.empty()) {
        throw GpuError(problem);
    }

    std::vector<const char*> layers;
    std::vector<const char*> extensions;
    bool layer_settings = false;
    if (validation != GpuValidation::off) {
        const auto available = instance_layers();
        const bool installed =
            std::any_of(available.begin(), available.end(), [](const VkLayerProperties& layer) {
                return std::strcmp(layer.layerName, validation_layer) == 0;
            });
        std::string problem;
        if (!installed) {
            problem = "the Vulkan validation layer (" + std::string(validation_layer) +
                      ") is not installed";
        } else {
            const auto layer_extensions = instance_extensions(validation_layer);
            // Synchronisation validation is switched on through VK_EXT_layer_settings, or, in
            // layers older than that extension, through VK_EXT_validation_features.
            layer_settings = contains(layer_extensions, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
            if (!contains(layer_extensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) ||
                (!layer_settings &&
                 !contains(layer_extensions, VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME))) {
                problem = "the installed Vulkan validation layer is too old (it cannot report "
                          "through VK_EXT_debug_utils or cannot validate synchronisation)";
            }
        }
        if (problem.empty()) {
            validation_ = true;
            layers.push_back(validation_layer);
            extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            extensions.push_back(layer_settings ? VK_EXT_LAYER_SETTINGS_EXTENSION_NAME
                                                : VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
        } else if (validation == GpuValidation::required) {
            throw GpuError("Validation was required, but " + problem + ".");
        }
    }

    VkApplicationInfo application{};
    application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application.pApplicationName = "Starbench";
    application.pEngineName = "Starbench";
    application.apiVersion = requested_api_version;

    VkInstanceCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create.pApplicationInfo = &application;
    create.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    create.ppEnabledLayerNames = layers.data();
    create.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    create.ppEnabledExtensionNames = extensions.data();

    // With validation: a messenger in the chain receives the messages of vkCreateInstance and
    // vkDestroyInstance (specification, VK_EXT_debug_utils), and synchronisation validation is
    // switched on (setting validate_sync of the layer, documented in its manifest). Recent layers
    // check the accesses of shaders to storage buffers only with the setting
    // syncval_shader_accesses_heuristic as well; without it, a missing barrier between a copy and
    // a kernel goes unreported (tried with layer 1.4.341). Layers that do not know a setting
    // ignore it.
    VkDebugUtilsMessengerCreateInfoEXT messenger = messenger_info(log);
    const VkBool32 enable = VK_TRUE;
    std::array<VkLayerSettingEXT, 2> setting_list{};
    for (VkLayerSettingEXT& setting : setting_list) {
        setting.pLayerName = validation_layer;
        setting.type = VK_LAYER_SETTING_TYPE_BOOL32_EXT;
        setting.valueCount = 1;
        setting.pValues = &enable;
    }
    setting_list[0].pSettingName = "validate_sync";
    setting_list[1].pSettingName = "syncval_shader_accesses_heuristic";
    VkLayerSettingsCreateInfoEXT settings{};
    settings.sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT;
    settings.settingCount = static_cast<std::uint32_t>(setting_list.size());
    settings.pSettings = setting_list.data();
    const VkValidationFeatureEnableEXT feature =
        VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{};
    features.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
    features.enabledValidationFeatureCount = 1;
    features.pEnabledValidationFeatures = &feature;
    if (validation_) {
        if (layer_settings) {
            messenger.pNext = &settings;
        } else {
            messenger.pNext = &features;
        }
        create.pNext = &messenger;
    }

    const VkResult result = vkCreateInstance(&create, nullptr, &instance_);
    if (result == VK_ERROR_INCOMPATIBLE_DRIVER) {
        throw GpuError("No Vulkan driver was found; GPU support needs the Vulkan driver of the "
                       "graphics card.");
    }
    check(result, "vkCreateInstance", "Vulkan");
    {
        const std::lock_guard lock(function_loading_mutex());
        volkLoadInstanceTable(&functions_, instance_);
    }

    if (validation_) {
        // The settings in the chain belong to the instance, not to this messenger.
        messenger.pNext = nullptr;
        const VkResult messenger_result =
            functions_.vkCreateDebugUtilsMessengerEXT(instance_, &messenger, nullptr, &messenger_);
        if (messenger_result != VK_SUCCESS) {
            functions_.vkDestroyInstance(instance_, nullptr);
            check(messenger_result, "vkCreateDebugUtilsMessengerEXT", "Vulkan");
        }
    }
}

Instance::~Instance() {
    if (messenger_ != VK_NULL_HANDLE) {
        functions_.vkDestroyDebugUtilsMessengerEXT(instance_, messenger_, nullptr);
    }
    functions_.vkDestroyInstance(instance_, nullptr);
}

void Instance::load_device_functions(VkDevice device, VolkDeviceTable& table) const {
    // volkLoadDeviceTable looks the functions up through volk's global vkGetDeviceProcAddr, which
    // volkLoadInstanceTable sets from the instance it loads. Loading this instance's table again
    // first makes that pointer the one of this instance (volk.c, volkLoadInstanceTable).
    const std::lock_guard lock(function_loading_mutex());
    VolkInstanceTable instance_functions{};
    volkLoadInstanceTable(&instance_functions, instance_);
    volkLoadDeviceTable(&table, device);
}

std::vector<PhysicalDevice> physical_devices(const Instance& instance) {
    const VolkInstanceTable& vk = instance.functions();
    std::vector<VkPhysicalDevice> handles;
    for (;;) {
        std::uint32_t count = 0;
        check(vk.vkEnumeratePhysicalDevices(instance.handle(), &count, nullptr),
              "vkEnumeratePhysicalDevices", "Vulkan");
        handles.resize(count);
        const VkResult result =
            vk.vkEnumeratePhysicalDevices(instance.handle(), &count, handles.data());
        if (result != VK_INCOMPLETE) {
            check(result, "vkEnumeratePhysicalDevices", "Vulkan");
            handles.resize(count);
            break;
        }
    }

    std::vector<PhysicalDevice> devices;
    std::size_t usable = 0;
    for (const VkPhysicalDevice handle : handles) {
        PhysicalDevice device;
        device.handle = handle;
        VkPhysicalDeviceProperties basic{};
        vk.vkGetPhysicalDeviceProperties(handle, &basic);
        device.info.name = basic.deviceName;
        device.info.kind = device_kind(basic.deviceType);
        device.info.api_version = version_text(basic.apiVersion);
        if (basic.apiVersion < minimum_api_version) {
            device.unusable_reason = "it supports Vulkan " + version_text(basic.apiVersion) +
                                     " only; " + version_text(minimum_api_version) +
                                     " or newer is needed";
        } else {
            describe_usable_device(instance, basic, device);
        }
        if (device.unusable_reason.empty()) {
            device.info.index = usable++;
        }
        devices.push_back(std::move(device));
    }
    return devices;
}

} // namespace starbench::detail::vulkan
