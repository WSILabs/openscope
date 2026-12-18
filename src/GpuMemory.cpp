#include "GpuMemory.h"

#ifdef Q_OS_WIN
#include <dxgi1_4.h>
#include <wrl/client.h>

std::optional<GpuMemoryInfo> queryGpuMemory(quint32 luidLow, qint32 luidHigh) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return std::nullopt;
    LUID luid;
    luid.LowPart = luidLow;
    luid.HighPart = luidHigh;
    ComPtr<IDXGIAdapter3> adapter;
    if (FAILED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)))) return std::nullopt;
    DXGI_QUERY_VIDEO_MEMORY_INFO local{}, nonLocal{};
    if (FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)) || local.Budget == 0) return std::nullopt;
    adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocal);
    DXGI_ADAPTER_DESC1 desc{};
    adapter->GetDesc1(&desc);
    GpuMemoryInfo out;
    out.budget = local.Budget;
    out.usage = local.CurrentUsage;
    out.dedicated = desc.DedicatedVideoMemory;
    out.integrated = nonLocal.Budget == 0;  // one memory: UMA
    return out;
}
#else
std::optional<GpuMemoryInfo> queryGpuMemory(quint32, qint32) { return std::nullopt; }
#endif
