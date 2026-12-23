// SPDX-License-Identifier: GPL-3.0-or-later

// The Vulkan implementation of the GPU interface: opening devices, buffers, kernels and their
// runs.
//
// Synchronisation. A device has one queue. Every operation holds the device's mutex while it runs
// and waits for its own work before it returns, except a kernel sequence submitted by
// submit_kernel_sequence, which returns once it is submitted: the operations after it are ordered
// after it on the queue, a buffer is destroyed only once the work submitted before has finished,
// and an access to mapped memory first waits for the kernel sequences that use the buffer (each
// buffer remembers the last one), so that the host can fill one buffer while a kernel reads
// another. Each command buffer, and each run
// in a kernel sequence, starts with a memory barrier from all earlier transfer and compute writes
// to the accesses of its own commands. A barrier's first
// synchronisation scope covers every command submitted to the same queue before it, across
// command buffers and submissions (specification, "Synchronization and Cache Control", submission
// order), so this one barrier orders a run after the writes and runs before it, and a later write
// after earlier reads, whatever happened in between. Command buffers that copy into memory the
// host reads, and runs, which may write buffers the host maps, end with a barrier to host reads;
// the fence wait then makes those writes visible to the host. Host writes reach the device through
// the implicit memory dependency of vkQueueSubmit; memory that is not host-coherent is flushed or
// invalidated around them. The threads of a transfer (below) share the device's mutex, held by the
// operation; among themselves they take queue_mutex for the command pool and the queue, and the
// mutex of a staging slot for its buffer, command buffer and fence.
//
// Transfers. Buffers live in device-local memory. Where a device-local memory type is also
// host-visible, host-coherent and host-cached, as on integrated GPUs and software drivers that
// share main memory, buffers are mapped and copied directly. Otherwise data passes through
// staging_slots staging buffers in host-cached memory: transfer_threads threads each fill (or
// empty) one while the device copies the others. The caller's source or sink copies straight
// between its own memory and the staging or mapped memory, so a tile of an image needs no buffer
// of its own on the host. Buffers that the host only writes (create_upload_buffer) go, where the
// device has it, into device-local memory that the host can map (resizable BAR, write-combined):
// the host writes them directly, at least as fast as through staging, and without a copy on the
// queue, which would wait behind a running kernel (copies and kernels share the queue, and each
// command buffer waits for the work before it). Other buffers stay out of that memory, since
// reading it from the host is very slow; where it is full, upload buffers fall back to ordinary
// device-local memory and staging.

#include "gpu/gpu_common.h"
#include "gpu/vulkan/glsl_compiler.h"
#include "gpu/vulkan/spirv_float_controls.h"
#include "gpu/vulkan/spirv_interface.h"
#include "gpu/vulkan/vulkan_context.h"
#include "process/parallel.h"

#include <starbench/gpu.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starbench::detail {

using vulkan::check;

namespace {

/// Bytes of each staging buffer. Measured on a desktop graphics card with 312 MB on one thread:
/// with 2 x 4 or 8 MiB, writes run at the speed of a plain memcpy in main memory, with 2 x 16 MiB
/// slower and with 2 x 1 MiB slower still; reads reach their best from 4 MiB up and drop to half of
/// it with 2 x 64 MiB.
constexpr VkDeviceSize staging_size = VkDeviceSize{8} << 20U;
constexpr std::size_t staging_samples = staging_size / sizeof(float);

/// Threads of a transfer, and staging buffers (two per thread, so that each thread fills one
/// while the device copies the other). Measured on a desktop graphics card with a 460 MB image in
/// tiles of 64 MB, on a 64-thread processor busy with other work: the device alone copies 24 GB/s
/// each way (the bus); with the copies in main memory on one thread, writing reached 9 to
/// 13 GB/s and reading 8 to 10 GB/s, the device waiting for the processor; on four threads both
/// reach 15 GB/s; eight threads, or staging buffers of 16 MiB, were no faster.
constexpr unsigned transfer_threads = 4;
constexpr std::size_t staging_slots = 2 * transfer_threads;

/// Submission slots for kernel sequences, after the staging slots: two, so that a sequence can be
/// recorded while the one before still runs.
constexpr std::size_t kernel_slots = 2;

/// Samples per block of a copy into or out of mapped memory.
constexpr std::size_t mapped_block_samples = std::size_t{1} << 20U;

/// Accesses of earlier commands that later commands must wait for.
constexpr VkPipelineStageFlags earlier_stages =
    VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
constexpr VkAccessFlags earlier_writes = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;

void memory_barrier(const VolkDeviceTable& vk, VkCommandBuffer commands,
                    VkPipelineStageFlags source_stages, VkAccessFlags source_access,
                    VkPipelineStageFlags destination_stages, VkAccessFlags destination_access) {
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = source_access;
    barrier.dstAccessMask = destination_access;
    vk.vkCmdPipelineBarrier(commands, source_stages, destination_stages, 0, 1, &barrier, 0, nullptr,
                            0, nullptr);
}

std::string kernel_text(std::string_view name) { return "kernel '" + std::string(name) + "'"; }

} // namespace

/// A compute pipeline built from one kernel source.
struct CompiledKernel {
    ShaderInterface interface;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

struct GpuDeviceState {
    GpuDeviceState(std::optional<std::size_t> index, const GpuDeviceOptions& options);
    ~GpuDeviceState();
    GpuDeviceState(const GpuDeviceState&) = delete;
    GpuDeviceState& operator=(const GpuDeviceState&) = delete;
    GpuDeviceState(GpuDeviceState&&) = delete;
    GpuDeviceState& operator=(GpuDeviceState&&) = delete;

    /// The name of the device, for messages.
    [[nodiscard]] const std::string& name() const noexcept { return physical.info.name; }

    /// Like check, and remembers a lost device. Requires the lock.
    void checked(VkResult result, std::string_view operation);
    /// Throws GpuError if the device was lost before. Requires the lock.
    void ensure_usable() const;

    /// Starts recording into the command buffer of a slot, after waiting for its earlier
    /// submission. Requires the lock, and queue_mutex and the slot's mutex on a transfer thread.
    VkCommandBuffer begin(std::size_t slot);
    /// Ends the command buffer of a slot and submits it. Requires the lock, and queue_mutex and
    /// the slot's mutex on a transfer thread.
    void submit(std::size_t slot);
    /// Waits for the submission of a slot, if there is one. Requires the lock, and the slot's
    /// mutex on a transfer thread.
    void wait(std::size_t slot);
    /// Waits for the submissions of all slots. Requires the lock.
    void wait_all();
    /// Waits for the kernel sequences that use the buffer. Requires the lock.
    void wait_for_use(const GpuBufferState& buffer);
    /// Waits for all submissions, ignoring errors; for leaving an operation after an exception.
    /// Requires the lock.
    void wait_quietly() noexcept;

