// SPDX-License-Identifier: GPL-3.0-or-later

// The GPU interface of a build without GPU support (STARBENCH_WITH_VULKAN=OFF): there are no
// devices, and opening one fails. No GpuDevice, GpuBuffer or GpuKernel can exist in such a build,
// so their member functions are never reached; they are defined because the interface is the same
// in every build.

#include "gpu/gpu_common.h"

#include <starbench/gpu.h>

#include <stdexcept>

namespace starbench {

namespace {

[[noreturn]] void no_object() {
    throw std::logic_error("there are no GPU objects in a build without GPU support");
}

} // namespace

GpuDeviceList list_gpu_devices() {
    GpuDeviceList list;
    list.problem = std::string(detail::no_gpu_support_message);
    return list;
}

GpuDevice open_gpu_device(const GpuDeviceOptions& /*options*/) {
    throw GpuError(std::string(detail::no_gpu_support_message));
}

GpuDevice open_gpu_device(std::size_t /*index*/, const GpuDeviceOptions& /*options*/) {
    throw GpuError(std::string(detail::no_gpu_support_message));
}

const GpuDeviceInfo& GpuDevice::info() const { no_object(); }
bool GpuDevice::validation_enabled() const { no_object(); }
std::vector<std::string> GpuDevice::validation_messages() const { no_object(); }
GpuBuffer GpuDevice::create_buffer(std::size_t /*size*/) { no_object(); }
GpuKernel GpuDevice::create_kernel(std::string_view /*name*/, std::string_view /*source*/) {
    no_object();
}
std::size_t GpuDevice::compiled_kernel_count() const { no_object(); }

std::size_t GpuBuffer::size() const noexcept { return 0; }
void GpuBuffer::write(std::size_t /*offset*/, std::span<const float> /*samples*/) { no_object(); }
void GpuBuffer::read(std::size_t /*offset*/, std::span<float> /*samples*/) const { no_object(); }

const std::string& GpuKernel::name() const { no_object(); }
std::size_t GpuKernel::buffer_count() const { no_object(); }
std::size_t GpuKernel::parameter_size() const { no_object(); }
std::array<std::uint32_t, 3> GpuKernel::local_size() const { no_object(); }
void GpuKernel::run(std::span<GpuBuffer* const> /*buffers*/,
                    std::span<const std::byte> /*parameters*/,
                    const GpuWorkGroups& /*groups*/) const {
    no_object();
}

namespace detail {

void write_buffer(GpuBuffer& /*buffer*/, std::size_t /*offset*/, std::size_t /*count*/,
                  const GpuSampleSource& /*source*/) {
    no_object();
}
void read_buffer(const GpuBuffer& /*buffer*/, std::size_t /*offset*/, std::size_t /*count*/,
                 const GpuSampleSink& /*sink*/) {
    no_object();
}
GpuBuffer create_upload_buffer(GpuDevice& /*device*/, std::size_t /*size*/) { no_object(); }
bool host_writes_directly(const GpuBuffer& /*buffer*/) { no_object(); }
GpuBuffer make_buffer(const std::shared_ptr<GpuDeviceState>& /*device*/, std::size_t /*size*/,
                      bool /*host_writes*/) {
    no_object();
}
void submit_kernel_sequence(const GpuKernel& /*kernel*/, std::span<GpuBuffer* const> /*buffers*/,
                            std::span<const GpuDispatch> /*dispatches*/) {
    no_object();
}
void finish_device_work(const GpuDevice& /*device*/) { no_object(); }
void finish_device_work(const GpuKernel& /*kernel*/) { no_object(); }
GpuKernel create_kernel(GpuDevice& /*device*/, std::string_view /*name*/,
                        std::string_view /*source*/, const KernelCompilation& /*compilation*/) {
    no_object();
}
std::string device_identity(const GpuDevice& /*device*/) { no_object(); }
void force_float64_emulation(GpuDevice& /*device*/, bool /*forced*/) { no_object(); }
bool float64_emulation_forced(const GpuDevice& /*device*/) { no_object(); }
void note_device(const GpuDevice& /*device*/, const std::string& /*note*/) { no_object(); }
const std::shared_ptr<GpuMemoryLedger>& memory_ledger(const GpuDevice& /*device*/) { no_object(); }
std::optional<DriverMemory> driver_memory(const GpuDevice& /*device*/) { no_object(); }
void fail_gpu_buffer_allocations(GpuDevice& /*device*/, bool /*failing*/) { no_object(); }

} // namespace detail

} // namespace starbench
