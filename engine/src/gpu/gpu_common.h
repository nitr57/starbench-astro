// SPDX-License-Identifier: GPL-3.0-or-later

// Parts of the GPU interface that do not depend on the backend.

#pragma once

#include <starbench/gpu.h>
#include <starbench/process.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace starbench::detail {

/// The problem reported by a build without GPU support.
inline constexpr std::string_view no_gpu_support_message =
    "This build of Starbench has no GPU support (it was configured with "
    "STARBENCH_WITH_VULKAN=OFF).";

/// Most buffers a kernel may declare, whatever the device allows.
inline constexpr std::uint32_t max_kernel_buffers = 16;

/// Most bytes of a kernel's parameter block: the smallest push constant size every Vulkan device
/// supports.
inline constexpr std::uint32_t max_parameter_size = 128;

/// The device automatic choice opens: the first discrete device, else the first integrated,
/// virtual, software and other device, in this order.
[[nodiscard]] std::optional<std::size_t> automatic_choice(std::span<const GpuDeviceInfo> devices);

/// A number of bytes for messages, such as "312.0 MiB" or "20.0 GiB".
[[nodiscard]] std::string byte_size_text(std::uint64_t bytes);

/// Throws std::out_of_range unless the range [offset, offset + count) lies in a buffer of size
/// samples.
void check_buffer_range(std::size_t offset, std::size_t count, std::size_t size);

/// Grants the backends access to the private parts of the interface classes.
struct GpuAccess {
    [[nodiscard]] static GpuDevice make_device(std::shared_ptr<GpuDeviceState> state) noexcept {
        return GpuDevice(std::move(state));
    }
    [[nodiscard]] static GpuBuffer make_buffer(std::shared_ptr<GpuBufferState> state) noexcept {
        return GpuBuffer(std::move(state));
    }
    [[nodiscard]] static GpuKernel
    make_kernel(std::shared_ptr<const GpuKernelState> state) noexcept {
        return GpuKernel(std::move(state));
    }

    /// The state of an object; throw std::logic_error for a moved-from object.
    [[nodiscard]] static GpuDeviceState& state(const GpuDevice& device);
    [[nodiscard]] static const std::shared_ptr<GpuDeviceState>&
    shared_state(const GpuDevice& device);
    [[nodiscard]] static GpuBufferState& state(const GpuBuffer& buffer);
    [[nodiscard]] static const GpuKernelState& state(const GpuKernel& kernel);

    /// The state of a buffer, or null for a moved-from buffer.
    [[nodiscard]] static GpuBufferState* state_or_null(const GpuBuffer& buffer) noexcept {
        return buffer.state_.get();
    }
};

// Transfers and kernel runs for the tile loop (tiled_kernel.h), beyond the public interface. The
// backend implements them; they follow its rules for threads and errors.

/// Fills samples, the part of a range being written that starts at sample first of the range.
/// Called from several threads at once, for parts that do not overlap.
using GpuSampleSource = std::function<void(std::size_t first, std::span<float> samples)>;
/// Takes samples, the part of a range being read that starts at sample first of the range.
/// Called from several threads at once, for parts that do not overlap.
using GpuSampleSink = std::function<void(std::size_t first, std::span<const float> samples)>;

/// Writes count samples into the buffer from sample offset on, which source provides part by
/// part straight into the memory the device copies from (or into the buffer itself, where the
/// host maps it), on several threads. Returns when the samples are in the buffer. Throws like
/// GpuBuffer::write, and what source throws.
void write_buffer(GpuBuffer& buffer, std::size_t offset, std::size_t count,
                  const GpuSampleSource& source);

/// Reads count samples of the buffer from sample offset on and hands them to sink part by part,
/// on several threads. Waits for the work submitted before, kernel sequences included. Throws like
/// GpuBuffer::read, and what sink throws.
void read_buffer(const GpuBuffer& buffer, std::size_t offset, std::size_t count,
                 const GpuSampleSink& sink);