    /// Creates the staging buffers if they do not exist yet. Requires the lock.
    void ensure_staging();

    /// The first memory type allowed by bits that has all flags of required.
    [[nodiscard]] std::optional<std::uint32_t> memory_type(std::uint32_t bits,
                                                           VkMemoryPropertyFlags required) const;

    [[nodiscard]] std::shared_ptr<const CompiledKernel>
    build_kernel(std::string_view kernel_name, const std::vector<std::uint32_t>& spirv,
                 const ShaderInterface& interface);
    void destroy_kernel(const CompiledKernel& kernel) noexcept;

    /// Destroys every Vulkan object of the device that exists; used by the destructor and when the
    /// constructor fails.
    void destroy() noexcept;

    // Declared first, so that it is destroyed last: the instance reports messages into it until
    // vkDestroyInstance returns.
    vulkan::MessageLog log;
    std::unique_ptr<vulkan::Instance> instance;
    vulkan::PhysicalDevice physical;

    VkDevice device = VK_NULL_HANDLE;
    VolkDeviceTable vk{};
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool command_pool = VK_NULL_HANDLE;

    struct Submission {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool pending = false;
    };
    /// The staging slots, then the kernel slots.
    std::array<Submission, staging_slots + kernel_slots> submissions{};
    /// One descriptor set at a time per kernel slot: a sequence allocates it, and the next
    /// sequence in the slot resets the pool once the slot's earlier submission has finished.
    std::array<VkDescriptorPool, kernel_slots> descriptor_pools{};
    /// The kernel slot the next sequence uses.
    std::size_t next_kernel_slot = 0;
    /// Kernel sequences submitted so far, and the number of the one each kernel slot holds (from
    /// 1; 0 for none).
    std::uint64_t kernel_sequences = 0;
    std::array<std::uint64_t, kernel_slots> slot_sequences{};

    struct Staging {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        std::byte* mapped = nullptr;
        bool coherent = true;
    };
    std::array<Staging, staging_slots> staging{};

    /// Memory type for buffers the host maps directly, if the device has one.
    std::optional<std::uint32_t> direct_memory_type;
    /// Memory type for buffers the host writes directly (create_upload_buffer), if the device
    /// has one other than direct_memory_type.
    std::optional<std::uint32_t> upload_memory_type;

    mutable std::mutex mutex;
    /// Held by the threads of a transfer for the command pool and the queue.
    std::mutex queue_mutex;
    /// Held by the threads of a transfer for a staging slot.
    std::array<std::mutex, staging_slots> slot_mutexes;
    std::atomic<bool> lost{false};
    std::unordered_map<std::string, std::shared_ptr<const CompiledKernel>> kernels;

    /// GpuDeviceOptions::note_handler.
    std::function<void(const std::string&)> note_handler;
    /// Whether the exact kernels take the emulation whatever the device offers
    /// (force_float64_emulation).
    std::atomic<bool> float64_emulation_forced{false};
    /// What this program's runs hold of the device's memory (gpu_common.h).
    std::shared_ptr<GpuMemoryLedger> ledger = std::make_shared<GpuMemoryLedger>();
    /// Whether every buffer fails for lack of memory (fail_gpu_buffer_allocations).
    std::atomic<bool> buffers_failing{false};
};

struct GpuBufferState {
    GpuBufferState() = default;
    ~GpuBufferState();
    GpuBufferState(const GpuBufferState&) = delete;
    GpuBufferState& operator=(const GpuBufferState&) = delete;
    GpuBufferState(GpuBufferState&&) = delete;
    GpuBufferState& operator=(GpuBufferState&&) = delete;

