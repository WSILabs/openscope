// How much video memory the slide view can use before frames stall
// (Windows: DXGI). Past it the driver pages textures and frames take
// seconds, so the tile cache is held under it whatever the preference says.
#pragma once

#include <QtGlobal>

#include <algorithm>
#include <optional>

struct GpuMemoryInfo {
    quint64 budget = 0;     // what the OS will keep resident for us (local segment)
    quint64 usage = 0;      // what we use now: every resource of the process
    quint64 dedicated = 0;  // the adapter's own memory (an integrated GPU's carve-out)
    bool integrated = false;  // shares system memory (no non-local segment)

    // Memory the GPU works from at full speed. On an integrated GPU with a
    // carve-out the OS reports dedicated + shared memory as one budget (17 GB
    // on a Ryzen 7 5700U with 32 GB), but past the carve-out (3 GB there) the
    // driver pages and frames stall for seconds. A small carve-out (Intel's
    // 128 MB) isn't the working set: those drivers use shared memory as is.
    quint64 working() const {
        if (integrated && dedicated >= (1ull << 30)) return std::min(budget, dedicated);
        return budget;
    }
};

// The adapter by the LUID Qt's D3D backends report. None elsewhere.
std::optional<GpuMemoryInfo> queryGpuMemory(quint32 luidLow, qint32 luidHigh);
