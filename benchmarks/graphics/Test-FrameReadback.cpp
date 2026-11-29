// Measure the optional F11 history copy at native 1080p on the default device.
// Build with cl /O2 /EHsc /std:c++17 Test-FrameReadback.cpp d3d12.lib dxgi.lib
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;
static void check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) {
        std::fprintf(stderr, "%s failed with 0x%08lx\n", operation, static_cast<unsigned long>(hr));
        throw std::runtime_error(operation);
    }
}
#define CHECK(call) check((call), #call)

static D3D12_RESOURCE_DESC buffer(UINT64 bytes) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = bytes;
    d.Height = d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}
static ComPtr<ID3D12Resource> make(ID3D12Device* device, D3D12_HEAP_TYPE heap,
                                   const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES p{};
    p.Type = heap;
    p.CreationNodeMask = p.VisibleNodeMask = 1;
    ComPtr<ID3D12Resource> r;
    CHECK(device->CreateCommittedResource(&p, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&r)));
    return r;
}
static D3D12_TEXTURE_COPY_LOCATION footprintLocation(ID3D12Resource* r,
                                                       D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp) {
    D3D12_TEXTURE_COPY_LOCATION location{};
    location.pResource = r;
    location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    location.PlacedFootprint = fp;
    return location;
}
static int run() {
    ComPtr<ID3D12Device> device;
    CHECK(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device)));
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> adapter;
    CHECK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    CHECK(factory->EnumAdapterByLuid(device->GetAdapterLuid(), IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 id{};
    CHECK(adapter->GetDesc1(&id));
    if ((id.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || id.VendorId != 0x10de || id.DeviceId != 0x2b85)
        throw std::runtime_error("Unexpected graphics adapter");

    constexpr UINT width = 1920, height = 1080, rounds = 64, warm = 8, queryCount = rounds * 4;
    D3D12_RESOURCE_DESC tex{};
    tex.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    tex.Width = width;
    tex.Height = height;
    tex.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    tex.DepthOrArraySize = tex.MipLevels = tex.SampleDesc.Count = 1;
    auto source = make(device.Get(), D3D12_HEAP_TYPE_DEFAULT, tex, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    device->GetCopyableFootprints(&tex, 0, 1, 0, &fp, nullptr, nullptr, &total);
    auto upload = make(device.Get(), D3D12_HEAP_TYPE_UPLOAD, buffer(total), D3D12_RESOURCE_STATE_GENERIC_READ);
    std::array<ComPtr<ID3D12Resource>, 3> frames;
    for (auto& frame : frames)
        frame = make(device.Get(), D3D12_HEAP_TYPE_READBACK, buffer(total), D3D12_RESOURCE_STATE_COPY_DEST);
    std::vector<unsigned> pixels(width * height);
    for (unsigned i = 0; i < pixels.size(); ++i)
        pixels[i] = 0xff000000u | ((i * 2654435761u ^ (i / width) * 97u) & 0xffffffu);
    const D3D12_RANGE empty{0, 0};
    BYTE* bytes = nullptr;
    CHECK(upload->Map(0, &empty, reinterpret_cast<void**>(&bytes)));
    for (UINT y = 0; y < height; ++y)
        std::memcpy(bytes + fp.Offset + y * fp.Footprint.RowPitch, &pixels[y * width], width * 4);
    upload->Unmap(0, nullptr);

    D3D12_COMMAND_QUEUE_DESC q{};
    q.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    CHECK(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)));
    CHECK(device->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&allocator)));
    CHECK(device->CreateCommandList(0, q.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&list)));
    const D3D12_QUERY_HEAP_DESC qdesc{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, queryCount, 0};
    ComPtr<ID3D12QueryHeap> queries;
    CHECK(device->CreateQueryHeap(&qdesc, IID_PPV_ARGS(&queries)));
    auto times = make(device.Get(), D3D12_HEAP_TYPE_READBACK, buffer(queryCount * sizeof(UINT64)),
                      D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource = source.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    auto up = footprintLocation(upload.Get(), fp);
    list->CopyTextureRegion(&from, 0, 0, 0, &up, nullptr);
    D3D12_RESOURCE_BARRIER transition{};
    transition.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    transition.Transition = {source.Get(), 0, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE};
    list->ResourceBarrier(1, &transition);
    for (UINT i = 0; i < rounds; ++i) {
        for (UINT j = 0; j < 2; ++j) {
            const UINT query = 4 * i + 2 * j;
            list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, query);
            if (j == (i & 1)) {
                auto dst = footprintLocation(frames[i % frames.size()].Get(), fp);
                list->CopyTextureRegion(&dst, 0, 0, 0, &from, nullptr);
            }
            list->EndQuery(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, query + 1);
        }
    }
    list->ResolveQueryData(queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, queryCount, times.Get(), 0);
    CHECK(list->Close());
    ComPtr<ID3D12Fence> fence;
    CHECK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    ID3D12CommandList* lists[] = {list.Get()};
    queue->ExecuteCommandLists(1, lists);
    CHECK(queue->Signal(fence.Get(), 1));
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event) throw std::runtime_error("CreateEvent failed");
    const auto signal = fence->SetEventOnCompletion(1, event);
    const auto waited = SUCCEEDED(signal) ? WaitForSingleObject(event, 10000) : WAIT_FAILED;
    CloseHandle(event);
    CHECK(signal);
    if (waited != WAIT_OBJECT_0) throw std::runtime_error("GPU completion timed out");
    CHECK(device->GetDeviceRemovedReason());

    for (const auto& frame : frames) {
        const D3D12_RANGE range{0, static_cast<SIZE_T>(total)};
        CHECK(frame->Map(0, &range, reinterpret_cast<void**>(&bytes)));
        for (UINT y = 0; y < height; ++y)
            if (std::memcmp(bytes + fp.Offset + y * fp.Footprint.RowPitch, &pixels[y * width], width * 4))
                throw std::runtime_error("Pixel readback mismatch");
        frame->Unmap(0, &empty);
    }
    UINT64 hz = 0;
    CHECK(queue->GetTimestampFrequency(&hz));
    if (!hz) throw std::runtime_error("Invalid timestamp frequency");
    UINT64* stamps = nullptr;
    const D3D12_RANGE stampRange{0, queryCount * sizeof(UINT64)};
    CHECK(times->Map(0, &stampRange, reinterpret_cast<void**>(&stamps)));
    std::vector<double> differences;
    for (UINT i = warm; i < rounds; ++i) {
        const UINT k = i * 4;
        if (stamps[k + 1] < stamps[k] || stamps[k + 3] < stamps[k + 2])
            throw std::runtime_error("Invalid GPU timestamps");
        const double a = double(stamps[k + 1] - stamps[k]);
        const double b = double(stamps[k + 3] - stamps[k + 2]);
        differences.push_back(((i & 1) ? b - a : a - b) * 1000.0 / hz);
    }
    times->Unmap(0, &empty);
    std::sort(differences.begin(), differences.end());
    const auto n = differences.size();
    const double median = (differences[n/2-1] + differences[n/2]) / 2;
    std::printf("adapter %04x:%04x, %llu bytes per frame, %zu verified pixels, %zu paired samples, "
                "additional GPU copy time median %.4f ms, p95 %.4f ms\n", id.VendorId, id.DeviceId,
                total, pixels.size() * frames.size(), n, median, differences[(95 * n + 99) / 100 - 1]);
    return 0;
}
int main() {
    try { return run(); }
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
}
