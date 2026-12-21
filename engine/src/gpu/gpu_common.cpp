// SPDX-License-Identifier: GPL-3.0-or-later

#include "gpu/gpu_common.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <limits>
#include <stdexcept>
#include <utility>

namespace starbench {

std::string_view gpu_device_kind_name(GpuDeviceKind kind) noexcept {
    switch (kind) {
    case GpuDeviceKind::discrete:
        return "discrete";
    case GpuDeviceKind::integrated:
        return "integrated";
    case GpuDeviceKind::virtual_gpu:
        return "virtual";
    case GpuDeviceKind::software:
        return "software";
    case GpuDeviceKind::other:
        break;
    }
    return "other";
}

std::uint32_t gpu_group_count(std::size_t count, std::uint32_t group_size) {
    if (group_size == 0) {
        throw std::invalid_argument("gpu_group_count: the group size must be at least 1");
    }
    const std::size_t groups = count / group_size + (count % group_size != 0 ? 1 : 0);
    if (groups > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("gpu_group_count: " + std::to_string(count) +
                                " items need more than 2^32 - 1 groups of " +
                                std::to_string(group_size));
    }
    return static_cast<std::uint32_t>(groups);
}

GpuDevice::GpuDevice(std::shared_ptr<detail::GpuDeviceState> state) noexcept
    : state_(std::move(state)) {}
GpuDevice::GpuDevice(GpuDevice&& other) noexcept = default;
GpuDevice& GpuDevice::operator=(GpuDevice&& other) noexcept = default;
GpuDevice::~GpuDevice() = default;

GpuBuffer::GpuBuffer(std::shared_ptr<detail::GpuBufferState> state) noexcept
    : state_(std::move(state)) {}
GpuBuffer::GpuBuffer(GpuBuffer&& other) noexcept = default;
GpuBuffer& GpuBuffer::operator=(GpuBuffer&& other) noexcept = default;
GpuBuffer::~GpuBuffer() = default;

GpuKernel::GpuKernel(std::shared_ptr<const detail::GpuKernelState> state) noexcept
    : state_(std::move(state)) {}
GpuKernel::GpuKernel(const GpuKernel& other) = default;
GpuKernel& GpuKernel::operator=(const GpuKernel& other) = default;
GpuKernel::GpuKernel(GpuKernel&& other) noexcept = default;
GpuKernel& GpuKernel::operator=(GpuKernel&& other) noexcept = default;
GpuKernel::~GpuKernel() = default;

void GpuKernel::run(std::initializer_list<GpuBuffer*> buffers,
                    std::span<const std::byte> parameters, const GpuWorkGroups& groups) const {
    run(std::span<GpuBuffer* const>(buffers.begin(), buffers.size()), parameters, groups);
}

} // namespace starbench

