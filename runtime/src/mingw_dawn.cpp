// MinGW only: the prebuilt webgpu_dawn.dll is built with MSVC and aurora creates the WebGPU instance
// with dawn::native::DawnInstanceDescriptor, a C++ type that crosses that boundary.
//
// - Its constructor is exported under its MSVC name, which MinGW cannot link: defined here.
// - Its layout differs. MinGW puts the first member in the tail padding of the base class (offset
//   12); MSVC does not (offset 16). wgpuCreateInstance is wrapped (-Wl,--wrap) to hand the DLL a copy
//   with the layout it expects.
//
// The rest of the API is C, or wgpu:: types whose layout webgpu_cpp.h checks with static_assert.
#include <dawn/native/DawnNative.h>
#include <webgpu/webgpu.h>

#include <cstddef>
#include <cstdint>

namespace dawn::native {
DawnInstanceDescriptor::DawnInstanceDescriptor() { sType = wgpu::SType::DawnInstanceDescriptor; }
}  // namespace dawn::native

namespace {

struct MsvcDawnInstanceDescriptor {
  WGPUChainedStruct chain;  // 16 bytes with its padding, being a C type
  uint32_t search_paths_count;
  const char* const* search_paths;
  void* platform;
  int32_t validation_level;
  bool begin_capture;
  WGPULoggingCallbackInfo logging;
};
static_assert(sizeof(WGPUChainedStruct) == 16);
static_assert(offsetof(MsvcDawnInstanceDescriptor, search_paths_count) == 16);
static_assert(offsetof(MsvcDawnInstanceDescriptor, search_paths) == 24);
static_assert(offsetof(MsvcDawnInstanceDescriptor, platform) == 32);
static_assert(offsetof(MsvcDawnInstanceDescriptor, validation_level) == 40);
static_assert(offsetof(MsvcDawnInstanceDescriptor, begin_capture) == 44);
static_assert(offsetof(MsvcDawnInstanceDescriptor, logging) == 48);
static_assert(sizeof(dawn::native::BackendValidationLevel) == 4);

}  // namespace

extern "C" WGPUInstance __real_wgpuCreateInstance(const WGPUInstanceDescriptor* descriptor);

extern "C" WGPUInstance __wrap_wgpuCreateInstance(const WGPUInstanceDescriptor* descriptor) {
  // aurora puts it first in the chain.
  if (descriptor == nullptr || descriptor->nextInChain == nullptr ||
      descriptor->nextInChain->sType != static_cast<WGPUSType>(wgpu::SType::DawnInstanceDescriptor))
    return __real_wgpuCreateInstance(descriptor);
  const auto& d = *reinterpret_cast<const dawn::native::DawnInstanceDescriptor*>(descriptor->nextInChain);
  MsvcDawnInstanceDescriptor m{};
  m.chain = *descriptor->nextInChain;
  m.search_paths_count = d.additionalRuntimeSearchPathsCount;
  m.search_paths = d.additionalRuntimeSearchPaths;
  m.platform = d.platform;
  m.validation_level = static_cast<int32_t>(d.backendValidationLevel);
  m.begin_capture = d.beginCaptureOnStartup;
  m.logging = d.loggingCallbackInfo;
  WGPUInstanceDescriptor copy = *descriptor;
  copy.nextInChain = &m.chain;
  return __real_wgpuCreateInstance(&copy);
}
