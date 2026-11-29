// Standalone Windows SDK D3D12 test. It uses four synthetic 4x4 textures.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
using Microsoft::WRL::ComPtr;
template<typename T> using Ptr = ComPtr<T>;

void check(HRESULT hr, const char* name) {
    if (FAILED(hr)) {
        std::fprintf(stderr,"%s failed: 0x%08lX\n",name,static_cast<unsigned long>(hr));
        throw std::runtime_error(name);
    }
}
#define OK(expr) check((expr),#expr)

D3D12_RESOURCE_DESC buffer_desc(UINT64 size) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=size; desc.Height=1; desc.DepthOrArraySize=1; desc.MipLevels=1;
    desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return desc;
}
Ptr<ID3D12Resource> resource(ID3D12Device* device, D3D12_RESOURCE_DESC desc,
                             D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES props{}; props.Type=heap; props.CreationNodeMask=1; props.VisibleNodeMask=1;
    Ptr<ID3D12Resource> result;
    OK(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&result)));
    return result;
}
void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* object,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={object,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    list->ResourceBarrier(1,&barrier);
}
// BC7 single-subset mode 6. Both endpoints encode 128 in all channels. The
// remaining mode-6 indices can be zero because the two endpoints are equal.
void gray_bc7(unsigned char* dest) {
    unsigned int bit=0;
    auto put=[&](unsigned int value,unsigned int count) {
        for(unsigned int i=0;i<count;++i,++bit)
            dest[bit/8] |= ((value>>i)&1u)<<(bit%8);
    };
    std::memset(dest,0,16); put(1u<<6,7);
    for(unsigned int c=0;c<8;++c) put(64,7);
    put(0,2);
}
struct Context {
    Ptr<ID3D12Device> device;
    Ptr<ID3D12CommandQueue> queue;
    Ptr<ID3D12RootSignature> root;
    Ptr<ID3D12PipelineState> shader;
};
void prepare(Context& ctx) {
    Ptr<IDXGIFactory6> factory; OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    for(UINT i=0;;++i) {
        Ptr<IDXGIAdapter1> adapter;
        HRESULT hr=factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter));
        if(hr==DXGI_ERROR_NOT_FOUND) break;
        OK(hr); DXGI_ADAPTER_DESC1 desc{}; OK(adapter->GetDesc1(&desc));
        if(desc.VendorId!=0x10de || !std::wcsstr(desc.Description,L"RTX 5090") || (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&ctx.device)));
        std::cout<<"Adapter NVIDIA GeForce RTX 5090, vendor "<<std::hex<<desc.VendorId<<", device "<<desc.DeviceId<<std::dec<<"\n";
        break;
    }
    if(!ctx.device) throw std::runtime_error("RTX 5090 hardware adapter not available");
    D3D12_FEATURE_DATA_D3D12_OPTIONS3 opts{};
    OK(ctx.device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS3,&opts,sizeof(opts)));
    std::cout<<"CastingFullyTypedFormatSupported="<<opts.CastingFullyTypedFormatSupported<<"\n";
    if(!opts.CastingFullyTypedFormatSupported) throw std::runtime_error("Typed casting unsupported");
    D3D12_COMMAND_QUEUE_DESC q{}; q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    OK(ctx.device->CreateCommandQueue(&q,IID_PPV_ARGS(&ctx.queue)));
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable={1,&range}; params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    params[1].Descriptor={0,0};params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC desc{}; desc.NumParameters=2; desc.pParameters=params;
    Ptr<ID3DBlob> sig,diag;
    OK(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&sig,&diag));
    OK(ctx.device->CreateRootSignature(0,sig->GetBufferPointer(),sig->GetBufferSize(),IID_PPV_ARGS(&ctx.root)));
    const char* hlsl="Texture2D<float4> own:register(t0);Texture2D<float4> twin:register(t1);"
                     "RWStructuredBuffer<float4> outp:register(u0);"
                     "[numthreads(1,1,1)] void main(){outp[0]=own.Load(int3(0,0,0));outp[1]=twin.Load(int3(0,0,0));}";
    Ptr<ID3DBlob> code;
    OK(D3DCompile(hlsl,std::strlen(hlsl),"srgb_probe",nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&diag));
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipe{};
    pipe.pRootSignature=ctx.root.Get();pipe.CS={code->GetBufferPointer(),code->GetBufferSize()};
    OK(ctx.device->CreateComputePipelineState(&pipe,IID_PPV_ARGS(&ctx.shader)));
}
bool probe(Context& ctx,DXGI_FORMAT own,DXGI_FORMAT twin,bool block) {
    ID3D12Device* dev=ctx.device.Get();
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=4;desc.Height=4;desc.DepthOrArraySize=1;desc.MipLevels=1;desc.Format=own;desc.SampleDesc.Count=1;
    auto tex=resource(dev,desc,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot{};UINT rows=0;UINT64 bytes=0,total=0;
    dev->GetCopyableFootprints(&desc,0,1,0,&foot,&rows,&bytes,&total);
    auto upload=resource(dev,buffer_desc(total),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    void* mapped=nullptr;D3D12_RANGE empty{0,0};OK(upload->Map(0,&empty,&mapped));
    std::memset(mapped,0,static_cast<size_t>(total));
    auto pixels=static_cast<unsigned char*>(mapped)+foot.Offset;
    if(block) gray_bc7(pixels);
    else for(UINT row=0;row<rows;++row) std::memset(pixels+row*foot.Footprint.RowPitch,128,static_cast<size_t>(bytes));
    upload->Unmap(0,nullptr);
    D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors=2;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Ptr<ID3D12DescriptorHeap> views;OK(dev->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&views)));
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;srv.Texture2D.MipLevels=1;
    auto cpu=views->GetCPUDescriptorHandleForHeapStart();
    srv.Format=own;dev->CreateShaderResourceView(tex.Get(),&srv,cpu);
    cpu.ptr+=dev->GetDescriptorHandleIncrementSize(hd.Type);
    srv.Format=twin;dev->CreateShaderResourceView(tex.Get(),&srv,cpu);
    auto outDesc=buffer_desc(32);outDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto result=resource(dev,outDesc,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto readback=resource(dev,buffer_desc(32),D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    Ptr<ID3D12CommandAllocator> alloc;OK(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
    Ptr<ID3D12GraphicsCommandList> cmd;
    OK(dev->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),ctx.shader.Get(),IID_PPV_ARGS(&cmd)));
    D3D12_TEXTURE_COPY_LOCATION dst{},src{};dst.pResource=tex.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.pResource=upload.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;src.PlacedFootprint=foot;
    cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    transition(cmd.Get(),tex.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    cmd->SetComputeRootSignature(ctx.root.Get());
    ID3D12DescriptorHeap* heaps[]={views.Get()};cmd->SetDescriptorHeaps(1,heaps);
    cmd->SetComputeRootDescriptorTable(0,views->GetGPUDescriptorHandleForHeapStart());
    cmd->SetComputeRootUnorderedAccessView(1,result->GetGPUVirtualAddress());
    cmd->Dispatch(1,1,1);
    transition(cmd.Get(),result.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmd->CopyBufferRegion(readback.Get(),0,result.Get(),0,32);OK(cmd->Close());
    ID3D12CommandList* cmds[]={cmd.Get()};ctx.queue->ExecuteCommandLists(1,cmds);
    Ptr<ID3D12Fence> fence;OK(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));OK(ctx.queue->Signal(fence.Get(),1));
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if(!event) throw std::runtime_error("Cannot create fence event");
    OK(fence->SetEventOnCompletion(1,event));DWORD wait=WaitForSingleObject(event,10000);CloseHandle(event);
    if(wait!=WAIT_OBJECT_0) throw std::runtime_error("GPU fence did not complete");
    OK(dev->GetDeviceRemovedReason());
    D3D12_RANGE range{0,32};OK(readback->Map(0,&range,&mapped));
    float data[8]{};std::memcpy(data,mapped,sizeof data);readback->Unmap(0,&empty);
    const double unorm=128.0/255.0;
    const double decode=std::pow((unorm+0.055)/1.055,2.4);
    bool passed=true;
    for(int view=0;view<2;++view){
        DXGI_FORMAT fmt=view?twin:own;bool srgb=(fmt==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB||fmt==DXGI_FORMAT_BC7_UNORM_SRGB);
        for(int c=0;c<4;++c){double expected=srgb && c<3 ? decode:unorm;passed &= std::abs(data[view*4+c]-expected)<.001;}
        std::printf("Resource %u view %u %s  RGBA %.7f %.7f %.7f %.7f\n",own,fmt,view?"twin":"own ",data[view*4],data[view*4+1],data[view*4+2],data[view*4+3]);
    }
    return passed;
}
int main(){
    try {
        Context ctx;prepare(ctx);bool ok=true;
        ok &= probe(ctx,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,false);
        ok &= probe(ctx,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM,false);
        ok &= probe(ctx,DXGI_FORMAT_BC7_UNORM,DXGI_FORMAT_BC7_UNORM_SRGB,true);
        ok &= probe(ctx,DXGI_FORMAT_BC7_UNORM_SRGB,DXGI_FORMAT_BC7_UNORM,true);
        std::puts(ok?"PASS: all 32 sampled channels within 0.001 of reference":"FAIL: a channel missed tolerance");return ok?0:1;
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 2;}
}
