// Headless comparison of gpucost.rs's per-label timestamps and contiguous resolve.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
static void check(HRESULT hr, const char* op) {
    if (FAILED(hr)) { std::fprintf(stderr, "%s (0x%08lx)\n", op, static_cast<unsigned long>(hr)); throw std::runtime_error(op); }
}
#define OK(expr) check((expr), #expr)
static void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
static ComPtr<ID3D12Resource> buffer(ID3D12Device* device, UINT64 size, D3D12_HEAP_TYPE kind, D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=kind; heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=size;
    desc.Height=1; desc.DepthOrArraySize=1; desc.MipLevels=1; desc.SampleDesc.Count=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; desc.Flags=flags;
    ComPtr<ID3D12Resource> resource;
    OK(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&resource)));
    return resource;
}
static ComPtr<ID3D12QueryHeap> queries(ID3D12Device* device, UINT count) {
    D3D12_QUERY_HEAP_DESC desc{}; desc.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP; desc.Count=count;
    ComPtr<ID3D12QueryHeap> result; OK(device->CreateQueryHeap(&desc,IID_PPV_ARGS(&result)));
    return result;
}
static ComPtr<ID3D12PipelineState> pipeline(ID3D12Device* device, ID3D12RootSignature* root, const char* salt) {
    const char source[]="RWStructuredBuffer<uint> data:register(u0); cbuffer Off:register(b0){uint base;} "
        "[numthreads(32,1,1)]void main(uint3 id:SV_DispatchThreadID){uint index=base+id.x;data[index]=index+SALT;}";
    D3D_SHADER_MACRO defines[]={{"SALT",salt},{nullptr,nullptr}};
    ComPtr<ID3DBlob> shader,errors;
    HRESULT hr=D3DCompile(source,sizeof(source)-1,"fixture",defines,nullptr,"main","cs_5_1",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&shader,&errors);
    if (FAILED(hr) && errors) std::fprintf(stderr,"%s",static_cast<const char*>(errors->GetBufferPointer()));
    OK(hr);
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc{}; desc.pRootSignature=root;
    desc.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
    ComPtr<ID3D12PipelineState> result; OK(device->CreateComputePipelineState(&desc,IID_PPV_ARGS(&result)));
    return result;
}
static void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={r,0,from,to}; list->ResourceBarrier(1,&barrier);
}
static void probe() {
    constexpr UINT capacity=8192, maxWork=3000*8*32;
    ComPtr<ID3D12Device> device; OK(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device)));
    ComPtr<IDXGIFactory4> factory; OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    ComPtr<IDXGIAdapter1> adapter; OK(factory->EnumAdapterByLuid(device->GetAdapterLuid(),IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 id{}; OK(adapter->GetDesc1(&id));
    require(!(id.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && id.VendorId==0x10de && id.DeviceId==0x2b85, "Expected local physical RTX 5090");
    D3D12_COMMAND_QUEUE_DESC q{}; q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue; OK(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    UINT64 hz=0; OK(queue->GetTimestampFrequency(&hz)); require(hz>0,"Invalid GPU clock");
    std::fprintf(stderr,"adapter %04x:%04x LUID %ld:%08lx, %llu timestamp ticks/s\n",id.VendorId,id.DeviceId,id.AdapterLuid.HighPart,id.AdapterLuid.LowPart,hz);
    ComPtr<ID3D12CommandAllocator> allocator; OK(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&allocator)));
    ComPtr<ID3D12GraphicsCommandList> list; OK(device->CreateCommandList(0,q.Type,allocator.Get(),nullptr,IID_PPV_ARGS(&list))); OK(list->Close());
    ComPtr<ID3D12Fence> fence; OK(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"Could not create event");
    D3D12_ROOT_PARAMETER parameters[2]{};
    parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; parameters[1].Constants={0,0,1};
    D3D12_ROOT_SIGNATURE_DESC rs{}; rs.NumParameters=2; rs.pParameters=parameters;
    ComPtr<ID3DBlob> blob; OK(D3D12SerializeRootSignature(&rs,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr));
    ComPtr<ID3D12RootSignature> root; OK(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)));
    std::array<ComPtr<ID3D12PipelineState>,2> pipelines={pipeline(device.Get(),root.Get(),"31"),pipeline(device.Get(),root.Get(),"89")};
    auto outer=queries(device.Get(),2), diag=queries(device.Get(),capacity);
    auto outerData=buffer(device.Get(),16,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    auto diagData=buffer(device.Get(),capacity*8,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    auto out=buffer(device.Get(),maxWork*4,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    auto read=buffer(device.Get(),maxWork*4,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    auto poison=buffer(device.Get(),maxWork*4,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    const D3D12_RANGE empty{};
    UINT* reset=nullptr; OK(poison->Map(0,&empty,reinterpret_cast<void**>(&reset)));
    std::fill_n(reset,maxWork,0xdeadbeefu); poison->Unmap(0,nullptr);
    UINT64 serial=0;
    std::puts("groups,transitions,pair,order,enabled,stamps,fence,verified_words,gpu_ms,record_ms");
    for (UINT groups : {1u,8u}) for (UINT passes : {1000u,3000u}) {
        const UINT words=passes*groups*32, stamps=passes+2;
        for (int pair=-3;pair<15;++pair) for (int order=0;order<2;++order) {
            const bool enabled=((pair+3+order)%2)==1;
            const D3D12_RANGE dr{0,stamps*8u},wr{0,words*4u};
            UINT64* ticks=nullptr;
            OK(diagData->Map(0,&empty,reinterpret_cast<void**>(&ticks)));
            std::fill_n(ticks,stamps,UINT64_MAX); diagData->Unmap(0,&dr);
            OK(allocator->Reset()); OK(list->Reset(allocator.Get(),nullptr));
            transition(list.Get(),out.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyBufferRegion(out.Get(),0,poison.Get(),0,words*4u);
            transition(list.Get(),out.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            list->SetComputeRootSignature(root.Get()); list->SetComputeRootUnorderedAccessView(0,out->GetGPUVirtualAddress());
            const auto started=Clock::now();
            list->EndQuery(outer.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);
            if(enabled) list->EndQuery(diag.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);
            for (UINT p=0;p<passes;++p) {
                if(enabled) list->EndQuery(diag.Get(),D3D12_QUERY_TYPE_TIMESTAMP,1+p);
                list->SetPipelineState(pipelines[p%2].Get());
                list->SetComputeRoot32BitConstant(1,p*groups*32,0);
                list->Dispatch(groups,1,1);
            }
            if(enabled) {
                list->EndQuery(diag.Get(),D3D12_QUERY_TYPE_TIMESTAMP,stamps-1);
                list->ResolveQueryData(diag.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,stamps,diagData.Get(),0);
            }
            list->EndQuery(outer.Get(),D3D12_QUERY_TYPE_TIMESTAMP,1);
            const double recordMs=std::chrono::duration<double,std::milli>(Clock::now()-started).count();
            list->ResolveQueryData(outer.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,2,outerData.Get(),0);
            transition(list.Get(),out.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
            list->CopyBufferRegion(read.Get(),0,out.Get(),0,words*4u);
            transition(list.Get(),out.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            OK(list->Close()); ID3D12CommandList* submitted[]={list.Get()}; queue->ExecuteCommandLists(1,submitted);
            OK(queue->Signal(fence.Get(),++serial)); OK(fence->SetEventOnCompletion(serial,event));
            require(WaitForSingleObject(event,10000)==WAIT_OBJECT_0 && fence->GetCompletedValue()==serial,"GPU fence failed");
            OK(device->GetDeviceRemovedReason());
            const D3D12_RANGE two{0,16};
            OK(outerData->Map(0,&two,reinterpret_cast<void**>(&ticks)));
            UINT64 begin=ticks[0],end=ticks[1]; outerData->Unmap(0,&empty); require(end>begin,"Invalid outer timestamps");
            OK(diagData->Map(0,&dr,reinterpret_cast<void**>(&ticks)));
            if(enabled) require(ticks[0]>=begin && ticks[stamps-1]<=end && std::is_sorted(ticks,ticks+stamps),"Diagnostic timestamps invalid");
            else require(std::all_of(ticks,ticks+stamps,[](UINT64 t){return t==UINT64_MAX;}),"Unexpected diagnostic stamps");
            diagData->Unmap(0,&empty);
            UINT* values=nullptr; OK(read->Map(0,&wr,reinterpret_cast<void**>(&values)));
            for(UINT i=0;i<words;++i) require(values[i]==i+((i/(groups*32))%2?89:31),"Incorrect shader output");
            read->Unmap(0,&empty);
            if(pair>=0) std::printf("%u,%u,%d,%d,%d,%u,%llu,%u,%.6f,%.6f\n",groups,passes,pair,order,int(enabled),enabled?stamps:0,serial,words,double(end-begin)*1000/hz,recordMs);
        }
    }
    CloseHandle(event);
    std::fprintf(stderr,"All outputs and timestamps validated; final completed fence %llu.\n",serial);
}
int main() {
    try {probe();return 0;} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
