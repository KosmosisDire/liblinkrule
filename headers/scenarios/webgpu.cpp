// The same as webgpu.steps, by hand: WebGPU's C interface, as Dawn has it.
#include <cstdint>
#include <cstdio>

#include "webgpu/webgpu.h"

static void print(long long n) { std::printf("%lld\n", n); }
static void text(WGPUStringView s) { std::printf("%.*s\n", static_cast<int>(s.length), s.data); }
static WGPUStringView words(const char* s) { return {s, WGPU_STRLEN}; }

static void got_adapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* to, void* mark) {
    print(status);
    print(message.length);
    print(*static_cast<int*>(mark));
    *static_cast<WGPUAdapter*>(to) = adapter;
}
static void got_device(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* to, void* mark) {
    print(status);
    print(message.length);
    print(*static_cast<int*>(mark));
    *static_cast<WGPUDevice*>(to) = device;
}
static void done(WGPUQueueWorkDoneStatus status, WGPUStringView, void*, void* mark) {
    print(status);
    print(*static_cast<int*>(mark));
}
static void mapped(WGPUMapAsyncStatus status, WGPUStringView message, void*, void* mark) {
    print(status);
    print(message.length);
    print(*static_cast<int*>(mark));
}
static void wrong(WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView message, void*, void* mark) {
    print(status);
    print(type);
    text(message);
    print(*static_cast<int*>(mark));
}
static void lost(WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView message, void*, void* mark) {
    print(reason);
    text(message);
    print(*static_cast<int*>(mark));
}

