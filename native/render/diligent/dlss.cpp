#include "dlss.hpp"
#include "log.hpp"
#ifdef OPENBUS_DLSS
#include <volk.h>
#include <RenderDeviceVk.h>
#include <DeviceContextVk.h>
#include <TextureVk.h>
#include <TextureViewVk.h>
#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_helpers_vk.h>
#include "platform/platform.hpp"
#endif

namespace openbus::render::diligent {
using namespace Diligent;
#ifdef OPENBUS_DLSS
namespace {
bool success(NVSDK_NGX_Result result) { return result==NVSDK_NGX_Result_Success; }
void diagnostic(std::string_view operation,NVSDK_NGX_Result result) {
    log::write(log::Level::Warn,"DLSS",std::string(operation)+" returned "+std::to_string(static_cast<unsigned>(result)));
}
NVSDK_NGX_Resource_VK image(ITexture *texture,bool writable) {
    Handle<ITextureVk> vk(texture,IID_TextureVk);
    Handle<ITextureViewVk> view(texture->GetDefaultView(writable?TEXTURE_VIEW_UNORDERED_ACCESS:TEXTURE_VIEW_SHADER_RESOURCE),IID_TextureViewVk);
    TextureNativeInfoVk info;
    vk->GetVkImageInfo(info);
    const auto &desc=texture->GetDesc();
    return NVSDK_NGX_Create_ImageView_Resource_VK(view->GetVulkanImageView(),vk->GetVkImage(),
        {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1},info.Format,desc.Width,desc.Height,writable);
}
}
struct Dlss::Impl {
    const Context &gpu;
    Handle<IRenderDeviceVk> device;
    Handle<IDeviceContextVk> command;
    NVSDK_NGX_Parameter *params{};
    NVSDK_NGX_Handle *feature{};
    bool initialized{},available{};
    int width{},height{},scale{},input_w{},input_h{};
    NVSDK_NGX_PerfQuality_Value quality=NVSDK_NGX_PerfQuality_Value_MaxQuality;
    explicit Impl(const Context &context):gpu(context),device(gpu.device,IID_RenderDeviceVk),command(gpu.commands,IID_DeviceContextVk) {
        if (!gpu.dlss_extensions || !device || !command) return;
        auto path=platform::user_base(false)/"OpenBus-NGX";
        if (path.empty() || !path.is_absolute()) return;
        std::error_code ec; std::filesystem::create_directories(path,ec); if(ec) return;
        auto result=NVSDK_NGX_VULKAN_Init_with_ProjectID("a0f8048a-b9e9-4f4c-994d-befb76a95663",NVSDK_NGX_ENGINE_TYPE_CUSTOM,
            "OpenBus",path.c_str(),device->GetVkInstance(),device->GetVkPhysicalDevice(),device->GetVkDevice(),
            vkGetInstanceProcAddr,vkGetDeviceProcAddr);
        if (!success(result)) { diagnostic("Initialization",result); return; }
        initialized=true;
        result=NVSDK_NGX_VULKAN_GetCapabilityParameters(&params);
        int supported=0;
        available=success(result) && success(NVSDK_NGX_Parameter_GetI(params,NVSDK_NGX_Parameter_SuperSampling_Available,&supported)) && supported;
        if (!available) log::write(log::Level::Warn,"DLSS","Super resolution unavailable on this device");
    }
    void release() {
        if (feature) { gpu.commands->WaitForIdle(); NVSDK_NGX_VULKAN_ReleaseFeature(feature); feature=nullptr; }
    }
    ~Impl() {
        release();
        if(params) NVSDK_NGX_VULKAN_DestroyParameters(params);
        if(initialized) NVSDK_NGX_VULKAN_Shutdown1(device->GetVkDevice());
    }
};
bool Dlss::extensions(EngineVkCreateInfo &info) {
    unsigned i=0,d=0; const char **instances=nullptr, **devices=nullptr;
    const auto result=NVSDK_NGX_VULKAN_RequiredExtensions(&i,&instances,&d,&devices);
    if (!success(result)) return false;
    info.InstanceExtensionCount=i; info.ppInstanceExtensionNames=instances;
    info.DeviceExtensionCount=d; info.ppDeviceExtensionNames=devices;
    return true;
}
Dlss::Dlss(const Context &gpu):impl(std::make_unique<Impl>(gpu)) {}
Dlss::~Dlss()=default;
bool Dlss::size(int width,int height,int scale,int &w,int &h) {
    auto &s=*impl;
    if(!s.available) return false;
    if(s.width!=width || s.height!=height || s.scale!=scale) {
        s.release(); s.width=width; s.height=height; s.scale=scale;
        s.quality=scale<=55?NVSDK_NGX_PerfQuality_Value_MaxPerf:scale<=65?NVSDK_NGX_PerfQuality_Value_Balanced:NVSDK_NGX_PerfQuality_Value_MaxQuality;
        unsigned ow=0,oh=0,maxw=0,maxh=0,minw=0,minh=0; float sharpness=0;
        auto result=NGX_DLSS_GET_OPTIMAL_SETTINGS(s.params,static_cast<unsigned>(width),static_cast<unsigned>(height),s.quality,&ow,&oh,&maxw,&maxh,&minw,&minh,&sharpness);
        if(!success(result)||!ow||!oh) { diagnostic("Optimal resolution",result); s.available=false; return false; }
        s.input_w=static_cast<int>(ow); s.input_h=static_cast<int>(oh);
    }
    w=s.input_w; h=s.input_h; return true;
}
bool Dlss::evaluate(ITexture *color,ITexture *velocity,ITexture *depth,ITexture *bias,ITexture *output,float jx,float jy,bool reset) {
    auto &s=*impl; if(!s.available) return false;
    auto &gpu=s.gpu;
    gpu.commands->SetRenderTargets(0,nullptr,nullptr,RESOURCE_STATE_TRANSITION_MODE_NONE);
    StateTransitionDesc barriers[]={{color,RESOURCE_STATE_UNKNOWN,RESOURCE_STATE_SHADER_RESOURCE},
        {velocity,RESOURCE_STATE_UNKNOWN,RESOURCE_STATE_SHADER_RESOURCE},
        {depth,RESOURCE_STATE_UNKNOWN,RESOURCE_STATE_SHADER_RESOURCE},
        {bias,RESOURCE_STATE_UNKNOWN,RESOURCE_STATE_SHADER_RESOURCE},
        {output,RESOURCE_STATE_UNKNOWN,RESOURCE_STATE_UNORDERED_ACCESS}};
    for(auto &barrier:barriers) barrier.Flags=STATE_TRANSITION_FLAG_UPDATE_STATE;
    gpu.commands->TransitionResourceStates(static_cast<Uint32>(std::size(barriers)),barriers);
    const auto cmd=s.command->GetVkCommandBuffer();
    if(!s.feature) {
        NVSDK_NGX_DLSS_Create_Params create{};
        create.Feature.InWidth=static_cast<unsigned>(s.input_w); create.Feature.InHeight=static_cast<unsigned>(s.input_h);
        create.Feature.InTargetWidth=static_cast<unsigned>(s.width); create.Feature.InTargetHeight=static_cast<unsigned>(s.height);
        create.Feature.InPerfQualityValue=s.quality;
        create.InFeatureCreateFlags=NVSDK_NGX_DLSS_Feature_Flags_MVLowRes|NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
        auto result=NGX_VULKAN_CREATE_DLSS_EXT(cmd,1,1,&s.feature,s.params,&create);
        if(!success(result)||!s.feature) { diagnostic("Create feature",result); gpu.commands->InvalidateState(); s.available=false; return false; }
        reset=true;
        log::write(log::Level::Info,"DLSS","Created native Vulkan super resolution context");
    }
    auto c=image(color,false), v=image(velocity,false), d=image(depth,false), b=image(bias,false), o=image(output,true);
    NVSDK_NGX_VK_DLSS_Eval_Params eval{};
    eval.Feature.pInColor=&c; eval.Feature.pInOutput=&o; eval.pInMotionVectors=&v; eval.pInDepth=&d; eval.pInBiasCurrentColorMask=&b;
    eval.InJitterOffsetX=jx; eval.InJitterOffsetY=jy; eval.InMVScaleX=1; eval.InMVScaleY=1;
    eval.InReset=reset?1:0; eval.InRenderSubrectDimensions={static_cast<unsigned>(s.input_w),static_cast<unsigned>(s.input_h)};
    eval.InPreExposure=1; eval.InExposureScale=1;
    auto result=NGX_VULKAN_EVALUATE_DLSS_EXT(cmd,s.feature,s.params,&eval);
    gpu.commands->InvalidateState();
    if(!success(result)) { diagnostic("Evaluate",result); s.available=false; return false; }
    return true;
}
#else
struct Dlss::Impl {};
Dlss::Dlss(const Context &):impl(std::make_unique<Impl>()) {}
Dlss::~Dlss()=default;
bool Dlss::extensions(EngineVkCreateInfo &) {return false;}
bool Dlss::size(int,int,int,int &,int &) {return false;}
bool Dlss::evaluate(ITexture *,ITexture *,ITexture *,ITexture *,ITexture *,float,float,bool) {return false;}
#endif
} // namespace openbus::render::diligent