/// A buffer like GpuDevice::create_buffer makes, for samples the host writes and kernels only
/// read (with GpuBuffer::write or write_buffer; reading it back is allowed but may be slow). Where
/// the device has memory of its own that the host can write directly, as a graphics card with a
/// resizable BAR, the buffer lies there and the host writes it without staging memory and without
/// waiting for kernels that do not use it; elsewhere it is an ordinary buffer. Throws like
/// GpuDevice::create_buffer.
[[nodiscard]] GpuBuffer create_upload_buffer(GpuDevice& device, std::size_t size);

/// Whether the host writes the buffer directly, without staging memory: then writing it waits
/// only for the kernels that use it, and overlaps every other kernel.
[[nodiscard]] bool host_writes_directly(const GpuBuffer& buffer);

/// Makes a buffer; create_buffer and create_upload_buffer call it. The backend implements it.
[[nodiscard]] GpuBuffer make_buffer(const std::shared_ptr<GpuDeviceState>& device, std::size_t size,
                                    bool host_writes);

/// One run of a kernel in a sequence: its parameter block and its work groups.
struct GpuDispatch {
    std::span<const std::byte> parameters;
    GpuWorkGroups groups;
};

/// Submits the runs of the kernel on the buffers, one after the other, each seeing the writes of
/// those before, in one submission, and returns without waiting for them. Later operations on
/// the device are ordered after them; a buffer is destroyed only once they have finished.
/// finish_device_work waits for them. Checks the buffers and parameter blocks as GpuKernel::run
/// does, before anything is submitted.
void submit_kernel_sequence(const GpuKernel& kernel, std::span<GpuBuffer* const> buffers,
                            std::span<const GpuDispatch> dispatches);

/// submit_kernel_sequence for one run.
inline void submit_kernel(const GpuKernel& kernel, std::span<GpuBuffer* const> buffers,
                          std::span<const std::byte> parameters, const GpuWorkGroups& groups) {
    const GpuDispatch dispatch{.parameters = parameters, .groups = groups};
    submit_kernel_sequence(kernel, buffers, std::span(&dispatch, 1));
}

/// Waits until the device has finished all work submitted to it. Throws GpuError if the device
/// failed meanwhile.
void finish_device_work(const GpuDevice& device);
void finish_device_work(const GpuKernel& kernel);

class GpuMemoryTrace;

/// How create_kernel compiles a source beyond what GpuDevice::create_kernel does.
struct KernelCompilation {
    /// The float controls of the native way of the exact kernels (gpu/float64_native.glsl):
    /// DenormPreserve, SignedZeroInfNanPreserve and RoundingModeRTE for 32 and 64 bits, and
    /// NoContraction on every floating-point conversion and arithmetic instruction
    /// (gpu/vulkan/spirv_float_controls.h). The device must offer them
    /// (GpuDeviceInfo::float64_float_controls), else std::invalid_argument.
    bool exact_float_controls = false;
    /// Whether the device keeps the pipeline for later kernels of the same source and
    /// compilation, as GpuDevice::create_kernel does. A kernel not kept is built anew, is not
    /// counted by compiled_kernel_count, and is destroyed with its last copy; it may only be run
    /// with GpuKernel::run.
    bool keep = true;
    /// Receives checkpoints only on a cache miss. Never retained by the compiled kernel.
    const GpuMemoryTrace* trace = nullptr;
};

/// GpuDevice::create_kernel with the choices of compilation; GpuDevice::create_kernel is this
/// with the defaults. Throws as GpuDevice::create_kernel.
[[nodiscard]] GpuKernel create_kernel(GpuDevice& device, std::string_view name,
                                      std::string_view source,
                                      const KernelCompilation& compilation);

/// The device and its driver, told apart from every other device and driver version of the
/// machine, for what is learnt about a device once per process (gpu/float64_way.h).
[[nodiscard]] std::string device_identity(const GpuDevice& device);