int main() {
    static int mark = 1;
    const WGPUInstanceFeatureName waits = WGPUInstanceFeatureName_TimedWaitAny;
    WGPUInstanceDescriptor how = {};
    how.requiredFeatureCount = 1;
    how.requiredFeatures = &waits;
    WGPUInstance instance = wgpuCreateInstance(&how);

    WGPUAdapter adapter = nullptr;
    WGPURequestAdapterCallbackInfo on_adapter = {nullptr, WGPUCallbackMode_WaitAnyOnly, got_adapter, &adapter, &mark};
    WGPUFutureWaitInfo wait = {};
    wait.future = wgpuInstanceRequestAdapter(instance, nullptr, on_adapter);
    print(wgpuInstanceWaitAny(instance, 1, &wait, UINT64_MAX));
    if (!adapter) {
        std::printf("not here: Dawn finds no adapter on this system\n");
        return 77;
    }
    print(wait.completed);
    WGPUAdapterInfo info = {};
    print(wgpuAdapterGetInfo(adapter, &info));
    print(info.backendType);
    print(info.adapterType);
    text(info.vendor);
    text(info.device);
    std::fprintf(stderr, "uses backend %d, %.*s\n", static_cast<int>(info.backendType), static_cast<int>(info.device.length), info.device.data);
    wgpuAdapterInfoFreeMembers(info);
    if (info.backendType == WGPUBackendType_Null) { // Dawn offers it if there is nothing else. It says yes to everything and computes nothing
        std::printf("not here: Dawn finds no adapter but its Null backend\n");
        return 77;
    }

    mark = 2;
    const char* const off = "use_dxc"; // as in dawn.cpp
    WGPUDawnTogglesDescriptor toggles = {};
    toggles.chain.sType = WGPUSType_DawnTogglesDescriptor;
    toggles.disabledToggleCount = 1;
    toggles.disabledToggles = &off;
    WGPUDeviceDescriptor wanted = {};
    wanted.nextInChain = &toggles.chain;
    wanted.label = words("the device");
    wanted.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
    wanted.deviceLostCallbackInfo.callback = lost;
    wanted.deviceLostCallbackInfo.userdata2 = &mark;
    WGPUDevice device = nullptr;
    wait = {};
    wait.future = wgpuAdapterRequestDevice(adapter, &wanted, {nullptr, WGPUCallbackMode_WaitAnyOnly, got_device, &device, &mark});
    print(wgpuInstanceWaitAny(instance, 1, &wait, UINT64_MAX));
    if (!device) {
        std::printf("not here: the adapter gives no device\n");
        return 77;
    }
    WGPUQueue queue = wgpuDeviceGetQueue(device);

    WGPUShaderSourceWGSL source = {};
    source.chain.sType = WGPUSType_ShaderSourceWGSL;
    source.code = words("@group(0) @binding(0) var<storage, read_write> all : array<u32>; @compute @workgroup_size(8) fn main(@builtin(global_invocation_id) at : vec3u) "
                        "{ var n = at.x + 1u; var steps = 0u; while (n != 1u) { n = select(n / 2u, 3u * n + 1u, n % 2u == 1u); steps++; } all[at.x] += steps; }");
    WGPUShaderModuleDescriptor of = {};
    of.nextInChain = &source.chain;
    WGPUShaderModule module = wgpuDeviceCreateShaderModule(device, &of);
    WGPUComputePipelineDescriptor steps = {};
    steps.compute.module = module;
    steps.compute.entryPoint = words("main");
    WGPUComputePipeline pipeline = wgpuDeviceCreateComputePipeline(device, &steps);

    WGPUBufferDescriptor size = {};
    size.size = 64;
    size.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst;
    WGPUBuffer numbers = wgpuDeviceCreateBuffer(device, &size);
    const unsigned first[2] = {1000, 2000};
    wgpuQueueWriteBuffer(queue, numbers, 0, first, 8);
    size.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    WGPUBuffer back = wgpuDeviceCreateBuffer(device, &size);

    WGPUBindGroupEntry entry = {};
    entry.buffer = numbers;
    entry.size = WGPU_WHOLE_SIZE;
    WGPUBindGroupDescriptor group = {};
    group.layout = wgpuComputePipelineGetBindGroupLayout(pipeline, 0);
    group.entryCount = 1;
    group.entries = &entry;
    WGPUBindGroup bound = wgpuDeviceCreateBindGroup(device, &group);
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(device, nullptr);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(encoder, nullptr);
    wgpuComputePassEncoderSetPipeline(pass, pipeline);
    wgpuComputePassEncoderSetBindGroup(pass, 0, bound, 0, nullptr);
    wgpuComputePassEncoderDispatchWorkgroups(pass, 2, 1, 1);
    wgpuComputePassEncoderEnd(pass);
    wgpuCommandEncoderCopyBufferToBuffer(encoder, numbers, 0, back, 0, 64);
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(queue, 1, &commands);
    mark = 3;
    wait = {};
    wait.future = wgpuQueueOnSubmittedWorkDone(queue, {nullptr, WGPUCallbackMode_WaitAnyOnly, done, nullptr, &mark});
    print(wgpuInstanceWaitAny(instance, 1, &wait, UINT64_MAX));
    mark = 4;
    wait = {};
    wait.future = wgpuBufferMapAsync(back, WGPUMapMode_Read, 0, 64, {nullptr, WGPUCallbackMode_WaitAnyOnly, mapped, nullptr, &mark});
    print(wgpuInstanceWaitAny(instance, 1, &wait, UINT64_MAX));
    const unsigned* result = static_cast<const unsigned*>(wgpuBufferGetConstMappedRange(back, 0, 64));
    for (int i = 0; i < 16; ++i) print(result[i]);
    wgpuBufferUnmap(back);

    mark = 5;
    wgpuDevicePushErrorScope(device, WGPUErrorFilter_Validation);
    size.label = words("one of no size that fits");
    size.size = 7;
    size.mappedAtCreation = 1;
    WGPUBuffer none = wgpuDeviceCreateBuffer(device, &size);
    wait = {};
    wait.future = wgpuDevicePopErrorScope(device, {nullptr, WGPUCallbackMode_WaitAnyOnly, wrong, nullptr, &mark});
    print(wgpuInstanceWaitAny(instance, 1, &wait, UINT64_MAX));
    mark = 6;
    wgpuDeviceDestroy(device);

    wgpuBufferRelease(none);
    wgpuCommandBufferRelease(commands);
    wgpuComputePassEncoderRelease(pass);
    wgpuCommandEncoderRelease(encoder);
    wgpuBindGroupRelease(bound);
    wgpuBindGroupLayoutRelease(group.layout);
    wgpuBufferRelease(back);
    wgpuBufferRelease(numbers);
    wgpuComputePipelineRelease(pipeline);
    wgpuShaderModuleRelease(module);
    wgpuQueueRelease(queue);
    wgpuDeviceRelease(device);
    wgpuAdapterRelease(adapter);
    wgpuInstanceRelease(instance);
}
