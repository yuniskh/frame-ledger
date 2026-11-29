// Standalone D3D12 test of actual RGBA samples from four fully committed mip levels.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
using Microsoft::WRL::ComPtr;

static void checked(HRESULT result, const char* what) {
    if (FAILED(result)) {
        std::fprintf(stderr, "%s failed (0x%08X)\n", what, static_cast<unsigned>(result));
        throw std::runtime_error(what);
    }
}
#define CHECK(call) checked((call), #call)

static D3D12_RESOURCE_DESC buffer(UINT64 bytes) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; d.Width=bytes; d.Height=1;
    d.DepthOrArraySize=1; d.MipLevels=1; d.SampleDesc.Count=1; d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}
static ComPtr<ID3D12Resource> allocate(ID3D12Device* dev, D3D12_HEAP_TYPE type,
                                        const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=type; heap.CreationNodeMask=1; heap.VisibleNodeMask=1;
    ComPtr<ID3D12Resource> resource;
    CHECK(dev->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&resource)));
    return resource;
}
static void transition(ID3D12GraphicsCommandList* cmd, ID3D12Resource* res,
                       D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={res,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
    cmd->ResourceBarrier(1,&barrier);
}
static constexpr char shaderText[]=R"(
Texture2D<float4> full:register(t0), minView:register(t1), subView:register(t2);
SamplerState linearMips:register(s0), pointMips:register(s1);
RWStructuredBuffer<float4> answers:register(u0);
[numthreads(1,1,1)] void main() {
    float2 uv=float2(0.375,0.625);
    answers[0]=full.SampleLevel(pointMips,uv,0);
    answers[1]=full.SampleLevel(pointMips,uv,1);
    answers[2]=full.SampleLevel(pointMips,uv,2);
    answers[3]=full.SampleLevel(pointMips,uv,3);
    answers[4]=full.SampleLevel(linearMips,uv,0.5);
    answers[5]=full.SampleLevel(linearMips,uv,1.25);
    answers[6]=full.SampleLevel(linearMips,uv,2.5);
    answers[7]=full.SampleGrad(linearMips,uv,float2(0.125,0),float2(0,0.125));
    answers[8]=full.SampleGrad(linearMips,uv,float2(0.25,0),float2(0,0.25));
    answers[9]=full.SampleGrad(linearMips,uv,float2(0.5,0),float2(0,0.5));
    answers[10]=full.SampleGrad(linearMips,uv,float2(1,0),float2(0,1));
    answers[11]=minView.SampleLevel(linearMips,uv,0);
    answers[12]=minView.SampleLevel(linearMips,uv,2);
    answers[13]=minView.SampleGrad(linearMips,uv,float2(0.125,0),float2(0,0.125));
    answers[14]=subView.SampleLevel(pointMips,uv,0);
    answers[15]=subView.SampleLevel(pointMips,uv,1);
    answers[16]=subView.SampleLevel(pointMips,uv,9);
})";
using Color=std::array<float,4>;
static constexpr Color red={1,0,0,1},green={0,1,0,1},blue={0,0,1,1},white={1,1,1,1};
struct Expected {const char* label; Color color;};
static constexpr Expected checks[]={
    {"point LOD 0",red},{"point LOD 1",green},{"point LOD 2",blue},{"point LOD 3",white},
    {"linear LOD 0.5",{.5f,.5f,0,1}},{"linear LOD 1.25",{0,.75f,.25f,1}},{"linear LOD 2.5",{.5f,.5f,1,1}},
    {"gradient 1 texel",red},{"gradient 2 texels",green},{"gradient 4 texels",blue},{"gradient 8 texels",white},
    {"view min 1.5, requested 0",{0,.5f,.5f,1}},{"view min 1.5, requested 2",blue},
    {"view min 1.5, gradient 1 texel",{0,.5f,.5f,1}},{"view mip 1..2, requested 0",green},
    {"view mip 1..2, requested 1",blue},{"view mip 1..2, requested 9",blue}};