    std::shared_ptr<GpuDeviceState> device;
    std::size_t size = 0;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    /// The mapped memory of a buffer the host accesses directly; null for a staged buffer.
    std::byte* mapped = nullptr;
    /// The number of the last kernel sequence that uses the buffer (0 for none). Under the
    /// device's lock.
    std::uint64_t last_sequence = 0;
    /// Bytes of its memory as allocated, counted in the device's ledger.
    std::uint64_t allocated = 0;
};

struct GpuKernelState {
    std::shared_ptr<GpuDeviceState> device;
    std::string name;
    std::shared_ptr<const CompiledKernel> compiled;
};

namespace {

std::string no_usable_device_problem(const std::vector<vulkan::PhysicalDevice>& devices) {
    if (devices.empty()) {
        return "Vulkan reports no GPU device.";
    }
    return "No GPU device meets the requirements (Vulkan " +
           vulkan::version_text(vulkan::minimum_api_version) +
           " or newer with a queue for computation).";
}

} // namespace

GpuDeviceState::GpuDeviceState(std::optional<std::size_t> index, const GpuDeviceOptions& options)
    : log(options.validation_message_handler) {
    instance = std::make_unique<vulkan::Instance>(options.validation, &log);

    const std::vector<vulkan::PhysicalDevice> devices = vulkan::physical_devices(*instance);
    std::vector<GpuDeviceInfo> usable;
    for (const auto& candidate : devices) {
        if (candidate.unusable_reason.empty()) {
            usable.push_back(candidate.info);
        }
    }
    if (usable.empty()) {
        throw GpuError(no_usable_device_problem(devices));
    }
    if (index && *index >= usable.size()) {
        throw GpuError("There is no GPU device with index " + std::to_string(*index) +
                       "; the usable devices have the indices 0 to " +
                       std::to_string(usable.size() - 1) + ".");
    }
    // A non-empty list always has an automatic choice.
    const std::size_t chosen = index ? *index : automatic_choice(usable).value_or(0);
    physical = *std::find_if(devices.begin(), devices.end(), [&](const auto& candidate) {
        return candidate.unusable_reason.empty() && candidate.info.index == chosen;
    });
    physical.info.float64 = physical.info.float64 && options.float64;
    physical.info.float64_float_controls =
        physical.info.float64_float_controls && physical.info.float64;
    physical.info.float64_fma = physical.info.float64_fma && physical.info.float64;
    note_handler = options.note_handler;
    ledger->memory_trace = options.memory_trace;

    try {
        // 64-bit floats in kernels, where the device has them and they are wanted, and their
        // fused multiply-add where the device offers it.
        VkPhysicalDeviceFeatures features{};
        features.shaderFloat64 = physical.info.float64 ? VK_TRUE : VK_FALSE;
        vulkan::ShaderFmaFeatures fma{};
        fma.sType = vulkan::shader_fma_features_type;
        fma.shaderFmaFloat64 = VK_TRUE;
        // And the report of what is free on the heaps, where the driver offers it.
        std::vector<const char*> extensions;
        if (physical.info.float64_fma) {
            extensions.push_back(vulkan::shader_fma_extension);
        }
        if (physical.memory_budget) {
            extensions.push_back(vulkan::memory_budget_extension);
        }
        const float priority = 1.0F;
        VkDeviceQueueCreateInfo queue_info{};
        queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_info.queueFamilyIndex = physical.queue_family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;
        VkDeviceCreateInfo device_info{};
        device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        device_info.queueCreateInfoCount = 1;
        device_info.pQueueCreateInfos = &queue_info;
        device_info.pEnabledFeatures = &features;
        if (physical.info.float64_fma) {
            device_info.pNext = &fma;
        }
        device_info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        device_info.ppEnabledExtensionNames = extensions.empty() ? nullptr : extensions.data();
        check(instance->functions().vkCreateDevice(physical.handle, &device_info, nullptr, &device),
              "vkCreateDevice", name());
        instance->load_device_functions(device, vk);
        vk.vkGetDeviceQueue(device, physical.queue_family, 0, &queue);

        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = physical.queue_family;
        check(vk.vkCreateCommandPool(device, &pool_info, nullptr, &command_pool),
              "vkCreateCommandPool", name());
        for (Submission& submission : submissions) {
            VkCommandBufferAllocateInfo allocate{};
            allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            allocate.commandPool = command_pool;
            allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            allocate.commandBufferCount = 1;
            check(vk.vkAllocateCommandBuffers(device, &allocate, &submission.commands),
                  "vkAllocateCommandBuffers", name());
            VkFenceCreateInfo fence_info{};
            fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            check(vk.vkCreateFence(device, &fence_info, nullptr, &submission.fence),
                  "vkCreateFence", name());
        }

        VkDescriptorPoolSize pool_size{};
        pool_size.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        pool_size.descriptorCount = max_kernel_buffers;
        VkDescriptorPoolCreateInfo descriptor_info{};
        descriptor_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        descriptor_info.maxSets = 1;
        descriptor_info.poolSizeCount = 1;
        descriptor_info.pPoolSizes = &pool_size;
        for (VkDescriptorPool& pool : descriptor_pools) {
            check(vk.vkCreateDescriptorPool(device, &descriptor_info, nullptr, &pool),
                  "vkCreateDescriptorPool", name());
        }

        direct_memory_type = memory_type(
            std::numeric_limits<std::uint32_t>::max(),
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        if (!direct_memory_type) {
            std::uint64_t largest_heap = 0;
            for (std::uint32_t i = 0; i < physical.memory.memoryHeapCount; ++i) {
                const VkMemoryHeap& heap = physical.memory.memoryHeaps[i];
                if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
                    largest_heap = std::max<std::uint64_t>(largest_heap, heap.size);
                }
            }
            for (std::uint32_t i = 0; i < physical.memory.memoryTypeCount; ++i) {
                const VkMemoryType& type = physical.memory.memoryTypes[i];
                const VkMemoryPropertyFlags wanted = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
                if ((type.propertyFlags & wanted) == wanted &&
                    physical.memory.memoryHeaps[type.heapIndex].size == largest_heap) {
                    upload_memory_type = i;
                    break;
                }
            }
        }
    } catch (...) {
        destroy();
        throw;
    }
}

GpuDeviceState::~GpuDeviceState() { destroy(); }

void GpuDeviceState::destroy() noexcept {
    if (device == VK_NULL_HANDLE) {
        return;
    }
    // Nothing is pending when the last owner goes, but a failed operation may have left work
    // behind on a lost device.
    (void)vk.vkDeviceWaitIdle(device);
    for (const auto& [source, kernel] : kernels) {
        destroy_kernel(*kernel);
    }
    kernels.clear();
    for (Staging& buffer : staging) {
        if (buffer.mapped != nullptr) {
            vk.vkUnmapMemory(device, buffer.memory);
        }
        vk.vkDestroyBuffer(device, buffer.buffer, nullptr);
        vk.vkFreeMemory(device, buffer.memory, nullptr);
        buffer = Staging{};
    }
    for (VkDescriptorPool& pool : descriptor_pools) {
        vk.vkDestroyDescriptorPool(device, pool, nullptr);
        pool = VK_NULL_HANDLE;
    }
    for (Submission& submission : submissions) {
        vk.vkDestroyFence(device, submission.fence, nullptr);
        submission = Submission{};
    }
    // Destroying the pool frees its command buffers.
    vk.vkDestroyCommandPool(device, command_pool, nullptr);
    vk.vkDestroyDevice(device, nullptr);
    device = VK_NULL_HANDLE;
}

void GpuDeviceState::checked(VkResult result, std::string_view operation) {
    if (result == VK_ERROR_DEVICE_LOST) {
        lost.store(true);
    }
    check(result, operation, name());
}

void GpuDeviceState::ensure_usable() const {
    if (lost) {
        throw GpuError(name() + ": the device stopped working earlier (Vulkan reported it as "
                                "lost); open it again.");
    }
}

VkCommandBuffer GpuDeviceState::begin(std::size_t slot) {
    wait(slot);
    const VkCommandBuffer commands = submissions[slot].commands;
    checked(vk.vkResetCommandBuffer(commands, 0), "vkResetCommandBuffer");
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checked(vk.vkBeginCommandBuffer(commands, &begin_info), "vkBeginCommandBuffer");
    return commands;
}

void GpuDeviceState::submit(std::size_t slot) {
    Submission& submission = submissions[slot];
    checked(vk.vkEndCommandBuffer(submission.commands), "vkEndCommandBuffer");
    checked(vk.vkResetFences(device, 1, &submission.fence), "vkResetFences");
    VkSubmitInfo submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &submission.commands;
    checked(vk.vkQueueSubmit(queue, 1, &submit_info, submission.fence), "vkQueueSubmit");
    submission.pending = true;
}

void GpuDeviceState::wait(std::size_t slot) {
    Submission& submission = submissions[slot];
    if (!submission.pending) {
        return;
    }
    // No time limit: a long kernel is not an error, and a hung device is reported as lost by the
    // driver.
    const VkResult result = vk.vkWaitForFences(device, 1, &submission.fence, VK_TRUE,
                                               std::numeric_limits<std::uint64_t>::max());
    submission.pending = false;
    checked(result, "vkWaitForFences");
}

void GpuDeviceState::wait_all() {
    for (std::size_t slot = 0; slot < submissions.size(); ++slot) {
        wait(slot);
    }
}

void GpuDeviceState::wait_for_use(const GpuBufferState& buffer) {
    // The last sequence that used the buffer is enough: every command buffer begins with a barrier
    // after all work submitted before it, so a sequence ends after the ones before it. A sequence
    // that no slot holds any more has finished, since a slot takes a new one only then.
    if (buffer.last_sequence == 0) {
        return;
    }
    for (std::size_t slot = 0; slot < kernel_slots; ++slot) {
        if (slot_sequences[slot] == buffer.last_sequence) {
            wait(staging_slots + slot);
        }
    }
}

void GpuDeviceState::wait_quietly() noexcept {
    for (Submission& submission : submissions) {
        if (submission.pending) {
            (void)vk.vkWaitForFences(device, 1, &submission.fence, VK_TRUE,
                                     std::numeric_limits<std::uint64_t>::max());
            submission.pending = false;
        }
    }
}

std::optional<std::uint32_t> GpuDeviceState::memory_type(std::uint32_t bits,
                                                         VkMemoryPropertyFlags required) const {
    // Memory types are ordered so that the first one with the wanted properties is the best one
    // (specification, "Device Memory").
    for (std::uint32_t i = 0; i < physical.memory.memoryTypeCount; ++i) {
        if ((bits & (1U << i)) != 0 &&
            (physical.memory.memoryTypes[i].propertyFlags & required) == required) {
            return i;
        }
    }
    return std::nullopt;
}

void GpuDeviceState::ensure_staging() {
    if (staging[0].buffer != VK_NULL_HANDLE) {
        return;
    }
    try {
        for (Staging& buffer : staging) {
            VkBufferCreateInfo buffer_info{};
            buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            buffer_info.size = staging_size;
            buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            checked(vk.vkCreateBuffer(device, &buffer_info, nullptr, &buffer.buffer),
                    "vkCreateBuffer for a staging buffer");
            VkMemoryRequirements requirements{};
            vk.vkGetBufferMemoryRequirements(device, buffer.buffer, &requirements);
            // Cached memory, because the processor reads results from it; coherent memory, if
            // there is such, because it needs no flushing. Every device has host-visible coherent
            // memory (specification, "Device Memory").
            std::optional<std::uint32_t> type =
                memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                             VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
            if (!type) {
                type = memory_type(requirements.memoryTypeBits,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                       VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
            }
            if (!type) {
                type = memory_type(requirements.memoryTypeBits,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            }
            if (!type) {
                throw GpuError(name() + ": the device offers no host-visible memory for transfers");
            }
            buffer.coherent = (physical.memory.memoryTypes[*type].propertyFlags &
                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
            VkMemoryAllocateInfo allocate{};
            allocate.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            allocate.allocationSize = requirements.size;
            allocate.memoryTypeIndex = *type;
            checked(vk.vkAllocateMemory(device, &allocate, nullptr, &buffer.memory),
                    "vkAllocateMemory for a staging buffer");
            checked(vk.vkBindBufferMemory(device, buffer.buffer, buffer.memory, 0),
                    "vkBindBufferMemory");
            void* mapped = nullptr;
            checked(vk.vkMapMemory(device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapped),
                    "vkMapMemory");
            buffer.mapped = static_cast<std::byte*>(mapped);
        }
    } catch (...) {
        for (Staging& buffer : staging) {
            if (buffer.mapped != nullptr) {
                vk.vkUnmapMemory(device, buffer.memory);
            }
            vk.vkDestroyBuffer(device, buffer.buffer, nullptr);
            vk.vkFreeMemory(device, buffer.memory, nullptr);
            buffer = Staging{};
        }
        throw;
    }
}

std::shared_ptr<const CompiledKernel>
GpuDeviceState::build_kernel(std::string_view kernel_name, const std::vector<std::uint32_t>& spirv,
                             const ShaderInterface& interface) {
    const std::string owner = name() + ": " + kernel_text(kernel_name);
    auto kernel = std::make_shared<CompiledKernel>();
    kernel->interface = interface;
    VkShaderModule module = VK_NULL_HANDLE;
    try {
        if (interface.buffer_count > 0) {
            std::vector<VkDescriptorSetLayoutBinding> bindings(interface.buffer_count);
            for (std::uint32_t i = 0; i < interface.buffer_count; ++i) {
                bindings[i].binding = i;
                bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                bindings[i].descriptorCount = 1;
                bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
            }
            VkDescriptorSetLayoutCreateInfo set_info{};
            set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            set_info.bindingCount = interface.buffer_count;
            set_info.pBindings = bindings.data();
            check(vk.vkCreateDescriptorSetLayout(device, &set_info, nullptr, &kernel->set_layout),
                  "vkCreateDescriptorSetLayout", owner);
        }

        VkPushConstantRange range{};
        range.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        range.offset = 0;
        range.size = interface.parameter_size;
        VkPipelineLayoutCreateInfo layout_info{};
        layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout_info.setLayoutCount = kernel->set_layout != VK_NULL_HANDLE ? 1 : 0;
        layout_info.pSetLayouts = &kernel->set_layout;
        layout_info.pushConstantRangeCount = interface.parameter_size > 0 ? 1 : 0;
        layout_info.pPushConstantRanges = &range;
        check(vk.vkCreatePipelineLayout(device, &layout_info, nullptr, &kernel->layout),
              "vkCreatePipelineLayout", owner);

        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = spirv.size() * sizeof(std::uint32_t);
        module_info.pCode = spirv.data();
        check(vk.vkCreateShaderModule(device, &module_info, nullptr, &module),
              "vkCreateShaderModule", owner);

        VkComputePipelineCreateInfo pipeline_info{};
        pipeline_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        pipeline_info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeline_info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipeline_info.stage.module = module;
        pipeline_info.stage.pName = "main";
        pipeline_info.layout = kernel->layout;
        check(vk.vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
                                          &kernel->pipeline),
              "vkCreateComputePipelines", owner);
        vk.vkDestroyShaderModule(device, module, nullptr);
    } catch (...) {
        vk.vkDestroyShaderModule(device, module, nullptr);
        destroy_kernel(*kernel);
        throw;
    }
    return kernel;
}

void GpuDeviceState::destroy_kernel(const CompiledKernel& kernel) noexcept {
    vk.vkDestroyPipeline(device, kernel.pipeline, nullptr);
    vk.vkDestroyPipelineLayout(device, kernel.layout, nullptr);
    vk.vkDestroyDescriptorSetLayout(device, kernel.set_layout, nullptr);
}

GpuBufferState::~GpuBufferState() {
    if (!device) {
        return;
    }
    // The lock orders the destruction after any operation of another thread on the device, and
    // a kernel sequence that uses the buffer may still run.
    const std::lock_guard lock(device->mutex);
    device->wait_quietly();
    const VolkDeviceTable& vk = device->vk;
    if (mapped != nullptr) {
        vk.vkUnmapMemory(device->device, memory);
    }
    vk.vkDestroyBuffer(device->device, buffer, nullptr);
    if (allocated == 0) {
        vk.vkFreeMemory(device->device, memory, nullptr);
        return;
    }
    // Freed and taken out of the ledger in one step for a run that decides meanwhile
    // (gpu_common.h); a run that waits for memory of this program's runs looks again.
    GpuMemoryLedger& ledger = *device->ledger;
    {
        const std::lock_guard counted(ledger.mutex);
        vk.vkFreeMemory(device->device, memory, nullptr);
        ledger.allocated -= std::min(allocated, ledger.allocated);
        if (ledger.buffer_memory_changed) {
            ledger.buffer_memory_changed();
        }
    }
    ledger.changed.notify_all();
}

namespace {

std::size_t chunk_count(std::size_t count, std::size_t chunk) {
    return count / chunk + (count % chunk != 0 ? 1 : 0);
}

/// Calls body(chunk) for every chunk from 0 to chunks - 1 on up to transfer_threads threads, the
/// calling thread among them.
void for_each_chunk(std::size_t chunks, const std::function<void(std::size_t chunk)>& body) {
    ExecutionContext threads;
    threads.thread_limit = transfer_threads;
    parallel_for(chunks, 1, threads, [&](std::size_t begin, std::size_t end) {
        for (std::size_t chunk = begin; chunk < end; ++chunk) {
            body(chunk);
        }
    });
}

/// Flushes or invalidates the whole memory of a staging buffer that is not host-coherent.
void synchronise_staging(GpuDeviceState& device, const GpuDeviceState::Staging& staging,
                         bool flush) {
    if (staging.coherent) {
        return;
    }
    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = staging.memory;
    range.size = VK_WHOLE_SIZE;
    if (flush) {
        device.checked(device.vk.vkFlushMappedMemoryRanges(device.device, 1, &range),
                       "vkFlushMappedMemoryRanges");
    } else {
        device.checked(device.vk.vkInvalidateMappedMemoryRanges(device.device, 1, &range),
                       "vkInvalidateMappedMemoryRanges");
    }
}

/// Waits for all work on the device.
void finish(GpuDeviceState& device) {
    const std::lock_guard lock(device.mutex);
    try {
        device.wait_all();
    } catch (...) {
        device.wait_quietly();
        throw;
    }
}

} // namespace

void write_buffer(GpuBuffer& target, std::size_t offset, std::size_t count,
                  const GpuSampleSource& source) {
    GpuBufferState& buffer = GpuAccess::state(target);
    check_buffer_range(offset, count, buffer.size);
    if (count == 0) {
        return;
    }
    GpuDeviceState& device = *buffer.device;
    const std::lock_guard lock(device.mutex);
    device.ensure_usable();
    try {
        if (buffer.mapped != nullptr) {
            // A kernel sequence that is still running may read the buffer.
            device.wait_for_use(buffer);
            auto* samples = reinterpret_cast<float*>(buffer.mapped) + offset;
            for_each_chunk(chunk_count(count, mapped_block_samples), [&](std::size_t chunk) {
                const std::size_t first = chunk * mapped_block_samples;
                const std::size_t size = std::min(mapped_block_samples, count - first);
                source(first, std::span<float>(samples + first, size));
            });
            return;
        }
        device.ensure_staging();
        const VolkDeviceTable& vk = device.vk;
        for_each_chunk(chunk_count(count, staging_samples), [&](std::size_t chunk) {
            const std::size_t slot = chunk % staging_slots;
            const std::lock_guard slot_lock(device.slot_mutexes[slot]);
            device.wait(slot);
            const GpuDeviceState::Staging& staging = device.staging[slot];
            const std::size_t first = chunk * staging_samples;
            const std::size_t size = std::min(staging_samples, count - first);
            source(first, std::span<float>(reinterpret_cast<float*>(staging.mapped), size));
            synchronise_staging(device, staging, true);
            const std::lock_guard queue_lock(device.queue_mutex);
            const VkCommandBuffer commands = device.begin(slot);
            memory_barrier(vk, commands, earlier_stages, earlier_writes,
                           VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            VkBufferCopy region{};
            region.srcOffset = 0;
            region.dstOffset = VkDeviceSize{offset + first} * sizeof(float);
            region.size = VkDeviceSize{size} * sizeof(float);
            vk.vkCmdCopyBuffer(commands, staging.buffer, buffer.buffer, 1, &region);
            device.submit(slot);
        });
        for (std::size_t slot = 0; slot < staging_slots; ++slot) {
            device.wait(slot);
        }
    } catch (...) {
        device.wait_quietly();
        throw;
    }
}

void read_buffer(const GpuBuffer& source, std::size_t offset, std::size_t count,
                 const GpuSampleSink& sink) {
    GpuBufferState& buffer = GpuAccess::state(source);
    check_buffer_range(offset, count, buffer.size);
    if (count == 0) {
        return;
    }
    GpuDeviceState& device = *buffer.device;
    const std::lock_guard lock(device.mutex);
    device.ensure_usable();
    try {
        if (buffer.mapped != nullptr) {
            // A kernel sequence that is still running may write the buffer.
            device.wait_for_use(buffer);
            const auto* samples = reinterpret_cast<const float*>(buffer.mapped) + offset;
            for_each_chunk(chunk_count(count, mapped_block_samples), [&](std::size_t chunk) {
                const std::size_t first = chunk * mapped_block_samples;
                const std::size_t size = std::min(mapped_block_samples, count - first);
                sink(first, std::span<const float>(samples + first, size));
            });
            return;
        }
        device.ensure_staging();
        const VolkDeviceTable& vk = device.vk;
        for_each_chunk(chunk_count(count, staging_samples), [&](std::size_t chunk) {
            const std::size_t slot = chunk % staging_slots;
            const std::lock_guard slot_lock(device.slot_mutexes[slot]);
            const GpuDeviceState::Staging& staging = device.staging[slot];
            const std::size_t first = chunk * staging_samples;
            const std::size_t size = std::min(staging_samples, count - first);
            {
                const std::lock_guard queue_lock(device.queue_mutex);
                const VkCommandBuffer commands = device.begin(slot);
                memory_barrier(vk, commands, earlier_stages, earlier_writes,
                               VK_PIPELINE_STAGE_TRANSFER_BIT,
                               VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
                VkBufferCopy region{};
                region.srcOffset = VkDeviceSize{offset + first} * sizeof(float);
                region.dstOffset = 0;
                region.size = VkDeviceSize{size} * sizeof(float);
                vk.vkCmdCopyBuffer(commands, buffer.buffer, staging.buffer, 1, &region);
                memory_barrier(vk, commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                               VK_ACCESS_HOST_READ_BIT);
                device.submit(slot);
            }
            device.wait(slot);
            synchronise_staging(device, staging, false);
            sink(first,
                 std::span<const float>(reinterpret_cast<const float*>(staging.mapped), size));
        });
    } catch (...) {
        device.wait_quietly();
        throw;
    }
}

void submit_kernel_sequence(const GpuKernel& kernel, std::span<GpuBuffer* const> buffers,
                            std::span<const GpuDispatch> dispatches) {
    const GpuKernelState& state = GpuAccess::state(kernel);
    const CompiledKernel& compiled = *state.compiled;
    GpuDeviceState& device = *state.device;
    const std::string what = "GpuKernel::run: " + kernel_text(state.name);

    if (buffers.size() != compiled.interface.buffer_count) {
        throw std::invalid_argument(
            what + " declares " + std::to_string(compiled.interface.buffer_count) +
            " buffers, but " + std::to_string(buffers.size()) + " were given");
    }
    std::vector<VkDescriptorBufferInfo> buffer_infos(buffers.size());
    std::vector<GpuBufferState*> buffer_states(buffers.size());
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        GpuBufferState* buffer =
            buffers[i] == nullptr ? nullptr : GpuAccess::state_or_null(*buffers[i]);
        if (buffer == nullptr) {
            throw std::invalid_argument(what + ": buffer " + std::to_string(i) +
                                        " is null or was moved from");
        }
        if (buffer->device != state.device) {
            throw std::invalid_argument(what + ": buffer " + std::to_string(i) +
                                        " belongs to another device");
        }
        buffer_states[i] = buffer;
        buffer_infos[i].buffer = buffer->buffer;
        buffer_infos[i].offset = 0;
        buffer_infos[i].range = VK_WHOLE_SIZE;
    }
    bool any_work = false;
    for (const GpuDispatch& dispatch : dispatches) {
        if (dispatch.parameters.size() != compiled.interface.parameter_size) {
            throw std::invalid_argument(
                what + " has a parameter block of " +
                std::to_string(compiled.interface.parameter_size) + " bytes, but " +
                std::to_string(dispatch.parameters.size()) + " bytes were given");
        }
        const GpuWorkGroups& groups = dispatch.groups;
        const std::array<std::uint32_t, 3> counts{groups.x, groups.y, groups.z};
        for (std::size_t i = 0; i < 3; ++i) {
            if (counts[i] > device.physical.info.max_work_groups[i]) {
                throw GpuError(device.name() + ": " + kernel_text(state.name) + ": " +
                               std::to_string(counts[i]) + " work groups in " + "xyz"[i] +
                               " exceed the device's limit of " +
                               std::to_string(device.physical.info.max_work_groups[i]));
            }
        }
        any_work = any_work || (groups.x != 0 && groups.y != 0 && groups.z != 0);
    }
    if (!any_work) {
        return;
    }

    const std::lock_guard lock(device.mutex);
    device.ensure_usable();
    const VolkDeviceTable& vk = device.vk;
    try {
        const std::size_t kernel_slot = device.next_kernel_slot;
        const std::size_t slot = staging_slots + kernel_slot;
        // The slot's earlier sequence must have finished before its descriptor set goes.
        device.wait(slot);
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (compiled.set_layout != VK_NULL_HANDLE) {
            const VkDescriptorPool pool = device.descriptor_pools[kernel_slot];
            device.checked(vk.vkResetDescriptorPool(device.device, pool, 0),
                           "vkResetDescriptorPool");
            VkDescriptorSetAllocateInfo allocate{};
            allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            allocate.descriptorPool = pool;
            allocate.descriptorSetCount = 1;
            allocate.pSetLayouts = &compiled.set_layout;
            device.checked(vk.vkAllocateDescriptorSets(device.device, &allocate, &set),
                           "vkAllocateDescriptorSets");
            std::vector<VkWriteDescriptorSet> writes(buffer_infos.size());
            for (std::size_t i = 0; i < writes.size(); ++i) {
                writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[i].dstSet = set;
                writes[i].dstBinding = static_cast<std::uint32_t>(i);
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                writes[i].pBufferInfo = &buffer_infos[i];
            }
            vk.vkUpdateDescriptorSets(device.device, static_cast<std::uint32_t>(writes.size()),
                                      writes.data(), 0, nullptr);
        }

        const VkCommandBuffer commands = device.begin(slot);
        vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, compiled.pipeline);
        if (set != VK_NULL_HANDLE) {
            vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, compiled.layout, 0,
                                       1, &set, 0, nullptr);
        }
        for (const GpuDispatch& dispatch : dispatches) {
            const GpuWorkGroups& groups = dispatch.groups;
            if (groups.x == 0 || groups.y == 0 || groups.z == 0) {
                continue;
            }
            // Each dispatch sees the writes of all work before it, its own sequence included.
            memory_barrier(vk, commands, earlier_stages, earlier_writes,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            if (!dispatch.parameters.empty()) {
                vk.vkCmdPushConstants(commands, compiled.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                      static_cast<std::uint32_t>(dispatch.parameters.size()),
                                      dispatch.parameters.data());
            }
            vk.vkCmdDispatch(commands, groups.x, groups.y, groups.z);
        }
        memory_barrier(vk, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                       VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                       VK_ACCESS_HOST_READ_BIT);
        device.submit(slot);
        device.next_kernel_slot = (kernel_slot + 1) % kernel_slots;
        device.slot_sequences[kernel_slot] = ++device.kernel_sequences;
        for (GpuBufferState* buffer : buffer_states) {
            buffer->last_sequence = device.kernel_sequences;
        }
    } catch (...) {
        device.wait_quietly();
        throw;
    }
}

GpuBuffer make_buffer(const std::shared_ptr<GpuDeviceState>& owner, std::size_t size,
                      bool host_writes) {
    GpuDeviceState& device = *owner;
    if (size == 0) {
        throw std::invalid_argument("GpuDevice::create_buffer: a buffer needs at least one sample");
    }
    const std::uint64_t limit = device.physical.info.max_buffer_size;
    if (size > limit / sizeof(float)) {
        throw GpuError(device.name() + ": a buffer of " + std::to_string(size) + " samples (" +
                       byte_size_text(std::uint64_t{size} * sizeof(float)) +
                       ") is larger than the largest buffer the device allows (" +
                       byte_size_text(limit) + ")");
    }
    const VkDeviceSize bytes = VkDeviceSize{size} * sizeof(float);

    auto state = std::make_shared<GpuBufferState>();
    const std::lock_guard lock(device.mutex);
    device.ensure_usable();
    const VolkDeviceTable& vk = device.vk;

    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = bytes;
    buffer_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                        VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    std::uint64_t requirements_size = 0;
    // Bytes entered in the ledger with the allocation.
    std::uint64_t counted_bytes = 0;
    try {
        device.checked(vk.vkCreateBuffer(device.device, &buffer_info, nullptr, &buffer),
                       "vkCreateBuffer");
        VkMemoryRequirements requirements{};
        vk.vkGetBufferMemoryRequirements(device.device, buffer, &requirements);
        requirements_size = requirements.size;
        std::optional<std::uint32_t> type;
        if (host_writes && device.upload_memory_type &&
            (requirements.memoryTypeBits & (1U << *device.upload_memory_type)) != 0) {
            type = device.upload_memory_type;
        } else if (device.direct_memory_type &&
                   (requirements.memoryTypeBits & (1U << *device.direct_memory_type)) != 0) {
            type = device.direct_memory_type;
        } else {
            type = device.memory_type(requirements.memoryTypeBits,
                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (!type) {
                type = device.memory_type(requirements.memoryTypeBits, 0);
            }
        }
        if (!type) {
            throw GpuError(device.name() + ": the device offers no memory type for buffers");
        }
        VkMemoryAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocate.allocationSize = requirements.size;
        allocate.memoryTypeIndex = *type;
        VkResult result = VK_SUCCESS;
        {
            // Allocated and entered in the ledger in one step for a run that decides meanwhile
            // (gpu_common.h).
            const std::lock_guard counted(device.ledger->mutex);
            result = vk.vkAllocateMemory(device.device, &allocate, nullptr, &memory);
            if ((result == VK_ERROR_OUT_OF_DEVICE_MEMORY ||
                 result == VK_ERROR_OUT_OF_HOST_MEMORY) &&
                host_writes && type == device.upload_memory_type) {
                // Memory the host writes directly may be scarcer than the device's own: an
                // ordinary buffer then.
                type = device.memory_type(requirements.memoryTypeBits,
                                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
                if (type) {
                    allocate.memoryTypeIndex = *type;
                    result = vk.vkAllocateMemory(device.device, &allocate, nullptr, &memory);
                }
            }
            if (result == VK_SUCCESS) {
                counted_bytes = requirements_size;
                device.ledger->allocated += counted_bytes;
                if (device.ledger->buffer_memory_changed) {
                    device.ledger->buffer_memory_changed();
                }
            }
        }
        if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY ||
            device.buffers_failing.load()) {
            throw GpuMemoryError(device.name() + ": not enough free memory for a buffer of " +
                                 byte_size_text(bytes) +
                                 "; free other buffers or use smaller "
                                 "ones");
        }
        device.checked(result, "vkAllocateMemory");
        device.checked(vk.vkBindBufferMemory(device.device, buffer, memory, 0),
                       "vkBindBufferMemory");
        if (type == device.direct_memory_type ||
            (host_writes && type == device.upload_memory_type)) {
            device.checked(vk.vkMapMemory(device.device, memory, 0, VK_WHOLE_SIZE, 0, &mapped),
                           "vkMapMemory");
        }
    } catch (...) {
        vk.vkDestroyBuffer(device.device, buffer, nullptr);
        if (counted_bytes == 0) {
            vk.vkFreeMemory(device.device, memory, nullptr);
            throw;
        }
        {
            const std::lock_guard counted(device.ledger->mutex);
            vk.vkFreeMemory(device.device, memory, nullptr);
            device.ledger->allocated -= std::min(counted_bytes, device.ledger->allocated);
            if (device.ledger->buffer_memory_changed) {
                device.ledger->buffer_memory_changed();
            }
        }
        device.ledger->changed.notify_all();
        throw;
    }
    state->device = owner;
    state->size = size;
    state->buffer = buffer;
    state->memory = memory;
    state->mapped = static_cast<std::byte*>(mapped);
    state->allocated = counted_bytes;
    return GpuAccess::make_buffer(std::move(state));
}

bool host_writes_directly(const GpuBuffer& buffer) {
    return GpuAccess::state(buffer).mapped != nullptr;
}

GpuBuffer create_upload_buffer(GpuDevice& device, std::size_t size) {
    return make_buffer(GpuAccess::shared_state(device), size, true);
}

void finish_device_work(const GpuDevice& device) { finish(GpuAccess::state(device)); }

void finish_device_work(const GpuKernel& kernel) { finish(*GpuAccess::state(kernel).device); }

} // namespace starbench::detail

namespace starbench {

using detail::GpuAccess;

GpuDeviceList list_gpu_devices() {
    GpuDeviceList list;
    try {
        const detail::vulkan::Instance instance(GpuValidation::off, nullptr);
        const auto devices = detail::vulkan::physical_devices(instance);
        for (const auto& device : devices) {
            if (device.unusable_reason.empty()) {
                list.devices.push_back(device.info);
            } else {
                list.unusable.push_back(device.info.name + ": " + device.unusable_reason);
            }
        }
        if (list.devices.empty()) {
            list.problem = detail::no_usable_device_problem(devices);
        }
    } catch (const GpuError& error) {
        list.devices.clear();
        list.unusable.clear();
        list.problem = error.what();
    }
    list.automatic_choice = detail::automatic_choice(list.devices);
    return list;
}

GpuDevice open_gpu_device(const GpuDeviceOptions& options) {
    return GpuAccess::make_device(std::make_shared<detail::GpuDeviceState>(std::nullopt, options));
}

GpuDevice open_gpu_device(std::size_t index, const GpuDeviceOptions& options) {
    return GpuAccess::make_device(std::make_shared<detail::GpuDeviceState>(index, options));
}

const GpuDeviceInfo& GpuDevice::info() const { return GpuAccess::state(*this).physical.info; }

bool GpuDevice::validation_enabled() const {
    return GpuAccess::state(*this).instance->validation_enabled();
}

std::vector<std::string> GpuDevice::validation_messages() const {
    return GpuAccess::state(*this).log.messages();
}

std::size_t GpuDevice::compiled_kernel_count() const {
    const detail::GpuDeviceState& device = GpuAccess::state(*this);
    const std::lock_guard lock(device.mutex);
    return device.kernels.size();
}

GpuBuffer GpuDevice::create_buffer(std::size_t size) {
    return detail::make_buffer(GpuAccess::shared_state(*this), size, false);
}

GpuKernel GpuDevice::create_kernel(std::string_view name, std::string_view source) {
    return detail::create_kernel(*this, name, source, {});
}

namespace detail {

GpuKernel create_kernel(GpuDevice& gpu, std::string_view name, std::string_view source,
                        const KernelCompilation& compilation) {
    GpuDeviceState& device = GpuAccess::state(gpu);
    // A source compiled with the float controls is another kernel than without them.
    const std::string key =
        (compilation.exact_float_controls ? std::string("exact\n") : std::string()) +
        std::string(source);
    auto make = [&](std::shared_ptr<const CompiledKernel> compiled) {
        auto kernel = std::make_shared<GpuKernelState>();
        kernel->device = GpuAccess::shared_state(gpu);
        kernel->name = std::string(name);
        kernel->compiled = std::move(compiled);
        return GpuAccess::make_kernel(std::move(kernel));
    };
    if (compilation.exact_float_controls && !device.physical.info.float64_float_controls) {
        throw std::invalid_argument("create_kernel: " + kernel_text(name) +
                                    " asks for float controls the device does not offer");
    }
    {
        const std::lock_guard lock(device.mutex);
        device.ensure_usable();
        if (const auto found = device.kernels.find(key);
            compilation.keep && found != device.kernels.end()) {
            return make(found->second);
        }
    }

    // Compiling and building the pipeline need no lock (Vulkan does not require external
    // synchronisation of the device for creating objects), so other threads can use the device
    // meanwhile.
    const std::string owner = device.name() + ": " + kernel_text(name);
    std::vector<std::uint32_t> spirv;
    ShaderInterface interface;
    try {
        if (compilation.trace) {
            compilation.trace->sample("compile GLSL");
        }
        spirv = compile_compute_shader(source);
        if (compilation.exact_float_controls) {
            spirv = apply_float_controls(spirv, FloatControls{.widths = {32, 64}});
        }
        interface = read_shader_interface(spirv);
    } catch (const GpuError& error) {
        throw GpuError(owner + ": " + error.what());
    }

    const VkPhysicalDeviceLimits& limits = device.physical.limits;
    const auto& size = interface.local_size;
    for (std::size_t i = 0; i < 3; ++i) {
        if (size[i] > limits.maxComputeWorkGroupSize[i]) {
            throw GpuError(owner + ": the local group size " + std::to_string(size[i]) + " in " +
                           "xyz"[i] + " exceeds the device's limit of " +
                           std::to_string(limits.maxComputeWorkGroupSize[i]));
        }
    }
    const std::uint64_t invocations = std::uint64_t{size[0]} * size[1] * size[2];
    if (invocations > limits.maxComputeWorkGroupInvocations) {
        throw GpuError(owner + ": a local group of " + std::to_string(invocations) +
                       " invocations exceeds the device's limit of " +
                       std::to_string(limits.maxComputeWorkGroupInvocations));
    }
    const std::uint32_t buffer_limit =
        std::min(limits.maxPerStageDescriptorStorageBuffers, limits.maxDescriptorSetStorageBuffers);
    if (interface.buffer_count > buffer_limit) {
        throw GpuError(owner + ": " + std::to_string(interface.buffer_count) +
                       " buffers exceed the device's limit of " + std::to_string(buffer_limit));
    }
    if (interface.parameter_size > limits.maxPushConstantsSize) {
        throw GpuError(
            owner + ": a parameter block of " + std::to_string(interface.parameter_size) +
            " bytes exceeds the device's limit of " + std::to_string(limits.maxPushConstantsSize));
    }

    if (compilation.trace) {
        compilation.trace->sample("create Vulkan pipeline");
    }
    std::shared_ptr<const CompiledKernel> compiled = device.build_kernel(name, spirv, interface);
    if (!compilation.keep) {
        // Destroyed with the last copy of the kernel, which holds the device until then.
        GpuDeviceState* const state = &device;
        return make(std::shared_ptr<const CompiledKernel>(
            compiled.get(),
            [state, compiled](const CompiledKernel* kernel) { state->destroy_kernel(*kernel); }));
    }
    const std::lock_guard lock(device.mutex);
    const auto [entry, inserted] = device.kernels.try_emplace(key, compiled);
    if (!inserted) {
        // Another thread built the same source meanwhile; use its pipeline.
        device.destroy_kernel(*compiled);
    }
    return make(entry->second);
}

std::string device_identity(const GpuDevice& gpu) {
    return GpuAccess::state(gpu).physical.identity;
}

void force_float64_emulation(GpuDevice& gpu, bool forced) {
    GpuAccess::state(gpu).float64_emulation_forced.store(forced);
}

bool float64_emulation_forced(const GpuDevice& gpu) {
    return GpuAccess::state(gpu).float64_emulation_forced.load();
}

void note_device(const GpuDevice& gpu, const std::string& note) {
    const GpuDeviceState& device = GpuAccess::state(gpu);
    if (device.note_handler) {
        device.note_handler(note);
    }
}

const std::shared_ptr<GpuMemoryLedger>& memory_ledger(const GpuDevice& gpu) {
    return GpuAccess::state(gpu).ledger;
}

std::optional<DriverMemory> driver_memory(const GpuDevice& gpu) {
    const GpuDeviceState& device = GpuAccess::state(gpu);
    if (!device.physical.memory_budget) {
        return std::nullopt;
    }
    // Asked now, not when the device was opened: what is free changes with every program that
    // uses the device, this one included. The budget of a heap is what this process may use of
    // it, its usage what this process uses now.
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
    budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    VkPhysicalDeviceMemoryProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
    properties.pNext = &budget;
    device.instance->functions().vkGetPhysicalDeviceMemoryProperties2(device.physical.handle,
                                                                      &properties);
    DriverMemory result;
    const VkPhysicalDeviceMemoryProperties& heaps = properties.memoryProperties;
    for (std::uint32_t i = 0; i < heaps.memoryHeapCount && i < VK_MAX_MEMORY_HEAPS; ++i) {
        if ((heaps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
            result.usage += budget.heapUsage[i];
            result.budget += budget.heapBudget[i];
            if (budget.heapBudget[i] > budget.heapUsage[i]) {
                result.free += budget.heapBudget[i] - budget.heapUsage[i];
            }
        }
    }
    return result;
}

void fail_gpu_buffer_allocations(GpuDevice& gpu, bool failing) {
    GpuAccess::state(gpu).buffers_failing.store(failing);
}

} // namespace detail

std::size_t GpuBuffer::size() const noexcept { return state_ ? state_->size : 0; }

void GpuBuffer::write(std::size_t offset, std::span<const float> samples) {
    detail::write_buffer(*this, offset, samples.size(),
                         [&](std::size_t first, std::span<float> part) {
                             std::memcpy(part.data(), samples.data() + first, part.size_bytes());
                         });
}

void GpuBuffer::read(std::size_t offset, std::span<float> samples) const {
    detail::read_buffer(*this, offset, samples.size(),
                        [&](std::size_t first, std::span<const float> part) {
                            std::memcpy(samples.data() + first, part.data(), part.size_bytes());
                        });
}

const std::string& GpuKernel::name() const { return GpuAccess::state(*this).name; }

std::size_t GpuKernel::buffer_count() const {
    return GpuAccess::state(*this).compiled->interface.buffer_count;
}

std::size_t GpuKernel::parameter_size() const {
    return GpuAccess::state(*this).compiled->interface.parameter_size;
}

std::array<std::uint32_t, 3> GpuKernel::local_size() const {
    return GpuAccess::state(*this).compiled->interface.local_size;
}

void GpuKernel::run(std::span<GpuBuffer* const> buffers, std::span<const std::byte> parameters,
                    const GpuWorkGroups& groups) const {
    const detail::GpuDispatch dispatch{.parameters = parameters, .groups = groups};
    detail::submit_kernel_sequence(*this, buffers, std::span(&dispatch, 1));
    detail::finish_device_work(*this);
}

} // namespace starbench
