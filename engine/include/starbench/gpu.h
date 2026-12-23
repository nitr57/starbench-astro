// SPDX-License-Identifier: GPL-3.0-or-later

// GPU computation: the GPU devices of the machine, buffers of samples on a device, and compute
// kernels written in GLSL that run on those buffers.
//
// The interface is Starbench's own; the implementation behind it uses Vulkan, but no Vulkan type
// appears here. A build without GPU support (CMake option STARBENCH_WITH_VULKAN=OFF) has the same
// interface: it lists no device, and opening one throws GpuError.
//
// Requirements: a device is usable if its driver supports Vulkan 1.2 or newer and it has a queue
// for computation. Version 1.2 is the lowest version that provides, without extensions, what the
// backend relies on: the driver's name and version as text for the device list, and the largest
// memory allocation for the largest buffer. Nothing else beyond Vulkan 1.0 is needed: buffers are
// plain storage buffers and parameters are push constants. No optional feature is required; 64-bit
// floating point in kernels is used where a device offers it (GpuDeviceInfo::float64), and the
// fused multiply-add of VK_KHR_shader_fma likewise (GpuDeviceInfo::float64_fma).
//
// Errors: GpuError (a std::runtime_error) reports problems of the device or the driver: no device,
// a failed Vulkan call, device memory exhausted (as GpuMemoryError), a buffer larger than the
// device allows, a kernel that does not compile, a device that was lost. Its message names the
// device and says what went wrong in words a user can act on. Mistakes of the calling code that
// do not depend on the device, such as a range outside a buffer or a wrong number of buffers for
// a kernel, are reported as std::out_of_range or std::invalid_argument, so that code which falls
// back to the CPU on GpuError does not hide them.
//
// Thread safety: every function of this header may be called from several threads at the same
// time, also on the same object, with one exception that holds for all C++ objects: an object must
// not be moved from, assigned to or destroyed while another thread uses it. A device carries out
// one operation at a time (a mutex inside serialises them); only the compilation of a new kernel
// runs outside that lock.
//
// Lifetime: buffers and kernels keep their device alive. The device's Vulkan objects are destroyed
// when the GpuDevice and every buffer and kernel created from it are gone, in whichever order that
// happens.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace starbench {

/// A GPU device could not do what was asked. The message names the device and the problem.
class GpuError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// A GPU device had not enough free memory for what was asked: the driver refused an allocation,
/// or what is free on the device was too little to start. The device itself works; Process::apply
/// computes the process on the CPU instead.
class GpuMemoryError : public GpuError {
  public:
    using GpuError::GpuError;
};

/// What kind of device a GPU device is.
enum class GpuDeviceKind {
    discrete,    ///< A graphics card of its own.
    integrated,  ///< A GPU built into the processor.
    virtual_gpu, ///< A GPU of a virtual machine.
    software,    ///< A driver that computes on the processor, such as lavapipe.
    other,
};

/// Name of a device kind in English: "discrete", "integrated", "virtual", "software" or "other".
[[nodiscard]] std::string_view gpu_device_kind_name(GpuDeviceKind kind) noexcept;

/// Description of a usable GPU device.
struct GpuDeviceInfo {
    /// Position in GpuDeviceList::devices; the number to open the device with.
    std::size_t index = 0;
    /// Name of the device as the driver gives it: the model, with some drivers followed by the
    /// driver and the chip in brackets.
    std::string name;
    GpuDeviceKind kind = GpuDeviceKind::other;
    /// Name of the driver, such as "radv".
    std::string driver_name;
    /// Version of the driver as the driver describes it, such as "Mesa 26.0.0".
    std::string driver_version;
    /// Highest Vulkan version the driver supports for the device, such as "1.4.335".
    std::string api_version;
    /// Bytes of memory that belong to the device itself (for a software driver: main memory).
    std::uint64_t device_local_memory = 0;
    /// Bytes of the largest buffer the device allows; a multiple of 4. GpuDevice::create_buffer
    /// accepts up to max_buffer_size / 4 samples.
    std::uint64_t max_buffer_size = 0;
    /// Largest number of work groups per dimension in one run of a kernel; at least 65535.
    std::array<std::uint32_t, 3> max_work_groups{};
    /// Whether kernels may compute in 64-bit floating point (double) rounded to nearest: the
    /// device offers 64-bit floats in shaders and lets a kernel ask for rounding to nearest, ties
    /// to even, for them. Processes that need it run on the CPU on a device without it. False for
    /// a device opened with GpuDeviceOptions::float64 off.
    bool float64 = false;
    /// Whether kernels may also ask, for 32-bit and 64-bit floating point alike, that subnormal
    /// numbers are kept, that signed zeros, infinities and NaN are preserved, and that results are
    /// rounded to nearest, ties to even (the float controls DenormPreserve,
    /// SignedZeroInfNanPreserve and RoundingModeRTE of Vulkan 1.2 for both widths). The exact
    /// kernels compute natively only on such a device. False where float64 is.
    bool float64_float_controls = false;
    /// Whether kernels may compute a fused multiply-add of 64-bit floats, rounded once
    /// (VK_KHR_shader_fma with shaderFmaFloat64; enabled where offered), which the exact kernels
    /// that divide need to compute natively. False where float64 is.
    bool float64_fma = false;
    /// Bytes of memory the invocations of one work group of a kernel may share; at least 16384.
    std::uint32_t max_shared_memory = 0;
    /// Most invocations of a work group whose local size lies along x alone; at least 128.
    std::uint32_t max_group_invocations = 0;
};

