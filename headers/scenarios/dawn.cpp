// The same as dawn.steps, by hand: Dawn's C++ interface, and a few questions to dawn::native.
#include <cstdint>
#include <cstdio>
#include <vector>

#include "dawn/native/DawnNative.h"
#include "webgpu/webgpu_cpp.h"

static void print(long long n) { std::printf("%lld\n", n); }
static void text(wgpu::StringView s) { std::printf("%.*s\n", static_cast<int>(s.length), s.data); }

// Each gets its object by value and keeps another reference.
static void got_adapter(wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message, wgpu::Adapter* to) {
    print(static_cast<int>(status));
    print(message.length);
    *to = adapter;
}
static void got_device(wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message, wgpu::Device* to) {
    print(static_cast<int>(status));
    print(message.length);
    *to = device;
}
static void mapped(wgpu::MapAsyncStatus status, wgpu::StringView message, int* times) {
    print(static_cast<int>(status));
    print(message.length);
    *times += 1;
}
static void wrong(const wgpu::Device& device, wgpu::ErrorType type, wgpu::StringView message, int* times) {
    print(bool(device));
    print(static_cast<int>(type));
    text(message);
    *times += 1;
}
static void lost(const wgpu::Device&, wgpu::DeviceLostReason reason, wgpu::StringView message, int* times) {
    print(static_cast<int>(reason));
    text(message);
    *times += 1;
}

static const char shader[] = "@group(0) @binding(0) var<storage, read_write> all : array<u32>; @group(0) @binding(1) var<uniform> by : vec4u; "
                             "@compute @workgroup_size(4) fn main(@builtin(global_invocation_id) at : vec3u) { all[at.x] = all[at.x] * by.x + at.x + by.y; }";

static int work(wgpu::Instance instance, wgpu::Adapter adapter) {
    wgpu::Future future;
    int times = 0;
    wgpu::DeviceDescriptor wanted;
    wanted.label = "the device";
    // Without Microsoft's newer compiler of shaders, whose DLLs Windows does not have. Elsewhere it changes nothing.
    const char* const off = "use_dxc";
    wgpu::DawnTogglesDescriptor toggles;
    toggles.disabledToggleCount = 1;
    toggles.disabledToggles = &off;
    wanted.nextInChain = &toggles;
    wanted.SetUncapturedErrorCallback(wrong, &times);
    wanted.SetDeviceLostCallback(wgpu::CallbackMode::AllowSpontaneous, lost, &times);
    wgpu::Device device;
    future = adapter.RequestDevice(&wanted, wgpu::CallbackMode::WaitAnyOnly, got_device, &device);
    print(static_cast<int>(instance.WaitAny(future, UINT64_MAX)));
    if (!device) {
        std::printf("not here: the adapter gives no device\n");
        return 77;
    }
    wgpu::Limits limits;
    print(static_cast<int>(device.GetLimits(&limits)));
    print(limits.maxComputeWorkgroupSizeX);
    wgpu::Queue queue = device.GetQueue();

    wgpu::ShaderSourceWGSL source;
    source.code = shader;
    wgpu::ShaderModuleDescriptor of;
    of.nextInChain = &source;
    wgpu::ShaderModule module = device.CreateShaderModule(&of);
    wgpu::ComputePipelineDescriptor steps;
    steps.compute.module = module;
    steps.compute.entryPoint = "main";
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&steps);

    wgpu::BufferDescriptor size;
    size.size = 64;
    size.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc;
    size.mappedAtCreation = true;
    wgpu::Buffer numbers = device.CreateBuffer(&size);
    unsigned* before = static_cast<unsigned*>(numbers.GetMappedRange(0, wgpu::kWholeMapSize));
    for (int i = 0; i < 4; ++i) before[i] = 100u + i;
    numbers.Unmap();
    size.mappedAtCreation = false;
    size.size = 16;
    size.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    wgpu::Buffer by = device.CreateBuffer(&size);
    const unsigned factors[4] = {3, 7};
    queue.WriteBuffer(by, 0, factors, 16);
    size.size = 64;
    size.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
    wgpu::Buffer back = device.CreateBuffer(&size);
    print(back.GetSize());
    print(static_cast<long long>(back.GetUsage()));

    wgpu::BindGroupEntry entries[2];
    entries[0].binding = 0;
    entries[0].buffer = numbers;
    entries[1].binding = 1;
    entries[1].buffer = by;
    wgpu::BindGroupDescriptor group;
    group.layout = pipeline.GetBindGroupLayout(0);
    group.entryCount = 2;
    group.entries = entries;
    wgpu::BindGroup bound = device.CreateBindGroup(&group);
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bound);
        pass.DispatchWorkgroups(4);
        pass.End();
        encoder.CopyBufferToBuffer(numbers, 0, back, 0, 64);
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);
    }
    future = back.MapAsync(wgpu::MapMode::Read, 0, 64, wgpu::CallbackMode::WaitAnyOnly, mapped, &times);
    print(static_cast<int>(instance.WaitAny(future, UINT64_MAX)));
    const unsigned* result = static_cast<const unsigned*>(back.GetConstMappedRange(0, wgpu::kWholeMapSize));
    for (int i = 0; i < 16; ++i) print(result[i]);
    back.Unmap();

    size.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::Storage;
    size.label = "a wrong one";
    wgpu::Buffer none = device.CreateBuffer(&size);
    print(dawn::native::CheckIsErrorForTesting(none.Get()));
    print(times);
    device.Destroy();
    print(times);
    return 0;
}

int main() {
    wgpu::InstanceFeatureName waits = wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor how;
    how.requiredFeatureCount = 1;
    how.requiredFeatures = &waits;
    dawn::native::Instance native(&how);
    wgpu::Instance instance = wgpu::CreateInstance(&how); // what most programs do; only the other one lists its adapters
    print(instance.HasWGSLLanguageFeature(wgpu::WGSLLanguageFeatureName::Packed4x8IntegerDotProduct));

    // The last one is in software where there is one: WARP on Windows, llvmpipe with Mesa.
    wgpu::RequestAdapterOptions options;
    options.backendType = LR_BACKEND;
    std::vector<dawn::native::Adapter> every = native.EnumerateAdapters(&options);
    if (every.empty()) {
        std::printf("not here: Dawn finds no adapter for its backend on this system\n");
        return 77;
    }
    wgpu::Adapter adapter(every.back().Get());
    wgpu::AdapterInfo info;
    print(static_cast<int>(adapter.GetInfo(&info)));
    print(static_cast<int>(info.backendType));
    print(static_cast<int>(info.adapterType));
    text(info.vendor);
    text(info.architecture);
    text(info.device);
    std::fprintf(stderr, "uses backend %d, %.*s\n", static_cast<int>(info.backendType), static_cast<int>(info.device.length), info.device.data);

    wgpu::Adapter first;
    wgpu::Future future = instance.RequestAdapter(&options, wgpu::CallbackMode::WaitAnyOnly, got_adapter, &first);
    print(static_cast<int>(instance.WaitAny(future, UINT64_MAX)));
    print(first.HasFeature(wgpu::FeatureName::CoreFeaturesAndLimits));

    if (const int why = work(native.Get(), adapter)) return why;
    print(native.GetDeviceCountForTesting()); // none: no callback kept one
}