/// For tests: whether the exact kernels take the emulation on this device whatever it offers
/// (gpu/float64_way.h). Off when a device is opened.
void force_float64_emulation(GpuDevice& device, bool forced);
[[nodiscard]] bool float64_emulation_forced(const GpuDevice& device);

/// Passes a note to the note handler the device was opened with (GpuDeviceOptions::note_handler),
/// if it has one.
void note_device(const GpuDevice& device, const std::string& note);

// How much of a device's memory a process may take. A process asks when it decides where it runs
// and how large its buffers are: where the driver reports what is free on the device's own heaps
// (VK_EXT_memory_budget), what is free less a reserve of 10 % of the device's memory, at least
// 512 MiB, so that the desktop and other programs keep room; elsewhere half of the device's
// memory. Every process that sizes its buffers by the device's memory takes this allowance
// (tiled_kernel.h, Dynamic Range Compression, the integration of frames, the resampling of the
// registration). The answer may be out of date as soon as it is given, when another program takes
// memory meanwhile; an allocation that fails then throws GpuMemoryError, and the process runs on
// the CPU (Process::apply, and the integration and registration of frames by themselves).
//
// Runs of this program on one device share the allowance through reservations
// (reserve_gpu_memory). A run states the least it needs and what it would like, and reserves
// before it makes its buffers; it may take what a run may take with none of this program's runs
// on the device (the memory the driver reports free, and what this program's runs hold of their
// reservations, less the reserve), less what the other runs have reserved. Two runs that start
// together therefore do not both count the same free memory. Where the least does not fit only
// because other runs of this program hold or have reserved memory, the run waits until they have
// ended; where it would not fit even without them, it leaves the device at once.
//
// One reservation per run: the first function on a run's call chain that sizes buffers by the
// allowance (the tile loop, Masked Stretch, Dynamic Range Compression, the integration of
// frames, the resampling of the registration) reserves, and hands the reservation down in
// GpuExecution::reservation. A function below it that asks again (the tile loop under Masked
// Stretch) draws from that reservation: it neither waits nor reserves anew, so a run never waits
// for itself; what it takes beyond the reservation is entered in the ledger as long as it holds
// it, so that no other run counts it as free. A run that waits holds no reservation and every
// run that holds one goes on without waiting, so the waits end. A run that leaves the device
// ends its reservation then, not when it returns.
//
// The buffers' memory enters the ledger (GpuMemoryLedger::allocated) in one step with its
// allocation, and leaves it in one step with its release, under the ledger's mutex, so that a
// run that decides while another allocates or frees never sees memory that the driver already
// counts as used, or no longer counts, on the wrong side of the ledger.

/// What a process may take of a device's memory, and what it comes from.
struct GpuMemoryAllowance {
    /// Bytes the buffers of one process may take together, when none of this program's other
    /// runs holds memory on the device.
    std::uint64_t bytes = 0;
    /// Bytes of the device's own memory (GpuDeviceInfo::device_local_memory).
    std::uint64_t device_memory = 0;
    /// Bytes free on the device's own heaps as the driver reported them when asked, summed over
    /// the heaps as GpuDeviceInfo::device_local_memory sums their sizes; empty where the driver
    /// does not report them (then bytes is half of device_memory).
    std::optional<std::uint64_t> free;
    /// Bytes that other runs of this program held of their reservations when asked: not in
    /// free, but in bytes, since they come free when those runs end.
    std::uint64_t held = 0;
};

/// What stays free of a device's memory besides a process: 10 % of it, at least 512 MiB.
[[nodiscard]] std::uint64_t gpu_memory_reserve(std::uint64_t device_memory) noexcept;

/// The allowance by the rule above, for a device with device_memory bytes of its own of which
/// free bytes are free (empty where the driver does not say).
[[nodiscard]] GpuMemoryAllowance gpu_memory_allowance(std::uint64_t device_memory,
                                                      std::optional<std::uint64_t> free) noexcept;