/// Result of looking for GPU devices.
struct GpuDeviceList {
    /// The usable devices, in the order of the driver; devices[i].index is i.
    std::vector<GpuDeviceInfo> devices;
    /// Devices that exist but do not meet the requirements, each as "<name>: <reason>".
    std::vector<std::string> unusable;
    /// Why the list of usable devices is empty, as a sentence for the user: no GPU support in this
    /// build, no Vulkan loader, no Vulkan driver, no device that meets the requirements. Empty if
    /// there is a usable device.
    std::string problem;
    /// Index of the device that automatic choice opens: the first discrete device, else the first
    /// integrated, virtual, software and other device, in this order. Empty if there is none.
    std::optional<std::size_t> automatic_choice;
};

/// Looks for GPU devices. Never throws because Vulkan is missing or fails; the result then has no
/// devices and says why. May throw std::bad_alloc.
[[nodiscard]] GpuDeviceList list_gpu_devices();

/// Whether a device is opened with the Khronos validation layer.
enum class GpuValidation {
    off,
    /// Use the layer if it is installed, otherwise open the device without it.
    if_available,
    /// Use the layer; opening fails with GpuError if it is not installed.
    required,
};

/// How a device is opened.
struct GpuDeviceOptions {
    /// With validation, the Khronos validation layer checks every use of Vulkan, including
    /// synchronisation (VK_LAYER_KHRONOS_validation with synchronisation validation enabled). Each
    /// warning and error it reports is recorded (GpuDevice::validation_messages). It slows the
    /// device down considerably; it is meant for tests.
    GpuValidation validation = GpuValidation::off;

    /// Called with every validation message as it is recorded, also those reported while the
    /// device is opened and while its last parts are destroyed, when it can no longer be asked.
    /// Calls never overlap, but they may come from any thread. May be empty.
    std::function<void(const std::string& message)> validation_message_handler;

    /// Whether kernels may use 64-bit floating point where the device offers it. Off opens the
    /// device as if it had none (GpuDeviceInfo::float64 is false), so that processes behave as on
    /// such a device; tests use it.
    bool float64 = true;

    /// Called with a note about the device that belongs in a program's log, as a sentence that
    /// names the device: that the self-test of its 64-bit floating point found results that
    /// differ from the CPU's, so that the exact kernels compute in integers there instead. Calls
    /// never overlap, but they may come from any thread. May be empty.
    std::function<void(const std::string& note)> note_handler;

    /// Optional diagnostic checkpoints for instrumented kernels. Called synchronously on the
    /// computing thread, possibly concurrently for different runs. Contains no image samples.
    std::function<void(const std::string&)> memory_trace;
};

class GpuBuffer;
class GpuDevice;
class GpuKernel;

namespace detail {
struct GpuDeviceState;
struct GpuBufferState;
struct GpuKernelState;
struct GpuAccess;
} // namespace detail

/// Opens the device that automatic choice selects (GpuDeviceList::automatic_choice).
///
/// Throws GpuError if there is no usable device (with the reason from list_gpu_devices), if
/// validation is required and the layer is not installed, or if the device cannot be opened.
[[nodiscard]] GpuDevice open_gpu_device(const GpuDeviceOptions& options = {});