namespace starbench::detail {

std::optional<std::size_t> automatic_choice(std::span<const GpuDeviceInfo> devices) {
    constexpr std::array preference{GpuDeviceKind::discrete, GpuDeviceKind::integrated,
                                    GpuDeviceKind::virtual_gpu, GpuDeviceKind::software,
                                    GpuDeviceKind::other};
    for (const GpuDeviceKind kind : preference) {
        for (std::size_t i = 0; i < devices.size(); ++i) {
            if (devices[i].kind == kind) {
                return i;
            }
        }
    }
    return std::nullopt;
}

std::string byte_size_text(std::uint64_t bytes) {
    // Integer arithmetic, so that the text does not depend on the locale of the program.
    constexpr std::array<std::pair<std::uint64_t, std::string_view>, 3> units{{
        {std::uint64_t{1} << 30U, " GiB"},
        {std::uint64_t{1} << 20U, " MiB"},
        {std::uint64_t{1} << 10U, " KiB"},
    }};
    for (const auto& [unit, name] : units) {
        if (bytes >= unit) {
            std::uint64_t whole = bytes / unit;
            std::uint64_t tenths = ((bytes % unit) * 10 + unit / 2) / unit;
            if (tenths == 10) {
                ++whole;
                tenths = 0;
            }
            return std::to_string(whole) + "." + std::to_string(tenths) + std::string(name);
        }
    }
    return std::to_string(bytes) + " bytes";
}

std::uint64_t gpu_memory_reserve(std::uint64_t device_memory) noexcept {
    return std::max(device_memory / 10, std::uint64_t{512} << 20U);
}

GpuMemoryAllowance gpu_memory_allowance(std::uint64_t device_memory,
                                        std::optional<std::uint64_t> free) noexcept {
    GpuMemoryAllowance allowance{
        .bytes = device_memory / 2, .device_memory = device_memory, .free = free};
    if (free) {
        const std::uint64_t reserve = gpu_memory_reserve(device_memory);
        allowance.bytes = *free > reserve ? *free - reserve : 0;
    }
    return allowance;
}

std::string gpu_memory_allowance_text(const GpuMemoryAllowance& allowance) {
    if (allowance.free) {
        const std::string held = allowance.held == 0 ? std::string()
                                                     : " and " + byte_size_text(allowance.held) +
                                                           " held by other runs of this program";
        return "had " + byte_size_text(*allowance.free) + " of memory free" + held +
               ", of which a process may take " + byte_size_text(allowance.bytes);
    }
    return "has " + byte_size_text(allowance.device_memory) +
           " of memory and does not report how much is free, so a process may take half of it, " +
           byte_size_text(allowance.bytes);
}

namespace {

/// The allowance of the device, with the ledger's mutex held: the fixed one, or from the driver's
/// report and what this program's runs hold of their reservations.
GpuMemoryAllowance allowance_under_lock(const GpuDevice& device, const GpuMemoryLedger& ledger) {
    if (ledger.fixed) {
        return *ledger.fixed;
    }
    const std::uint64_t memory = device.info().device_local_memory;
    const auto report = driver_memory(device);
    if (!report) {
        return gpu_memory_allowance(memory, std::nullopt);
    }
    // The buffers of the runs that hold reservations come free when those runs end; the driver
    // counts them as used. Buffers beyond the reservations are counted as another program's.
    const std::uint64_t held = std::min(ledger.allocated, ledger.reserved);
    GpuMemoryAllowance allowance = gpu_memory_allowance(memory, report->free + held);
    allowance.free = report->free;
    allowance.held = held;
    return allowance;
}

/// What a run may take now: the allowance less what the runs of this program have reserved,
/// apart from except.
std::uint64_t available(const GpuMemoryAllowance& allowance, const GpuMemoryLedger& ledger,
                        std::uint64_t except = 0) {
    const std::uint64_t others = ledger.reserved - std::min(except, ledger.reserved);
    return allowance.bytes > others ? allowance.bytes - others : 0;
}

/// How often a waiting run looks at its cancellation flag when nothing else wakes it.
constexpr auto cancel_poll = std::chrono::milliseconds(20);

} // namespace

GpuMemoryTrace::GpuMemoryTrace(const GpuDevice& device, std::string_view label)
    : device_(device), exceptions_(std::uncaught_exceptions()) {
    if (!label.empty() && memory_ledger(device)->memory_trace) {
        static std::atomic<std::uint64_t> next{1};
        start_ = std::chrono::steady_clock::now();
        prefix_ = std::string(label) + " #" + std::to_string(next++) +
                  " GPU=" + std::to_string(device.info().index) + " ";
    }
}

GpuMemoryTrace::~GpuMemoryTrace() {
    sample(std::uncaught_exceptions() > exceptions_ ? "interrupted" : "finished");
}

void GpuMemoryTrace::sample(std::string_view step) const noexcept {
    if (!enabled()) {
        return;
    }
    try {
        const auto& ledger = memory_ledger(device_);
        std::uint64_t buffers;
        std::uint64_t reserved;
        {
            const std::lock_guard lock(ledger->mutex);
            buffers = ledger->allocated;
            reserved = ledger->reserved;
        }
        const auto elapsed = std::chrono::steady_clock::now() - start_;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
        std::string line = prefix_ + "+" + std::to_string(ms) + "ms " + std::string(step) +
                           " buffers=" + byte_size_text(buffers) +
                           " reserved=" + byte_size_text(reserved);
        if (const auto report = driver_memory(device_)) {
            line += " heapUsage=" + byte_size_text(report->usage) +
                    " heapBudget=" + byte_size_text(report->budget);
        } else {
            line += " VK_EXT_memory_budget=n/a";
        }
        ledger->memory_trace(line);
    } catch (...) {
        // A failed diagnostic must not mask a computation error or prevent buffer release.
    }
}

GpuMemoryAllowance gpu_memory_allowance(const GpuDevice& device) {
    const std::shared_ptr<GpuMemoryLedger>& ledger = memory_ledger(device);
    const std::lock_guard lock(ledger->mutex);
    return allowance_under_lock(device, *ledger);
}

void fix_gpu_memory_allowance(GpuDevice& device, std::optional<GpuMemoryAllowance> allowance) {
    const std::shared_ptr<GpuMemoryLedger>& ledger = memory_ledger(device);
    {
        const std::lock_guard lock(ledger->mutex);
        ledger->fixed = allowance;
    }
    ledger->changed.notify_all();
}

void watch_gpu_buffer_memory(GpuDevice& device, std::function<void()> watch) {
    const std::shared_ptr<GpuMemoryLedger>& ledger = memory_ledger(device);
    const std::lock_guard lock(ledger->mutex);
    ledger->buffer_memory_changed = std::move(watch);
}

std::pair<std::uint64_t, std::size_t> gpu_memory_reserved(const GpuDevice& device) {
    const std::shared_ptr<GpuMemoryLedger>& ledger = memory_ledger(device);
    const std::lock_guard lock(ledger->mutex);
    return {ledger->reserved, ledger->reservations};
}

GpuMemoryReservation::~GpuMemoryReservation() { release(); }

GpuMemoryReservation::GpuMemoryReservation(GpuMemoryReservation&& other) noexcept
    : ledger_(std::move(other.ledger_)), device_(other.device_), bytes_(other.bytes_),
      entered_(other.entered_), own_(other.own_), granted_(other.granted_),
      allowance_(other.allowance_) {
    other.ledger_.reset();
    other.bytes_ = 0;
    other.entered_ = 0;
    other.own_ = false;
    other.granted_ = false;
}

GpuMemoryReservation& GpuMemoryReservation::operator=(GpuMemoryReservation&& other) noexcept {
    if (this != &other) {
        release();
        ledger_ = std::move(other.ledger_);
        device_ = other.device_;
        bytes_ = other.bytes_;
        entered_ = other.entered_;
        own_ = other.own_;
        granted_ = other.granted_;
        allowance_ = other.allowance_;
        other.ledger_.reset();
        other.bytes_ = 0;
        other.entered_ = 0;
        other.own_ = false;
        other.granted_ = false;
    }
    return *this;
}

void GpuMemoryReservation::release() noexcept {
    if (!ledger_) {
        return;
    }
    {
        const std::lock_guard lock(ledger_->mutex);
        ledger_->reserved -= std::min(entered_, ledger_->reserved);
        if (own_) {
            ledger_->reservations -= std::min<std::size_t>(1, ledger_->reservations);
        }
    }
    ledger_->changed.notify_all();
    ledger_.reset();
    entered_ = 0;
}

GpuMemoryReservation reserve_gpu_memory(const ExecutionContext& context, std::uint64_t least,
                                        std::uint64_t wanted) {
    if (context.gpu.device == nullptr) {
        throw std::invalid_argument("reserve_gpu_memory: the context has no GPU device");
    }
    const GpuDevice& device = *context.gpu.device;
    const std::shared_ptr<GpuMemoryLedger>& ledger = memory_ledger(device);
    wanted = std::max(wanted, least);
    GpuMemoryReservation reservation;
    reservation.device_ = ledger.get();
    const auto granted = [&](std::uint64_t bytes) {
        reservation.bytes_ = bytes;
        reservation.granted_ = true;
        if (context.gpu.use != nullptr) {
            context.gpu.use->device.store(true);
        }
    };

    const GpuMemoryReservation* outer = context.gpu.reservation;
    if (outer != nullptr && outer->granted() && outer->device_ == ledger.get()) {
        // Part of a run that holds a reservation on this device: drawn from it, never waiting.
        const std::lock_guard lock(ledger->mutex);
        reservation.allowance_ = allowance_under_lock(device, *ledger);
        if (least <= outer->bytes()) {
            granted(std::min(wanted, outer->bytes()));
        } else if (const std::uint64_t now = available(reservation.allowance_, *ledger,
                                                       outer->own() ? outer->bytes() : 0);
                   least <= now) {
            // Beyond the run's reservation: what it takes more is entered in the ledger until
            // this one ends, so that other runs do not count it as free.
            granted(std::min(wanted, now));
            reservation.entered_ = reservation.bytes_ - outer->bytes();
            ledger->reserved += reservation.entered_;
            reservation.ledger_ = ledger;
        }
        return reservation;
    }

    std::unique_lock lock(ledger->mutex);
    bool waiting = false;
    const auto stop_waiting = [&] {
        if (waiting) {
            lock.unlock();
            context.report_waiting(std::nullopt);
            lock.lock();
            waiting = false;
        }
    };
    for (;;) {
        if (context.cancel_requested()) {
            stop_waiting();
            throw ProcessCancelled();
        }
        reservation.allowance_ = allowance_under_lock(device, *ledger);
        const std::uint64_t now = available(reservation.allowance_, *ledger);
        if (least <= now) {
            ledger->reserved += std::min(wanted, now);
            ++ledger->reservations;
            reservation.ledger_ = ledger;
            reservation.own_ = true;
            granted(std::min(wanted, now));
            reservation.entered_ = reservation.bytes_;
            break;
        }
        if (least > reservation.allowance_.bytes || ledger->reservations == 0) {
            // Too little even with none of this program's runs on the device: the run leaves it.
            break;
        }
        if (!waiting) {
            waiting = true;
            lock.unlock();
            context.report_waiting(
                ExecutionWait{.process = {}, .target = {}, .device_memory = true});
            lock.lock();
            continue;
        }
        ledger->changed.wait_for(lock, cancel_poll);
    }
    if (waiting) {
        lock.unlock();
        context.report_waiting(std::nullopt);
    }
    return reservation;
}

ExecutionContext within(const ExecutionContext& context, const GpuMemoryReservation& reservation) {
    ExecutionContext inner = context;
    if (reservation.own()) {
        inner.gpu.reservation = &reservation;
    }
    return inner;
}

void check_buffer_range(std::size_t offset, std::size_t count, std::size_t size) {
    if (offset > size || count > size - offset) {
        throw std::out_of_range("GPU buffer: " + std::to_string(count) + " samples from sample " +
                                std::to_string(offset) + " on do not fit into a buffer of " +
                                std::to_string(size) + " samples");
    }
}

GpuDeviceState& GpuAccess::state(const GpuDevice& device) {
    if (!device.state_) {
        throw std::logic_error("GpuDevice: the device was moved from");
    }
    return *device.state_;
}

const std::shared_ptr<GpuDeviceState>& GpuAccess::shared_state(const GpuDevice& device) {
    if (!device.state_) {
        throw std::logic_error("GpuDevice: the device was moved from");
    }
    return device.state_;
}

GpuBufferState& GpuAccess::state(const GpuBuffer& buffer) {
    if (!buffer.state_) {
        throw std::logic_error("GpuBuffer: the buffer was moved from");
    }
    return *buffer.state_;
}

const GpuKernelState& GpuAccess::state(const GpuKernel& kernel) {
    if (!kernel.state_) {
        throw std::logic_error("GpuKernel: the kernel was moved from");
    }
    return *kernel.state_;
}

} // namespace starbench::detail