/// The allowance of the device now: asks the driver what is free, unless the allowance was fixed
/// (fix_gpu_memory_allowance), and adds what this program's runs hold of their reservations
/// (GpuMemoryAllowance::held). What other runs have reserved is not taken off: a run takes it
/// into account through reserve_gpu_memory. Throws std::logic_error for a moved-from device.
[[nodiscard]] GpuMemoryAllowance gpu_memory_allowance(const GpuDevice& device);

/// The allowance in words, to follow the device's name in a sentence: "had 6.1 GiB of memory
/// free, of which a process may take 4.1 GiB", "had 3.6 GiB of memory free and 15.8 GiB held by
/// other runs of this program, of which a process may take 17.4 GiB" or "has 20.0 GiB of memory
/// and does not report how much is free, so a process may take half of it, 10.0 GiB".
[[nodiscard]] std::string gpu_memory_allowance_text(const GpuMemoryAllowance& allowance);

/// For tests: the allowance gpu_memory_allowance(device) gives from now on, whatever the driver
/// reports, so that a run decides alike on every machine; empty asks the driver again. A fixed
/// allowance stands for the device with none of this program's runs on it: what runs hold of
/// their reservations is not added to it (held stays as given).
void fix_gpu_memory_allowance(GpuDevice& device, std::optional<GpuMemoryAllowance> allowance);

/// What this program's runs hold on one device: their reservations and the buffers that exist.
/// The backend keeps one per device (memory_ledger) and counts the buffers it makes.
struct GpuMemoryLedger {
    std::mutex mutex;
    /// Notified when a reservation ends or a buffer is destroyed.
    std::condition_variable changed;
    /// Bytes of the reservations held, under mutex.
    std::uint64_t reserved = 0;
    /// The reservations held, under mutex.
    std::size_t reservations = 0;
    /// Bytes of the buffers of the device that exist, as their memory was allocated, under mutex.
    std::uint64_t allocated = 0;
    /// The allowance fixed for tests (fix_gpu_memory_allowance), under mutex.
    std::optional<GpuMemoryAllowance> fixed;
    /// For tests (watch_gpu_buffer_memory): called with mutex held, right after the memory of a
    /// buffer has been allocated or freed and allocated changed with it.
    std::function<void()> buffer_memory_changed;
    /// Fixed when the device opens. Called without the ledger lock.
    std::function<void(const std::string&)> memory_trace;
};

/// The ledger of a device; the backend implements it. Throws std::logic_error for a moved-from
/// device.
[[nodiscard]] const std::shared_ptr<GpuMemoryLedger>& memory_ledger(const GpuDevice& device);

/// Sums over device-local heaps. Clamp the headroom on each heap separately, as a heap
/// over budget does not take away the space still available on another one.
struct DriverMemory {
    std::uint64_t usage = 0;
    std::uint64_t budget = 0;
    std::uint64_t free = 0;
};

[[nodiscard]] std::optional<DriverMemory> driver_memory(const GpuDevice& device);

/// One run, including its initial compilation. Declare before the buffers and reservation so
/// the last sample sees their release, including on an exception or cancellation.
class GpuMemoryTrace {
  public:
    GpuMemoryTrace(const GpuDevice& device, std::string_view label);
    ~GpuMemoryTrace();
    GpuMemoryTrace(const GpuMemoryTrace&) = delete;
    GpuMemoryTrace& operator=(const GpuMemoryTrace&) = delete;
    [[nodiscard]] bool enabled() const { return !prefix_.empty(); }
    void sample(std::string_view step) const noexcept;

  private:
    const GpuDevice& device_;
    std::string prefix_;
    int exceptions_;
    std::chrono::steady_clock::time_point start_;
};

/// Memory reserved for one run on a device (reserve_gpu_memory), released when the reservation
/// is destroyed or released. Moving it moves the reservation.
class GpuMemoryReservation {
  public:
    GpuMemoryReservation() = default;
    ~GpuMemoryReservation();
    GpuMemoryReservation(const GpuMemoryReservation&) = delete;
    GpuMemoryReservation& operator=(const GpuMemoryReservation&) = delete;
    GpuMemoryReservation(GpuMemoryReservation&& other) noexcept;
    GpuMemoryReservation& operator=(GpuMemoryReservation&& other) noexcept;