/// Opens the device with the given index in GpuDeviceList::devices. Throws GpuError if there is
/// no such device and as open_gpu_device above.
[[nodiscard]] GpuDevice open_gpu_device(std::size_t index, const GpuDeviceOptions& options = {});

/// Number of groups needed to cover count items with groups of group_size items: count divided
/// by group_size, rounded up. Throws std::invalid_argument if group_size is 0 and std::length_error
/// if the result does not fit in 32 bits.
[[nodiscard]] std::uint32_t gpu_group_count(std::size_t count, std::uint32_t group_size);

/// Number of work groups of one run of a kernel in each dimension. A run with 0 in any dimension
/// does nothing.
struct GpuWorkGroups {
    std::uint32_t x = 1;
    std::uint32_t y = 1;
    std::uint32_t z = 1;
};

/// The bytes of a parameter block for GpuKernel::run.
template <typename Parameters>
    requires std::is_trivially_copyable_v<Parameters>
[[nodiscard]] std::span<const std::byte>
gpu_parameter_bytes(const Parameters& parameters) noexcept {
    return std::as_bytes(std::span<const Parameters, 1>(&parameters, 1));
}

/// An open GPU device.
///
/// Created by open_gpu_device. Movable, not copyable; a moved-from device may only be destroyed
/// or assigned to, its other functions throw std::logic_error.
class GpuDevice {
  public:
    GpuDevice(GpuDevice&& other) noexcept;
    GpuDevice& operator=(GpuDevice&& other) noexcept;
    GpuDevice(const GpuDevice&) = delete;
    GpuDevice& operator=(const GpuDevice&) = delete;
    ~GpuDevice();

    [[nodiscard]] const GpuDeviceInfo& info() const;

    /// Whether the device was opened with the validation layer.
    [[nodiscard]] bool validation_enabled() const;

    /// The validation messages recorded so far, oldest first, each starting with "error: " or
    /// "warning: ". Always empty without validation.
    [[nodiscard]] std::vector<std::string> validation_messages() const;

    /// A buffer of size samples (32-bit floating point) in the device's own memory. Its content
    /// is undefined until written.
    ///
    /// Throws std::invalid_argument if size is 0, GpuError if the buffer would be larger than the
    /// device allows (GpuDeviceInfo::max_buffer_size), and GpuMemoryError if the device has not
    /// enough free memory.
    [[nodiscard]] GpuBuffer create_buffer(std::size_t size);

    /// A kernel made from GLSL source; see GpuKernel for the rules the source follows.
    ///
    /// Compiles the source to SPIR-V and builds the compute pipeline. Sources that were compiled
    /// for this device before are not compiled again: the device keeps every pipeline it built
    /// until it is destroyed, and kernels with the same source share it, whatever their names.
    ///
    /// Throws GpuError naming the kernel if the source does not compile (with the compiler's
    /// messages and their line numbers), if it breaks the rules, or if the device's limits do not
    /// allow it (local group size, number of buffers).
    [[nodiscard]] GpuKernel create_kernel(std::string_view name, std::string_view source);

    /// Number of different kernel sources compiled for this device so far and kept. (The kernel
    /// of the self-test of the exact kernels' 64-bit arithmetic is not kept.)
    [[nodiscard]] std::size_t compiled_kernel_count() const;

  private:
    friend struct detail::GpuAccess;
    explicit GpuDevice(std::shared_ptr<detail::GpuDeviceState> state) noexcept;

    std::shared_ptr<detail::GpuDeviceState> state_;
};

/// Samples (32-bit floating point) in the memory of a GPU device.
///
/// Writing and reading copy the bits unchanged, NaN payloads, infinities, negative zero and
/// subnormal numbers included. Each call returns when the copy is complete.
///
/// Created by GpuDevice::create_buffer. Movable, not copyable; a moved-from buffer has size 0, and
/// its other functions throw std::logic_error.
class GpuBuffer {
  public:
    GpuBuffer(GpuBuffer&& other) noexcept;
    GpuBuffer& operator=(GpuBuffer&& other) noexcept;
    GpuBuffer(const GpuBuffer&) = delete;
    GpuBuffer& operator=(const GpuBuffer&) = delete;
    ~GpuBuffer();

    /// Number of samples.
    [[nodiscard]] std::size_t size() const noexcept;