static int run() {
    ComPtr<IDXGIFactory6> factory; CHECK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    ComPtr<ID3D12Device> dev;
    CHECK(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&dev)));
    ComPtr<IDXGIAdapter1> adapter; const auto luid=dev->GetAdapterLuid();
    CHECK(factory->EnumAdapterByLuid(luid,IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 gpu{}; CHECK(adapter->GetDesc1(&gpu));
    if (gpu.VendorId!=0x10de || gpu.DeviceId!=0x2b85 || (gpu.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) throw std::runtime_error("Default adapter is not the physical RTX 5090");
    std::printf("Default adapter %ls, PCI %04x:%04x, LUID %08x:%08x\n",gpu.Description,gpu.VendorId,gpu.DeviceId,static_cast<unsigned>(luid.HighPart),luid.LowPart);
    D3D12_RESOURCE_DESC texDesc{}; texDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; texDesc.Width=8; texDesc.Height=8;
    texDesc.DepthOrArraySize=1; texDesc.MipLevels=4; texDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; texDesc.SampleDesc.Count=1;
    auto tex=allocate(dev.Get(),D3D12_HEAP_TYPE_DEFAULT,texDesc,D3D12_RESOURCE_STATE_COPY_DEST);
    constexpr UINT levels=4;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprints[levels]{}; UINT64 total{};
    dev->GetCopyableFootprints(&texDesc,0,levels,0,footprints,nullptr,nullptr,&total);
    auto upload=allocate(dev.Get(),D3D12_HEAP_TYPE_UPLOAD,buffer(total),D3D12_RESOURCE_STATE_GENERIC_READ);
    const uint8_t colors[levels][4]={{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,255,255}};
    D3D12_RANGE empty{0,0}; void* mapped=nullptr; CHECK(upload->Map(0,&empty,&mapped));
    for (UINT i=0;i<levels;++i) {
        const auto& f=footprints[i];
        for (UINT y=0;y<f.Footprint.Height;++y) {
            auto row=static_cast<uint8_t*>(mapped)+f.Offset+y*f.Footprint.RowPitch;
            for (UINT x=0;x<f.Footprint.Width;++x) std::memcpy(row+x*4,colors[i],4);
        }
    }
    upload->Unmap(0,nullptr);
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.NumDescriptors=3; hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; ComPtr<ID3D12DescriptorHeap> views;
    CHECK(dev->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&views))); auto handle=views->GetCPUDescriptorHandleForHeapStart();
    for (UINT i=0;i<3;++i) {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{}; srv.Format=texDesc.Format; srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MostDetailedMip=i==2?1:0; srv.Texture2D.MipLevels=i==2?2:levels;
        srv.Texture2D.ResourceMinLODClamp=i==1?1.5f:0.f;
        dev->CreateShaderResourceView(tex.Get(),&srv,handle); handle.ptr+=dev->GetDescriptorHandleIncrementSize(hd.Type);
    }
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,0,0,0}; D3D12_ROOT_PARAMETER param[2]{};
    param[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; param[0].DescriptorTable={1,&range};
    param[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV; param[1].Descriptor={0,0};
    D3D12_STATIC_SAMPLER_DESC samplers[2]{};
    for (UINT i=0;i<2;++i) {
        auto& s=samplers[i]; s.ShaderRegister=i; s.AddressU=s.AddressV=s.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        s.Filter=i==0?D3D12_FILTER_MIN_MAG_MIP_LINEAR:D3D12_FILTER_MIN_MAG_MIP_POINT;
        s.MaxAnisotropy=1; s.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS; s.MaxLOD=D3D12_FLOAT32_MAX;
    }
    D3D12_ROOT_SIGNATURE_DESC rs{}; rs.NumParameters=2; rs.pParameters=param; rs.NumStaticSamplers=2; rs.pStaticSamplers=samplers;
    ComPtr<ID3DBlob> sig,errors,code; CHECK(D3D12SerializeRootSignature(&rs,D3D_ROOT_SIGNATURE_VERSION_1,&sig,&errors));
    ComPtr<ID3D12RootSignature> root; CHECK(dev->CreateRootSignature(0,sig->GetBufferPointer(),sig->GetBufferSize(),IID_PPV_ARGS(&root)));
    HRESULT compiled=D3DCompile(shaderText,sizeof(shaderText)-1,"CommittedMipProbe",nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors);
    if(FAILED(compiled)&&errors) std::fprintf(stderr,"%s\n",static_cast<const char*>(errors->GetBufferPointer()));
    CHECK(compiled);
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipe{}; pipe.pRootSignature=root.Get(); pipe.CS={code->GetBufferPointer(),code->GetBufferSize()};
    ComPtr<ID3D12PipelineState> state; CHECK(dev->CreateComputePipelineState(&pipe,IID_PPV_ARGS(&state)));
    constexpr UINT64 resultBytes=std::size(checks)*sizeof(Color);
    auto desc=buffer(resultBytes); desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto result=allocate(dev.Get(),D3D12_HEAP_TYPE_DEFAULT,desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto readback=allocate(dev.Get(),D3D12_HEAP_TYPE_READBACK,buffer(resultBytes),D3D12_RESOURCE_STATE_COPY_DEST);
    ComPtr<ID3D12CommandQueue> queue; D3D12_COMMAND_QUEUE_DESC q{}; CHECK(dev->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    ComPtr<ID3D12CommandAllocator> alloc; CHECK(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
    ComPtr<ID3D12GraphicsCommandList> cmd; CHECK(dev->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),state.Get(),IID_PPV_ARGS(&cmd)));
    for (UINT i=0;i<levels;++i) {
        D3D12_TEXTURE_COPY_LOCATION dst{},src{}; dst.pResource=tex.Get(); dst.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; dst.SubresourceIndex=i;
        src.pResource=upload.Get(); src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; src.PlacedFootprint=footprints[i];
        cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    }
    transition(cmd.Get(),tex.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    cmd->SetComputeRootSignature(root.Get()); ID3D12DescriptorHeap* heaps[]={views.Get()}; cmd->SetDescriptorHeaps(1,heaps);
    cmd->SetComputeRootDescriptorTable(0,views->GetGPUDescriptorHandleForHeapStart()); cmd->SetComputeRootUnorderedAccessView(1,result->GetGPUVirtualAddress());
    cmd->Dispatch(1,1,1); transition(cmd.Get(),result.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmd->CopyBufferRegion(readback.Get(),0,result.Get(),0,resultBytes); CHECK(cmd->Close());
    ID3D12CommandList* lists[]={cmd.Get()}; queue->ExecuteCommandLists(1,lists);
    ComPtr<ID3D12Fence> fence; CHECK(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))); CHECK(queue->Signal(fence.Get(),1));
    HANDLE done=CreateEventW(nullptr,FALSE,FALSE,nullptr); if (!done) throw std::runtime_error("CreateEventW");
    CHECK(fence->SetEventOnCompletion(1,done)); const auto wait=WaitForSingleObject(done,15000); CloseHandle(done);
    if(wait!=WAIT_OBJECT_0) throw std::runtime_error("GPU completion timeout"); CHECK(dev->GetDeviceRemovedReason());
    D3D12_RANGE bytes{0,static_cast<SIZE_T>(resultBytes)}; CHECK(readback->Map(0,&bytes,&mapped));
    std::array<Color,std::size(checks)> samples{}; std::memcpy(samples.data(),mapped,resultBytes); readback->Unmap(0,&empty);
    unsigned failures=0;
    for(size_t i=0;i<samples.size();++i) {
        const auto& actual=samples[i]; bool ok=true;
        for(size_t c=0;c<4;++c) ok=ok && std::isfinite(actual[c]) && std::abs(actual[c]-checks[i].color[c])<=1.f/255.f;
        std::printf("%-31s  %.6f %.6f %.6f %.6f   %s\n",checks[i].label,actual[0],actual[1],actual[2],actual[3],ok?"OK":"MISMATCH");
        if(!ok) ++failures;
    }
    std::printf("Committed RGBA8 texture; %zu of %zu samples matched within 1/255 per channel. Device healthy.\n",samples.size()-failures,samples.size());
    return failures?1:0;
}
int main() {try {return run();} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what()); return 2;}}