    /// Whether the run may stay on the device: memory was reserved for it, or drawn from the
    /// reservation of the run it is part of. False where the run must leave the device.
    [[nodiscard]] bool granted() const noexcept { return granted_; }
    /// Bytes the run may take: at least what it needed, at most what it wanted; 0 if not
    /// granted.
    [[nodiscard]] std::uint64_t bytes() const noexcept { return bytes_; }
    /// The allowance the decision came from, for messages: where the run must leave the device,
    /// what a run may take with none of this program's other runs on it.
    [[nodiscard]] const GpuMemoryAllowance& allowance() const noexcept { return allowance_; }
    /// Whether this is a reservation of its own, rather than one drawn from the run's.
    [[nodiscard]] bool own() const noexcept { return own_; }
    /// Bytes it has entered in the device's ledger: all of a reservation of its own, what one
    /// drawn from the run's takes beyond the run's reservation, 0 once released.
    [[nodiscard]] std::uint64_t entered() const noexcept { return entered_; }
    /// Ends the reservation before it is destroyed: what it entered in the ledger is free for
    /// other runs from then on.
    void release() noexcept;

  private:
    friend GpuMemoryReservation reserve_gpu_memory(const ExecutionContext& context,
                                                   std::uint64_t least, std::uint64_t wanted);

    /// The ledger of a reservation that entered bytes in it; null otherwise.
    std::shared_ptr<GpuMemoryLedger> ledger_;
    /// The ledger of the device the memory was granted on, for telling nested requests apart.
    const GpuMemoryLedger* device_ = nullptr;
    std::uint64_t bytes_ = 0;
    std::uint64_t entered_ = 0;
    bool own_ = false;
    bool granted_ = false;
    GpuMemoryAllowance allowance_;
};

/// Reserves between least and wanted bytes of context.gpu.device's memory for a run (see above),
/// before the run makes its buffers. Where the context carries a reservation on the same device
/// (GpuExecution::reservation), the memory is drawn from it without waiting: up to what it
/// holds, beyond that from what a run may take now apart from it, the part beyond entered in the
/// ledger until the drawn reservation ends. Otherwise, where least fits
/// what a run may take now, the run gets as much as it wants of that; where it does not fit only
/// because other runs of this program hold or have reserved memory, the run waits for them,
/// saying so through context.report_waiting (ExecutionWait::device_memory), polling
/// cancellation; and where it does not fit even without them, the reservation is not granted
/// and its allowance says why. A granted request marks the run as computing on the device
/// (GpuExecution::use). Throws ProcessCancelled when the run is cancelled while it waits, and
/// std::invalid_argument for a context without a device.
[[nodiscard]] GpuMemoryReservation reserve_gpu_memory(const ExecutionContext& context,
                                                      std::uint64_t least, std::uint64_t wanted);

/// The context for the work of a run within its reservation: the context with the reservation
/// in GpuExecution::reservation, where it is one of its own; the context as it is otherwise.
[[nodiscard]] ExecutionContext within(const ExecutionContext& context,
                                      const GpuMemoryReservation& reservation);

/// For tests: the bytes and the number of the reservations held on the device now.
[[nodiscard]] std::pair<std::uint64_t, std::size_t> gpu_memory_reserved(const GpuDevice& device);

/// For tests: watch runs each time the memory of a buffer of the device has been allocated or
/// freed, while the ledger's mutex is still held for that step; empty stops it. It must not take
/// that mutex itself.
void watch_gpu_buffer_memory(GpuDevice& device, std::function<void()> watch);

/// For tests: while failing is set, every buffer the device is asked for fails with
/// GpuMemoryError, as when another program took the memory after the process asked what is free.
void fail_gpu_buffer_allocations(GpuDevice& device, bool failing);

} // namespace starbench::detail