    /// Copies samples into the buffer, starting at sample offset. Throws std::out_of_range if
    /// offset + samples.size() exceeds the size of the buffer, and GpuError if the device fails.
    void write(std::size_t offset, std::span<const float> samples);

    /// Copies samples out of the buffer, starting at sample offset; fills all of samples. Throws
    /// like write.
    void read(std::size_t offset, std::span<float> samples) const;

  private:
    friend struct detail::GpuAccess;
    explicit GpuBuffer(std::shared_ptr<detail::GpuBufferState> state) noexcept;

    std::shared_ptr<detail::GpuBufferState> state_;
};

/// A compute kernel: a GLSL compute shader with a fixed form, built for one device.
///
/// The source is a complete GLSL compute shader (#version 450 or newer) with the entry point
/// main and these declarations, and no other resources (no uniform blocks, images or samplers):
///
/// - The local group size, as literal numbers:
///       layout(local_size_x = 256) in;
///   (local_size_y and local_size_z default to 1). Its product must not exceed the device's limit
///   for the number of invocations in a group, which is at least 128.
/// - The buffers, as storage blocks of set 0 at the bindings 0 to n-1 without gaps, each holding
///   exactly one array of float without a size:
///       layout(std430, set = 0, binding = 0) readonly buffer Input { float input_samples[]; };
///       layout(std430, set = 0, binding = 1) writeonly buffer Output { float output_samples[]; };
///   At most 16 buffers, and not more than the device allows. Each buffer is bound whole, and
///   input_samples.length() is its size in samples.
///   The array may also be declared as uint (or int): the kernel then reads and writes the bits of
///   the samples. Vulkan leaves the result of floating-point operations on NaN and infinity
///   undefined unless a shader declares an optional execution mode, and allows a driver to assume
///   that no float value is NaN or infinite; a kernel that must keep or produce such values exactly
///   decides on them by their bits (floatBitsToUint, uintBitsToFloat) and stores bits.
/// - Optionally, the parameters, as one push constant block:
///       layout(push_constant) uniform Parameters { float gain; float offset; uint count; } p;
///   It is laid out by the std430 rules and holds at most 128 bytes. The bytes given to run are
///   copied into it as they are; a C++ struct of the same members in the same order matches it
///   when all members are 32-bit scalars (float, int, uint). Vectors and matrices have alignment
///   rules of their own; the size check below catches most, but not all, mismatches.
///
/// Created by GpuDevice::create_kernel. Copying a kernel is cheap; copies share the pipeline.
/// A moved-from kernel may only be destroyed or assigned to.
class GpuKernel {
  public:
    GpuKernel(const GpuKernel& other);
    GpuKernel& operator=(const GpuKernel& other);
    GpuKernel(GpuKernel&& other) noexcept;
    GpuKernel& operator=(GpuKernel&& other) noexcept;
    ~GpuKernel();

    /// The name given at creation, used in messages.
    [[nodiscard]] const std::string& name() const;

    /// Number of buffers the source declares; run expects that many.
    [[nodiscard]] std::size_t buffer_count() const;

    /// Size in bytes of the push constant block; 0 if the source declares none.
    [[nodiscard]] std::size_t parameter_size() const;

    /// The local group size (x, y, z) declared in the source.
    [[nodiscard]] std::array<std::uint32_t, 3> local_size() const;

    /// Runs the kernel and returns when it has finished. buffers[i] is bound to binding i; the
    /// same buffer may appear more than once. parameters are the bytes of the push constant block
    /// (see gpu_parameter_bytes). Every buffer write and run before this call is complete and
    /// visible to the kernel, and the kernel's writes are visible to every later read and run.
    ///
    /// Throws std::invalid_argument if the number of buffers or of parameter bytes differs from
    /// what the source declares, a buffer is null, moved-from or belongs to another device; and
    /// GpuError if a number of work groups exceeds the device's limit
    /// (GpuDeviceInfo::max_work_groups) or the device fails.
    void run(std::span<GpuBuffer* const> buffers, std::span<const std::byte> parameters,
             const GpuWorkGroups& groups) const;
    void run(std::initializer_list<GpuBuffer*> buffers, std::span<const std::byte> parameters,
             const GpuWorkGroups& groups) const;

  private:
    friend struct detail::GpuAccess;
    explicit GpuKernel(std::shared_ptr<const detail::GpuKernelState> state) noexcept;

    std::shared_ptr<const detail::GpuKernelState> state_;
};

} // namespace starbench
