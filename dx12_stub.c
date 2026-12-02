// Native shim for laplaceliu/tycho_dx12 (M1a: hand-written minimal surface).
//
// Zero link flags: d3d12.dll / dxgi.dll are loaded at runtime, every entry point
// is resolved with GetProcAddress, and the COM vtable calls live here because
// MoonBit cannot dereference function pointers.
//
// Windows-only by construction; every exported symbol still exists on other
// hosts (returning 0) so the package keeps building on Linux/macOS CI.

#include "moonbit.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>

// ---------------------------------------------------------------------------
// Entry points resolved at runtime
// ---------------------------------------------------------------------------

typedef HRESULT(WINAPI *PFN_D3D12CreateDevice)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D12GetDebugInterface)(REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D12SerializeVersionedRootSignature)(
    const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *, ID3DBlob **, ID3DBlob **);
typedef HRESULT(WINAPI *PFN_CreateDXGIFactory2)(UINT, REFIID, void **);

static PFN_D3D12CreateDevice g_create_device = NULL;
static PFN_D3D12GetDebugInterface g_get_debug = NULL;
static PFN_D3D12SerializeVersionedRootSignature g_serialize_rs = NULL;
static PFN_CreateDXGIFactory2 g_create_factory2 = NULL;
static HMODULE g_d3d12_mod = NULL;
static HMODULE g_dxgi_mod = NULL;
static HRESULT g_last_hr = S_OK;

// Hand-written IIDs. Verified byte-for-byte against the Windows SDK (INITGUID)
// in the M0 spike; every one of them is exercised by the triangle test below, so
// a typo surfaces as a failed HRESULT instead of silent misbehaviour.
static const GUID kIID_IDXGIFactory4 = {0x1bc6ea02, 0xef36, 0x464f,
                                        {0xbf, 0x0c, 0x21, 0xca, 0x39, 0xe5, 0x16, 0x8a}};
static const GUID kIID_IDXGIAdapter1 = {0x29038f61, 0x3839, 0x4626,
                                        {0x91, 0xfd, 0x08, 0x68, 0x79, 0x01, 0x1a, 0x05}};
static const GUID kIID_ID3D12Device = {0x189819f1, 0x1db6, 0x4b57,
                                       {0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7}};
static const GUID kIID_ID3D12Debug = {0x344488b7, 0x6846, 0x474b,
                                      {0xb9, 0x89, 0xf0, 0x27, 0x44, 0x82, 0x45, 0xe0}};
static const GUID kIID_ID3D12InfoQueue = {0x0742a90b, 0xc387, 0x483f,
                                          {0xb9, 0x46, 0x30, 0xa7, 0xe4, 0xe6, 0x14, 0x58}};
static const GUID kIID_ID3D12RootSignature = {0xc54a6b66, 0x72df, 0x4ee8,
                                              {0x8b, 0xe5, 0xa9, 0x46, 0xa1, 0x42, 0x92, 0x14}};
static const GUID kIID_ID3D12PipelineState = {0x765a30f3, 0xf624, 0x4c6f,
                                              {0xa8, 0x28, 0xac, 0xe9, 0x48, 0x62, 0x24, 0x45}};
static const GUID kIID_ID3D12Resource = {0x696442be, 0xa72e, 0x4059,
                                         {0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad}};
static const GUID kIID_ID3D12Fence = {0x0a753dcf, 0xc4d8, 0x4b91,
                                      {0xad, 0xf6, 0xbe, 0x5a, 0x60, 0xd9, 0x5a, 0x76}};
static const GUID kIID_ID3D12CommandQueue = {0x0ec870a6, 0x5d7e, 0x4c22,
                                             {0x8c, 0xfc, 0x5b, 0xaa, 0xe0, 0x76, 0x16, 0xed}};
static const GUID kIID_ID3D12CommandAllocator = {0x6102dee4, 0xaf59, 0x4b09,
                                                 {0xb9, 0x99, 0xb4, 0x4d, 0x73, 0xf0, 0x9b, 0x24}};
static const GUID kIID_ID3D12GraphicsCommandList = {0x5b160d0f, 0xac1b, 0x4185,
                                                    {0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55}};
static const GUID kIID_ID3D12DescriptorHeap = {0x8efb471d, 0x616c, 0x4f49,
                                               {0x90, 0xf7, 0x12, 0x7b, 0xb7, 0x63, 0xfa, 0x51}};
static const GUID kIID_ID3D12GraphicsCommandList4 = {
    0x8754318e, 0xd3a9, 0x4541, {0x98, 0xcf, 0x64, 0x5b, 0x50, 0xdc, 0x48, 0x74}};
static const GUID kIID_ID3D12DeviceRemovedExtendedDataSettings = {
    0x82bc481c, 0x6b9b, 0x4030, {0xae, 0xdb, 0x7e, 0xe3, 0xd1, 0x0f, 0x1e, 0x65}};
static const GUID kIID_ID3D12DeviceRemovedExtendedData = {
    0x98931d33, 0x5ae8, 0x4791, {0xaa, 0x3c, 0x1a, 0x73, 0xc3, 0x6d, 0x6f, 0xdf}};
static const GUID kIID_ID3D12Device5 = {
    0x8b4f173b, 0x2fea, 0x4b80, {0x8f, 0x58, 0x43, 0x07, 0x19, 0x1a, 0xb9, 0x5d}};
static const GUID kIID_ID3D12Device2 = {
    0x30baa41e, 0xb15b, 0x475c, {0xa0, 0xbb, 0x1a, 0xf5, 0xc5, 0xb6, 0x43, 0x28}};
static const GUID kIID_ID3D12GraphicsCommandList6 = {
    0xc3827890, 0xe548, 0x4cfa, {0x96, 0xcf, 0x56, 0x89, 0xa9, 0x37, 0x0f, 0x80}};
static const GUID kIID_ID3D12CommandSignature = {
    0xc36a797c, 0xec80, 0x4f0a, {0x89, 0x85, 0xa7, 0xb2, 0x47, 0x50, 0x82, 0xd1}};
static const GUID kIID_ID3D12QueryHeap = {
    0x0d9658ae, 0xed45, 0x469e, {0xa6, 0x1d, 0x97, 0x0e, 0xc5, 0x83, 0xca, 0xb4}};
static const GUID kIID_ID3D12Heap = {0x6b3b2502, 0x6e51, 0x45b3,
                                    {0x90, 0xee, 0x98, 0x84, 0x26, 0x5e, 0x8d, 0xf3}};
static const GUID kIID_IDXGISwapChain3 = {0x94d99bdb, 0xf1f8, 0x4ab0,
                                          {0xb2, 0x36, 0x7d, 0xa0, 0x17, 0x0e, 0xda, 0xb1}};

#include "dx12_blit_dxil.h"

#define TYCHO_DX12_RT_FORMAT DXGI_FORMAT_R8G8B8A8_UNORM
#define TYCHO_DX12_DEPTH_FORMAT DXGI_FORMAT_D32_FLOAT
#define TYCHO_DX12_RT_FORMAT_PIXEL_BYTES 4
#define TYCHO_DX12_PITCH_ALIGNMENT 256
#define TYCHO_DX12_FRAME_COUNT 3
#define TYCHO_DX12_SRV_HEAP_SIZE 8192
#define TYCHO_DX12_TRANSIENT_SRV_BASE 7680
#define TYCHO_DX12_SAMPLER_HEAP_SIZE 2048
#define TYCHO_DX12_BLIT_PSO_CACHE_MAX 16
#define TYCHO_DX12_MAX_TOUCHED_BUFFERS 128

// Typed resource states crossing the FFI. D3D12_RESOURCE_STATE_COMMON and
// D3D12_RESOURCE_STATE_PRESENT are both numerically 0, so the shim keeps its own
// enum (so "present" stays expressible) while tracking the native value.
enum {
  TYCHO_DX12_STATE_COMMON = 0,
  TYCHO_DX12_STATE_RENDER_TARGET = 1,
  TYCHO_DX12_STATE_COPY_SOURCE = 2,
  TYCHO_DX12_STATE_COPY_DEST = 3,
  TYCHO_DX12_STATE_PRESENT = 4,
  TYCHO_DX12_STATE_SHADER_RESOURCE = 5,
  TYCHO_DX12_STATE_UNORDERED_ACCESS = 6,
  TYCHO_DX12_STATE_DEPTH_WRITE = 7,
  TYCHO_DX12_STATE_DEPTH_READ = 8,
  TYCHO_DX12_STATE_RESOLVE_SOURCE = 9,
  TYCHO_DX12_STATE_RESOLVE_DEST = 10,
};

static D3D12_RESOURCE_STATES dx12_native_state(int32_t state) {
  switch (state) {
    case TYCHO_DX12_STATE_RENDER_TARGET:
      return D3D12_RESOURCE_STATE_RENDER_TARGET;
    case TYCHO_DX12_STATE_COPY_SOURCE:
      return D3D12_RESOURCE_STATE_COPY_SOURCE;
    case TYCHO_DX12_STATE_COPY_DEST:
      return D3D12_RESOURCE_STATE_COPY_DEST;
    case TYCHO_DX12_STATE_PRESENT:
      return D3D12_RESOURCE_STATE_PRESENT;
    case TYCHO_DX12_STATE_SHADER_RESOURCE:
      return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
             D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case TYCHO_DX12_STATE_UNORDERED_ACCESS:
      return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    case TYCHO_DX12_STATE_DEPTH_WRITE:
      return D3D12_RESOURCE_STATE_DEPTH_WRITE;
    case TYCHO_DX12_STATE_DEPTH_READ:
      return D3D12_RESOURCE_STATE_DEPTH_READ |
             D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
             D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case TYCHO_DX12_STATE_RESOLVE_SOURCE:
      return D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
    case TYCHO_DX12_STATE_RESOLVE_DEST:
      return D3D12_RESOURCE_STATE_RESOLVE_DEST;
    default:
      return D3D12_RESOURCE_STATE_COMMON;
  }
}

// ---------------------------------------------------------------------------
// Object wrappers (opaque handles crossing the FFI as uint64_t)
// ---------------------------------------------------------------------------

typedef struct TychoDxDevice {
  ID3D12Device *device;
  ID3D12Device2 *device2;  // lazily queried; mesh pipeline state objects need it
  ID3D12Device5 *device5;  // lazily queried; acceleration structures need it
  ID3D12CommandQueue *queue;
  ID3D12Fence *fence;
  IDXGIFactory4 *factory;
  HANDLE fence_event;
  UINT64 fence_value;
  ID3D12InfoQueue *info_queue;
  // Shader-visible CBV/SRV/UAV heap: persistent slots [0..TRANSIENT_SRV_BASE-1],
  // transient ring [TRANSIENT_SRV_BASE..SRV_HEAP_SIZE-1] for offset buffer views.
  ID3D12DescriptorHeap *srv_heap;
  UINT srv_increment;
  UINT srv_capacity;
  UINT srv_used;
  UINT srv_free[TYCHO_DX12_SRV_HEAP_SIZE];
  UINT srv_free_count;
  UINT transient_srv_cursor;
  // Samplers live in their own heap. Slot 0 = linear/clamp, slot 1 = point/clamp.
  ID3D12DescriptorHeap *sampler_heap;
  UINT sampler_increment;
  UINT sampler_capacity;
  UINT sampler_used;
  UINT sampler_free[TYCHO_DX12_SAMPLER_HEAP_SIZE];
  UINT sampler_free_count;
  // One command signature per argument layout, created on first use.
  // 0 = draw, 1 = draw-indexed, 2 = dispatch.
  ID3D12CommandSignature *indirect_sig[3];
  // Blit helper root signature + per-format PSO cache (lazy, freed on destroy).
  ID3D12RootSignature *blit_rs;
  DXGI_FORMAT blit_pso_fmt[TYCHO_DX12_BLIT_PSO_CACHE_MAX];
  ID3D12PipelineState *blit_pso[TYCHO_DX12_BLIT_PSO_CACHE_MAX];
  int blit_pso_count;
  // Identity {0,1,2,...} per-instance vertex buffer for TYCHO_INSTID (slot 7).
  ID3D12Resource *instance_id_buf;
  // Reusable freed bindless descriptor ranges so Renderer recreate loops never exhaust heaps.
  UINT bindless_free_srv[16];
  UINT bindless_free_samp[16];
  UINT bindless_free_cap[16];
  int bindless_free_count;
  UINT64 timestamp_freq;
  int is_warp;
  int shader_model;
  int mesh_tier;
  int raytracing_tier;
} TychoDxDevice;

typedef struct TychoDxPipeline {
  ID3D12RootSignature *root_signature;
  ID3D12PipelineState *pso;
  D3D_PRIMITIVE_TOPOLOGY topology;
  int has_base_info;
  UINT base_info_root;
  int uses_instid;
} TychoDxPipeline;

typedef struct TychoDxTexture {
  ID3D12Resource *resource;
  DXGI_FORMAT format;
  DXGI_FORMAT resource_format;  // typeless format for depth textures with SRV
  ID3D12DescriptorHeap *rtv_heap;  // owned by the wrapper unless `owned` is 0
  D3D12_CPU_DESCRIPTOR_HANDLE rtv;
  ID3D12DescriptorHeap *dsv_heap;
  D3D12_CPU_DESCRIPTOR_HANDLE dsv;
  int is_depth;
  D3D12_RESOURCE_STATES state;  // native state, what the barriers need
  int state_tag;                // typed enum reported across the FFI
  int width;
  int height;
  int mip_levels;
  int array_layers;
  int is_cube;
  int sample_count;
  int owned;  // 0 for swapchain back buffers, whose lifetime is the swapchain's
  UINT srv_slot;  // SRV slot in the device's shader-visible heap
  int has_srv;
  UINT uav_slot;  // separate UAV slot so storage textures can also be sampled
  int has_uav;
  struct TychoDxDevice *srv_device;  // heap owner, for slot recycling
} TychoDxTexture;

// A sampler slot in the device's shader-visible sampler heap.
typedef struct TychoDxSampler {
  UINT slot;
  D3D12_SAMPLER_DESC desc;
  struct TychoDxDevice *dev;  // heap owner, for slot recycling
} TychoDxSampler;

typedef struct TychoDxBuffer {
  ID3D12Resource *resource;
  void *mapped;
  int size;
  int placed;     // 1 when the resource lives inside a TychoDxBufferHeap
  int heap_type;  // 0 = UPLOAD, 1 = DEFAULT, 2 = READBACK
  D3D12_RESOURCE_STATES state;  // tracked state for DEFAULT buffers (starts COMMON)
  UINT srv_slot;
  int has_srv;
  UINT uav_slot;
  int has_uav;
  struct TychoDxDevice *uav_device;  // heap owner, for slot recycling & staged writes
} TychoDxBuffer;

// A UPLOAD heap that placed buffers are carved out of: the free-list lives on
// the MoonBit side (RegionPool), this only owns the native objects.
typedef struct TychoDxBufferHeap {
  ID3D12Heap *heap;
  ID3D12Device *device;  // held for CreatePlacedResource
  int size;
} TychoDxBufferHeap;

// A TIMESTAMP query heap plus its READBACK-side staging buffer, so resolving
// is a single ResolveQueryData and reading is a plain memcpy afterwards.
typedef struct TychoDxTimestampPool {
  ID3D12QueryHeap *heap;
  ID3D12Resource *readback;
  UINT64 *mapped;
  UINT count;
  UINT64 frequency;
} TychoDxTimestampPool;

typedef struct TychoDxSwapchain {
  IDXGISwapChain3 *swapchain;
  ID3D12DescriptorHeap *rtv_heap;
  D3D12_CPU_DESCRIPTOR_HANDLE rtv[TYCHO_DX12_FRAME_COUNT];
  UINT width;
  UINT height;
  int has_views;
} TychoDxSwapchain;

typedef struct TychoDxReadback {
  ID3D12Resource *resource;
  UINT row_pitch;
  int width;
  int height;
  int bpp;
} TychoDxReadback;

typedef struct TychoDxCommands {
  ID3D12CommandAllocator *allocator;
  ID3D12GraphicsCommandList *list;
  struct TychoDxDevice *dev;     // owns the shader-visible SRV heap
  struct TychoDxTexture *depth;  // optional DSV bound by cmd_set_target
  // Colour targets, in MRT order. `cmd_draw`'s texture argument is slot 0; the
  // extra slots come from `cmd_set_extra_targets`.
  struct TychoDxTexture *targets[4];
  int target_count;
  int has_custom_viewport;
  D3D12_VIEWPORT custom_viewport;
  int has_custom_scissor;
  D3D12_RECT custom_scissor;
  D3D_PRIMITIVE_TOPOLOGY topology;
  struct TychoDxBuffer *touched_buffers[TYCHO_DX12_MAX_TOUCHED_BUFFERS];
  int touched_buffer_count;
  int has_base_info;
  UINT base_info_root;
} TychoDxCommands;

static TychoDxDevice *as_device(uint64_t p) { return (TychoDxDevice *)(uintptr_t)p; }
static TychoDxPipeline *as_pipeline(uint64_t p) { return (TychoDxPipeline *)(uintptr_t)p; }
static TychoDxTexture *as_texture(uint64_t p) { return (TychoDxTexture *)(uintptr_t)p; }
static TychoDxReadback *as_readback(uint64_t p) { return (TychoDxReadback *)(uintptr_t)p; }
static void dump_info_queue(TychoDxDevice *dev, const char *what);
static DXGI_FORMAT dx12_format_from_code(int32_t code);
static int dx12_format_is_depth(DXGI_FORMAT format);
static int dx12_format_bpp(DXGI_FORMAT format);
static DXGI_FORMAT dx12_depth_typeless_format(DXGI_FORMAT dsv_format);
static DXGI_FORMAT dx12_depth_srv_format(DXGI_FORMAT dsv_format);
static int ensure_srv_heap(TychoDxDevice *dev);
static int srv_alloc_slot(TychoDxDevice *dev, UINT *out_slot);
static void srv_free_slot(TychoDxDevice *dev, UINT slot);
static int texture_make_srv(TychoDxDevice *dev, TychoDxTexture *tex);
static void dx12_buffer_transition(TychoDxCommands *cmds, TychoDxBuffer *buf,
                                   D3D12_RESOURCE_STATES after);
static void dx12_commands_reset_buffer_states(TychoDxCommands *cmds);
static int dx12_isg1_uses_slang_x10(const uint8_t *bc, int32_t len);
static void dx12_bind_descriptor_heaps(TychoDxCommands *cmds);
MOONBIT_FFI_EXPORT void tycho_dx12_texture_destroy(uint64_t p);

static TychoDxCommands *as_commands(uint64_t p) { return (TychoDxCommands *)(uintptr_t)p; }
static TychoDxSwapchain *as_swapchain(uint64_t p) { return (TychoDxSwapchain *)(uintptr_t)p; }
static TychoDxBuffer *as_buffer(uint64_t p) { return (TychoDxBuffer *)(uintptr_t)p; }
static TychoDxSampler *as_sampler(uint64_t p) { return (TychoDxSampler *)(uintptr_t)p; }
static TychoDxBufferHeap *as_buffer_heap(uint64_t p) {
  return (TychoDxBufferHeap *)(uintptr_t)p;
}
// Mesh pipelines (and any stream-descriptor PSO) go through Device2.
static ID3D12Device5 *ensure_device5(TychoDxDevice *dev) {
  HRESULT hr;
  if (!dev || !dev->device) return NULL;
  if (dev->device5) return dev->device5;
  hr = dev->device->lpVtbl->QueryInterface(dev->device, &kIID_ID3D12Device5,
                                          (void **)&dev->device5);
  if (FAILED(hr)) {
    dev->device5 = NULL;
    return NULL;
  }
  return dev->device5;
}

static ID3D12Device2 *ensure_device2(TychoDxDevice *dev) {
  HRESULT hr;
  if (!dev || !dev->device) return NULL;
  if (dev->device2) return dev->device2;
  hr = dev->device->lpVtbl->QueryInterface(dev->device, &kIID_ID3D12Device2,
                                          (void **)&dev->device2);
  if (FAILED(hr)) {
    dev->device2 = NULL;
    return NULL;
  }
  return dev->device2;
}

static TychoDxTimestampPool *as_timestamp_pool(uint64_t p) {
  return (TychoDxTimestampPool *)(uintptr_t)p;
}

static void set_hr(HRESULT hr) {
  if (FAILED(hr)) {
    g_last_hr = hr;
  }
}

// ---------------------------------------------------------------------------
// Loader
// ---------------------------------------------------------------------------

static int g_init_state = -1;  // -1 = not tried, 0 = failed, 1 = loaded

MOONBIT_FFI_EXPORT int32_t tycho_dx12_init(void) {
  if (g_init_state >= 0) return g_init_state;
  g_init_state = 0;
  const char *d3d12_path = getenv("TYCHO_D3D12_LIB");
  const char *dxgi_path = getenv("TYCHO_DXGI_LIB");
  HMODULE d3d12 = (d3d12_path && d3d12_path[0]) ? LoadLibraryA(d3d12_path) : NULL;
  if (!d3d12) d3d12 = LoadLibraryA("d3d12.dll");
  HMODULE dxgi = (dxgi_path && dxgi_path[0]) ? LoadLibraryA(dxgi_path) : NULL;
  if (!dxgi) dxgi = LoadLibraryA("dxgi.dll");
  if (!d3d12 || !dxgi) return 0;
  g_d3d12_mod = d3d12;
  g_dxgi_mod = dxgi;
  g_create_device = (PFN_D3D12CreateDevice)GetProcAddress(d3d12, "D3D12CreateDevice");
  g_get_debug = (PFN_D3D12GetDebugInterface)GetProcAddress(d3d12, "D3D12GetDebugInterface");
  g_serialize_rs = (PFN_D3D12SerializeVersionedRootSignature)GetProcAddress(
      d3d12, "D3D12SerializeVersionedRootSignature");
  g_create_factory2 = (PFN_CreateDXGIFactory2)GetProcAddress(dxgi, "CreateDXGIFactory2");
  if (!g_create_device || !g_serialize_rs || !g_create_factory2) return 0;
  g_init_state = 1;
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_last_error(void) { return (int32_t)g_last_hr; }

// Data pointer of a MoonBit array, for the raw ABI-style calls the generated
// dispatch layer exposes (distinct name from the Vulkan package's helper so both
// modules can be linked into one executable).
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_as_ptr(const void *p) {
  return (uint64_t)(uintptr_t)p;
}

// IUnknown lifetime for raw COM objects handed out by the generated dispatch
// layer (the manifest deliberately omits QueryInterface/AddRef/Release). Every
// COM vtable begins with IUnknown, so slot 0 is QueryInterface, 1 is AddRef, 2 is Release.
MOONBIT_FFI_EXPORT int32_t tycho_dx12_com_query_interface(uint64_t obj, uint64_t riid,
                                                          uint64_t ppv_out) {
  IUnknown *u = (IUnknown *)(uintptr_t)obj;
  if (!u || !riid || !ppv_out) return (int32_t)E_INVALIDARG;
  return (int32_t)u->lpVtbl->QueryInterface(u, (REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv_out);
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_com_add_ref(uint64_t obj) {
  IUnknown *u = (IUnknown *)(uintptr_t)obj;
  return u ? (uint64_t)u->lpVtbl->AddRef(u) : 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_com_release(uint64_t obj) {
  IUnknown *u = (IUnknown *)(uintptr_t)obj;
  return u ? (uint64_t)u->lpVtbl->Release(u) : 0;
}

// ---------------------------------------------------------------------------
// Free DLL entry points (d3d12.dll + dxgi.dll) resolved via GetProcAddress
// ---------------------------------------------------------------------------

typedef HRESULT(WINAPI *PFN_D3D12SerializeRootSignature)(
    const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **);
typedef HRESULT(WINAPI *PFN_D3D12CreateRootSignatureDeserializer)(
    LPCVOID, SIZE_T, REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D12CreateVersionedRootSignatureDeserializer)(
    LPCVOID, SIZE_T, REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D12CreateVersionedRootSignatureDeserializerFromSubobjectInLibrary)(
    LPCVOID, SIZE_T, LPCWSTR, REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D12EnableExperimentalFeatures)(
    UINT, const IID *, void *, UINT *);
typedef HRESULT(WINAPI *PFN_D3D12GetInterface)(REFCLSID, REFIID, void **);
typedef HRESULT(WINAPI *PFN_CreateDXGIFactory)(REFIID, void **);
typedef HRESULT(WINAPI *PFN_CreateDXGIFactory1)(REFIID, void **);
typedef HRESULT(WINAPI *PFN_DXGIGetDebugInterface1)(UINT, REFIID, void **);
typedef HRESULT(WINAPI *PFN_DXGIDeclareAdapterRemovalSupport)(void);
typedef HRESULT(WINAPI *PFN_DXGIDisableVBlankVirtualization)(void);

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_device(uint64_t adapter, int32_t feature_level,
                                                       uint64_t riid, uint64_t ppv) {
  if (!tycho_dx12_init() || !g_create_device) return (int32_t)E_NOINTERFACE;
  return (int32_t)g_create_device((IUnknown *)(uintptr_t)adapter,
                                  (D3D_FEATURE_LEVEL)feature_level,
                                  (REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_get_debug_interface(uint64_t riid, uint64_t ppv) {
  if (!tycho_dx12_init() || !g_get_debug) return (int32_t)E_NOINTERFACE;
  return (int32_t)g_get_debug((REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_serialize_root_signature(uint64_t desc, int32_t version,
                                                                  uint64_t pp_blob,
                                                                  uint64_t pp_err) {
  if (!tycho_dx12_init() || !g_d3d12_mod) return (int32_t)E_NOINTERFACE;
  PFN_D3D12SerializeRootSignature fn = (PFN_D3D12SerializeRootSignature)GetProcAddress(
      g_d3d12_mod, "D3D12SerializeRootSignature");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((const D3D12_ROOT_SIGNATURE_DESC *)(uintptr_t)desc,
                     (D3D_ROOT_SIGNATURE_VERSION)version,
                     (ID3DBlob **)(uintptr_t)pp_blob, (ID3DBlob **)(uintptr_t)pp_err);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_root_signature_deserializer(
    uint64_t src, int64_t src_bytes, uint64_t riid, uint64_t ppv) {
  if (!tycho_dx12_init() || !g_d3d12_mod) return (int32_t)E_NOINTERFACE;
  PFN_D3D12CreateRootSignatureDeserializer fn =
      (PFN_D3D12CreateRootSignatureDeserializer)GetProcAddress(
          g_d3d12_mod, "D3D12CreateRootSignatureDeserializer");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((LPCVOID)(uintptr_t)src, (SIZE_T)src_bytes,
                     (REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_serialize_versioned_root_signature(
    uint64_t desc, uint64_t pp_blob, uint64_t pp_err) {
  if (!tycho_dx12_init() || !g_serialize_rs) return (int32_t)E_NOINTERFACE;
  return (int32_t)g_serialize_rs(
      (const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *)(uintptr_t)desc,
      (ID3DBlob **)(uintptr_t)pp_blob, (ID3DBlob **)(uintptr_t)pp_err);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_versioned_root_signature_deserializer(
    uint64_t src, int64_t src_bytes, uint64_t riid, uint64_t ppv) {
  if (!tycho_dx12_init() || !g_d3d12_mod) return (int32_t)E_NOINTERFACE;
  PFN_D3D12CreateVersionedRootSignatureDeserializer fn =
      (PFN_D3D12CreateVersionedRootSignatureDeserializer)GetProcAddress(
          g_d3d12_mod, "D3D12CreateVersionedRootSignatureDeserializer");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((LPCVOID)(uintptr_t)src, (SIZE_T)src_bytes,
                     (REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t
tycho_dx12_fn_create_versioned_root_signature_deserializer_from_subobject_in_library(
    uint64_t src, int64_t src_bytes, uint64_t name_wstr, uint64_t riid, uint64_t ppv) {
  if (!tycho_dx12_init() || !g_d3d12_mod) return (int32_t)E_NOINTERFACE;
  PFN_D3D12CreateVersionedRootSignatureDeserializerFromSubobjectInLibrary fn =
      (PFN_D3D12CreateVersionedRootSignatureDeserializerFromSubobjectInLibrary)GetProcAddress(
          g_d3d12_mod, "D3D12CreateVersionedRootSignatureDeserializerFromSubobjectInLibrary");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((LPCVOID)(uintptr_t)src, (SIZE_T)src_bytes,
                     (LPCWSTR)(uintptr_t)name_wstr,
                     (REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_enable_experimental_features(
    int32_t num, uint64_t riids, uint64_t configs, uint64_t config_sizes) {
  if (!tycho_dx12_init() || !g_d3d12_mod) return (int32_t)E_NOINTERFACE;
  PFN_D3D12EnableExperimentalFeatures fn =
      (PFN_D3D12EnableExperimentalFeatures)GetProcAddress(
          g_d3d12_mod, "D3D12EnableExperimentalFeatures");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((UINT)num, (const IID *)(uintptr_t)riids,
                     (void *)(uintptr_t)configs, (UINT *)(uintptr_t)config_sizes);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_get_interface(uint64_t rclsid, uint64_t riid,
                                                       uint64_t ppv) {
  if (!tycho_dx12_init() || !g_d3d12_mod) return (int32_t)E_NOINTERFACE;
  PFN_D3D12GetInterface fn =
      (PFN_D3D12GetInterface)GetProcAddress(g_d3d12_mod, "D3D12GetInterface");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((REFCLSID)(uintptr_t)rclsid, (REFIID)(uintptr_t)riid,
                     (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_dxgi_factory(uint64_t riid, uint64_t ppv) {
  if (!tycho_dx12_init() || !g_dxgi_mod) return (int32_t)E_NOINTERFACE;
  PFN_CreateDXGIFactory fn =
      (PFN_CreateDXGIFactory)GetProcAddress(g_dxgi_mod, "CreateDXGIFactory");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_dxgi_factory1(uint64_t riid, uint64_t ppv) {
  if (!tycho_dx12_init() || !g_dxgi_mod) return (int32_t)E_NOINTERFACE;
  PFN_CreateDXGIFactory1 fn =
      (PFN_CreateDXGIFactory1)GetProcAddress(g_dxgi_mod, "CreateDXGIFactory1");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_dxgi_factory2(int32_t flags, uint64_t riid,
                                                               uint64_t ppv) {
  if (!tycho_dx12_init() || !g_create_factory2) return (int32_t)E_NOINTERFACE;
  return (int32_t)g_create_factory2((UINT)flags, (REFIID)(uintptr_t)riid,
                                    (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_dxgi_get_debug_interface1(int32_t flags, uint64_t riid,
                                                                   uint64_t ppv) {
  if (!tycho_dx12_init() || !g_dxgi_mod) return (int32_t)E_NOINTERFACE;
  PFN_DXGIGetDebugInterface1 fn =
      (PFN_DXGIGetDebugInterface1)GetProcAddress(g_dxgi_mod, "DXGIGetDebugInterface1");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn((UINT)flags, (REFIID)(uintptr_t)riid, (void **)(uintptr_t)ppv);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_dxgi_declare_adapter_removal_support(void) {
  if (!tycho_dx12_init() || !g_dxgi_mod) return (int32_t)E_NOINTERFACE;
  PFN_DXGIDeclareAdapterRemovalSupport fn =
      (PFN_DXGIDeclareAdapterRemovalSupport)GetProcAddress(
          g_dxgi_mod, "DXGIDeclareAdapterRemovalSupport");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn();
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_dxgi_disable_vblank_virtualization(void) {
  if (!tycho_dx12_init() || !g_dxgi_mod) return (int32_t)E_NOINTERFACE;
  PFN_DXGIDisableVBlankVirtualization fn =
      (PFN_DXGIDisableVBlankVirtualization)GetProcAddress(
          g_dxgi_mod, "DXGIDisableVBlankVirtualization");
  if (!fn) return (int32_t)E_NOTIMPL;
  return (int32_t)fn();
}

// ---------------------------------------------------------------------------
// Win32 events & raw memory marshalling helpers
// ---------------------------------------------------------------------------

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_create_event(void) {
  return (uint64_t)(uintptr_t)CreateEventW(NULL, FALSE, FALSE, NULL);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_wait_event(uint64_t h, int32_t timeout_ms) {
  if (!h) return -1;
  return (int32_t)WaitForSingleObject((HANDLE)(uintptr_t)h, (DWORD)timeout_ms);
}

MOONBIT_FFI_EXPORT void tycho_dx12_close_handle(uint64_t h) {
  if (h) CloseHandle((HANDLE)(uintptr_t)h);
}

MOONBIT_FFI_EXPORT uint32_t tycho_dx12_read_u32(uint64_t ptr, int32_t byte_offset) {
  uint32_t val = 0;
  if (ptr) memcpy(&val, (const uint8_t *)(uintptr_t)ptr + byte_offset, sizeof val);
  return val;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_read_u64(uint64_t ptr, int32_t byte_offset) {
  uint64_t val = 0;
  if (ptr) memcpy(&val, (const uint8_t *)(uintptr_t)ptr + byte_offset, sizeof val);
  return val;
}

MOONBIT_FFI_EXPORT void tycho_dx12_write_u32(uint64_t ptr, int32_t byte_offset, uint32_t val) {
  if (ptr) memcpy((uint8_t *)(uintptr_t)ptr + byte_offset, &val, sizeof val);
}

MOONBIT_FFI_EXPORT void tycho_dx12_write_u64(uint64_t ptr, int32_t byte_offset, uint64_t val) {
  if (ptr) memcpy((uint8_t *)(uintptr_t)ptr + byte_offset, &val, sizeof val);
}

MOONBIT_FFI_EXPORT void tycho_dx12_memcpy_ptr(uint64_t dst, uint64_t src, int32_t bytes) {
  if (dst && src && bytes > 0) memcpy((void *)(uintptr_t)dst, (const void *)(uintptr_t)src, (size_t)bytes);
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_alloc(int32_t bytes) {
  if (bytes <= 0) return 0;
  return (uint64_t)(uintptr_t)calloc(1, (size_t)bytes);
}

MOONBIT_FFI_EXPORT void tycho_dx12_free(uint64_t ptr) {
  if (ptr) free((void *)(uintptr_t)ptr);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_env_requests_warp(void) {
  const char *e = getenv("TYCHO_DX12_WARP");
  return (e && (strcmp(e, "1") == 0 || strcmp(e, "true") == 0 || strcmp(e, "yes") == 0)) ? 1 : 0;
}

// ---------------------------------------------------------------------------
// Device
// ---------------------------------------------------------------------------

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_device_create(int32_t use_warp, int32_t debug) {
  if (!tycho_dx12_init()) return 0;

  if (debug && g_get_debug) {
    ID3D12Debug *dbg = NULL;
    if (SUCCEEDED(g_get_debug(&kIID_ID3D12Debug, (void **)&dbg)) && dbg) {
      dbg->lpVtbl->EnableDebugLayer(dbg);
      // DRED is what turns an acceleration-structure fault from "device hung"
      // into a reportable page fault with an address.
      {
        ID3D12DeviceRemovedExtendedDataSettings *dred = NULL;
        if (SUCCEEDED(g_get_debug(&kIID_ID3D12DeviceRemovedExtendedDataSettings,
                                   (void **)&dred)) &&
            dred) {
          dred->lpVtbl->SetAutoBreadcrumbsEnablement(
              dred, D3D12_DRED_ENABLEMENT_FORCED_ON);
          dred->lpVtbl->SetPageFaultEnablement(dred, D3D12_DRED_ENABLEMENT_FORCED_ON);
          dred->lpVtbl->Release(dred);
        }
      }
      dbg->lpVtbl->Release(dbg);
    }
  }

  IDXGIFactory4 *factory = NULL;
  IDXGIAdapter1 *adapter = NULL;
  TychoDxDevice *dev = NULL;
  HRESULT hr;

  hr = g_create_factory2(0, &kIID_IDXGIFactory4, (void **)&factory);
  set_hr(hr);
  if (FAILED(hr)) return 0;

  if (use_warp) {
    hr = factory->lpVtbl->EnumWarpAdapter(factory, &kIID_IDXGIAdapter1, (void **)&adapter);
  } else {
    hr = factory->lpVtbl->EnumAdapters1(factory, 0, &adapter);
  }
  set_hr(hr);
  if (FAILED(hr) || !adapter) {
    factory->lpVtbl->Release(factory);
    return 0;
  }

  dev = (TychoDxDevice *)calloc(1, sizeof(TychoDxDevice));
  if (!dev) {
    adapter->lpVtbl->Release(adapter);
    return 0;
  }
  dev->is_warp = use_warp ? 1 : 0;
  dev->factory = factory;  // kept for swapchain creation, released in destroy

  hr = g_create_device((IUnknown *)adapter, D3D_FEATURE_LEVEL_12_0, &kIID_ID3D12Device,
                       (void **)&dev->device);
  set_hr(hr);
  adapter->lpVtbl->Release(adapter);
  if (FAILED(hr) || !dev->device) {
    factory->lpVtbl->Release(factory);
    free(dev);
    return 0;
  }

  D3D12_COMMAND_QUEUE_DESC qd;
  memset(&qd, 0, sizeof qd);
  qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
  hr = dev->device->lpVtbl->CreateCommandQueue(dev->device, &qd, &kIID_ID3D12CommandQueue,
                                               (void **)&dev->queue);
  set_hr(hr);
  if (FAILED(hr)) goto fail;

  hr = dev->device->lpVtbl->CreateFence(dev->device, 0, D3D12_FENCE_FLAG_NONE, &kIID_ID3D12Fence,
                                        (void **)&dev->fence);
  set_hr(hr);
  if (FAILED(hr)) goto fail;
  dev->fence_event = CreateEventExA(NULL, NULL, 0, EVENT_MODIFY_STATE | SYNCHRONIZE);
  if (!dev->fence_event) goto fail;

  if (debug) {
    if (SUCCEEDED(dev->device->lpVtbl->QueryInterface(dev->device, &kIID_ID3D12InfoQueue,
                                                      (void **)&dev->info_queue))) {
      dev->info_queue->lpVtbl->SetMuteDebugOutput(dev->info_queue, FALSE);
    } else {
      dev->info_queue = NULL;
    }
  }

  {
    D3D12_FEATURE_DATA_SHADER_MODEL sm;
    memset(&sm, 0, sizeof sm);
    sm.HighestShaderModel = D3D_SHADER_MODEL_6_7;
    if (SUCCEEDED(dev->device->lpVtbl->CheckFeatureSupport(dev->device,
                                                           D3D12_FEATURE_SHADER_MODEL, &sm,
                                                           sizeof sm))) {
      dev->shader_model = (int)sm.HighestShaderModel;
    }
  }
  {
    D3D12_FEATURE_DATA_D3D12_OPTIONS7 opt7;
    memset(&opt7, 0, sizeof opt7);
    if (SUCCEEDED(dev->device->lpVtbl->CheckFeatureSupport(dev->device,
                                                           D3D12_FEATURE_D3D12_OPTIONS7, &opt7,
                                                           sizeof opt7))) {
      dev->mesh_tier = (int)opt7.MeshShaderTier;
    }
  }
  {
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 opt5;
    memset(&opt5, 0, sizeof opt5);
    if (SUCCEEDED(dev->device->lpVtbl->CheckFeatureSupport(dev->device,
                                                           D3D12_FEATURE_D3D12_OPTIONS5, &opt5,
                                                           sizeof opt5))) {
      dev->raytracing_tier = (int)opt5.RaytracingTier;
    }
  }
  return (uint64_t)(uintptr_t)dev;

fail:
  if (dev->info_queue) dev->info_queue->lpVtbl->Release(dev->info_queue);
  if (dev->fence_event) CloseHandle(dev->fence_event);
  if (dev->fence) dev->fence->lpVtbl->Release(dev->fence);
  if (dev->queue) dev->queue->lpVtbl->Release(dev->queue);
  {
    int sig;
    for (sig = 0; sig < 3; sig++) {
      if (dev->indirect_sig[sig]) dev->indirect_sig[sig]->lpVtbl->Release(dev->indirect_sig[sig]);
    }
  }
  if (dev->device5) dev->device5->lpVtbl->Release(dev->device5);
  if (dev->device2) dev->device2->lpVtbl->Release(dev->device2);
  if (dev->sampler_heap) dev->sampler_heap->lpVtbl->Release(dev->sampler_heap);
  if (dev->srv_heap) dev->srv_heap->lpVtbl->Release(dev->srv_heap);
  if (dev->factory) dev->factory->lpVtbl->Release(dev->factory);
  if (dev->device) dev->device->lpVtbl->Release(dev->device);
  free(dev);
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_device_destroy(uint64_t p) {
  TychoDxDevice *dev = as_device(p);
  if (!dev) return;
  if (dev->queue && dev->fence) {
    dev->fence_value += 1;
    if (SUCCEEDED(dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value))) {
      if (dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value,
                                                   dev->fence_event) == S_OK) {
        WaitForSingleObject(dev->fence_event, 5000);
      }
    }
  }
  {
    int sig;
    for (sig = 0; sig < 3; sig++) {
      if (dev->indirect_sig[sig]) dev->indirect_sig[sig]->lpVtbl->Release(dev->indirect_sig[sig]);
    }
    for (sig = 0; sig < dev->blit_pso_count; sig++) {
      if (dev->blit_pso[sig]) dev->blit_pso[sig]->lpVtbl->Release(dev->blit_pso[sig]);
    }
    if (dev->blit_rs) dev->blit_rs->lpVtbl->Release(dev->blit_rs);
    if (dev->instance_id_buf) dev->instance_id_buf->lpVtbl->Release(dev->instance_id_buf);
  }
  if (dev->device5) dev->device5->lpVtbl->Release(dev->device5);
  if (dev->device2) dev->device2->lpVtbl->Release(dev->device2);
  if (dev->info_queue) dev->info_queue->lpVtbl->Release(dev->info_queue);
  if (dev->fence_event) CloseHandle(dev->fence_event);
  if (dev->fence) dev->fence->lpVtbl->Release(dev->fence);
  if (dev->queue) dev->queue->lpVtbl->Release(dev->queue);
  if (dev->sampler_heap) dev->sampler_heap->lpVtbl->Release(dev->sampler_heap);
  if (dev->srv_heap) dev->srv_heap->lpVtbl->Release(dev->srv_heap);
  if (dev->factory) dev->factory->lpVtbl->Release(dev->factory);
  if (dev->device) dev->device->lpVtbl->Release(dev->device);
  free(dev);
}

// Signals the fence and waits for the queue to drain. Required before releasing
// anything the GPU may still reference: the debug layer turns such a release
// into a CORRUPTION message (and an exception when a debugger is attached).
MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_wait_idle(uint64_t p) {
  TychoDxDevice *dev = as_device(p);
  HRESULT hr;
  if (!dev || !dev->queue || !dev->fence) return 0;
  dev->fence_value += 1;
  hr = dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  if (dev->fence->lpVtbl->GetCompletedValue(dev->fence) < dev->fence_value) {
    hr = dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value, dev->fence_event);
    set_hr(hr);
    if (FAILED(hr)) return 0;
    if (WaitForSingleObject(dev->fence_event, 30000) != WAIT_OBJECT_0) {
      g_last_hr = (HRESULT)0x80004004;
      return 0;
    }
  }
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_validation_errors(uint64_t p) {
  TychoDxDevice *dev = as_device(p);
  UINT64 i, n;
  int errors = 0;
  if (!dev || !dev->info_queue) return 0;
  n = dev->info_queue->lpVtbl->GetNumStoredMessages(dev->info_queue);
  for (i = 0; i < n; i++) {
    SIZE_T len = 0;
    if (SUCCEEDED(dev->info_queue->lpVtbl->GetMessage(dev->info_queue, i, NULL, &len)) && len) {
      D3D12_MESSAGE *m = (D3D12_MESSAGE *)malloc(len);
      if (m && SUCCEEDED(dev->info_queue->lpVtbl->GetMessage(dev->info_queue, i, m, &len))) {
        if (m->Severity == D3D12_MESSAGE_SEVERITY_ERROR ||
            m->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION) {
          errors++;
          if (errors <= 5) {
            fprintf(stderr, "[dx12] VALIDATION id=%d: %s\n", (int)m->ID, m->pDescription);
          }
        }
      }
      free(m);
    }
  }
  return errors;
}

// The raw ID3D12Device pointer, for the generated COM dispatch layer and any
// other interop that needs the real COM object.
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_device_raw(uint64_t p) {
  TychoDxDevice *dev = as_device(p);
  return dev ? (uint64_t)(uintptr_t)dev->device : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_is_warp(uint64_t p) {
  TychoDxDevice *dev = as_device(p);
  return dev ? dev->is_warp : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_shader_model(uint64_t p) {
  TychoDxDevice *dev = as_device(p);
  return dev ? dev->shader_model : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_mesh_tier(uint64_t p) {
  TychoDxDevice *dev = as_device(p);
  return dev ? dev->mesh_tier : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_raytracing_tier(uint64_t p) {
  TychoDxDevice *dev = as_device(p);
  return dev ? dev->raytracing_tier : 0;
}

// ---------------------------------------------------------------------------
// Command list
// ---------------------------------------------------------------------------

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_commands_create(uint64_t dev_p) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxCommands *cmds;
  HRESULT hr;
  if (!dev) return 0;
  cmds = (TychoDxCommands *)calloc(1, sizeof(TychoDxCommands));
  if (!cmds) return 0;
  hr = dev->device->lpVtbl->CreateCommandAllocator(dev->device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   &kIID_ID3D12CommandAllocator,
                                                   (void **)&cmds->allocator);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] CreateCommandAllocator failed: 0x%08lX\n", (unsigned long)hr);
    dump_info_queue(dev, "CreateCommandAllocator");
    free(cmds);
    return 0;
  }
  hr = dev->device->lpVtbl->CreateCommandList(dev->device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                              cmds->allocator, NULL,
                                              &kIID_ID3D12GraphicsCommandList,
                                              (void **)&cmds->list);
  set_hr(hr);
  if (FAILED(hr)) {
    cmds->allocator->lpVtbl->Release(cmds->allocator);
    free(cmds);
    return 0;
  }
  cmds->dev = dev;
  // A freshly created list is already recording; close it so begin() can reset.
  cmds->list->lpVtbl->Close(cmds->list);
  return (uint64_t)(uintptr_t)cmds;
}

MOONBIT_FFI_EXPORT void tycho_dx12_commands_destroy(uint64_t p) {
  TychoDxCommands *cmds = as_commands(p);
  if (!cmds) return;
  if (cmds->list) cmds->list->lpVtbl->Release(cmds->list);
  if (cmds->allocator) cmds->allocator->lpVtbl->Release(cmds->allocator);
  free(cmds);
}

static void dx12_buffer_transition(TychoDxCommands *cmds, TychoDxBuffer *buf,
                                   D3D12_RESOURCE_STATES after) {
  D3D12_RESOURCE_BARRIER barrier;
  int i, seen = 0;
  if (!cmds || !buf || !buf->resource || buf->heap_type != 1) return;
  if (buf->state == after) return;
  memset(&barrier, 0, sizeof barrier);
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
  barrier.Transition.pResource = buf->resource;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = buf->state;
  barrier.Transition.StateAfter = after;
  cmds->list->lpVtbl->ResourceBarrier(cmds->list, 1, &barrier);
  buf->state = after;
  for (i = 0; i < cmds->touched_buffer_count; i++) {
    if (cmds->touched_buffers[i] == buf) {
      seen = 1;
      break;
    }
  }
  if (!seen && cmds->touched_buffer_count < TYCHO_DX12_MAX_TOUCHED_BUFFERS) {
    cmds->touched_buffers[cmds->touched_buffer_count++] = buf;
  }
}

static void dx12_commands_reset_buffer_states(TychoDxCommands *cmds) {
  int i;
  if (!cmds) return;
  for (i = 0; i < cmds->touched_buffer_count; i++) {
    TychoDxBuffer *buf = cmds->touched_buffers[i];
    if (buf && buf->resource && buf->heap_type == 1 &&
        buf->state != D3D12_RESOURCE_STATE_COMMON) {
      D3D12_RESOURCE_BARRIER barrier;
      memset(&barrier, 0, sizeof barrier);
      barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      barrier.Transition.pResource = buf->resource;
      barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      barrier.Transition.StateBefore = buf->state;
      barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
      cmds->list->lpVtbl->ResourceBarrier(cmds->list, 1, &barrier);
      buf->state = D3D12_RESOURCE_STATE_COMMON;
    }
  }
  cmds->touched_buffer_count = 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_commands_begin(uint64_t p) {
  TychoDxCommands *cmds = as_commands(p);
  HRESULT hr;
  if (!cmds) return 0;
  hr = cmds->allocator->lpVtbl->Reset(cmds->allocator);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  hr = cmds->list->lpVtbl->Reset(cmds->list, cmds->allocator, NULL);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  cmds->depth = NULL;
  cmds->targets[0] = NULL;
  cmds->targets[1] = NULL;
  cmds->targets[2] = NULL;
  cmds->targets[3] = NULL;
  cmds->target_count = 0;
  cmds->has_custom_viewport = 0;
  cmds->has_custom_scissor = 0;
  cmds->topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
  cmds->touched_buffer_count = 0;
  cmds->has_base_info = 0;
  cmds->base_info_root = 0;
  return 1;
}

// Resource state tracking. Every texture keeps its native state, so a transition
// is only emitted when the requested state actually differs; drawing into or
// copying from a texture whose state is wrong is rejected instead of silently
// producing corrupt frames.
static int texture_transition(TychoDxTexture *tex, int32_t state,
                              ID3D12GraphicsCommandList *list) {
  D3D12_RESOURCE_BARRIER barrier;
  D3D12_RESOURCE_STATES after = dx12_native_state(state);
  if (!tex || !list) return 0;
  if (tex->state == after) {
    tex->state_tag = state;
    return 1;
  }
  memset(&barrier, 0, sizeof barrier);
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
  barrier.Transition.pResource = tex->resource;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = tex->state;
  barrier.Transition.StateAfter = after;
  list->lpVtbl->ResourceBarrier(list, 1, &barrier);
  tex->state = after;
  tex->state_tag = state;
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_transition(uint64_t cmd_p, uint64_t tex_p,
                                                     int32_t state) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds) return 0;
  return texture_transition(as_texture(tex_p), state, cmds->list);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_uav_barrier(uint64_t cmd_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  D3D12_RESOURCE_BARRIER barrier;
  if (!cmds) return 0;
  memset(&barrier, 0, sizeof barrier);
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
  barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
  barrier.UAV.pResource = NULL;
  cmds->list->lpVtbl->ResourceBarrier(cmds->list, 1, &barrier);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_texture_state(uint64_t tex_p) {
  TychoDxTexture *tex = as_texture(tex_p);
  return tex ? tex->state_tag : -1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_clear(uint64_t cmd_p, uint64_t tex_p, float r, float g,
                                                float b, float a) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTexture *tex = as_texture(tex_p);
  const float color[4] = {r, g, b, a};
  if (!cmds || !tex) return 0;
  if (tex->state != D3D12_RESOURCE_STATE_RENDER_TARGET) {
    g_last_hr = (HRESULT)0x8000000E;  // E_ILLEGAL_METHOD_CALL: clear before transition
    return 0;
  }
  cmds->list->lpVtbl->ClearRenderTargetView(cmds->list, tex->rtv, color, 0, NULL);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_cbv(uint64_t cmd_p, int32_t index,
                                                  uint64_t gpu_address) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0) return 0;
  cmds->list->lpVtbl->SetGraphicsRootConstantBufferView(cmds->list, (UINT)index,
                                                        (D3D12_GPU_VIRTUAL_ADDRESS)gpu_address);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_cbv(uint64_t cmd_p, int32_t index,
                                                          uint64_t gpu_address) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0) return 0;
  cmds->list->lpVtbl->SetComputeRootConstantBufferView(cmds->list, (UINT)index,
                                                       (D3D12_GPU_VIRTUAL_ADDRESS)gpu_address);
  return 1;
}

#define TYCHO_DX12_MAX_INSTANCE_IDS 65536U

static int ensure_instance_id_buf(TychoDxDevice *dev) {
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  void *mapped = NULL;
  uint32_t *dst;
  UINT i;
  HRESULT hr;
  if (!dev || !dev->device) return 0;
  if (dev->instance_id_buf) return 1;
  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;
  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = (UINT64)TYCHO_DX12_MAX_INSTANCE_IDS * 4ULL;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  hr = dev->device->lpVtbl->CreateCommittedResource(
      dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
      &kIID_ID3D12Resource, (void **)&dev->instance_id_buf);
  set_hr(hr);
  if (FAILED(hr) || !dev->instance_id_buf) {
    dev->instance_id_buf = NULL;
    return 0;
  }
  hr = dev->instance_id_buf->lpVtbl->Map(dev->instance_id_buf, 0, NULL, &mapped);
  set_hr(hr);
  if (FAILED(hr) || !mapped) {
    dev->instance_id_buf->lpVtbl->Release(dev->instance_id_buf);
    dev->instance_id_buf = NULL;
    return 0;
  }
  dst = (uint32_t *)mapped;
  for (i = 0; i < TYCHO_DX12_MAX_INSTANCE_IDS; i++) {
    dst[i] = i;
  }
  dev->instance_id_buf->lpVtbl->Unmap(dev->instance_id_buf, 0, NULL);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_pipeline(uint64_t cmd_p, uint64_t pipe_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxPipeline *pipe = as_pipeline(pipe_p);
  if (!cmds || !pipe) return 0;
  cmds->list->lpVtbl->SetGraphicsRootSignature(cmds->list, pipe->root_signature);
  cmds->list->lpVtbl->SetPipelineState(cmds->list, pipe->pso);
  cmds->topology =
      pipe->topology ? pipe->topology : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
  cmds->list->lpVtbl->IASetPrimitiveTopology(cmds->list, cmds->topology);
  cmds->has_base_info = pipe->has_base_info;
  cmds->base_info_root = pipe->base_info_root;
  if (pipe->uses_instid && cmds->dev && ensure_instance_id_buf(cmds->dev)) {
    D3D12_VERTEX_BUFFER_VIEW vbv;
    vbv.BufferLocation = cmds->dev->instance_id_buf->lpVtbl->GetGPUVirtualAddress(
        cmds->dev->instance_id_buf);
    vbv.SizeInBytes = TYCHO_DX12_MAX_INSTANCE_IDS * 4U;
    vbv.StrideInBytes = 4U;
    cmds->list->lpVtbl->IASetVertexBuffers(cmds->list, 7, 1, &vbv);
  }
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_viewport(uint64_t cmd_p, float x, float y, float w,
                                                       float h, int32_t flip_y) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || w <= 0.0f || h <= 0.0f) return 0;
  cmds->has_custom_viewport = 1;
  cmds->custom_viewport.TopLeftX = x;
  cmds->custom_viewport.TopLeftY = flip_y ? (y + h) : y;
  cmds->custom_viewport.Width = w;
  cmds->custom_viewport.Height = flip_y ? -h : h;
  cmds->custom_viewport.MinDepth = 0.0f;
  cmds->custom_viewport.MaxDepth = 1.0f;
  cmds->list->lpVtbl->RSSetViewports(cmds->list, 1, &cmds->custom_viewport);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_scissor(uint64_t cmd_p, int32_t x, int32_t y,
                                                      int32_t w, int32_t h) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || w < 0 || h < 0) return 0;
  cmds->has_custom_scissor = 1;
  cmds->custom_scissor.left = x < 0 ? 0 : x;
  cmds->custom_scissor.top = y < 0 ? 0 : y;
  cmds->custom_scissor.right = x + w;
  cmds->custom_scissor.bottom = y + h;
  if (cmds->custom_scissor.right < cmds->custom_scissor.left)
    cmds->custom_scissor.right = cmds->custom_scissor.left;
  if (cmds->custom_scissor.bottom < cmds->custom_scissor.top)
    cmds->custom_scissor.bottom = cmds->custom_scissor.top;
  cmds->list->lpVtbl->RSSetScissorRects(cmds->list, 1, &cmds->custom_scissor);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_reset_viewport_scissor(uint64_t cmd_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds) return 0;
  cmds->has_custom_viewport = 0;
  cmds->has_custom_scissor = 0;
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_stencil_ref(uint64_t cmd_p, int32_t ref_val) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds) return 0;
  cmds->list->lpVtbl->OMSetStencilRef(cmds->list, (UINT)ref_val);
  return 1;
}

// State every draw needs: render target (plus depth), viewport, scissor and
// topology. Supports both colour passes (1..4 RTVs) and depth-only passes
// (tex == NULL && cmds->depth != NULL). Honors dynamic viewport/scissor.
static int dx12_prepare_draw(TychoDxCommands *cmds, TychoDxTexture *tex, int32_t flip_y) {
  D3D12_VIEWPORT vp;
  D3D12_RECT scissor;
  int ref_w, ref_h;
  if (!cmds) return 0;
  if (!tex && !cmds->depth) return 0;
  if (tex) {
    if (tex->state != D3D12_RESOURCE_STATE_RENDER_TARGET) {
      g_last_hr = (HRESULT)0x8000000E;  // E_ILLEGAL_METHOD_CALL: draw before transition
      return 0;
    }
    ref_w = tex->width;
    ref_h = tex->height;
    {
      D3D12_CPU_DESCRIPTOR_HANDLE rtvs[4];
      UINT bound = 0;
      int slot;
      rtvs[bound++] = tex->rtv;
      for (slot = 1; slot < 4; slot++) {
        if (cmds->targets[slot]) {
          rtvs[bound++] = cmds->targets[slot]->rtv;
        }
      }
      cmds->list->lpVtbl->OMSetRenderTargets(cmds->list, bound, rtvs, FALSE,
                                            cmds->depth ? &cmds->depth->dsv : NULL);
    }
  } else {
    ref_w = cmds->depth->width;
    ref_h = cmds->depth->height;
    cmds->list->lpVtbl->OMSetRenderTargets(cmds->list, 0, NULL, FALSE, &cmds->depth->dsv);
  }
  if (cmds->has_custom_viewport) {
    cmds->list->lpVtbl->RSSetViewports(cmds->list, 1, &cmds->custom_viewport);
  } else {
    memset(&vp, 0, sizeof vp);
    vp.TopLeftX = 0.0f;
    vp.TopLeftY = flip_y ? (float)ref_h : 0.0f;
    vp.Width = (float)ref_w;
    vp.Height = flip_y ? -(float)ref_h : (float)ref_h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    cmds->list->lpVtbl->RSSetViewports(cmds->list, 1, &vp);
  }
  if (cmds->has_custom_scissor) {
    cmds->list->lpVtbl->RSSetScissorRects(cmds->list, 1, &cmds->custom_scissor);
  } else {
    memset(&scissor, 0, sizeof scissor);
    scissor.right = ref_w;
    scissor.bottom = ref_h;
    cmds->list->lpVtbl->RSSetScissorRects(cmds->list, 1, &scissor);
  }
  cmds->list->lpVtbl->IASetPrimitiveTopology(
      cmds->list, cmds->topology ? cmds->topology : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  return 1;
}

// Extra colour targets for MRT: slot 0 always comes from the draw call, these fill
// slots 1..3. Passing 0 clears a slot.
MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_extra_targets(uint64_t cmd_p, uint64_t t1,
                                                            uint64_t t2, uint64_t t3) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds) return 0;
  cmds->targets[1] = as_texture(t1);
  cmds->targets[2] = as_texture(t2);
  cmds->targets[3] = as_texture(t3);
  return 1;
}

static void dx12_set_base_info(TychoDxCommands *cmds, int32_t base_vertex,
                               int32_t base_instance) {
  if (cmds && cmds->has_base_info) {
    int32_t vals[2];
    vals[0] = base_vertex;
    vals[1] = base_instance;
    cmds->list->lpVtbl->SetGraphicsRoot32BitConstants(cmds->list, cmds->base_info_root, 2, vals, 0);
  }
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_draw(uint64_t cmd_p, uint64_t tex_p, int32_t vertices,
                                              int32_t instances, int32_t flip_y) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!dx12_prepare_draw(cmds, as_texture(tex_p), flip_y)) return 0;
  dx12_set_base_info(cmds, 0, 0);
  cmds->list->lpVtbl->DrawInstanced(cmds->list, (UINT)vertices,
                                    instances > 0 ? (UINT)instances : 1U, 0, 0);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_draw_instanced(uint64_t cmd_p, uint64_t tex_p,
                                                         int32_t vertices, int32_t instances,
                                                         int32_t first_vertex,
                                                         int32_t first_instance, int32_t flip_y) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!dx12_prepare_draw(cmds, as_texture(tex_p), flip_y)) return 0;
  dx12_set_base_info(cmds, first_vertex, first_instance);
  cmds->list->lpVtbl->DrawInstanced(cmds->list, (UINT)vertices,
                                    instances > 0 ? (UINT)instances : 1U, (UINT)first_vertex,
                                    (UINT)first_instance);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_draw_indexed(uint64_t cmd_p, uint64_t tex_p,
                                                       int32_t index_count, int32_t instances,
                                                       int32_t first_index,
                                                       int32_t vertex_offset, int32_t flip_y) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!dx12_prepare_draw(cmds, as_texture(tex_p), flip_y)) return 0;
  dx12_set_base_info(cmds, vertex_offset, 0);
  cmds->list->lpVtbl->DrawIndexedInstanced(cmds->list, (UINT)index_count,
                                           instances > 0 ? (UINT)instances : 1U,
                                           (UINT)first_index, vertex_offset, 0);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_draw_indexed_instanced(
    uint64_t cmd_p, uint64_t tex_p, int32_t index_count, int32_t instances, int32_t first_index,
    int32_t vertex_offset, int32_t first_instance, int32_t flip_y) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!dx12_prepare_draw(cmds, as_texture(tex_p), flip_y)) return 0;
  dx12_set_base_info(cmds, vertex_offset, first_instance);
  cmds->list->lpVtbl->DrawIndexedInstanced(cmds->list, (UINT)index_count,
                                           instances > 0 ? (UINT)instances : 1U,
                                           (UINT)first_index, vertex_offset, (UINT)first_instance);
  return 1;
}

// Vertex/index buffers are plain GPU addresses; the stride is a pipeline
// property (D3D12 needs it per binding, Vulkan takes it from the pipeline too).
MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_bind_vertex(uint64_t cmd_p, int32_t slot,
                                                      uint64_t gpu_address, int32_t size,
                                                      int32_t stride) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  D3D12_VERTEX_BUFFER_VIEW view;
  if (!cmds || slot < 0 || size <= 0 || stride <= 0) return 0;
  memset(&view, 0, sizeof view);
  view.BufferLocation = (D3D12_GPU_VIRTUAL_ADDRESS)gpu_address;
  view.SizeInBytes = (UINT)size;
  view.StrideInBytes = (UINT)stride;
  cmds->list->lpVtbl->IASetVertexBuffers(cmds->list, (UINT)slot, 1, &view);
  return 1;
}

// `index32` selects R32_UINT over R16_UINT.
MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_bind_index(uint64_t cmd_p, uint64_t gpu_address,
                                                     int32_t size, int32_t index32) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  D3D12_INDEX_BUFFER_VIEW view;
  if (!cmds || size <= 0) return 0;
  memset(&view, 0, sizeof view);
  view.BufferLocation = (D3D12_GPU_VIRTUAL_ADDRESS)gpu_address;
  view.SizeInBytes = (UINT)size;
  view.Format = index32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
  cmds->list->lpVtbl->IASetIndexBuffer(cmds->list, &view);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_copy_to_readback_mip(uint64_t cmd_p, uint64_t tex_p,
                                                               uint64_t rb_p, int32_t mip,
                                                               int32_t layer) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTexture *tex = as_texture(tex_p);
  TychoDxReadback *rb = as_readback(rb_p);
  D3D12_TEXTURE_COPY_LOCATION dst;
  D3D12_TEXTURE_COPY_LOCATION src;
  int mips;
  if (!cmds || !tex || !rb || mip < 0 || layer < 0) return 0;
  if (tex->state != D3D12_RESOURCE_STATE_COPY_SOURCE) {
    g_last_hr = (HRESULT)0x8000000E;  // E_ILLEGAL_METHOD_CALL: copy before transition
    return 0;
  }
  mips = tex->mip_levels > 0 ? tex->mip_levels : 1;
  memset(&dst, 0, sizeof dst);
  dst.pResource = rb->resource;
  dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  dst.PlacedFootprint.Offset = 0;
  dst.PlacedFootprint.Footprint.Format = tex->format;
  dst.PlacedFootprint.Footprint.Width = (UINT)rb->width;
  dst.PlacedFootprint.Footprint.Height = (UINT)rb->height;
  dst.PlacedFootprint.Footprint.Depth = 1;
  dst.PlacedFootprint.Footprint.RowPitch = rb->row_pitch;
  memset(&src, 0, sizeof src);
  src.pResource = tex->resource;
  src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  src.SubresourceIndex = (UINT)(mip + layer * mips);
  cmds->list->lpVtbl->CopyTextureRegion(cmds->list, &dst, 0, 0, 0, &src, NULL);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_copy_to_readback(uint64_t cmd_p, uint64_t tex_p,
                                                           uint64_t rb_p) {
  return tycho_dx12_cmd_copy_to_readback_mip(cmd_p, tex_p, rb_p, 0, 0);
}

static ID3D12PipelineState *dx12_ensure_blit_pso(TychoDxDevice *dev, DXGI_FORMAT fmt) {
  int i;
  HRESULT hr;
  if (!dev || !dev->device) return NULL;
  for (i = 0; i < dev->blit_pso_count; i++) {
    if (dev->blit_pso_fmt[i] == fmt) return dev->blit_pso[i];
  }
  if (!dev->blit_rs) {
    D3D12_DESCRIPTOR_RANGE srv_range;
    D3D12_DESCRIPTOR_RANGE samp_range;
    D3D12_ROOT_PARAMETER params[2];
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs_desc;
    ID3DBlob *blob = NULL;
    ID3DBlob *err = NULL;
    memset(&srv_range, 0, sizeof srv_range);
    srv_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srv_range.NumDescriptors = 1;
    srv_range.BaseShaderRegister = 0;
    srv_range.RegisterSpace = 0;
    memset(&samp_range, 0, sizeof samp_range);
    samp_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    samp_range.NumDescriptors = 1;
    samp_range.BaseShaderRegister = 0;
    samp_range.RegisterSpace = 0;
    memset(params, 0, sizeof params);
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable.NumDescriptorRanges = 1;
    params[0].DescriptorTable.pDescriptorRanges = &srv_range;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &samp_range;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    memset(&rs_desc, 0, sizeof rs_desc);
    rs_desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
    rs_desc.Desc_1_0.NumParameters = 2;
    rs_desc.Desc_1_0.pParameters = params;
    hr = g_serialize_rs(&rs_desc, &blob, &err);
    set_hr(hr);
    if (err) err->lpVtbl->Release(err);
    if (FAILED(hr) || !blob) return NULL;
    hr = dev->device->lpVtbl->CreateRootSignature(
        dev->device, 0, blob->lpVtbl->GetBufferPointer(blob), blob->lpVtbl->GetBufferSize(blob),
        &kIID_ID3D12RootSignature, (void **)&dev->blit_rs);
    blob->lpVtbl->Release(blob);
    set_hr(hr);
    if (FAILED(hr)) return NULL;
  }
  if (dev->blit_pso_count >= TYCHO_DX12_BLIT_PSO_CACHE_MAX) return NULL;
  {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;
    ID3D12PipelineState *pso = NULL;
    memset(&desc, 0, sizeof desc);
    desc.pRootSignature = dev->blit_rs;
    desc.VS.pShaderBytecode = kTychoDx12BlitVs;
    desc.VS.BytecodeLength = sizeof(kTychoDx12BlitVs);
    desc.PS.pShaderBytecode = kTychoDx12BlitPs;
    desc.PS.BytecodeLength = sizeof(kTychoDx12BlitPs);
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = TRUE;
    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.SampleMask = UINT_MAX;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = fmt;
    desc.SampleDesc.Count = 1;
    hr = dev->device->lpVtbl->CreateGraphicsPipelineState(
        dev->device, &desc, &kIID_ID3D12PipelineState, (void **)&pso);
    set_hr(hr);
    if (FAILED(hr) || !pso) return NULL;
    dev->blit_pso_fmt[dev->blit_pso_count] = fmt;
    dev->blit_pso[dev->blit_pso_count] = pso;
    dev->blit_pso_count += 1;
    return pso;
  }
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_blit(uint64_t cmd_p, uint64_t src_p, uint64_t dst_p,
                                               int32_t linear) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTexture *src = as_texture(src_p);
  TychoDxTexture *dst = as_texture(dst_p);
  if (!cmds || !cmds->dev || !src || !dst || !src->resource || !dst->resource) return 0;
  if (src->width == dst->width && src->height == dst->height && src->format == dst->format &&
      (src->sample_count <= 1) && (dst->sample_count <= 1) && !src->is_depth && !dst->is_depth) {
    texture_transition(src, TYCHO_DX12_STATE_COPY_SOURCE, cmds->list);
    texture_transition(dst, TYCHO_DX12_STATE_COPY_DEST, cmds->list);
    cmds->list->lpVtbl->CopyResource(cmds->list, dst->resource, src->resource);
    return 1;
  }
  if (!texture_make_srv(cmds->dev, src)) return 0;
  {
    ID3D12PipelineState *pso = dx12_ensure_blit_pso(cmds->dev, dst->format);
    ID3D12DescriptorHeap *heaps[2];
    D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu, samp_gpu;
    D3D12_VIEWPORT vp;
    D3D12_RECT sc;
    if (!pso || !cmds->dev->srv_heap || !cmds->dev->sampler_heap) return 0;
    texture_transition(src, src->is_depth ? TYCHO_DX12_STATE_DEPTH_READ
                                          : TYCHO_DX12_STATE_SHADER_RESOURCE,
                       cmds->list);
    texture_transition(dst, TYCHO_DX12_STATE_RENDER_TARGET, cmds->list);
    cmds->list->lpVtbl->OMSetRenderTargets(cmds->list, 1, &dst->rtv, FALSE, NULL);
    memset(&vp, 0, sizeof vp);
    vp.Width = (float)dst->width;
    vp.Height = (float)dst->height;
    vp.MaxDepth = 1.0f;
    cmds->list->lpVtbl->RSSetViewports(cmds->list, 1, &vp);
    memset(&sc, 0, sizeof sc);
    sc.right = dst->width;
    sc.bottom = dst->height;
    cmds->list->lpVtbl->RSSetScissorRects(cmds->list, 1, &sc);
    heaps[0] = cmds->dev->srv_heap;
    heaps[1] = cmds->dev->sampler_heap;
    cmds->list->lpVtbl->SetDescriptorHeaps(cmds->list, 2, heaps);
    cmds->list->lpVtbl->SetGraphicsRootSignature(cmds->list, cmds->dev->blit_rs);
    cmds->list->lpVtbl->SetPipelineState(cmds->list, pso);
    cmds->dev->srv_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &srv_gpu);
    srv_gpu.ptr += (SIZE_T)src->srv_slot * cmds->dev->srv_increment;
    cmds->list->lpVtbl->SetGraphicsRootDescriptorTable(cmds->list, 0, srv_gpu);
    cmds->dev->sampler_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->sampler_heap,
                                                                        &samp_gpu);
    if (!linear) samp_gpu.ptr += (SIZE_T)cmds->dev->sampler_increment;  // slot 1 = point/clamp
    cmds->list->lpVtbl->SetGraphicsRootDescriptorTable(cmds->list, 1, samp_gpu);
    cmds->list->lpVtbl->IASetPrimitiveTopology(cmds->list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmds->list->lpVtbl->DrawInstanced(cmds->list, 3, 1, 0, 0);
  }
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_resolve(uint64_t cmd_p, uint64_t src_p, uint64_t dst_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTexture *src = as_texture(src_p);
  TychoDxTexture *dst = as_texture(dst_p);
  if (!cmds || !src || !dst || !src->resource || !dst->resource) return 0;
  texture_transition(src, TYCHO_DX12_STATE_RESOLVE_SOURCE, cmds->list);
  texture_transition(dst, TYCHO_DX12_STATE_RESOLVE_DEST, cmds->list);
  cmds->list->lpVtbl->ResolveSubresource(cmds->list, dst->resource, 0, src->resource, 0,
                                         dst->format);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_commands_execute_wait(uint64_t dev_p, uint64_t cmd_p) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxCommands *cmds = as_commands(cmd_p);
  HRESULT hr;
  DWORD wait_result;
  if (!dev || !cmds) return 0;
  dx12_commands_reset_buffer_states(cmds);
  hr = cmds->list->lpVtbl->Close(cmds->list);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  dev->queue->lpVtbl->ExecuteCommandLists(dev->queue, 1,
                                          (ID3D12CommandList *const *)&cmds->list);
  dev->fence_value += 1;
  hr = dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  if (dev->fence->lpVtbl->GetCompletedValue(dev->fence) < dev->fence_value) {
    hr = dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value, dev->fence_event);
    set_hr(hr);
    if (FAILED(hr)) return 0;
    wait_result = WaitForSingleObject(dev->fence_event, 30000);
    if (wait_result != WAIT_OBJECT_0) {
      g_last_hr = (HRESULT)0x80004004;  // E_ABORT: GPU wait timed out
      return 0;
    }
  }
  return 1;
}

// ---------------------------------------------------------------------------
// Pipeline (root signature with `cbv_count` root CBVs + graphics PSO from DXIL)
// ---------------------------------------------------------------------------

#define TYCHO_DX12_MAX_ROOT_CBVS 8

// Prints the stored debug-layer messages. Kept in the shim because the layer's
// diagnostics are the difference between "E_INVALIDARG" and a fixable message.
static void dump_info_queue(TychoDxDevice *dev, const char *what) {
  UINT64 count;
  UINT64 i;
  if (!dev || !dev->info_queue) return;
  count = dev->info_queue->lpVtbl->GetNumStoredMessages(dev->info_queue);
  fprintf(stderr, "[tycho-dx12] %s failed; debug layer stored %llu message(s)\n", what,
          (unsigned long long)count);
  for (i = 0; i < count && i < 8; i++) {
    SIZE_T len = 0;
    if (SUCCEEDED(dev->info_queue->lpVtbl->GetMessage(dev->info_queue, i, NULL, &len)) && len) {
      D3D12_MESSAGE *msg = (D3D12_MESSAGE *)malloc(len);
      if (msg && SUCCEEDED(dev->info_queue->lpVtbl->GetMessage(dev->info_queue, i, msg, &len))) {
        fprintf(stderr, "[tycho-dx12]   [sev=%d id=%d] %s\n", (int)msg->Severity,
                (int)msg->ID, msg->pDescription);
      }
      if (msg) free(msg);
    }
  }
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_pipeline_create(uint64_t dev_p, const uint8_t *vs,
                                                       int32_t vs_len, const uint8_t *ps,
                                                       int32_t ps_len, int32_t cbv_count,
                                                       int32_t flip_y, int32_t depth_enable,
                                                       int32_t depth_write,
                                                       int32_t srv_tables,
                                                       int32_t push_bytes,
                                                       int32_t color_count,
                                                       const int32_t *color_formats,
                                                       int32_t input_count,
                                                       const int32_t *inputs) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxPipeline *pipe;
  ID3DBlob *rs_blob = NULL;
  ID3DBlob *rs_err = NULL;
  D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs_desc;
  D3D12_ROOT_PARAMETER root_params[TYCHO_DX12_MAX_ROOT_CBVS + 18];
  D3D12_DESCRIPTOR_RANGE srv_ranges[8];
  D3D12_DESCRIPTOR_RANGE sampler_range;
  D3D12_INPUT_ELEMENT_DESC *input_elements = NULL;
  int input_index;
  D3D12_GRAPHICS_PIPELINE_STATE_DESC pso_desc;
  HRESULT hr;
  int i;
  if (!dev || !vs || !ps || vs_len <= 0 || ps_len <= 0) return 0;
  if (cbv_count < 0 || cbv_count > TYCHO_DX12_MAX_ROOT_CBVS) return 0;
  if (srv_tables < 0 || srv_tables > 8) return 0;
  if (push_bytes < 0 || push_bytes > 256 || (push_bytes % 4) != 0) return 0;
  if (input_count < 0 || (input_count > 0 && !inputs)) return 0;

  pipe = (TychoDxPipeline *)calloc(1, sizeof(TychoDxPipeline));
  if (!pipe) return 0;

  // Uniform slots map to root CBVs: slot i is register b<i> in space 0, which is
  // what `[[vk::binding(i, 0)]]` / `register(b<i>, space0)` compiles to on both
  // backends. Root CBVs need no descriptor heap, only a 256-byte aligned address.
  memset(root_params, 0, sizeof root_params);
  for (i = 0; i < cbv_count; i++) {
    root_params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[i].Descriptor.ShaderRegister = (UINT)i;
    root_params[i].Descriptor.RegisterSpace = 0;
    root_params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  }
  memset(&rs_desc, 0, sizeof rs_desc);
  rs_desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
  rs_desc.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
  if (srv_tables > 0) {
    // One single-descriptor table per texture slot: each slot is bound to its own
    // heap entry, so textures do not have to be contiguous in the heap. The
    // sampler table follows the slots.
    int slot;
    if (srv_tables > 8) return 0;
    for (slot = 0; slot < srv_tables; slot++) {
      memset(&srv_ranges[slot], 0, sizeof srv_ranges[slot]);
      srv_ranges[slot].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
      srv_ranges[slot].NumDescriptors = 1;
      srv_ranges[slot].BaseShaderRegister = (UINT)slot;
      srv_ranges[slot].RegisterSpace = 0;
      srv_ranges[slot].OffsetInDescriptorsFromTableStart = 0;
      root_params[cbv_count + slot].ParameterType =
          D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      root_params[cbv_count + slot].DescriptorTable.NumDescriptorRanges = 1;
      root_params[cbv_count + slot].DescriptorTable.pDescriptorRanges = &srv_ranges[slot];
      root_params[cbv_count + slot].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    }
    memset(&sampler_range, 0, sizeof sampler_range);
    sampler_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    sampler_range.NumDescriptors = 1;
    sampler_range.BaseShaderRegister = 0;
    sampler_range.RegisterSpace = 0;
    sampler_range.OffsetInDescriptorsFromTableStart = 0;
    root_params[cbv_count + srv_tables].ParameterType =
        D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[cbv_count + srv_tables].DescriptorTable.NumDescriptorRanges = 1;
    root_params[cbv_count + srv_tables].DescriptorTable.pDescriptorRanges = &sampler_range;
    root_params[cbv_count + srv_tables].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  }
  {
    // Push constants have no D3D12 equivalent, so they map to root constants at
    // `b15, space0`; a Slang shader pins them there with
    // `[[vk::push_constant]] ConstantBuffer<T> pc : register(b15, space0);`
    // (verified: the DXIL resource binds at cb15).
    int push_index = cbv_count + srv_tables + (srv_tables > 0 ? 1 : 0);
    if (push_bytes > 0) {
      root_params[push_index].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
      root_params[push_index].Constants.ShaderRegister = 15;
      root_params[push_index].Constants.RegisterSpace = 0;
      root_params[push_index].Constants.Num32BitValues = (UINT)(push_bytes / 4);
      root_params[push_index].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    }
    rs_desc.Desc_1_0.NumParameters = (UINT)(cbv_count + srv_tables +
                                            (srv_tables > 0 ? 1 : 0) +
                                            (push_bytes > 0 ? 1 : 0));
  }
  rs_desc.Desc_1_0.pParameters = rs_desc.Desc_1_0.NumParameters > 0 ? root_params : NULL;
  hr = g_serialize_rs(&rs_desc, &rs_blob, &rs_err);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] SerializeVersionedRootSignature failed: 0x%08lX\n",
            (unsigned long)hr);
    if (rs_err) {
      fprintf(stderr, "[tycho-dx12] %s\n",
              (const char *)rs_err->lpVtbl->GetBufferPointer(rs_err));
      rs_err->lpVtbl->Release(rs_err);
    }
    free(pipe);
    return 0;
  }
  hr = dev->device->lpVtbl->CreateRootSignature(
      dev->device, 0, rs_blob->lpVtbl->GetBufferPointer(rs_blob),
      rs_blob->lpVtbl->GetBufferSize(rs_blob), &kIID_ID3D12RootSignature,
      (void **)&pipe->root_signature);
  set_hr(hr);
  rs_blob->lpVtbl->Release(rs_blob);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] CreateRootSignature failed: 0x%08lX\n",
            (unsigned long)hr);
    dump_info_queue(dev, "CreateRootSignature");
    free(pipe);
    return 0;
  }

  memset(&pso_desc, 0, sizeof pso_desc);
  if (input_count > 0) {
    // Five int32 per element: location, format, slot, offset, per-instance flag.
    // Indexed by `VertexFormat::code()`; keep the order in sync.
    static const DXGI_FORMAT kFormats[8] = {
        DXGI_FORMAT_R32G32_FLOAT,       /* 0 Float2 */
        DXGI_FORMAT_R32G32B32_FLOAT,    /* 1 Float3 */
        DXGI_FORMAT_R32G32B32A32_FLOAT, /* 2 Float4 */
        DXGI_FORMAT_R32_FLOAT,          /* 3 Float1 */
        DXGI_FORMAT_R32_SINT,           /* 4 Int1 */
        DXGI_FORMAT_R32_UINT,           /* 5 Uint1 */
        DXGI_FORMAT_R8G8B8A8_UNORM,     /* 6 Unorm8x4 */
        DXGI_FORMAT_R16G16B16A16_UINT,  /* 7 Uint16x4 */
    };
    int slang_x10 = dx12_isg1_uses_slang_x10(vs, vs_len);
    input_elements = (D3D12_INPUT_ELEMENT_DESC *)calloc((size_t)input_count,
                                                        sizeof(D3D12_INPUT_ELEMENT_DESC));
    if (!input_elements) {
      free(pipe);
      return 0;
    }
    for (input_index = 0; input_index < input_count; input_index++) {
      const int32_t *e = inputs + input_index * 5;
      D3D12_INPUT_ELEMENT_DESC *dst = &input_elements[input_index];
      // Slang's DXIL backend can encode TEXCOORD<n> as n * 10 while HLSL /
      // spirv-cross uses 1:1; inspect ISG1 to match whichever convention the
      // vertex shader bytecode actually declares.
      dst->SemanticName = "TEXCOORD";
      dst->SemanticIndex = (UINT)(slang_x10 ? (e[0] * 10) : e[0]);
      dst->Format = kFormats[e[1] < 0 || e[1] > 7 ? 0 : e[1]];
      dst->InputSlot = (UINT)e[2];
      dst->AlignedByteOffset = (UINT)e[3];
      dst->InputSlotClass =
          e[4] ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA
               : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
      dst->InstanceDataStepRate = e[4] ? 1U : 0U;
    }
    pso_desc.InputLayout.pInputElementDescs = input_elements;
    pso_desc.InputLayout.NumElements = (UINT)input_count;
  }
  pso_desc.pRootSignature = pipe->root_signature;
  pso_desc.VS.pShaderBytecode = vs;
  pso_desc.VS.BytecodeLength = (SIZE_T)vs_len;
  pso_desc.PS.pShaderBytecode = ps;
  pso_desc.PS.BytecodeLength = (SIZE_T)ps_len;
  pso_desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  pso_desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  // A flipped viewport mirrors the image, which reverses triangle winding, so the
  // front-face convention has to flip with it (see the negative viewport in
  // tycho_dx12_cmd_draw).
  pso_desc.RasterizerState.FrontCounterClockwise = flip_y ? TRUE : FALSE;
  pso_desc.RasterizerState.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
  pso_desc.RasterizerState.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
  pso_desc.RasterizerState.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
  pso_desc.RasterizerState.DepthClipEnable = TRUE;
  pso_desc.RasterizerState.MultisampleEnable = FALSE;
  pso_desc.RasterizerState.AntialiasedLineEnable = FALSE;
  pso_desc.RasterizerState.ForcedSampleCount = 0;
  pso_desc.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
  pso_desc.BlendState.AlphaToCoverageEnable = FALSE;
  pso_desc.BlendState.IndependentBlendEnable = FALSE;
  {
    D3D12_RENDER_TARGET_BLEND_DESC *rt = &pso_desc.BlendState.RenderTarget[0];
    rt->BlendEnable = FALSE;
    rt->LogicOpEnable = FALSE;
    rt->SrcBlend = D3D12_BLEND_ONE;
    rt->DestBlend = D3D12_BLEND_ZERO;
    rt->BlendOp = D3D12_BLEND_OP_ADD;
    rt->SrcBlendAlpha = D3D12_BLEND_ONE;
    rt->DestBlendAlpha = D3D12_BLEND_ZERO;
    rt->BlendOpAlpha = D3D12_BLEND_OP_ADD;
    rt->LogicOp = D3D12_LOGIC_OP_NOOP;
    rt->RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
  }
  pso_desc.DepthStencilState.DepthEnable = depth_enable ? TRUE : FALSE;
  pso_desc.DepthStencilState.DepthWriteMask =
      depth_write ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
  pso_desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
  pso_desc.DepthStencilState.StencilEnable = FALSE;
  if (depth_enable) {
    pso_desc.DSVFormat = TYCHO_DX12_DEPTH_FORMAT;
  }
  pso_desc.SampleMask = UINT_MAX;
  pso_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  if (color_count < 0 || color_count > 4) {
    free(pipe);
    return 0;
  }
  if (color_count == 0) {
    // No explicit formats means the documented default: a single RGBA8 UNORM
    // render target (the same format Texture::create uses).
    pso_desc.NumRenderTargets = 1;
    pso_desc.RTVFormats[0] = TYCHO_DX12_RT_FORMAT;
    pso_desc.BlendState.RenderTarget[0].RenderTargetWriteMask =
        D3D12_COLOR_WRITE_ENABLE_ALL;
  } else {
    int target;
    pso_desc.NumRenderTargets = (UINT)color_count;
    for (target = 0; target < color_count; target++) {
      DXGI_FORMAT format = dx12_format_from_code(color_formats[target]);
      if (format == DXGI_FORMAT_UNKNOWN) {
        free(pipe);
        return 0;
      }
      pso_desc.RTVFormats[target] = format;
      // D3D12 disables a target's writes when its mask is zero.
      pso_desc.BlendState.RenderTarget[target].RenderTargetWriteMask =
          D3D12_COLOR_WRITE_ENABLE_ALL;
    }
  }
  pso_desc.SampleDesc.Count = 1;
  pso_desc.SampleDesc.Quality = 0;
  hr = dev->device->lpVtbl->CreateGraphicsPipelineState(dev->device, &pso_desc,
                                                        &kIID_ID3D12PipelineState,
                                                        (void **)&pipe->pso);
  set_hr(hr);
  free(input_elements);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] CreateGraphicsPipelineState failed: 0x%08lX\n",
            (unsigned long)hr);
    dump_info_queue(dev, "CreateGraphicsPipelineState");
    pipe->root_signature->lpVtbl->Release(pipe->root_signature);
    free(pipe);
    return 0;
  }
  (void)rs_err;
  return (uint64_t)(uintptr_t)pipe;
}

MOONBIT_FFI_EXPORT void tycho_dx12_pipeline_destroy(uint64_t p) {
  TychoDxPipeline *pipe = as_pipeline(p);
  if (!pipe) return;
  if (pipe->pso) pipe->pso->lpVtbl->Release(pipe->pso);
  if (pipe->root_signature) pipe->root_signature->lpVtbl->Release(pipe->root_signature);
  free(pipe);
}

// Inspect the DXBC container's ISG1 (Input Signature) chunk to auto-detect
// whether TEXCOORD semantic indices use Slang's `* 10` convention (TEXCOORD10)
// or standard HLSL / spirv-cross `1:1` convention (TEXCOORD1).
static int dx12_isg1_uses_slang_x10(const uint8_t *bc, int32_t len) {
  uint32_t part_count, i;
  if (!bc || len < 36) return 0;
  if (bc[0] != 'D' || bc[1] != 'X' || bc[2] != 'B' || bc[3] != 'C') return 0;
  memcpy(&part_count, bc + 28, 4);
  if (part_count > 64 || (int64_t)32 + (int64_t)part_count * 4 > len) return 0;
  for (i = 0; i < part_count; i++) {
    uint32_t off, psize;
    memcpy(&off, bc + 32 + i * 4, 4);
    if ((int64_t)off + 8 > len) continue;
    memcpy(&psize, bc + off + 4, 4);
    if (memcmp(bc + off, "ISG1", 4) == 0 && (int64_t)off + 8 + psize <= len && psize >= 8) {
      const uint8_t *p = bc + off + 8;
      uint32_t elem_count, j;
      int saw_x10 = 0;
      memcpy(&elem_count, p, 4);
      if (elem_count > 64 || 8 + elem_count * 32 > psize) return 0;
      for (j = 0; j < elem_count; j++) {
        uint32_t name_off, sem_idx;
        memcpy(&name_off, p + 8 + j * 32 + 4, 4);
        memcpy(&sem_idx, p + 8 + j * 32 + 8, 4);
        if (name_off < psize) {
          const char *sname = (const char *)(p + name_off);
          if (strncmp(sname, "TEXCOORD", 8) == 0 && sname[8] == '\0') {
            if (sem_idx >= 1 && sem_idx < 10) return 0;
            if (sem_idx >= 10 && (sem_idx % 10) == 0) saw_x10 = 1;
          }
        }
      }
      return saw_x10;
    }
  }
  return 0;
}

static D3D12_COMPARISON_FUNC dx12_compare_func(int32_t code) {
  switch (code) {
    case 0: return D3D12_COMPARISON_FUNC_NEVER;
    case 1: return D3D12_COMPARISON_FUNC_LESS;
    case 2: return D3D12_COMPARISON_FUNC_EQUAL;
    case 3: return D3D12_COMPARISON_FUNC_LESS_EQUAL;
    case 4: return D3D12_COMPARISON_FUNC_GREATER;
    case 5: return D3D12_COMPARISON_FUNC_NOT_EQUAL;
    case 6: return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    case 7: return D3D12_COMPARISON_FUNC_ALWAYS;
    default: return D3D12_COMPARISON_FUNC_LESS_EQUAL;
  }
}

static D3D12_STENCIL_OP dx12_stencil_op(int32_t code) {
  switch (code) {
    case 0: return D3D12_STENCIL_OP_KEEP;
    case 1: return D3D12_STENCIL_OP_ZERO;
    case 2: return D3D12_STENCIL_OP_REPLACE;
    case 3: return D3D12_STENCIL_OP_INCR_SAT;
    case 4: return D3D12_STENCIL_OP_DECR_SAT;
    case 5: return D3D12_STENCIL_OP_INVERT;
    case 6: return D3D12_STENCIL_OP_INCR;
    case 7: return D3D12_STENCIL_OP_DECR;
    default: return D3D12_STENCIL_OP_KEEP;
  }
}

static D3D12_BLEND dx12_blend_factor(int32_t code, int is_alpha) {
  switch (code) {
    case 0: return D3D12_BLEND_ZERO;
    case 1: return D3D12_BLEND_ONE;
    case 2: return is_alpha ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_SRC_COLOR;
    case 3: return is_alpha ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_INV_SRC_COLOR;
    case 4: return is_alpha ? D3D12_BLEND_DEST_ALPHA : D3D12_BLEND_DEST_COLOR;
    case 5: return is_alpha ? D3D12_BLEND_INV_DEST_ALPHA : D3D12_BLEND_INV_DEST_COLOR;
    case 6: return D3D12_BLEND_SRC_ALPHA;
    case 7: return D3D12_BLEND_INV_SRC_ALPHA;
    case 8: return D3D12_BLEND_DEST_ALPHA;
    case 9: return D3D12_BLEND_INV_DEST_ALPHA;
    default: return D3D12_BLEND_ONE;
  }
}

static D3D12_BLEND_OP dx12_blend_op(int32_t code) {
  switch (code) {
    case 0: return D3D12_BLEND_OP_ADD;
    case 1: return D3D12_BLEND_OP_SUBTRACT;
    case 2: return D3D12_BLEND_OP_REV_SUBTRACT;
    case 3: return D3D12_BLEND_OP_MIN;
    case 4: return D3D12_BLEND_OP_MAX;
    default: return D3D12_BLEND_OP_ADD;
  }
}

static int dx12_dxil_uses_cbv(const uint8_t *bc, int32_t len, uint32_t reg) {
  uint32_t part_count, i;
  if (!bc || len < 36) return 0;
  if (bc[0] != 'D' || bc[1] != 'X' || bc[2] != 'B' || bc[3] != 'C') return 0;
  memcpy(&part_count, bc + 28, 4);
  if (part_count > 64 || (int64_t)32 + (int64_t)part_count * 4 > len) return 0;
  for (i = 0; i < part_count; i++) {
    uint32_t off, psize;
    memcpy(&off, bc + 32 + i * 4, 4);
    if ((int64_t)off + 8 > len) continue;
    memcpy(&psize, bc + off + 4, 4);
    if (memcmp(bc + off, "PSV0", 4) == 0 && (int64_t)off + 8 + psize <= len && psize >= 8) {
      const uint8_t *p = bc + off + 8;
      uint32_t info_sz, res_cnt, res_sz, pos, j;
      memcpy(&info_sz, p, 4);
      pos = 4 + info_sz;
      if (pos + 4 > psize) return 0;
      memcpy(&res_cnt, p + pos, 4);
      pos += 4;
      if (res_cnt == 0 || pos + 4 > psize) return 0;
      memcpy(&res_sz, p + pos, 4);
      pos += 4;
      if (res_sz < 16 || pos + (uint64_t)res_cnt * res_sz > psize) return 0;
      for (j = 0; j < res_cnt; j++) {
        uint32_t rtype, rspace, lb, ub;
        memcpy(&rtype, p + pos + j * res_sz + 0, 4);
        memcpy(&rspace, p + pos + j * res_sz + 4, 4);
        memcpy(&lb, p + pos + j * res_sz + 8, 4);
        memcpy(&ub, p + pos + j * res_sz + 12, 4);
        if (rtype == 2 && rspace == 0 && reg >= lb && reg <= ub) {
          return 1;
        }
      }
      return 0;
    }
  }
  return 0;
}

static int dx12_isg1_uses_instid(const uint8_t *bc, int32_t len) {
  uint32_t part_count, i;
  if (!bc || len < 36) return 0;
  if (bc[0] != 'D' || bc[1] != 'X' || bc[2] != 'B' || bc[3] != 'C') return 0;
  memcpy(&part_count, bc + 28, 4);
  if (part_count > 64 || (int64_t)32 + (int64_t)part_count * 4 > len) return 0;
  for (i = 0; i < part_count; i++) {
    uint32_t off, psize;
    memcpy(&off, bc + 32 + i * 4, 4);
    if ((int64_t)off + 8 > len) continue;
    memcpy(&psize, bc + off + 4, 4);
    if (memcmp(bc + off, "ISG1", 4) == 0 && (int64_t)off + 8 + psize <= len && psize >= 8) {
      const uint8_t *p = bc + off + 8;
      uint32_t cnt, j;
      memcpy(&cnt, p, 4);
      if (8 + (uint64_t)cnt * 32 > psize) return 0;
      for (j = 0; j < cnt; j++) {
        uint32_t name_off;
        memcpy(&name_off, p + 8 + j * 32 + 4, 4);
        if (name_off + 12 < psize && strcmp((const char *)(p + name_off), "TYCHO_INSTID") == 0) {
          return 1;
        }
      }
      return 0;
    }
  }
  return 0;
}

// Full RHI graphics pipeline creation: supports explicit register layouts
// (CBVs, per-slot Texture SRV+Sampler pairs, Storage Buffer SRVs, Accel SRVs,
// Bindless space1 tables, Push Constants at b15), BlendMode/BlendState,
// CullMode, FrontFace, Topology, DepthCompare, Stencil, DepthBias, ColorWrite,
// Depth-only passes (ps_len == 0), and MSAA sample counts.
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_pipeline_create_ex(
    uint64_t dev_p, const uint8_t *vs, int32_t vs_len, const uint8_t *ps, int32_t ps_len,
    const int32_t *regs, int32_t regs_len, const int32_t *state, int32_t state_len,
    float bias_constant, float bias_slope, int32_t color_count, const int32_t *color_formats,
    const int32_t *blend_params, int32_t input_count, const int32_t *inputs) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxPipeline *pipe;
  ID3DBlob *rs_blob = NULL;
  ID3DBlob *rs_err = NULL;
  D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs_desc;
  D3D12_ROOT_PARAMETER root_params[64];
  D3D12_DESCRIPTOR_RANGE tex_srv_ranges[16];
  D3D12_DESCRIPTOR_RANGE tex_samp_ranges[16];
  D3D12_DESCRIPTOR_RANGE storage_ranges[16];
  D3D12_DESCRIPTOR_RANGE accel_ranges[8];
  D3D12_DESCRIPTOR_RANGE bindless_srv_range;
  D3D12_DESCRIPTOR_RANGE bindless_samp_range;
  D3D12_INPUT_ELEMENT_DESC *input_elements = NULL;
  D3D12_GRAPHICS_PIPELINE_STATE_DESC pso_desc;
  int cbv_count, tex_count, storage_count, accel_count, has_bindless, push_bytes;
  const int32_t *cbv_regs, *tex_regs, *storage_regs, *accel_regs;
  int p_idx = 0, i;
  HRESULT hr;

  if (!dev || !vs || vs_len <= 0 || !regs || regs_len < 6 || !state || state_len < 22) return 0;
  cbv_count = regs[0];
  tex_count = regs[1];
  storage_count = regs[2];
  accel_count = regs[3];
  has_bindless = regs[4];
  push_bytes = regs[5];
  if (cbv_count < 0 || cbv_count > 8 || tex_count < 0 || tex_count > 16 || storage_count < 0 ||
      storage_count > 16 || accel_count < 0 || accel_count > 8) {
    return 0;
  }
  if (regs_len < 6 + cbv_count + tex_count + storage_count + accel_count) return 0;
  if (push_bytes < 0 || push_bytes > 256 || (push_bytes % 4) != 0) return 0;
  if (color_count < 0 || color_count > 4) return 0;
  if (input_count < 0 || (input_count > 0 && !inputs)) return 0;

  cbv_regs = regs + 6;
  tex_regs = cbv_regs + cbv_count;
  storage_regs = tex_regs + tex_count;
  accel_regs = storage_regs + storage_count;

  pipe = (TychoDxPipeline *)calloc(1, sizeof(TychoDxPipeline));
  if (!pipe) return 0;

  memset(root_params, 0, sizeof root_params);
  // 1. Root CBVs
  for (i = 0; i < cbv_count; i++) {
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[p_idx].Descriptor.ShaderRegister = (UINT)cbv_regs[i];
    root_params[p_idx].Descriptor.RegisterSpace = 0;
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  // 2. Per-slot Texture SRV tables (t<reg>, space0)
  for (i = 0; i < tex_count; i++) {
    memset(&tex_srv_ranges[i], 0, sizeof tex_srv_ranges[i]);
    tex_srv_ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    tex_srv_ranges[i].NumDescriptors = 1;
    tex_srv_ranges[i].BaseShaderRegister = (UINT)tex_regs[i];
    tex_srv_ranges[i].RegisterSpace = 0;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &tex_srv_ranges[i];
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  // 3. Per-slot Texture Sampler tables (s<reg>, space0)
  for (i = 0; i < tex_count; i++) {
    memset(&tex_samp_ranges[i], 0, sizeof tex_samp_ranges[i]);
    tex_samp_ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    tex_samp_ranges[i].NumDescriptors = 1;
    tex_samp_ranges[i].BaseShaderRegister = (UINT)tex_regs[i];
    tex_samp_ranges[i].RegisterSpace = 0;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &tex_samp_ranges[i];
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  // 4. Per-slot Storage Buffer SRV tables (ByteAddressBuffer at t<reg>, space0)
  for (i = 0; i < storage_count; i++) {
    memset(&storage_ranges[i], 0, sizeof storage_ranges[i]);
    storage_ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    storage_ranges[i].NumDescriptors = 1;
    storage_ranges[i].BaseShaderRegister = (UINT)storage_regs[i];
    storage_ranges[i].RegisterSpace = 0;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &storage_ranges[i];
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  // 5. Per-slot Acceleration Structure SRV tables (t<reg>, space0)
  for (i = 0; i < accel_count; i++) {
    memset(&accel_ranges[i], 0, sizeof accel_ranges[i]);
    accel_ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    accel_ranges[i].NumDescriptors = 1;
    accel_ranges[i].BaseShaderRegister = (UINT)accel_regs[i];
    accel_ranges[i].RegisterSpace = 0;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &accel_ranges[i];
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  // 6. Optional Bindless tables (unbounded t0, space1 + unbounded s0, space1)
  if (has_bindless) {
    memset(&bindless_srv_range, 0, sizeof bindless_srv_range);
    bindless_srv_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    bindless_srv_range.NumDescriptors = UINT_MAX;
    bindless_srv_range.BaseShaderRegister = 0;
    bindless_srv_range.RegisterSpace = 1;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &bindless_srv_range;
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;

    memset(&bindless_samp_range, 0, sizeof bindless_samp_range);
    bindless_samp_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    bindless_samp_range.NumDescriptors = UINT_MAX;
    bindless_samp_range.BaseShaderRegister = 0;
    bindless_samp_range.RegisterSpace = 1;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &bindless_samp_range;
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  // 7. Optional Push Constants (32-bit root constants at b15, space0)
  if (push_bytes > 0) {
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    root_params[p_idx].Constants.ShaderRegister = 15;
    root_params[p_idx].Constants.RegisterSpace = 0;
    root_params[p_idx].Constants.Num32BitValues = (UINT)(push_bytes / 4);
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  // 8. Optional SPIRV_Cross_VertexInfo (BaseVertex, BaseInstance at b14, space0)
  if (dx12_dxil_uses_cbv(vs, vs_len, 14)) {
    pipe->has_base_info = 1;
    pipe->base_info_root = (UINT)p_idx;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    root_params[p_idx].Constants.ShaderRegister = 14;
    root_params[p_idx].Constants.RegisterSpace = 0;
    root_params[p_idx].Constants.Num32BitValues = 2;
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    p_idx++;
  }

  memset(&rs_desc, 0, sizeof rs_desc);
  rs_desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
  rs_desc.Desc_1_0.NumParameters = (UINT)p_idx;
  rs_desc.Desc_1_0.pParameters = p_idx > 0 ? root_params : NULL;
  rs_desc.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
  hr = g_serialize_rs(&rs_desc, &rs_blob, &rs_err);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] SerializeVersionedRootSignature(ex) failed: 0x%08lX\n",
            (unsigned long)hr);
    if (rs_err) {
      fprintf(stderr, "[tycho-dx12] %s\n",
              (const char *)rs_err->lpVtbl->GetBufferPointer(rs_err));
      rs_err->lpVtbl->Release(rs_err);
    }
    free(pipe);
    return 0;
  }
  hr = dev->device->lpVtbl->CreateRootSignature(
      dev->device, 0, rs_blob->lpVtbl->GetBufferPointer(rs_blob),
      rs_blob->lpVtbl->GetBufferSize(rs_blob), &kIID_ID3D12RootSignature,
      (void **)&pipe->root_signature);
  set_hr(hr);
  rs_blob->lpVtbl->Release(rs_blob);
  if (rs_err) rs_err->lpVtbl->Release(rs_err);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] CreateRootSignature(ex) failed: 0x%08lX\n", (unsigned long)hr);
    dump_info_queue(dev, "CreateRootSignature(ex)");
    free(pipe);
    return 0;
  }

  memset(&pso_desc, 0, sizeof pso_desc);
  {
    int uses_instid = dx12_isg1_uses_instid(vs, vs_len);
    int total_inputs = (input_count > 0 ? input_count : 0) + (uses_instid ? 1 : 0);
    pipe->uses_instid = uses_instid;
    if (total_inputs > 0) {
      static const DXGI_FORMAT kFormats[8] = {
          DXGI_FORMAT_R32G32_FLOAT,       /* 0 Float2 */
          DXGI_FORMAT_R32G32B32_FLOAT,    /* 1 Float3 */
          DXGI_FORMAT_R32G32B32A32_FLOAT, /* 2 Float4 */
          DXGI_FORMAT_R32_FLOAT,          /* 3 Float1 */
          DXGI_FORMAT_R32_SINT,           /* 4 Int1 */
          DXGI_FORMAT_R32_UINT,           /* 5 Uint1 */
          DXGI_FORMAT_R8G8B8A8_UNORM,     /* 6 Unorm8x4 */
          DXGI_FORMAT_R16G16B16A16_UINT,  /* 7 Uint16x4 */
      };
      int slang_x10 = input_count > 0 ? dx12_isg1_uses_slang_x10(vs, vs_len) : 0;
      input_elements = (D3D12_INPUT_ELEMENT_DESC *)calloc((size_t)total_inputs,
                                                          sizeof(D3D12_INPUT_ELEMENT_DESC));
      if (!input_elements) {
        pipe->root_signature->lpVtbl->Release(pipe->root_signature);
        free(pipe);
        return 0;
      }
      for (i = 0; i < input_count; i++) {
        const int32_t *e = inputs + i * 5;
        D3D12_INPUT_ELEMENT_DESC *dst = &input_elements[i];
        dst->SemanticName = "TEXCOORD";
        dst->SemanticIndex = (UINT)(slang_x10 ? (e[0] * 10) : e[0]);
        dst->Format = kFormats[e[1] < 0 || e[1] > 7 ? 0 : e[1]];
        dst->InputSlot = (UINT)e[2];
        dst->AlignedByteOffset = (UINT)e[3];
        dst->InputSlotClass = e[4] ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA
                                   : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        dst->InstanceDataStepRate = e[4] ? 1U : 0U;
      }
      if (uses_instid) {
        D3D12_INPUT_ELEMENT_DESC *dst = &input_elements[input_count > 0 ? input_count : 0];
        dst->SemanticName = "TYCHO_INSTID";
        dst->SemanticIndex = 0;
        dst->Format = DXGI_FORMAT_R32_UINT;
        dst->InputSlot = 7;
        dst->AlignedByteOffset = 0;
        dst->InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
        dst->InstanceDataStepRate = 1U;
      }
      pso_desc.InputLayout.pInputElementDescs = input_elements;
      pso_desc.InputLayout.NumElements = (UINT)total_inputs;
    }
  }

  pso_desc.pRootSignature = pipe->root_signature;
  pso_desc.VS.pShaderBytecode = vs;
  pso_desc.VS.BytecodeLength = (SIZE_T)vs_len;
  if (ps && ps_len > 0) {
    pso_desc.PS.pShaderBytecode = ps;
    pso_desc.PS.BytecodeLength = (SIZE_T)ps_len;
  }

  pso_desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  pso_desc.RasterizerState.CullMode =
      state[2] == 1 ? D3D12_CULL_MODE_BACK
                    : (state[2] == 2 ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_NONE);
  // Screen-space winding with flip_y (negative viewport height) matches Vulkan
  // screen-space winding directly: Clockwise -> FALSE, CounterClockwise -> TRUE.
  pso_desc.RasterizerState.FrontCounterClockwise = state[3] ? TRUE : FALSE;
  if (state[21]) {
    pso_desc.RasterizerState.DepthBias = (INT)bias_constant;
    pso_desc.RasterizerState.DepthBiasClamp = 0.0f;
    pso_desc.RasterizerState.SlopeScaledDepthBias = bias_slope;
  } else {
    pso_desc.RasterizerState.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
    pso_desc.RasterizerState.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
    pso_desc.RasterizerState.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
  }
  pso_desc.RasterizerState.DepthClipEnable = TRUE;
  pso_desc.RasterizerState.MultisampleEnable = state[4] > 1 ? TRUE : FALSE;
  pso_desc.RasterizerState.AntialiasedLineEnable = FALSE;
  pso_desc.RasterizerState.ForcedSampleCount = 0;
  pso_desc.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

  pso_desc.BlendState.AlphaToCoverageEnable = FALSE;
  pso_desc.BlendState.IndependentBlendEnable = (color_count > 1 && blend_params != NULL) ? TRUE : FALSE;

  pso_desc.DepthStencilState.DepthEnable = state[5] ? TRUE : FALSE;
  pso_desc.DepthStencilState.DepthWriteMask =
      state[6] ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
  pso_desc.DepthStencilState.DepthFunc = dx12_compare_func(state[7]);
  pso_desc.DepthStencilState.StencilEnable = state[10] ? TRUE : FALSE;
  pso_desc.DepthStencilState.StencilReadMask = (UINT8)(state[11] & 0xFF);
  pso_desc.DepthStencilState.StencilWriteMask = (UINT8)(state[12] & 0xFF);
  pso_desc.DepthStencilState.FrontFace.StencilFailOp = dx12_stencil_op(state[13]);
  pso_desc.DepthStencilState.FrontFace.StencilDepthFailOp = dx12_stencil_op(state[14]);
  pso_desc.DepthStencilState.FrontFace.StencilPassOp = dx12_stencil_op(state[15]);
  pso_desc.DepthStencilState.FrontFace.StencilFunc = dx12_compare_func(state[16]);
  pso_desc.DepthStencilState.BackFace.StencilFailOp = dx12_stencil_op(state[17]);
  pso_desc.DepthStencilState.BackFace.StencilDepthFailOp = dx12_stencil_op(state[18]);
  pso_desc.DepthStencilState.BackFace.StencilPassOp = dx12_stencil_op(state[19]);
  pso_desc.DepthStencilState.BackFace.StencilFunc = dx12_compare_func(state[20]);
  if (state[8] >= 0) {
    pso_desc.DSVFormat = dx12_format_from_code(state[8]);
  } else if (state[5] || state[10] || state[9]) {
    pso_desc.DSVFormat = TYCHO_DX12_DEPTH_FORMAT;
  }

  pso_desc.SampleMask = UINT_MAX;
  switch (state[1]) {
    case 1:
      pso_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      pipe->topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
      break;
    case 2:
      pso_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
      pipe->topology = D3D_PRIMITIVE_TOPOLOGY_LINELIST;
      break;
    case 3:
      pso_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
      pipe->topology = D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
      break;
    case 4:
      pso_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
      pipe->topology = D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
      break;
    default:
      pso_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      pipe->topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
      break;
  }

  if (state[9]) {
    // Depth-only pass (0 render targets).
    pso_desc.NumRenderTargets = 0;
  } else if (color_count == 0) {
    pso_desc.NumRenderTargets = 1;
    pso_desc.RTVFormats[0] = TYCHO_DX12_RT_FORMAT;
    pso_desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
  } else {
    pso_desc.NumRenderTargets = (UINT)color_count;
    for (i = 0; i < color_count; i++) {
      DXGI_FORMAT fmt = dx12_format_from_code(color_formats[i]);
      D3D12_RENDER_TARGET_BLEND_DESC *rt = &pso_desc.BlendState.RenderTarget[i];
      if (fmt == DXGI_FORMAT_UNKNOWN) {
        free(input_elements);
        pipe->root_signature->lpVtbl->Release(pipe->root_signature);
        free(pipe);
        return 0;
      }
      pso_desc.RTVFormats[i] = fmt;
      if (blend_params) {
        const int32_t *bp = blend_params + i * 8;
        rt->BlendEnable = bp[0] ? TRUE : FALSE;
        rt->LogicOpEnable = FALSE;
        rt->RenderTargetWriteMask = (UINT8)(bp[1] & 0x0F);
        rt->SrcBlend = dx12_blend_factor(bp[2], 0);
        rt->DestBlend = dx12_blend_factor(bp[3], 0);
        rt->BlendOp = dx12_blend_op(bp[4]);
        rt->SrcBlendAlpha = dx12_blend_factor(bp[5], 1);
        rt->DestBlendAlpha = dx12_blend_factor(bp[6], 1);
        rt->BlendOpAlpha = dx12_blend_op(bp[7]);
        rt->LogicOp = D3D12_LOGIC_OP_NOOP;
      } else {
        rt->BlendEnable = FALSE;
        rt->RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
      }
    }
  }
  pso_desc.SampleDesc.Count = state[4] > 1 ? (UINT)state[4] : 1U;
  pso_desc.SampleDesc.Quality = 0;

  hr = dev->device->lpVtbl->CreateGraphicsPipelineState(dev->device, &pso_desc,
                                                        &kIID_ID3D12PipelineState,
                                                        (void **)&pipe->pso);
  set_hr(hr);
  free(input_elements);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] CreateGraphicsPipelineState(ex) failed: 0x%08lX\n",
            (unsigned long)hr);
    dump_info_queue(dev, "CreateGraphicsPipelineState(ex)");
    pipe->root_signature->lpVtbl->Release(pipe->root_signature);
    free(pipe);
    return 0;
  }
  return (uint64_t)(uintptr_t)pipe;
}

// ---------------------------------------------------------------------------
// Render target texture / readback buffer
// ---------------------------------------------------------------------------

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_texture_create_ex(uint64_t dev_p, int32_t width,
                                                         int32_t height, int32_t format_code,
                                                         int32_t flags, int32_t mip_levels,
                                                         int32_t array_layers, int32_t is_cube,
                                                         int32_t sample_count) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxTexture *tex;
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  D3D12_DESCRIPTOR_HEAP_DESC heap_desc;
  D3D12_CLEAR_VALUE clear_value;
  D3D12_CLEAR_VALUE *p_clear = NULL;
  D3D12_RESOURCE_STATES init_state = D3D12_RESOURCE_STATE_COMMON;
  int init_tag = TYCHO_DX12_STATE_COMMON;
  int want_rt = (flags & 1) != 0;
  int want_uav = (flags & 2) != 0;
  int want_depth = (flags & 4) != 0;
  int want_srv = (flags & 8) != 0;
  HRESULT hr;
  if (!dev || width <= 0 || height <= 0) return 0;
  if (mip_levels <= 0) mip_levels = 1;
  if (array_layers <= 0) array_layers = 1;
  if (sample_count <= 0) sample_count = 1;

  tex = (TychoDxTexture *)calloc(1, sizeof(TychoDxTexture));
  if (!tex) return 0;
  tex->width = width;
  tex->height = height;
  tex->mip_levels = mip_levels;
  tex->array_layers = array_layers;
  tex->is_cube = is_cube ? 1 : 0;
  tex->sample_count = sample_count;
  tex->owned = 1;
  tex->format = dx12_format_from_code(format_code);
  if (tex->format == DXGI_FORMAT_UNKNOWN) {
    free(tex);
    return 0;
  }
  if (dx12_format_is_depth(tex->format)) {
    want_depth = 1;
    want_rt = 0;
  }
  tex->is_depth = want_depth ? 1 : 0;
  tex->resource_format = (want_depth && sample_count == 1)
                             ? dx12_depth_typeless_format(tex->format)
                             : tex->format;

  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;

  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = (UINT64)width;
  desc.Height = (UINT)height;
  desc.DepthOrArraySize = (UINT16)array_layers;
  desc.MipLevels = (UINT16)mip_levels;
  desc.Format = tex->resource_format;
  desc.SampleDesc.Count = (UINT)sample_count;
  desc.SampleDesc.Quality = 0;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  desc.Flags = D3D12_RESOURCE_FLAG_NONE;
  if (want_rt) desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  if (want_uav) desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
  if (want_depth) {
    desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    memset(&clear_value, 0, sizeof clear_value);
    clear_value.Format = tex->format;
    clear_value.DepthStencil.Depth = 1.0f;
    clear_value.DepthStencil.Stencil = 0;
    p_clear = &clear_value;
    init_state = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    init_tag = TYCHO_DX12_STATE_DEPTH_WRITE;
  } else if (want_uav && !want_rt) {
    init_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    init_tag = TYCHO_DX12_STATE_UNORDERED_ACCESS;
  }
  tex->state = init_state;
  tex->state_tag = init_tag;

  hr = dev->device->lpVtbl->CreateCommittedResource(dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                    init_state, p_clear, &kIID_ID3D12Resource,
                                                    (void **)&tex->resource);
  set_hr(hr);
  if (FAILED(hr)) {
    dump_info_queue(dev, "CreateCommittedResource(texture_ex)");
    free(tex);
    return 0;
  }

  if (want_rt) {
    D3D12_RENDER_TARGET_VIEW_DESC rtv_desc;
    memset(&heap_desc, 0, sizeof heap_desc);
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap_desc.NumDescriptors = 1;
    hr = dev->device->lpVtbl->CreateDescriptorHeap(dev->device, &heap_desc,
                                                   &kIID_ID3D12DescriptorHeap,
                                                   (void **)&tex->rtv_heap);
    set_hr(hr);
    if (FAILED(hr)) {
      tex->resource->lpVtbl->Release(tex->resource);
      free(tex);
      return 0;
    }
    tex->rtv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(tex->rtv_heap, &tex->rtv);
    memset(&rtv_desc, 0, sizeof rtv_desc);
    rtv_desc.Format = tex->format;
    rtv_desc.ViewDimension =
        sample_count > 1 ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
    dev->device->lpVtbl->CreateRenderTargetView(dev->device, tex->resource, &rtv_desc, tex->rtv);
  }

  if (want_depth) {
    D3D12_DEPTH_STENCIL_VIEW_DESC dsv_desc;
    memset(&heap_desc, 0, sizeof heap_desc);
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    heap_desc.NumDescriptors = 1;
    hr = dev->device->lpVtbl->CreateDescriptorHeap(dev->device, &heap_desc,
                                                   &kIID_ID3D12DescriptorHeap,
                                                   (void **)&tex->dsv_heap);
    set_hr(hr);
    if (FAILED(hr)) {
      if (tex->rtv_heap) tex->rtv_heap->lpVtbl->Release(tex->rtv_heap);
      tex->resource->lpVtbl->Release(tex->resource);
      free(tex);
      return 0;
    }
    tex->dsv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(tex->dsv_heap, &tex->dsv);
    memset(&dsv_desc, 0, sizeof dsv_desc);
    dsv_desc.Format = tex->format;
    dsv_desc.ViewDimension =
        sample_count > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
    dev->device->lpVtbl->CreateDepthStencilView(dev->device, tex->resource, &dsv_desc, tex->dsv);
  }

  if (want_uav) {
    UINT slot;
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav_desc;
    D3D12_CPU_DESCRIPTOR_HANDLE handle;
    if (!srv_alloc_slot(dev, &slot)) {
      if (tex->rtv_heap) tex->rtv_heap->lpVtbl->Release(tex->rtv_heap);
      if (tex->dsv_heap) tex->dsv_heap->lpVtbl->Release(tex->dsv_heap);
      tex->resource->lpVtbl->Release(tex->resource);
      free(tex);
      return 0;
    }
    dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(dev->srv_heap, &handle);
    handle.ptr += (SIZE_T)slot * dev->srv_increment;
    memset(&uav_desc, 0, sizeof uav_desc);
    uav_desc.Format = tex->format;
    uav_desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    dev->device->lpVtbl->CreateUnorderedAccessView(dev->device, tex->resource, NULL, &uav_desc,
                                                   handle);
    tex->uav_slot = slot;
    tex->has_uav = 1;
    tex->srv_device = dev;
  }

  if (want_srv && sample_count == 1) {
    if (!texture_make_srv(dev, tex)) {
      tycho_dx12_texture_destroy((uint64_t)(uintptr_t)tex);
      return 0;
    }
  }
  return (uint64_t)(uintptr_t)tex;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_texture_create(uint64_t dev_p, int32_t width,
                                                      int32_t height, int32_t format_code) {
  // Always create both RTV and SRV so render targets can be sampled in later passes.
  return tycho_dx12_texture_create_ex(dev_p, width, height, format_code, 1 | 8, 1, 1, 0, 1);
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_depth_create(uint64_t dev_p, int32_t width,
                                                    int32_t height, int32_t format_code) {
  // Typeless resource with both DSV and SRV so depth targets can be sampled (shadow maps, SSAO).
  return tycho_dx12_texture_create_ex(dev_p, width, height, format_code, 4 | 8, 1, 1, 0, 1);
}

// Binds the depth attachment that cmd_draw passes to OMSetRenderTargets. Clearing
// and drawing then see the same DSV, so a pass cannot silently render without
// depth by forgetting a second call.
MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_depth(uint64_t cmd_p, uint64_t tex_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTexture *tex = as_texture(tex_p);
  if (!cmds) return 0;
  if (tex && !tex->is_depth) return 0;
  cmds->depth = tex;
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_clear_depth_stencil(uint64_t cmd_p, uint64_t tex_p,
                                                              int32_t clear_depth, float depth,
                                                              int32_t clear_stencil,
                                                              int32_t stencil) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTexture *tex = as_texture(tex_p);
  D3D12_CLEAR_FLAGS flags = (D3D12_CLEAR_FLAGS)0;
  if (!cmds || !tex || !tex->is_depth) return 0;
  if (tex->state != D3D12_RESOURCE_STATE_DEPTH_WRITE) {
    g_last_hr = (HRESULT)0x8000000E;
    return 0;
  }
  if (clear_depth) flags |= D3D12_CLEAR_FLAG_DEPTH;
  if (clear_stencil && tex->format == DXGI_FORMAT_D24_UNORM_S8_UINT) {
    flags |= D3D12_CLEAR_FLAG_STENCIL;
  }
  if (flags == 0) return 1;
  cmds->list->lpVtbl->ClearDepthStencilView(cmds->list, tex->dsv, flags, depth,
                                            (UINT8)(stencil & 0xFF), 0, NULL);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_clear_depth(uint64_t cmd_p, uint64_t tex_p, float depth) {
  return tycho_dx12_cmd_clear_depth_stencil(cmd_p, tex_p, 1, depth, 1, 0);
}

// ---------------------------------------------------------------------------
// Shader-visible SRV/Sampler heaps + texture upload
// ---------------------------------------------------------------------------

static int ensure_srv_heap(TychoDxDevice *dev) {
  D3D12_DESCRIPTOR_HEAP_DESC desc;
  HRESULT hr;
  if (!dev || !dev->device) return 0;
  if (dev->srv_heap) return 1;
  memset(&desc, 0, sizeof desc);
  desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  desc.NumDescriptors = TYCHO_DX12_SRV_HEAP_SIZE;
  desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  hr = dev->device->lpVtbl->CreateDescriptorHeap(dev->device, &desc,
                                                 &kIID_ID3D12DescriptorHeap,
                                                 (void **)&dev->srv_heap);
  set_hr(hr);
  if (FAILED(hr)) {
    dev->srv_heap = NULL;
    return 0;
  }
  dev->srv_increment = dev->device->lpVtbl->GetDescriptorHandleIncrementSize(
      dev->device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  dev->srv_capacity = TYCHO_DX12_TRANSIENT_SRV_BASE;
  dev->srv_used = 0;
  dev->srv_free_count = 0;
  dev->transient_srv_cursor = 0;

  desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
  desc.NumDescriptors = TYCHO_DX12_SAMPLER_HEAP_SIZE;
  desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  hr = dev->device->lpVtbl->CreateDescriptorHeap(dev->device, &desc,
                                                 &kIID_ID3D12DescriptorHeap,
                                                 (void **)&dev->sampler_heap);
  set_hr(hr);
  if (FAILED(hr)) {
    dev->sampler_heap = NULL;
    return 0;
  }
  dev->sampler_increment = dev->device->lpVtbl->GetDescriptorHandleIncrementSize(
      dev->device, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
  dev->sampler_capacity = TYCHO_DX12_SAMPLER_HEAP_SIZE;
  dev->sampler_used = 0;
  dev->sampler_free_count = 0;
  {
    D3D12_SAMPLER_DESC sd;
    D3D12_CPU_DESCRIPTOR_HANDLE handle;
    memset(&sd, 0, sizeof sd);
    sd.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sd.MipLODBias = 0.0f;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sd.MinLOD = 0.0f;
    sd.MaxLOD = D3D12_FLOAT32_MAX;
    dev->sampler_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(dev->sampler_heap, &handle);
    // Slot 0: default linear/clamp sampler
    dev->device->lpVtbl->CreateSampler(dev->device, &sd, handle);
    // Slot 1: default point/clamp sampler (for nearest blit)
    sd.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    handle.ptr += (SIZE_T)dev->sampler_increment;
    dev->device->lpVtbl->CreateSampler(dev->device, &sd, handle);
    dev->sampler_used = 2;
  }
  return 1;
}

static int srv_alloc_slot(TychoDxDevice *dev, UINT *out_slot) {
  if (!dev || !out_slot || !ensure_srv_heap(dev)) return 0;
  if (dev->srv_free_count > 0) {
    dev->srv_free_count -= 1;
    *out_slot = dev->srv_free[dev->srv_free_count];
    return 1;
  }
  if (dev->srv_used < dev->srv_capacity) {
    *out_slot = dev->srv_used++;
    return 1;
  }
  g_last_hr = (HRESULT)0x8007000E;
  return 0;
}

static void srv_free_slot(TychoDxDevice *dev, UINT slot) {
  if (!dev || slot >= TYCHO_DX12_TRANSIENT_SRV_BASE) return;
  if (dev->srv_free_count < TYCHO_DX12_SRV_HEAP_SIZE) {
    dev->srv_free[dev->srv_free_count++] = slot;
  }
}

static UINT srv_alloc_transient_slot(TychoDxDevice *dev) {
  UINT ring_size = TYCHO_DX12_SRV_HEAP_SIZE - TYCHO_DX12_TRANSIENT_SRV_BASE;
  UINT slot = TYCHO_DX12_TRANSIENT_SRV_BASE + (dev->transient_srv_cursor % ring_size);
  dev->transient_srv_cursor += 1;
  return slot;
}

static void dx12_bind_descriptor_heaps(TychoDxCommands *cmds) {
  ID3D12DescriptorHeap *heaps[2];
  UINT count = 0;
  if (!cmds || !cmds->dev || !cmds->list) return;
  if (cmds->dev->srv_heap) heaps[count++] = cmds->dev->srv_heap;
  if (cmds->dev->sampler_heap) heaps[count++] = cmds->dev->sampler_heap;
  if (count > 0) {
    cmds->list->lpVtbl->SetDescriptorHeaps(cmds->list, count, heaps);
  }
}

static void dx12_fill_texture_srv_desc(TychoDxTexture *tex,
                                       D3D12_SHADER_RESOURCE_VIEW_DESC *desc) {
  UINT mips = tex->mip_levels > 0 ? (UINT)tex->mip_levels : 1U;
  UINT layers = tex->array_layers > 0 ? (UINT)tex->array_layers : 1U;
  memset(desc, 0, sizeof *desc);
  desc->Format = tex->is_depth ? dx12_depth_srv_format(tex->format) : tex->format;
  desc->Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  if (tex->sample_count > 1) {
    desc->ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
  } else if (tex->is_cube) {
    desc->ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
    desc->TextureCube.MostDetailedMip = 0;
    desc->TextureCube.MipLevels = mips;
  } else if (layers > 1) {
    desc->ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    desc->Texture2DArray.MostDetailedMip = 0;
    desc->Texture2DArray.MipLevels = mips;
    desc->Texture2DArray.FirstArraySlice = 0;
    desc->Texture2DArray.ArraySize = layers;
  } else {
    desc->ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    desc->Texture2D.MostDetailedMip = 0;
    desc->Texture2D.MipLevels = mips;
  }
}

static int texture_make_srv(TychoDxDevice *dev, TychoDxTexture *tex) {
  D3D12_SHADER_RESOURCE_VIEW_DESC desc;
  D3D12_CPU_DESCRIPTOR_HANDLE handle;
  UINT slot;
  if (!dev || !tex || !tex->resource) return 0;
  if (tex->has_srv) return 1;
  if (!srv_alloc_slot(dev, &slot)) return 0;
  dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(dev->srv_heap, &handle);
  handle.ptr += (SIZE_T)slot * dev->srv_increment;
  dx12_fill_texture_srv_desc(tex, &desc);
  dev->device->lpVtbl->CreateShaderResourceView(dev->device, tex->resource, &desc, handle);
  tex->srv_slot = slot;
  tex->has_srv = 1;
  tex->srv_device = dev;
  return 1;
}

// Copies `pixels` (tightly packed in the texture's actual format bpp) into a
// DEFAULT-heap texture through a throwaway command list, leaving it in
// SHADER_RESOURCE with an SRV.
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_texture_create_uploaded(uint64_t dev_p, int32_t width,
                                                               int32_t height,
                                                               const uint8_t *pixels,
                                                               int32_t pixel_bytes,
                                                               int32_t format_code) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxTexture *tex;
  ID3D12Resource *staging = NULL;
  ID3D12CommandAllocator *allocator = NULL;
  ID3D12GraphicsCommandList *list = NULL;
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint;
  D3D12_TEXTURE_COPY_LOCATION src;
  D3D12_TEXTURE_COPY_LOCATION dst;
  D3D12_RESOURCE_BARRIER barrier;
  D3D12_RANGE range;
  DXGI_FORMAT fmt;
  int bpp;
  UINT pitch;
  UINT row;
  uint8_t *mapped = NULL;
  HRESULT hr;
  if (!dev || width <= 0 || height <= 0 || !pixels) return 0;
  fmt = dx12_format_from_code(format_code);
  if (fmt == DXGI_FORMAT_UNKNOWN) return 0;
  bpp = dx12_format_bpp(fmt);
  if (pixel_bytes < width * height * bpp) return 0;

  pitch = (UINT)width * (UINT)bpp;
  pitch = (pitch + (TYCHO_DX12_PITCH_ALIGNMENT - 1)) & ~(TYCHO_DX12_PITCH_ALIGNMENT - 1);

  tex = (TychoDxTexture *)calloc(1, sizeof(TychoDxTexture));
  if (!tex) return 0;
  tex->width = width;
  tex->height = height;
  tex->mip_levels = 1;
  tex->array_layers = 1;
  tex->sample_count = 1;
  tex->owned = 1;
  tex->format = fmt;
  tex->resource_format = fmt;
  tex->state = D3D12_RESOURCE_STATE_COPY_DEST;
  tex->state_tag = TYCHO_DX12_STATE_COPY_DEST;

  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;
  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = (UINT64)width;
  desc.Height = (UINT)height;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = tex->format;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  desc.Flags = D3D12_RESOURCE_FLAG_NONE;
  hr = dev->device->lpVtbl->CreateCommittedResource(
      dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
      NULL, &kIID_ID3D12Resource, (void **)&tex->resource);
  set_hr(hr);
  if (FAILED(hr)) {
    free(tex);
    return 0;
  }

  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;
  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = (UINT64)pitch * (UINT64)height;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  hr = dev->device->lpVtbl->CreateCommittedResource(
      dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
      NULL, &kIID_ID3D12Resource, (void **)&staging);
  set_hr(hr);
  if (FAILED(hr)) {
    tex->resource->lpVtbl->Release(tex->resource);
    free(tex);
    return 0;
  }
  memset(&range, 0, sizeof range);
  hr = staging->lpVtbl->Map(staging, 0, &range, (void **)&mapped);
  set_hr(hr);
  if (FAILED(hr) || !mapped) {
    staging->lpVtbl->Release(staging);
    tex->resource->lpVtbl->Release(tex->resource);
    free(tex);
    return 0;
  }
  for (row = 0; row < (UINT)height; row++) {
    memcpy(mapped + (size_t)row * pitch, pixels + (size_t)row * (size_t)width * (size_t)bpp,
           (size_t)width * (size_t)bpp);
  }
  staging->lpVtbl->Unmap(staging, 0, NULL);

  hr = dev->device->lpVtbl->CreateCommandAllocator(dev->device,
                                                   D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   &kIID_ID3D12CommandAllocator,
                                                   (void **)&allocator);
  set_hr(hr);
  if (SUCCEEDED(hr)) {
    hr = dev->device->lpVtbl->CreateCommandList(dev->device, 0,
                                                D3D12_COMMAND_LIST_TYPE_DIRECT, allocator,
                                                NULL, &kIID_ID3D12GraphicsCommandList,
                                                (void **)&list);
    set_hr(hr);
  }
  if (SUCCEEDED(hr)) {
    memset(&footprint, 0, sizeof footprint);
    footprint.Footprint.Format = tex->format;
    footprint.Footprint.Width = (UINT)width;
    footprint.Footprint.Height = (UINT)height;
    footprint.Footprint.Depth = 1;
    footprint.Footprint.RowPitch = pitch;
    memset(&src, 0, sizeof src);
    src.pResource = staging;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = footprint;
    memset(&dst, 0, sizeof dst);
    dst.pResource = tex->resource;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = 0;
    list->lpVtbl->CopyTextureRegion(list, &dst, 0, 0, 0, &src, NULL);
    memset(&barrier, 0, sizeof barrier);
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = tex->resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barrier.Transition.StateAfter = dx12_native_state(TYCHO_DX12_STATE_SHADER_RESOURCE);
    list->lpVtbl->ResourceBarrier(list, 1, &barrier);
    hr = list->lpVtbl->Close(list);
    set_hr(hr);
    if (SUCCEEDED(hr)) {
      ID3D12CommandList *lists[1] = {(ID3D12CommandList *)list};
      dev->queue->lpVtbl->ExecuteCommandLists(dev->queue, 1, lists);
      dev->fence_value += 1;
      hr = dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value);
      set_hr(hr);
      if (SUCCEEDED(hr)) {
        if (dev->fence->lpVtbl->GetCompletedValue(dev->fence) < dev->fence_value) {
          hr = dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value,
                                                       dev->fence_event);
          if (FAILED(hr) || WaitForSingleObject(dev->fence_event, 30000) != WAIT_OBJECT_0) {
            hr = E_FAIL;
          }
        }
      }
      tex->state = dx12_native_state(TYCHO_DX12_STATE_SHADER_RESOURCE);
      tex->state_tag = TYCHO_DX12_STATE_SHADER_RESOURCE;
    }
  }
  if (list) list->lpVtbl->Release(list);
  if (allocator) allocator->lpVtbl->Release(allocator);
  staging->lpVtbl->Release(staging);
  if (FAILED(hr) || !texture_make_srv(dev, tex)) {
    tex->resource->lpVtbl->Release(tex->resource);
    free(tex);
    return 0;
  }
  return (uint64_t)(uintptr_t)tex;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_texture_upload_subregion(
    uint64_t dev_p, uint64_t tex_p, int32_t x, int32_t y, int32_t w, int32_t h,
    const uint8_t *pixels, int32_t pixel_bytes, int32_t layer, int32_t mip) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxTexture *tex = as_texture(tex_p);
  ID3D12Resource *staging = NULL;
  ID3D12CommandAllocator *allocator = NULL;
  ID3D12GraphicsCommandList *list = NULL;
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  D3D12_TEXTURE_COPY_LOCATION src, dst;
  D3D12_RANGE range;
  uint8_t *mapped = NULL;
  int bpp, mips;
  UINT pitch, row;
  HRESULT hr;
  if (!dev || !tex || !tex->resource || !pixels || w <= 0 || h <= 0 || x < 0 || y < 0 ||
      layer < 0 || mip < 0) {
    return 0;
  }
  bpp = dx12_format_bpp(tex->format);
  if (pixel_bytes < w * h * bpp) return 0;
  mips = tex->mip_levels > 0 ? tex->mip_levels : 1;
  pitch = (UINT)w * (UINT)bpp;
  pitch = (pitch + (TYCHO_DX12_PITCH_ALIGNMENT - 1)) & ~(TYCHO_DX12_PITCH_ALIGNMENT - 1);

  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;
  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = (UINT64)pitch * (UINT64)h;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  hr = dev->device->lpVtbl->CreateCommittedResource(dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                    D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
                                                    &kIID_ID3D12Resource, (void **)&staging);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  memset(&range, 0, sizeof range);
  hr = staging->lpVtbl->Map(staging, 0, &range, (void **)&mapped);
  set_hr(hr);
  if (FAILED(hr) || !mapped) {
    staging->lpVtbl->Release(staging);
    return 0;
  }
  for (row = 0; row < (UINT)h; row++) {
    memcpy(mapped + (size_t)row * pitch, pixels + (size_t)row * (size_t)w * (size_t)bpp,
           (size_t)w * (size_t)bpp);
  }
  staging->lpVtbl->Unmap(staging, 0, NULL);

  hr = dev->device->lpVtbl->CreateCommandAllocator(dev->device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   &kIID_ID3D12CommandAllocator,
                                                   (void **)&allocator);
  set_hr(hr);
  if (SUCCEEDED(hr)) {
    hr = dev->device->lpVtbl->CreateCommandList(dev->device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                allocator, NULL, &kIID_ID3D12GraphicsCommandList,
                                                (void **)&list);
    set_hr(hr);
  }
  if (SUCCEEDED(hr)) {
    texture_transition(tex, TYCHO_DX12_STATE_COPY_DEST, list);
    memset(&src, 0, sizeof src);
    src.pResource = staging;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Footprint.Format = tex->format;
    src.PlacedFootprint.Footprint.Width = (UINT)w;
    src.PlacedFootprint.Footprint.Height = (UINT)h;
    src.PlacedFootprint.Footprint.Depth = 1;
    src.PlacedFootprint.Footprint.RowPitch = pitch;
    memset(&dst, 0, sizeof dst);
    dst.pResource = tex->resource;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = (UINT)(mip + layer * mips);
    list->lpVtbl->CopyTextureRegion(list, &dst, (UINT)x, (UINT)y, 0, &src, NULL);
    texture_transition(tex, TYCHO_DX12_STATE_SHADER_RESOURCE, list);
    hr = list->lpVtbl->Close(list);
    set_hr(hr);
    if (SUCCEEDED(hr)) {
      ID3D12CommandList *lists[1] = {(ID3D12CommandList *)list};
      dev->queue->lpVtbl->ExecuteCommandLists(dev->queue, 1, lists);
      dev->fence_value += 1;
      hr = dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value);
      set_hr(hr);
      if (SUCCEEDED(hr) && dev->fence->lpVtbl->GetCompletedValue(dev->fence) < dev->fence_value) {
        hr = dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value,
                                                     dev->fence_event);
        if (FAILED(hr) || WaitForSingleObject(dev->fence_event, 30000) != WAIT_OBJECT_0) {
          hr = E_FAIL;
        }
      }
    }
  }
  if (list) list->lpVtbl->Release(list);
  if (allocator) allocator->lpVtbl->Release(allocator);
  staging->lpVtbl->Release(staging);
  return SUCCEEDED(hr) ? 1 : 0;
}

// Binds a texture's SRV through the descriptor table at `root_index` and its
// sampler at `sampler_root` (when sampler_root >= 0).
MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_texture(uint64_t cmd_p, int32_t root_index,
                                                      int32_t sampler_root, uint64_t tex_p,
                                                      uint64_t sampler_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTexture *tex = as_texture(tex_p);
  TychoDxSampler *sampler = as_sampler(sampler_p);
  UINT sampler_slot = sampler ? sampler->slot : 0;
  ID3D12DescriptorHeap *heaps[2];
  D3D12_GPU_DESCRIPTOR_HANDLE gpu;
  D3D12_GPU_DESCRIPTOR_HANDLE sampler_gpu;
  if (!cmds || !cmds->dev || !tex || root_index < 0) return 0;
  if (!tex->has_srv && !texture_make_srv(cmds->dev, tex)) return 0;
  if (!cmds->dev->sampler_heap) return 0;
  texture_transition(tex, tex->is_depth ? TYCHO_DX12_STATE_DEPTH_READ
                                        : TYCHO_DX12_STATE_SHADER_RESOURCE,
                     cmds->list);
  heaps[0] = cmds->dev->srv_heap;
  heaps[1] = cmds->dev->sampler_heap;
  cmds->list->lpVtbl->SetDescriptorHeaps(cmds->list, 2, heaps);
  cmds->dev->srv_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &gpu);
  gpu.ptr += (SIZE_T)tex->srv_slot * cmds->dev->srv_increment;
  cmds->list->lpVtbl->SetGraphicsRootDescriptorTable(cmds->list, (UINT)root_index, gpu);
  if (sampler_root >= 0) {
    cmds->dev->sampler_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->sampler_heap,
                                                                       &sampler_gpu);
    sampler_gpu.ptr += (SIZE_T)sampler_slot * cmds->dev->sampler_increment;
    cmds->list->lpVtbl->SetGraphicsRootDescriptorTable(cmds->list, (UINT)sampler_root,
                                                      sampler_gpu);
  }
  return 1;
}

MOONBIT_FFI_EXPORT void tycho_dx12_texture_destroy(uint64_t p) {
  TychoDxTexture *tex = as_texture(p);
  if (!tex) return;
  if (tex->has_srv && tex->srv_device) {
    srv_free_slot(tex->srv_device, tex->srv_slot);
  }
  if (tex->has_uav && tex->srv_device) {
    srv_free_slot(tex->srv_device, tex->uav_slot);
  }
  if (tex->owned) {
    if (tex->rtv_heap) tex->rtv_heap->lpVtbl->Release(tex->rtv_heap);
    if (tex->dsv_heap) tex->dsv_heap->lpVtbl->Release(tex->dsv_heap);
    if (tex->resource) tex->resource->lpVtbl->Release(tex->resource);
  }
  free(tex);
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_readback_create_ex(uint64_t dev_p, int32_t width,
                                                          int32_t height, int32_t bpp) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxReadback *rb;
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  UINT64 bytes;
  UINT pitch;
  HRESULT hr;
  if (!dev || width <= 0 || height <= 0 || bpp <= 0) return 0;

  rb = (TychoDxReadback *)calloc(1, sizeof(TychoDxReadback));
  if (!rb) return 0;
  rb->width = width;
  rb->height = height;
  rb->bpp = bpp;
  pitch = (UINT)width * (UINT)bpp;
  pitch = (pitch + (TYCHO_DX12_PITCH_ALIGNMENT - 1)) & ~(TYCHO_DX12_PITCH_ALIGNMENT - 1);
  rb->row_pitch = pitch;
  bytes = (UINT64)pitch * (UINT64)height;

  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_READBACK;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;

  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = bytes;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  desc.Flags = D3D12_RESOURCE_FLAG_NONE;

  hr = dev->device->lpVtbl->CreateCommittedResource(dev->device, &heap,
                                                    D3D12_HEAP_FLAG_NONE, &desc,
                                                    D3D12_RESOURCE_STATE_COPY_DEST, NULL,
                                                    &kIID_ID3D12Resource,
                                                    (void **)&rb->resource);
  set_hr(hr);
  if (FAILED(hr)) {
    free(rb);
    return 0;
  }
  return (uint64_t)(uintptr_t)rb;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_readback_create(uint64_t dev_p, int32_t width,
                                                       int32_t height) {
  return tycho_dx12_readback_create_ex(dev_p, width, height, TYCHO_DX12_RT_FORMAT_PIXEL_BYTES);
}

MOONBIT_FFI_EXPORT void tycho_dx12_readback_destroy(uint64_t p) {
  TychoDxReadback *rb = as_readback(p);
  if (!rb) return;
  if (rb->resource) rb->resource->lpVtbl->Release(rb->resource);
  free(rb);
}

// Copies the readback buffer into tightly packed moonbit Bytes, dropping the
// 256-byte row pitch padding according to the readback's actual bpp.
MOONBIT_FFI_EXPORT moonbit_bytes_t tycho_dx12_readback_bytes(uint64_t p) {
  TychoDxReadback *rb = as_readback(p);
  uint32_t row_bytes;
  uint32_t total;
  moonbit_bytes_t out;
  void *mapped = NULL;
  D3D12_RANGE range;
  int y;
  int bpp;
  if (!rb) return moonbit_make_bytes(0, 0);
  bpp = rb->bpp > 0 ? rb->bpp : TYCHO_DX12_RT_FORMAT_PIXEL_BYTES;
  row_bytes = (uint32_t)rb->width * (uint32_t)bpp;
  total = row_bytes * (uint32_t)rb->height;
  out = moonbit_make_bytes(total, 0);
  if (!out) return out;
  memset(&range, 0, sizeof range);
  range.Begin = 0;
  range.End = (SIZE_T)rb->row_pitch * (SIZE_T)rb->height;
  if (FAILED(rb->resource->lpVtbl->Map(rb->resource, 0, &range, &mapped)) || !mapped) {
    return moonbit_make_bytes(0, 0);
  }
  for (y = 0; y < rb->height; y++) {
    memcpy(out + (size_t)y * row_bytes,
           (const uint8_t *)mapped + (size_t)y * rb->row_pitch, row_bytes);
  }
  memset(&range, 0, sizeof range);
  range.Begin = 0;
  range.End = 0;
  rb->resource->lpVtbl->Unmap(rb->resource, 0, &range);
  return out;
}

// ---------------------------------------------------------------------------
// Samplers (slots in the device sampler heap)
// ---------------------------------------------------------------------------

// `filter`: 0 = point, 1 = linear, 2 = anisotropic.
// `address`: 0 = wrap, 1 = mirror, 2 = clamp, 3 = border, 4 = mirror-once.
static D3D12_FILTER dx12_filter(int32_t filter) {
  switch (filter) {
    case 0:
      return D3D12_FILTER_MIN_MAG_MIP_POINT;
    case 2:
      return D3D12_FILTER_ANISOTROPIC;
    default:
      return D3D12_FILTER_MIN_MAG_MIP_LINEAR;
  }
}

static D3D12_TEXTURE_ADDRESS_MODE dx12_address(int32_t address) {
  switch (address) {
    case 0:
      return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    case 1:
      return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    case 3:
      return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    case 4:
      return D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE;
    default:
      return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  }
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_sampler_create_ex(
    uint64_t dev_p, int32_t mag, int32_t min_f, int32_t mip, int32_t address,
    int32_t border_color, float anisotropy, float min_lod, float max_lod,
    float mip_lod_bias, int32_t compare_op) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxSampler *sampler;
  D3D12_SAMPLER_DESC desc;
  D3D12_CPU_DESCRIPTOR_HANDLE handle;
  UINT slot;
  if (!dev) return 0;
  if (!ensure_srv_heap(dev)) return 0;
  if (dev->sampler_free_count > 0) {
    dev->sampler_free_count -= 1;
    slot = dev->sampler_free[dev->sampler_free_count];
  } else if (dev->sampler_used < dev->sampler_capacity) {
    slot = dev->sampler_used++;
  } else {
    g_last_hr = (HRESULT)0x8007000E;
    return 0;
  }

  sampler = (TychoDxSampler *)calloc(1, sizeof(TychoDxSampler));
  if (!sampler) {
    dev->sampler_free[dev->sampler_free_count++] = slot;
    return 0;
  }
  sampler->slot = slot;
  sampler->dev = dev;

  memset(&desc, 0, sizeof desc);
  if (compare_op >= 0) {
    if (anisotropy > 1.0f) {
      desc.Filter = D3D12_FILTER_COMPARISON_ANISOTROPIC;
    } else {
      desc.Filter = D3D12_ENCODE_BASIC_FILTER(
          min_f ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
          mag ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
          mip ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
          D3D12_FILTER_REDUCTION_TYPE_COMPARISON);
    }
    desc.ComparisonFunc = dx12_compare_func(compare_op);
  } else {
    if (anisotropy > 1.0f) {
      desc.Filter = D3D12_FILTER_ANISOTROPIC;
    } else {
      desc.Filter = D3D12_ENCODE_BASIC_FILTER(
          min_f ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
          mag ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
          mip ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT,
          D3D12_FILTER_REDUCTION_TYPE_STANDARD);
    }
    desc.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
  }
  desc.AddressU = dx12_address(address);
  desc.AddressV = dx12_address(address);
  desc.AddressW = dx12_address(address);
  if (border_color == 1) {
    desc.BorderColor[3] = 1.0f;  // OpaqueBlack
  } else if (border_color == 2) {
    desc.BorderColor[0] = 1.0f;
    desc.BorderColor[1] = 1.0f;
    desc.BorderColor[2] = 1.0f;
    desc.BorderColor[3] = 1.0f;  // OpaqueWhite
  }
  desc.MipLODBias = mip_lod_bias;
  desc.MaxAnisotropy = anisotropy < 1.0f ? 1U : (UINT)anisotropy;
  desc.MinLOD = min_lod;
  desc.MaxLOD = max_lod;
  sampler->desc = desc;
  dev->sampler_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(dev->sampler_heap, &handle);
  handle.ptr += (SIZE_T)slot * dev->sampler_increment;
  dev->device->lpVtbl->CreateSampler(dev->device, &desc, handle);
  return (uint64_t)(uintptr_t)sampler;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_sampler_create(uint64_t dev_p, int32_t filter,
                                                      int32_t address, float anisotropy,
                                                      float min_lod, float max_lod,
                                                      float mip_lod_bias) {
  int lin = filter == 0 ? 0 : 1;
  float aniso = filter == 2 ? (anisotropy > 1.0f ? anisotropy : 16.0f) : anisotropy;
  return tycho_dx12_sampler_create_ex(dev_p, lin, lin, lin, address, 0, aniso, min_lod, max_lod,
                                      mip_lod_bias, -1);
}

MOONBIT_FFI_EXPORT void tycho_dx12_sampler_destroy(uint64_t p) {
  TychoDxSampler *sampler = as_sampler(p);
  if (!sampler) return;
  if (sampler->dev && sampler->dev->sampler_free_count < TYCHO_DX12_SAMPLER_HEAP_SIZE) {
    sampler->dev->sampler_free[sampler->dev->sampler_free_count] = sampler->slot;
    sampler->dev->sampler_free_count += 1;
  }
  free(sampler);
}

static ID3D12CommandSignature *ensure_indirect_signature(TychoDxDevice *dev, int32_t kind);

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_root_constants_bytes(uint64_t cmd_p, int32_t index,
                                                                   const void *data,
                                                                   int32_t words) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0 || !data || words <= 0) return 0;
  cmds->list->lpVtbl->SetGraphicsRoot32BitConstants(cmds->list, (UINT)index, (UINT)words, data, 0);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_root_constants_bytes_offset(
    uint64_t cmd_p, int32_t index, const void *data, int32_t words, int32_t word_offset) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0 || !data || words <= 0 || word_offset < 0) return 0;
  cmds->list->lpVtbl->SetGraphicsRoot32BitConstants(cmds->list, (UINT)index, (UINT)words, data,
                                                    (UINT)word_offset);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_root_constants_bytes(
    uint64_t cmd_p, int32_t index, const void *data, int32_t words) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0 || !data || words <= 0) return 0;
  cmds->list->lpVtbl->SetComputeRoot32BitConstants(cmds->list, (UINT)index, (UINT)words, data, 0);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_root_constants_bytes_offset(
    uint64_t cmd_p, int32_t index, const void *data, int32_t words, int32_t word_offset) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0 || !data || words <= 0 || word_offset < 0) return 0;
  cmds->list->lpVtbl->SetComputeRoot32BitConstants(cmds->list, (UINT)index, (UINT)words, data,
                                                   (UINT)word_offset);
  return 1;
}

// Storage buffers live in the DEFAULT heap, so reading one needs a GPU copy into
// a READBACK staging buffer through a one-shot list (same shape as the texture
// upload path).
MOONBIT_FFI_EXPORT int32_t tycho_dx12_buffer_download(uint64_t dev_p, uint64_t buf_p,
                                                      uint8_t *dst, int32_t size) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxBuffer *buf = as_buffer(buf_p);
  ID3D12Resource *staging = NULL;
  ID3D12CommandAllocator *allocator = NULL;
  ID3D12GraphicsCommandList *list = NULL;
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  D3D12_RANGE range;
  void *mapped = NULL;
  HRESULT hr;
  if (!dev || !buf || !buf->resource || !dst || size <= 0 || size > buf->size) return 0;
  if (buf->mapped) {
    memcpy(dst, buf->mapped, (size_t)size);
    return 1;
  }

  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_READBACK;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;
  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = (UINT64)size;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  hr = dev->device->lpVtbl->CreateCommittedResource(
      dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, NULL,
      &kIID_ID3D12Resource, (void **)&staging);
  set_hr(hr);
  if (FAILED(hr)) return 0;

  hr = dev->device->lpVtbl->CreateCommandAllocator(dev->device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   &kIID_ID3D12CommandAllocator,
                                                   (void **)&allocator);
  set_hr(hr);
  if (SUCCEEDED(hr)) {
    hr = dev->device->lpVtbl->CreateCommandList(dev->device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                allocator, NULL,
                                                &kIID_ID3D12GraphicsCommandList, (void **)&list);
    set_hr(hr);
  }
  if (SUCCEEDED(hr)) {
    // Buffers live in one implicit state for UAV access, so the copy needs no
    // barrier (the staging resource stays COPY_DEST for its lifetime).
    list->lpVtbl->CopyBufferRegion(list, staging, 0, buf->resource, 0, (UINT64)size);
    hr = list->lpVtbl->Close(list);
    set_hr(hr);
  }
  if (SUCCEEDED(hr)) {
    ID3D12CommandList *lists[1] = {(ID3D12CommandList *)list};
    dev->queue->lpVtbl->ExecuteCommandLists(dev->queue, 1, lists);
    dev->fence_value += 1;
    hr = dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value);
    set_hr(hr);
    if (SUCCEEDED(hr) && dev->fence->lpVtbl->GetCompletedValue(dev->fence) < dev->fence_value) {
      hr = dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value,
                                                   dev->fence_event);
      if (FAILED(hr) || WaitForSingleObject(dev->fence_event, 30000) != WAIT_OBJECT_0) {
        hr = E_FAIL;
      }
    }
  }
  if (SUCCEEDED(hr)) {
    hr = staging->lpVtbl->Map(staging, 0, NULL, &mapped);
    set_hr(hr);
    if (SUCCEEDED(hr) && mapped) {
      memcpy(dst, mapped, (size_t)size);
      memset(&range, 0, sizeof range);
      staging->lpVtbl->Unmap(staging, 0, &range);
    }
  }
  if (list) list->lpVtbl->Release(list);
  if (allocator) allocator->lpVtbl->Release(allocator);
  staging->lpVtbl->Release(staging);
  return SUCCEEDED(hr) ? 1 : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_root_constants(uint64_t cmd_p, int32_t index,
                                                             const uint32_t *data, int32_t count) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0 || !data || count <= 0) return 0;
  cmds->list->lpVtbl->SetGraphicsRoot32BitConstants(cmds->list, (UINT)index, (UINT)count, data, 0);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_root_constants_offset(uint64_t cmd_p, int32_t index,
                                                                    const uint32_t *data,
                                                                    int32_t count,
                                                                    int32_t word_offset) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0 || !data || count <= 0 || word_offset < 0) return 0;
  cmds->list->lpVtbl->SetGraphicsRoot32BitConstants(cmds->list, (UINT)index, (UINT)count, data,
                                                    (UINT)word_offset);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_root_constants(uint64_t cmd_p,
                                                                     int32_t index,
                                                                     const uint32_t *data,
                                                                     int32_t count) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0 || !data || count <= 0) return 0;
  cmds->list->lpVtbl->SetComputeRoot32BitConstants(cmds->list, (UINT)index, (UINT)count, data, 0);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_root_constants_offset(
    uint64_t cmd_p, int32_t index, const uint32_t *data, int32_t count, int32_t word_offset) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || index < 0 || !data || count <= 0 || word_offset < 0) return 0;
  cmds->list->lpVtbl->SetComputeRoot32BitConstants(cmds->list, (UINT)index, (UINT)count, data,
                                                   (UINT)word_offset);
  return 1;
}

// ---------------------------------------------------------------------------
// Mesh-shader pipelines
// ---------------------------------------------------------------------------

// A stream-descriptor subobject: the type tag followed by its payload, with every
// subobject 8-byte aligned — exactly the layout D3D12 documents for
// D3D12_PIPELINE_STATE_STREAM_DESC (the runtime advances by each type's size).
#define TYCHO_DX12_SUBOBJECT(name, payload) \
  typedef struct __declspec(align(8)) {     \
    D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type; \
    payload value;                            \
  } name

TYCHO_DX12_SUBOBJECT(TychoSubRootSig, ID3D12RootSignature *);
TYCHO_DX12_SUBOBJECT(TychoSubShader, D3D12_SHADER_BYTECODE);
TYCHO_DX12_SUBOBJECT(TychoSubBlend, D3D12_BLEND_DESC);
TYCHO_DX12_SUBOBJECT(TychoSubRasterizer, D3D12_RASTERIZER_DESC);
TYCHO_DX12_SUBOBJECT(TychoSubDepthStencil, D3D12_DEPTH_STENCIL_DESC);
// `D3D12_RT_FORMAT_ARRAY` is only declared behind a newer SDK version guard in
// some toolchains, so the identical layout is spelled out here.
typedef struct {
  // Order matters: D3D12_RT_FORMAT_ARRAY puts the formats before the count.
  DXGI_FORMAT RTFormats[D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT];
  UINT NumRenderTargets;
} TychoRtvFormats;
TYCHO_DX12_SUBOBJECT(TychoSubRtvFormats, TychoRtvFormats);
TYCHO_DX12_SUBOBJECT(TychoSubSampleDesc, DXGI_SAMPLE_DESC);
TYCHO_DX12_SUBOBJECT(TychoSubNodeMask, UINT);
TYCHO_DX12_SUBOBJECT(TychoSubFlags, D3D12_PIPELINE_STATE_FLAGS);

typedef struct {
  TychoSubRootSig root_signature;
  TychoSubShader mesh_shader;
  TychoSubShader pixel_shader;
  TychoSubBlend blend;
  TychoSubRasterizer rasterizer;
  TychoSubDepthStencil depth_stencil;
  TychoSubRtvFormats rtv_formats;
  TychoSubSampleDesc sample_desc;
  TychoSubNodeMask node_mask;
  TychoSubFlags flags;
} TychoDxMeshPipelineStream;

// Mesh pipelines carry no input layout: the mesh shader produces the vertices.
// The root signature is empty for now, so a mesh shader can only use what it
// generates itself (see the M2e note in docs/original-design/03-dx12.md).
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_mesh_pipeline_create(
    uint64_t dev_p, const uint8_t *ms, int32_t ms_len, const uint8_t *ps, int32_t ps_len,
    int32_t color_format, int32_t depth_enable, int32_t depth_write, int32_t flip_y) {
  TychoDxDevice *dev = as_device(dev_p);
  ID3D12Device2 *device2;
  TychoDxPipeline *pipe;
  TychoDxMeshPipelineStream stream;
  D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs_desc;
  D3D12_PIPELINE_STATE_STREAM_DESC stream_desc;
  ID3DBlob *rs_blob = NULL;
  ID3DBlob *rs_err = NULL;
  DXGI_FORMAT rtv_format;
  HRESULT hr;
  if (!dev || !ms || !ps || ms_len <= 0 || ps_len <= 0) return 0;
  device2 = ensure_device2(dev);
  if (!device2) {
    fprintf(stderr, "[tycho-dx12] ID3D12Device2 is unavailable; mesh pipelines need it\n");
    return 0;
  }
  rtv_format = dx12_format_from_code(color_format);
  if (rtv_format == DXGI_FORMAT_UNKNOWN) {
    fprintf(stderr, "[tycho-dx12] mesh: bad colour format code %d\n", color_format);
    return 0;
  }

  pipe = (TychoDxPipeline *)calloc(1, sizeof(TychoDxPipeline));
  if (!pipe) return 0;

  // An empty root signature: mesh shaders here consume no external resources.
  memset(&rs_desc, 0, sizeof rs_desc);
  rs_desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
  rs_desc.Desc_1_0.NumParameters = 0;
  rs_desc.Desc_1_0.pParameters = NULL;
  rs_desc.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
  hr = g_serialize_rs(&rs_desc, &rs_blob, &rs_err);
  set_hr(hr);
  if (FAILED(hr) || !rs_blob) {
    fprintf(stderr, "[tycho-dx12] mesh: SerializeRootSignature failed: 0x%08lX\n",
            (unsigned long)hr);
    if (rs_err) rs_err->lpVtbl->Release(rs_err);
    free(pipe);
    return 0;
  }
  hr = dev->device->lpVtbl->CreateRootSignature(
      dev->device, 0, rs_blob->lpVtbl->GetBufferPointer(rs_blob),
      rs_blob->lpVtbl->GetBufferSize(rs_blob), &kIID_ID3D12RootSignature,
      (void **)&pipe->root_signature);
  set_hr(hr);
  rs_blob->lpVtbl->Release(rs_blob);
  if (rs_err) rs_err->lpVtbl->Release(rs_err);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] mesh: CreateRootSignature failed: 0x%08lX\n",
            (unsigned long)hr);
    free(pipe);
    return 0;
  }

  memset(&stream, 0, sizeof stream);
  stream.root_signature.type =
      D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
  stream.root_signature.value = pipe->root_signature;
  stream.mesh_shader.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS;
  stream.mesh_shader.value.pShaderBytecode = ms;
  stream.mesh_shader.value.BytecodeLength = (SIZE_T)ms_len;
  stream.pixel_shader.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
  stream.pixel_shader.value.pShaderBytecode = ps;
  stream.pixel_shader.value.BytecodeLength = (SIZE_T)ps_len;

  stream.blend.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
  stream.blend.value.AlphaToCoverageEnable = FALSE;
  stream.blend.value.IndependentBlendEnable = FALSE;
  stream.blend.value.RenderTarget[0].BlendEnable = FALSE;
  stream.blend.value.RenderTarget[0].LogicOpEnable = FALSE;
  stream.blend.value.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
  stream.blend.value.RenderTarget[0].DestBlend = D3D12_BLEND_ZERO;
  stream.blend.value.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
  stream.blend.value.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
  stream.blend.value.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
  stream.blend.value.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
  stream.blend.value.RenderTarget[0].LogicOp = D3D12_LOGIC_OP_NOOP;
  stream.blend.value.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

  stream.rasterizer.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
  stream.rasterizer.value.FillMode = D3D12_FILL_MODE_SOLID;
  stream.rasterizer.value.CullMode = D3D12_CULL_MODE_NONE;
  // A flipped viewport mirrors the image, which reverses winding (see the
  // graphics path for the same reasoning).
  stream.rasterizer.value.FrontCounterClockwise = flip_y ? TRUE : FALSE;
  stream.rasterizer.value.DepthBias = 0;
  stream.rasterizer.value.DepthBiasClamp = 0.0f;
  stream.rasterizer.value.SlopeScaledDepthBias = 0.0f;
  stream.rasterizer.value.DepthClipEnable = TRUE;
  stream.rasterizer.value.MultisampleEnable = FALSE;
  stream.rasterizer.value.AntialiasedLineEnable = FALSE;
  stream.rasterizer.value.ForcedSampleCount = 0;
  stream.rasterizer.value.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

  stream.depth_stencil.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL;
  stream.depth_stencil.value.DepthEnable = depth_enable ? TRUE : FALSE;
  stream.depth_stencil.value.DepthWriteMask =
      depth_write ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
  stream.depth_stencil.value.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
  stream.depth_stencil.value.StencilEnable = FALSE;
  stream.depth_stencil.value.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
  stream.depth_stencil.value.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
  stream.depth_stencil.value.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
  stream.depth_stencil.value.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
  stream.depth_stencil.value.FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
  stream.depth_stencil.value.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
  stream.depth_stencil.value.BackFace = stream.depth_stencil.value.FrontFace;

  stream.rtv_formats.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
  stream.rtv_formats.value.NumRenderTargets = 1;
  stream.rtv_formats.value.RTFormats[0] = rtv_format;

  stream.sample_desc.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
  stream.sample_desc.value.Count = 1;
  stream.sample_desc.value.Quality = 0;

  stream.node_mask.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK;
  stream.node_mask.value = 1;

  stream.flags.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS;
  stream.flags.value = D3D12_PIPELINE_STATE_FLAG_NONE;

  memset(&stream_desc, 0, sizeof stream_desc);
  stream_desc.SizeInBytes = sizeof stream;
  stream_desc.pPipelineStateSubobjectStream = &stream;
  hr = device2->lpVtbl->CreatePipelineState(device2, &stream_desc,
                                            &kIID_ID3D12PipelineState,
                                            (void **)&pipe->pso);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] CreatePipelineState(mesh) failed: 0x%08lX\n",
            (unsigned long)hr);
    dump_info_queue(dev, "CreatePipelineState(mesh)");
    pipe->root_signature->lpVtbl->Release(pipe->root_signature);
    free(pipe);
    return 0;
  }
  return (uint64_t)(uintptr_t)pipe;
}

// DispatchMesh lives on ID3D12GraphicsCommandList6; the list is queried once and
// cached on the command state.
MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_dispatch_mesh(uint64_t cmd_p, uint64_t tex_p,
                                                        int32_t x, int32_t y, int32_t z,
                                                        int32_t flip_y) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  ID3D12GraphicsCommandList6 *list6 = NULL;
  HRESULT hr;
  if (!cmds || x < 0 || y < 0 || z < 0) return 0;
  if (!dx12_prepare_draw(cmds, as_texture(tex_p), flip_y)) return 0;
  hr = cmds->list->lpVtbl->QueryInterface(cmds->list, &kIID_ID3D12GraphicsCommandList6,
                                          (void **)&list6);
  if (FAILED(hr) || !list6) {
    fprintf(stderr, "[tycho-dx12] ID3D12GraphicsCommandList6 is unavailable; mesh shaders need it\n");
    return 0;
  }
  list6->lpVtbl->DispatchMesh(list6, (UINT)x, (UINT)y, (UINT)z);
  list6->lpVtbl->Release(list6);
  return 1;
}

// ---------------------------------------------------------------------------
// Storage (UAV) buffers and plain copies
// ---------------------------------------------------------------------------

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_storage_buffer_create(uint64_t dev_p, int32_t size) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxBuffer *buf;
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
  D3D12_SHADER_RESOURCE_VIEW_DESC srv;
  D3D12_CPU_DESCRIPTOR_HANDLE handle;
  UINT uav_slot = 0, srv_slot = 0;
  UINT64 aligned_width;
  UINT num_words;
  HRESULT hr;
  if (!dev || size <= 0) return 0;
  if (!ensure_srv_heap(dev)) return 0;

  buf = (TychoDxBuffer *)calloc(1, sizeof(TychoDxBuffer));
  if (!buf) return 0;
  buf->size = size;
  buf->heap_type = 1;
  buf->state = D3D12_RESOURCE_STATE_COMMON;
  aligned_width = (UINT64)((size + 3) & ~3);
  if (aligned_width < 4) aligned_width = 4;
  num_words = (UINT)(aligned_width / 4);

  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;
  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = aligned_width;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
  hr = dev->device->lpVtbl->CreateCommittedResource(
      dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON,
      NULL, &kIID_ID3D12Resource, (void **)&buf->resource);
  set_hr(hr);
  if (FAILED(hr)) {
    free(buf);
    return 0;
  }

  if (!srv_alloc_slot(dev, &uav_slot)) {
    buf->resource->lpVtbl->Release(buf->resource);
    free(buf);
    return 0;
  }
  if (!srv_alloc_slot(dev, &srv_slot)) {
    srv_free_slot(dev, uav_slot);
    buf->resource->lpVtbl->Release(buf->resource);
    free(buf);
    return 0;
  }

  dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(dev->srv_heap, &handle);
  {
    D3D12_CPU_DESCRIPTOR_HANDLE uh = handle;
    uh.ptr += (SIZE_T)uav_slot * dev->srv_increment;
    memset(&uav, 0, sizeof uav);
    // Raw buffer view (`RWByteAddressBuffer`): R32_TYPELESS plus the RAW flag.
    uav.Format = DXGI_FORMAT_R32_TYPELESS;
    uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    uav.Buffer.NumElements = num_words;
    uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    dev->device->lpVtbl->CreateUnorderedAccessView(dev->device, buf->resource, NULL, &uav, uh);
  }
  {
    D3D12_CPU_DESCRIPTOR_HANDLE sh = handle;
    sh.ptr += (SIZE_T)srv_slot * dev->srv_increment;
    memset(&srv, 0, sizeof srv);
    srv.Format = DXGI_FORMAT_R32_TYPELESS;
    srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Buffer.NumElements = num_words;
    srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
    dev->device->lpVtbl->CreateShaderResourceView(dev->device, buf->resource, &srv, sh);
  }
  buf->uav_slot = uav_slot;
  buf->has_uav = 1;
  buf->srv_slot = srv_slot;
  buf->has_srv = 1;
  buf->uav_device = dev;
  return (uint64_t)(uintptr_t)buf;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_buffer_uav_ex(uint64_t cmd_p, int32_t root_index,
                                                            uint64_t buf_p, int32_t offset,
                                                            int32_t size) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxBuffer *buf = as_buffer(buf_p);
  D3D12_GPU_DESCRIPTOR_HANDLE gpu;
  UINT slot;
  if (!cmds || !cmds->dev || !buf || !buf->has_uav || root_index < 0 || offset < 0) return 0;
  if (offset > buf->size) return 0;
  dx12_buffer_transition(cmds, buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  if (offset == 0 && (size <= 0 || size >= buf->size)) {
    slot = buf->uav_slot;
  } else {
    int32_t eff_size = (size <= 0 || offset + size > buf->size) ? (buf->size - offset) : size;
    UINT first_word = (UINT)(offset / 4);
    UINT num_words = (UINT)((eff_size + 3) / 4);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu;
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
    if (num_words == 0) num_words = 1;
    slot = srv_alloc_transient_slot(cmds->dev);
    cmds->dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &cpu);
    cpu.ptr += (SIZE_T)slot * cmds->dev->srv_increment;
    memset(&uav, 0, sizeof uav);
    uav.Format = DXGI_FORMAT_R32_TYPELESS;
    uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    uav.Buffer.FirstElement = first_word;
    uav.Buffer.NumElements = num_words;
    uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    cmds->dev->device->lpVtbl->CreateUnorderedAccessView(cmds->dev->device, buf->resource, NULL,
                                                         &uav, cpu);
  }
  dx12_bind_descriptor_heaps(cmds);
  cmds->dev->srv_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &gpu);
  gpu.ptr += (SIZE_T)slot * cmds->dev->srv_increment;
  cmds->list->lpVtbl->SetComputeRootDescriptorTable(cmds->list, (UINT)root_index, gpu);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_buffer_uav(uint64_t cmd_p, int32_t root_index,
                                                         uint64_t buf_p) {
  return tycho_dx12_cmd_set_buffer_uav_ex(cmd_p, root_index, buf_p, 0, 0);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_buffer_srv(uint64_t cmd_p, int32_t root_index,
                                                         uint64_t buf_p, int32_t offset,
                                                         int32_t size, int32_t compute) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxBuffer *buf = as_buffer(buf_p);
  D3D12_GPU_DESCRIPTOR_HANDLE gpu;
  UINT slot;
  if (!cmds || !cmds->dev || !buf || !buf->resource || root_index < 0 || offset < 0) return 0;
  if (offset > buf->size) return 0;
  if (!ensure_srv_heap(cmds->dev)) return 0;
  if (buf->heap_type == 1) {
    dx12_buffer_transition(
        cmds, buf,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  }
  if (offset == 0 && (size <= 0 || size >= buf->size)) {
    if (!buf->has_srv) {
      UINT new_slot = 0;
      UINT num_words = (UINT)((buf->size + 3) / 4);
      D3D12_CPU_DESCRIPTOR_HANDLE cpu;
      D3D12_SHADER_RESOURCE_VIEW_DESC srv;
      if (num_words == 0) num_words = 1;
      if (!srv_alloc_slot(cmds->dev, &new_slot)) return 0;
      cmds->dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &cpu);
      cpu.ptr += (SIZE_T)new_slot * cmds->dev->srv_increment;
      memset(&srv, 0, sizeof srv);
      srv.Format = DXGI_FORMAT_R32_TYPELESS;
      srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Buffer.NumElements = num_words;
      srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
      cmds->dev->device->lpVtbl->CreateShaderResourceView(cmds->dev->device, buf->resource, &srv,
                                                          cpu);
      buf->srv_slot = new_slot;
      buf->has_srv = 1;
      buf->uav_device = cmds->dev;
    }
    slot = buf->srv_slot;
  } else {
    int32_t eff_size = (size <= 0 || offset + size > buf->size) ? (buf->size - offset) : size;
    UINT first_word = (UINT)(offset / 4);
    UINT num_words = (UINT)((eff_size + 3) / 4);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv;
    if (num_words == 0) num_words = 1;
    slot = srv_alloc_transient_slot(cmds->dev);
    cmds->dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &cpu);
    cpu.ptr += (SIZE_T)slot * cmds->dev->srv_increment;
    memset(&srv, 0, sizeof srv);
    srv.Format = DXGI_FORMAT_R32_TYPELESS;
    srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Buffer.FirstElement = first_word;
    srv.Buffer.NumElements = num_words;
    srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
    cmds->dev->device->lpVtbl->CreateShaderResourceView(cmds->dev->device, buf->resource, &srv,
                                                        cpu);
  }
  dx12_bind_descriptor_heaps(cmds);
  cmds->dev->srv_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &gpu);
  gpu.ptr += (SIZE_T)slot * cmds->dev->srv_increment;
  if (compute) {
    cmds->list->lpVtbl->SetComputeRootDescriptorTable(cmds->list, (UINT)root_index, gpu);
  } else {
    cmds->list->lpVtbl->SetGraphicsRootDescriptorTable(cmds->list, (UINT)root_index, gpu);
  }
  return 1;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_readback_buffer_create(uint64_t dev_p, int32_t size) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxBuffer *buf;
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  void *mapped = NULL;
  HRESULT hr;
  if (!dev || size <= 0) return 0;
  buf = (TychoDxBuffer *)calloc(1, sizeof(TychoDxBuffer));
  if (!buf) return 0;
  buf->size = size;
  buf->heap_type = 2;
  buf->state = D3D12_RESOURCE_STATE_COPY_DEST;
  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_READBACK;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;
  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = (UINT64)size;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  hr = dev->device->lpVtbl->CreateCommittedResource(
      dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, NULL,
      &kIID_ID3D12Resource, (void **)&buf->resource);
  set_hr(hr);
  if (FAILED(hr)) {
    free(buf);
    return 0;
  }
  if (FAILED(buf->resource->lpVtbl->Map(buf->resource, 0, NULL, &mapped)) || !mapped) {
    buf->resource->lpVtbl->Release(buf->resource);
    free(buf);
    return 0;
  }
  buf->mapped = mapped;
  return (uint64_t)(uintptr_t)buf;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_copy_buffer(uint64_t cmd_p, uint64_t src_p,
                                                      uint64_t dst_p, int32_t size) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxBuffer *src = as_buffer(src_p);
  TychoDxBuffer *dst = as_buffer(dst_p);
  if (!cmds || !src || !dst || size <= 0) return 0;
  if (size > src->size || size > dst->size) return 0;
  dx12_buffer_transition(cmds, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
  dx12_buffer_transition(cmds, dst, D3D12_RESOURCE_STATE_COPY_DEST);
  cmds->list->lpVtbl->CopyBufferRegion(cmds->list, dst->resource, 0, src->resource, 0,
                                       (UINT64)size);
  return 1;
}

// `count_buffer` holds a single UINT32 that bounds how many arguments run.

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_execute_indirect_counted(
    uint64_t cmd_p, uint64_t tex_p, int32_t kind, uint64_t arg_buffer_p, int32_t arg_offset,
    int32_t max_count, uint64_t count_buffer_p, int32_t count_offset, int32_t flip_y) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxBuffer *args = as_buffer(arg_buffer_p);
  TychoDxBuffer *counts = as_buffer(count_buffer_p);
  ID3D12CommandSignature *sig;
  if (!cmds || !cmds->dev || !args || !args->resource || !counts || !counts->resource) return 0;
  if (max_count <= 0) return 0;
  sig = ensure_indirect_signature(cmds->dev, kind);
  if (!sig) return 0;
  dx12_buffer_transition(cmds, args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
  dx12_buffer_transition(cmds, counts, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
  if (kind != 2) {
    if (!dx12_prepare_draw(cmds, as_texture(tex_p), flip_y)) return 0;
    dx12_set_base_info(cmds, 0, 0);
  }
  cmds->list->lpVtbl->ExecuteIndirect(cmds->list, sig, (UINT)max_count, args->resource,
                                      (UINT64)arg_offset, counts->resource, (UINT64)count_offset);
  return 1;
}

// ---------------------------------------------------------------------------
// Indirect draws / dispatches and timestamp queries
// ---------------------------------------------------------------------------

// Argument layouts match Vulkan's byte-for-byte (the RHI buffers are shared):
// draw = 16 B, draw-indexed = 20 B, dispatch = 12 B.
static const UINT kIndirectStrides[3] = {16, 20, 12};

static ID3D12CommandSignature *ensure_indirect_signature(TychoDxDevice *dev, int32_t kind) {
  D3D12_INDIRECT_ARGUMENT_DESC arg;
  D3D12_COMMAND_SIGNATURE_DESC desc;
  HRESULT hr;
  if (!dev || kind < 0 || kind > 2) return NULL;
  if (dev->indirect_sig[kind]) return dev->indirect_sig[kind];
  memset(&arg, 0, sizeof arg);
  arg.Type = kind == 0   ? D3D12_INDIRECT_ARGUMENT_TYPE_DRAW
             : kind == 1 ? D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED
                         : D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
  memset(&desc, 0, sizeof desc);
  desc.ByteStride = kIndirectStrides[kind];
  desc.NumArgumentDescs = 1;
  desc.pArgumentDescs = &arg;
  hr = dev->device->lpVtbl->CreateCommandSignature(dev->device, &desc, NULL,
                                                   &kIID_ID3D12CommandSignature,
                                                   (void **)&dev->indirect_sig[kind]);
  set_hr(hr);
  if (FAILED(hr)) {
    dev->indirect_sig[kind] = NULL;
    return NULL;
  }
  return dev->indirect_sig[kind];
}

// `tex` is ignored for dispatch (kind 2); graphics kinds need the render target.
MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_execute_indirect(uint64_t cmd_p, uint64_t tex_p,
                                                           int32_t kind, uint64_t arg_buffer_p,
                                                           int32_t arg_offset, int32_t max_count,
                                                           int32_t flip_y) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxBuffer *args = as_buffer(arg_buffer_p);
  ID3D12CommandSignature *sig;
  if (!cmds || !cmds->dev || !args || !args->resource || max_count <= 0) return 0;
  sig = ensure_indirect_signature(cmds->dev, kind);
  if (!sig) return 0;
  dx12_buffer_transition(cmds, args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
  if (kind != 2) {
    if (!dx12_prepare_draw(cmds, as_texture(tex_p), flip_y)) return 0;
    dx12_set_base_info(cmds, 0, 0);
  }
  cmds->list->lpVtbl->ExecuteIndirect(cmds->list, sig, (UINT)max_count, args->resource,
                                      (UINT64)arg_offset, NULL, 0);
  return 1;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_timestamp_pool_create(uint64_t dev_p, int32_t count) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxTimestampPool *pool;
  D3D12_QUERY_HEAP_DESC heap_desc;
  D3D12_HEAP_PROPERTIES heap_props;
  D3D12_RESOURCE_DESC res_desc;
  void *mapped = NULL;
  HRESULT hr;
  if (!dev || count <= 0) return 0;
  pool = (TychoDxTimestampPool *)calloc(1, sizeof(TychoDxTimestampPool));
  if (!pool) return 0;
  pool->count = (UINT)count;

  memset(&heap_desc, 0, sizeof heap_desc);
  heap_desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
  heap_desc.Count = (UINT)count;
  hr = dev->device->lpVtbl->CreateQueryHeap(dev->device, &heap_desc, &kIID_ID3D12QueryHeap,
                                            (void **)&pool->heap);
  set_hr(hr);
  if (FAILED(hr)) {
    free(pool);
    return 0;
  }

  memset(&heap_props, 0, sizeof heap_props);
  heap_props.Type = D3D12_HEAP_TYPE_READBACK;
  heap_props.CreationNodeMask = 1;
  heap_props.VisibleNodeMask = 1;
  memset(&res_desc, 0, sizeof res_desc);
  res_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  res_desc.Width = (UINT64)count * sizeof(UINT64);
  res_desc.Height = 1;
  res_desc.DepthOrArraySize = 1;
  res_desc.MipLevels = 1;
  res_desc.Format = DXGI_FORMAT_UNKNOWN;
  res_desc.SampleDesc.Count = 1;
  res_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  hr = dev->device->lpVtbl->CreateCommittedResource(
      dev->device, &heap_props, D3D12_HEAP_FLAG_NONE, &res_desc, D3D12_RESOURCE_STATE_COPY_DEST,
      NULL, &kIID_ID3D12Resource, (void **)&pool->readback);
  set_hr(hr);
  if (FAILED(hr)) {
    pool->heap->lpVtbl->Release(pool->heap);
    free(pool);
    return 0;
  }
  if (FAILED(pool->readback->lpVtbl->Map(pool->readback, 0, NULL, &mapped)) || !mapped) {
    pool->readback->lpVtbl->Release(pool->readback);
    pool->heap->lpVtbl->Release(pool->heap);
    free(pool);
    return 0;
  }
  pool->mapped = (UINT64 *)mapped;
  if (!dev->timestamp_freq) {
    UINT64 freq = 0;
    if (SUCCEEDED(dev->queue->lpVtbl->GetTimestampFrequency(dev->queue, &freq))) {
      dev->timestamp_freq = freq;
    }
  }
  pool->frequency = dev->timestamp_freq;
  return (uint64_t)(uintptr_t)pool;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_write_timestamp(uint64_t cmd_p, uint64_t pool_p,
                                                          int32_t index) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTimestampPool *pool = as_timestamp_pool(pool_p);
  if (!cmds || !pool || index < 0 || (UINT)index >= pool->count) return 0;
  cmds->list->lpVtbl->EndQuery(cmds->list, pool->heap, D3D12_QUERY_TYPE_TIMESTAMP, (UINT)index);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_resolve_timestamps(uint64_t cmd_p, uint64_t pool_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTimestampPool *pool = as_timestamp_pool(pool_p);
  if (!cmds || !pool) return 0;
  cmds->list->lpVtbl->ResolveQueryData(cmds->list, pool->heap, D3D12_QUERY_TYPE_TIMESTAMP, 0,
                                       pool->count, pool->readback, 0);
  return 1;
}

MOONBIT_FFI_EXPORT int64_t tycho_dx12_timestamp_read(uint64_t pool_p, int32_t index) {
  TychoDxTimestampPool *pool = as_timestamp_pool(pool_p);
  if (!pool || !pool->mapped || index < 0 || (UINT)index >= pool->count) return -1;
  return (int64_t)pool->mapped[index];
}

MOONBIT_FFI_EXPORT int64_t tycho_dx12_timestamp_frequency(uint64_t pool_p) {
  TychoDxTimestampPool *pool = as_timestamp_pool(pool_p);
  return pool ? (int64_t)pool->frequency : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_timestamp_pool_count(uint64_t pool_p) {
  TychoDxTimestampPool *pool = as_timestamp_pool(pool_p);
  return pool ? (int32_t)pool->count : 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_timestamp_pool_destroy(uint64_t pool_p) {
  TychoDxTimestampPool *pool = as_timestamp_pool(pool_p);
  if (!pool) return;
  if (pool->readback) {
    pool->readback->lpVtbl->Unmap(pool->readback, 0, NULL);
    pool->readback->lpVtbl->Release(pool->readback);
  }
  if (pool->heap) pool->heap->lpVtbl->Release(pool->heap);
  free(pool);
}

// ---------------------------------------------------------------------------
// Placed buffers (offsets come from the shared RegionPool on the MoonBit side)
// ---------------------------------------------------------------------------

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_buffer_heap_create(uint64_t dev_p, int32_t size) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxBufferHeap *out;
  D3D12_HEAP_DESC desc;
  HRESULT hr;
  if (!dev || size <= 0) return 0;
  out = (TychoDxBufferHeap *)calloc(1, sizeof(TychoDxBufferHeap));
  if (!out) return 0;
  out->size = size;
  out->device = dev->device;
  out->device->lpVtbl->AddRef(out->device);
  memset(&desc, 0, sizeof desc);
  desc.SizeInBytes = (UINT64)size;
  desc.Properties.Type = D3D12_HEAP_TYPE_UPLOAD;
  desc.Properties.CreationNodeMask = 1;
  desc.Properties.VisibleNodeMask = 1;
  desc.Alignment = 0;
  desc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
  hr = dev->device->lpVtbl->CreateHeap(dev->device, &desc, &kIID_ID3D12Heap,
                                       (void **)&out->heap);
  set_hr(hr);
  if (FAILED(hr)) {
    out->device->lpVtbl->Release(out->device);
    free(out);
    return 0;
  }
  return (uint64_t)(uintptr_t)out;
}

MOONBIT_FFI_EXPORT void tycho_dx12_buffer_heap_destroy(uint64_t p) {
  TychoDxBufferHeap *heap = as_buffer_heap(p);
  if (!heap) return;
  if (heap->heap) heap->heap->lpVtbl->Release(heap->heap);
  if (heap->device) heap->device->lpVtbl->Release(heap->device);
  free(heap);
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_buffer_place(uint64_t heap_p, int32_t offset,
                                                    int32_t size) {
  TychoDxBufferHeap *heap = as_buffer_heap(heap_p);
  TychoDxBuffer *buf;
  D3D12_RESOURCE_DESC desc;
  void *mapped = NULL;
  HRESULT hr;
  if (!heap || !heap->heap || !heap->device) return 0;
  if (offset < 0 || size <= 0) return 0;
  if ((int64_t)offset + (int64_t)size > (int64_t)heap->size) return 0;

  buf = (TychoDxBuffer *)calloc(1, sizeof(TychoDxBuffer));
  if (!buf) return 0;
  buf->size = size;
  buf->placed = 1;

  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = (UINT64)size;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  hr = heap->device->lpVtbl->CreatePlacedResource(
      heap->device, heap->heap, (UINT64)offset, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
      NULL, &kIID_ID3D12Resource, (void **)&buf->resource);
  set_hr(hr);
  if (FAILED(hr)) {
    free(buf);
    return 0;
  }
  if (FAILED(buf->resource->lpVtbl->Map(buf->resource, 0, NULL, &mapped)) || !mapped) {
    buf->resource->lpVtbl->Release(buf->resource);
    free(buf);
    return 0;
  }
  buf->mapped = mapped;
  return (uint64_t)(uintptr_t)buf;
}

// ---------------------------------------------------------------------------
// Formats
// ---------------------------------------------------------------------------

// `TextureFormat` ordinals from tycho/types.mbt. The mapping lives here so the
// MoonBit side never has to know a numeric DXGI value.
static DXGI_FORMAT dx12_format_from_code(int32_t code) {
  switch (code) {
    case 0:
      return DXGI_FORMAT_R8G8B8A8_UNORM;
    case 1:
      return DXGI_FORMAT_B8G8R8A8_UNORM;
    case 2:
      return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case 3:
      return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case 4:
      return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case 5:
      return DXGI_FORMAT_R16G16_FLOAT;
    case 6:
      return DXGI_FORMAT_R8_UNORM;
    case 7:
      return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case 8:
      return DXGI_FORMAT_D32_FLOAT;
    case 9:
      return DXGI_FORMAT_D24_UNORM_S8_UINT;
    default:
      return DXGI_FORMAT_UNKNOWN;
  }
}

static int dx12_format_is_depth(DXGI_FORMAT format) {
  return format == DXGI_FORMAT_D32_FLOAT || format == DXGI_FORMAT_D24_UNORM_S8_UINT;
}

static int dx12_format_bpp(DXGI_FORMAT format) {
  switch (format) {
    case DXGI_FORMAT_R8_UNORM:
      return 1;
    case DXGI_FORMAT_R16G16_FLOAT:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
      return 4;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
      return 8;
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
      return 16;
    default:
      return 4;
  }
}

static DXGI_FORMAT dx12_depth_typeless_format(DXGI_FORMAT dsv_format) {
  if (dsv_format == DXGI_FORMAT_D24_UNORM_S8_UINT) {
    return DXGI_FORMAT_R24G8_TYPELESS;
  }
  return DXGI_FORMAT_R32_TYPELESS;
}

static DXGI_FORMAT dx12_depth_srv_format(DXGI_FORMAT dsv_format) {
  if (dsv_format == DXGI_FORMAT_D24_UNORM_S8_UINT) {
    return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
  }
  return DXGI_FORMAT_R32_FLOAT;
}

// ---------------------------------------------------------------------------
// Upload (CPU-visible) buffers
// ---------------------------------------------------------------------------

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_buffer_create(uint64_t dev_p, int32_t size) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxBuffer *buf;
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  void *mapped = NULL;
  UINT64 aligned_width;
  HRESULT hr;
  if (!dev || size <= 0) return 0;

  buf = (TychoDxBuffer *)calloc(1, sizeof(TychoDxBuffer));
  if (!buf) return 0;
  buf->size = size;
  buf->heap_type = 0;
  buf->state = D3D12_RESOURCE_STATE_GENERIC_READ;
  buf->uav_device = dev;
  aligned_width = (UINT64)((size + 3) & ~3);
  if (aligned_width < 4) aligned_width = 4;

  memset(&heap, 0, sizeof heap);
  heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;

  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = aligned_width;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  desc.Flags = D3D12_RESOURCE_FLAG_NONE;

  hr = dev->device->lpVtbl->CreateCommittedResource(dev->device, &heap, D3D12_HEAP_FLAG_NONE,
                                                    &desc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
                                                    &kIID_ID3D12Resource,
                                                    (void **)&buf->resource);
  set_hr(hr);
  if (FAILED(hr)) {
    free(buf);
    return 0;
  }
  if (FAILED(buf->resource->lpVtbl->Map(buf->resource, 0, NULL, &mapped)) || !mapped) {
    buf->resource->lpVtbl->Release(buf->resource);
    free(buf);
    return 0;
  }
  buf->mapped = mapped;
  return (uint64_t)(uintptr_t)buf;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_buffer_write(uint64_t buf_p, int32_t offset,
                                                   const uint8_t *data, int32_t len) {
  TychoDxBuffer *buf = as_buffer(buf_p);
  if (!buf || !data || len < 0 || offset < 0) return 0;
  if ((int64_t)offset + (int64_t)len > (int64_t)buf->size) return 0;
  if (len == 0) return 1;
  if (buf->mapped) {
    memcpy((uint8_t *)buf->mapped + offset, data, (size_t)len);
    return 1;
  }
  // DEFAULT-heap storage buffer: stage via one-shot UPLOAD copy.
  if (buf->heap_type == 1 && buf->uav_device && buf->resource) {
    TychoDxDevice *dev = buf->uav_device;
    ID3D12Resource *staging = NULL;
    ID3D12CommandAllocator *allocator = NULL;
    ID3D12GraphicsCommandList *list = NULL;
    D3D12_HEAP_PROPERTIES heap;
    D3D12_RESOURCE_DESC desc;
    void *mapped = NULL;
    HRESULT hr;
    memset(&heap, 0, sizeof heap);
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask = 1;
    memset(&desc, 0, sizeof desc);
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = (UINT64)len;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr = dev->device->lpVtbl->CreateCommittedResource(
        dev->device, &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
        &kIID_ID3D12Resource, (void **)&staging);
    set_hr(hr);
    if (FAILED(hr)) return 0;
    hr = staging->lpVtbl->Map(staging, 0, NULL, &mapped);
    set_hr(hr);
    if (SUCCEEDED(hr) && mapped) {
      memcpy(mapped, data, (size_t)len);
      staging->lpVtbl->Unmap(staging, 0, NULL);
    }
    if (SUCCEEDED(hr)) {
      hr = dev->device->lpVtbl->CreateCommandAllocator(dev->device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                       &kIID_ID3D12CommandAllocator,
                                                       (void **)&allocator);
      set_hr(hr);
    }
    if (SUCCEEDED(hr)) {
      hr = dev->device->lpVtbl->CreateCommandList(dev->device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                  allocator, NULL,
                                                  &kIID_ID3D12GraphicsCommandList, (void **)&list);
      set_hr(hr);
    }
    if (SUCCEEDED(hr)) {
      list->lpVtbl->CopyBufferRegion(list, buf->resource, (UINT64)offset, staging, 0, (UINT64)len);
      hr = list->lpVtbl->Close(list);
      set_hr(hr);
    }
    if (SUCCEEDED(hr)) {
      ID3D12CommandList *lists[1] = {(ID3D12CommandList *)list};
      dev->queue->lpVtbl->ExecuteCommandLists(dev->queue, 1, lists);
      dev->fence_value += 1;
      hr = dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value);
      set_hr(hr);
      if (SUCCEEDED(hr) && dev->fence->lpVtbl->GetCompletedValue(dev->fence) < dev->fence_value) {
        hr = dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value,
                                                      dev->fence_event);
        if (FAILED(hr) || WaitForSingleObject(dev->fence_event, 30000) != WAIT_OBJECT_0) {
          hr = E_FAIL;
        }
      }
    }
    if (list) list->lpVtbl->Release(list);
    if (allocator) allocator->lpVtbl->Release(allocator);
    if (staging) staging->lpVtbl->Release(staging);
    return SUCCEEDED(hr) ? 1 : 0;
  }
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_buffer_write_floats(uint64_t buf_p, int32_t offset,
                                                          const float *data, int32_t count) {
  if (count < 0) return 0;
  return tycho_dx12_buffer_write(buf_p, offset, (const uint8_t *)data, count * 4);
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_buffer_gpu_address(uint64_t buf_p) {
  TychoDxBuffer *buf = as_buffer(buf_p);
  if (!buf || !buf->resource) return 0;
  return (uint64_t)buf->resource->lpVtbl->GetGPUVirtualAddress(buf->resource);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_buffer_size(uint64_t buf_p) {
  TychoDxBuffer *buf = as_buffer(buf_p);
  return buf ? buf->size : 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_buffer_destroy(uint64_t buf_p) {
  TychoDxBuffer *buf = as_buffer(buf_p);
  if (!buf) return;
  if (buf->has_uav && buf->uav_device) {
    srv_free_slot(buf->uav_device, buf->uav_slot);
  }
  if (buf->has_srv && buf->uav_device) {
    srv_free_slot(buf->uav_device, buf->srv_slot);
  }
  if (buf->resource) {
    if (buf->mapped) {
      buf->resource->lpVtbl->Unmap(buf->resource, 0, NULL);
    }
    // A placed resource owns no heap of its own; releasing it is enough.
    buf->resource->lpVtbl->Release(buf->resource);
  }
  free(buf);
}

// ---------------------------------------------------------------------------
// Storage textures (UAV), compute pipelines and dispatch
// ---------------------------------------------------------------------------

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_storage_texture_create_ex(uint64_t dev_p, int32_t width,
                                                                 int32_t height,
                                                                 int32_t format_code) {
  // UAV + SRV so compute outputs can be sampled in subsequent passes.
  return tycho_dx12_texture_create_ex(dev_p, width, height, format_code, 2 | 8, 1, 1, 0, 1);
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_storage_texture_create(uint64_t dev_p, int32_t width,
                                                              int32_t height) {
  return tycho_dx12_storage_texture_create_ex(dev_p, width, height, 0);
}

// Inspect DXBC PSV0 resource bindings. Returns a bitmask of storage slots `i`
// (0..count-1) whose register `regs[i]` in space 0 is declared as an SRV (t<reg>,
// e.g. GLSL `readonly buffer` -> HLSL `ByteAddressBuffer`) instead of a UAV.
MOONBIT_FFI_EXPORT int32_t tycho_dx12_dxil_psv0_storage_srv_mask(const uint8_t *bc, int32_t len,
                                                                 const int32_t *regs,
                                                                 int32_t count) {
  uint32_t part_count, i;
  int32_t mask = 0;
  if (!bc || len < 36 || !regs || count <= 0) return 0;
  if (bc[0] != 'D' || bc[1] != 'X' || bc[2] != 'B' || bc[3] != 'C') return 0;
  memcpy(&part_count, bc + 28, 4);
  if (part_count > 64 || (int64_t)32 + (int64_t)part_count * 4 > len) return 0;
  for (i = 0; i < part_count; i++) {
    uint32_t off, psize;
    memcpy(&off, bc + 32 + i * 4, 4);
    if ((int64_t)off + 8 > len) continue;
    memcpy(&psize, bc + off + 4, 4);
    if (memcmp(bc + off, "PSV0", 4) == 0 && (int64_t)off + 8 + psize <= len && psize >= 8) {
      const uint8_t *p = bc + off + 8;
      uint32_t info_sz, res_cnt, res_sz, pos, j;
      memcpy(&info_sz, p, 4);
      pos = 4 + info_sz;
      if (pos + 4 > psize) return 0;
      memcpy(&res_cnt, p + pos, 4);
      pos += 4;
      if (res_cnt == 0 || pos + 4 > psize) return 0;
      memcpy(&res_sz, p + pos, 4);
      pos += 4;
      if (res_sz < 16 || pos + (uint64_t)res_cnt * res_sz > psize) return 0;
      for (j = 0; j < res_cnt; j++) {
        uint32_t rtype, rspace, lb, ub, rkind = 0;
        int32_t k;
        memcpy(&rtype, p + pos + j * res_sz + 0, 4);
        memcpy(&rspace, p + pos + j * res_sz + 4, 4);
        memcpy(&lb, p + pos + j * res_sz + 8, 4);
        memcpy(&ub, p + pos + j * res_sz + 12, 4);
        if (res_sz >= 20) memcpy(&rkind, p + pos + j * res_sz + 16, 4);
        // DXIL PSVResourceType: 1=SRVTyped, 4=SRVRaw (rk=16 is RTAS), 5=SRVStructured
        if (rspace == 0 && (rtype == 1 || rtype == 4 || rtype == 5) && rkind != 16) {
          for (k = 0; k < count && k < 31; k++) {
            uint32_t r = (uint32_t)regs[k];
            if (r >= lb && r <= ub) {
              mask |= (1 << k);
            }
          }
        }
      }
      return mask;
    }
  }
  return 0;
}

// Reflect a compute DXIL shader's PSV0 resource table into `out[0..47]`:
//   out[0] = cbv_count (space 0, excluding b15 push constants)
//   out[1] = storage_buf_count (SRV raw/struct + UAV raw/struct)
//   out[2] = storage_img_count (UAV typed)
//   out[3] = accel_count (RTAS, rk == 16)
//   out[4] = has_push (1 if b15 CBV is present)
//   out[5] = storage_srv_mask (bit k set if sorted storage_regs[k] is SRV)
//   out[6] = tex_count (SRV typed)
//   out[7] = sampler_count
//   out[8..15]  = sorted cbv_regs (up to 8)
//   out[16..31] = sorted storage_regs (up to 16)
//   out[32..39] = sorted image_regs (up to 8)
//   out[40..47] = sorted accel_regs (up to 8)
MOONBIT_FFI_EXPORT int32_t tycho_dx12_dxil_reflect_compute(const uint8_t *bc, int32_t len,
                                                           int32_t *out) {
  uint32_t part_count, i;
  int32_t storage_is_srv[16];
  if (!bc || len < 36 || !out) return 0;
  memset(out, 0, 48 * sizeof(int32_t));
  memset(storage_is_srv, 0, sizeof storage_is_srv);
  if (bc[0] != 'D' || bc[1] != 'X' || bc[2] != 'B' || bc[3] != 'C') return 0;
  memcpy(&part_count, bc + 28, 4);
  if (part_count > 64 || (int64_t)32 + (int64_t)part_count * 4 > len) return 0;
  for (i = 0; i < part_count; i++) {
    uint32_t off, psize;
    memcpy(&off, bc + 32 + i * 4, 4);
    if ((int64_t)off + 8 > len) continue;
    memcpy(&psize, bc + off + 4, 4);
    if (memcmp(bc + off, "PSV0", 4) == 0 && (int64_t)off + 8 + psize <= len && psize >= 8) {
      const uint8_t *p = bc + off + 8;
      uint32_t info_sz, res_cnt, res_sz, pos, j;
      memcpy(&info_sz, p, 4);
      pos = 4 + info_sz;
      if (pos + 4 > psize) return 0;
      memcpy(&res_cnt, p + pos, 4);
      pos += 4;
      if (res_cnt == 0) return 1;
      if (pos + 4 > psize) return 0;
      memcpy(&res_sz, p + pos, 4);
      pos += 4;
      if (res_sz < 16 || pos + (uint64_t)res_cnt * res_sz > psize) return 0;
      for (j = 0; j < res_cnt; j++) {
        uint32_t rtype, rspace, lb, rkind = 0;
        memcpy(&rtype, p + pos + j * res_sz + 0, 4);
        memcpy(&rspace, p + pos + j * res_sz + 4, 4);
        memcpy(&lb, p + pos + j * res_sz + 8, 4);
        if (res_sz >= 20) memcpy(&rkind, p + pos + j * res_sz + 16, 4);
        if (rspace != 0) continue;
        if (rtype == 2) {
          if (lb == 15) {
            out[4] = 1;
          } else if (out[0] < 8) {
            out[8 + out[0]] = (int32_t)lb;
            out[0] += 1;
          }
        } else if (rkind == 16) {
          if (out[3] < 8) {
            out[40 + out[3]] = (int32_t)lb;
            out[3] += 1;
          }
        } else if (rtype == 4 || rtype == 5) {
          if (out[1] < 16) {
            out[16 + out[1]] = (int32_t)lb;
            storage_is_srv[out[1]] = 1;
            out[1] += 1;
          }
        } else if (rtype == 7 || rtype == 8 || rtype == 9) {
          if (out[1] < 16) {
            out[16 + out[1]] = (int32_t)lb;
            storage_is_srv[out[1]] = 0;
            out[1] += 1;
          }
        } else if (rtype == 6) {
          if (out[2] < 8) {
            out[32 + out[2]] = (int32_t)lb;
            out[2] += 1;
          }
        } else if (rtype == 1) {
          out[6] += 1;
        } else if (rtype == 3) {
          out[7] += 1;
        }
      }
      // Sort each register list ascending so slot order matches binding order.
      {
        int a, b;
        for (a = 0; a < out[0]; a++) {
          for (b = a + 1; b < out[0]; b++) {
            if (out[8 + b] < out[8 + a]) {
              int32_t tmp = out[8 + a];
              out[8 + a] = out[8 + b];
              out[8 + b] = tmp;
            }
          }
        }
        for (a = 0; a < out[1]; a++) {
          for (b = a + 1; b < out[1]; b++) {
            if (out[16 + b] < out[16 + a]) {
              int32_t tmp = out[16 + a];
              int32_t ts = storage_is_srv[a];
              out[16 + a] = out[16 + b];
              storage_is_srv[a] = storage_is_srv[b];
              out[16 + b] = tmp;
              storage_is_srv[b] = ts;
            }
          }
        }
        out[5] = 0;
        for (a = 0; a < out[1]; a++) {
          if (storage_is_srv[a]) out[5] |= (1 << a);
        }
        for (a = 0; a < out[2]; a++) {
          for (b = a + 1; b < out[2]; b++) {
            if (out[32 + b] < out[32 + a]) {
              int32_t tmp = out[32 + a];
              out[32 + a] = out[32 + b];
              out[32 + b] = tmp;
            }
          }
        }
        for (a = 0; a < out[3]; a++) {
          for (b = a + 1; b < out[3]; b++) {
            if (out[40 + b] < out[40 + a]) {
              int32_t tmp = out[40 + a];
              out[40 + a] = out[40 + b];
              out[40 + b] = tmp;
            }
          }
        }
      }
      return 1;
    }
  }
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_compute_pipeline_create_ex(
    uint64_t dev_p, const uint8_t *cs, int32_t cs_len,
    int32_t cbv_count, const int32_t *cbv_regs,
    int32_t storage_count, const int32_t *storage_regs, int32_t storage_srv_mask,
    int32_t image_count, const int32_t *image_regs,
    int32_t accel_count, const int32_t *accel_regs,
    int32_t push_bytes) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxPipeline *pipe;
  ID3DBlob *rs_blob = NULL;
  ID3DBlob *rs_err = NULL;
  D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs_desc;
  D3D12_ROOT_PARAMETER root_params[48];
  D3D12_DESCRIPTOR_RANGE storage_ranges[16];
  D3D12_DESCRIPTOR_RANGE image_ranges[8];
  D3D12_DESCRIPTOR_RANGE accel_ranges[8];
  D3D12_COMPUTE_PIPELINE_STATE_DESC pso_desc;
  HRESULT hr;
  int i, p_idx = 0;
  if (!dev || !cs || cs_len <= 0) return 0;
  if (cbv_count < 0 || cbv_count > 8) return 0;
  if (storage_count < 0 || storage_count > 16) return 0;
  if (image_count < 0 || image_count > 8) return 0;
  if (accel_count < 0 || accel_count > 8) return 0;
  if (push_bytes < 0 || push_bytes > 256 || (push_bytes % 4) != 0) return 0;

  pipe = (TychoDxPipeline *)calloc(1, sizeof(TychoDxPipeline));
  if (!pipe) return 0;

  memset(root_params, 0, sizeof root_params);
  for (i = 0; i < cbv_count; i++) {
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[p_idx].Descriptor.ShaderRegister = (UINT)(cbv_regs ? cbv_regs[i] : i);
    root_params[p_idx].Descriptor.RegisterSpace = 0;
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  for (i = 0; i < storage_count; i++) {
    int is_srv = (storage_srv_mask & (1 << i)) != 0;
    memset(&storage_ranges[i], 0, sizeof storage_ranges[i]);
    storage_ranges[i].RangeType =
        is_srv ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV : D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    storage_ranges[i].NumDescriptors = 1;
    storage_ranges[i].BaseShaderRegister = (UINT)(storage_regs ? storage_regs[i] : i);
    storage_ranges[i].RegisterSpace = 0;
    storage_ranges[i].OffsetInDescriptorsFromTableStart = 0;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &storage_ranges[i];
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  for (i = 0; i < image_count; i++) {
    memset(&image_ranges[i], 0, sizeof image_ranges[i]);
    image_ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    image_ranges[i].NumDescriptors = 1;
    image_ranges[i].BaseShaderRegister =
        (UINT)(image_regs ? image_regs[i] : (storage_count + i));
    image_ranges[i].RegisterSpace = 0;
    image_ranges[i].OffsetInDescriptorsFromTableStart = 0;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &image_ranges[i];
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  for (i = 0; i < accel_count; i++) {
    memset(&accel_ranges[i], 0, sizeof accel_ranges[i]);
    accel_ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    accel_ranges[i].NumDescriptors = 1;
    accel_ranges[i].BaseShaderRegister = (UINT)(accel_regs ? accel_regs[i] : i);
    accel_ranges[i].RegisterSpace = 0;
    accel_ranges[i].OffsetInDescriptorsFromTableStart = 0;
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[p_idx].DescriptorTable.NumDescriptorRanges = 1;
    root_params[p_idx].DescriptorTable.pDescriptorRanges = &accel_ranges[i];
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  if (push_bytes > 0) {
    root_params[p_idx].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    root_params[p_idx].Constants.ShaderRegister = 15;
    root_params[p_idx].Constants.RegisterSpace = 0;
    root_params[p_idx].Constants.Num32BitValues = (UINT)(push_bytes / 4);
    root_params[p_idx].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p_idx++;
  }
  memset(&rs_desc, 0, sizeof rs_desc);
  rs_desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
  rs_desc.Desc_1_0.NumParameters = (UINT)p_idx;
  rs_desc.Desc_1_0.pParameters = p_idx > 0 ? root_params : NULL;
  rs_desc.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
  hr = g_serialize_rs(&rs_desc, &rs_blob, &rs_err);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] compute(ex) root signature serialise failed: 0x%08lX\n",
            (unsigned long)hr);
    if (rs_err) {
      fprintf(stderr, "[tycho-dx12] %s\n", (const char *)rs_err->lpVtbl->GetBufferPointer(rs_err));
      rs_err->lpVtbl->Release(rs_err);
    }
    free(pipe);
    return 0;
  }
  hr = dev->device->lpVtbl->CreateRootSignature(
      dev->device, 0, rs_blob->lpVtbl->GetBufferPointer(rs_blob),
      rs_blob->lpVtbl->GetBufferSize(rs_blob), &kIID_ID3D12RootSignature,
      (void **)&pipe->root_signature);
  set_hr(hr);
  rs_blob->lpVtbl->Release(rs_blob);
  if (rs_err) rs_err->lpVtbl->Release(rs_err);
  if (FAILED(hr)) {
    dump_info_queue(dev, "CreateRootSignature(compute_ex)");
    free(pipe);
    return 0;
  }

  memset(&pso_desc, 0, sizeof pso_desc);
  pso_desc.pRootSignature = pipe->root_signature;
  pso_desc.CS.pShaderBytecode = cs;
  pso_desc.CS.BytecodeLength = (SIZE_T)cs_len;
  hr = dev->device->lpVtbl->CreateComputePipelineState(dev->device, &pso_desc,
                                                       &kIID_ID3D12PipelineState,
                                                       (void **)&pipe->pso);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] CreateComputePipelineState(ex) failed: 0x%08lX\n",
            (unsigned long)hr);
    dump_info_queue(dev, "CreateComputePipelineState(ex)");
    pipe->root_signature->lpVtbl->Release(pipe->root_signature);
    free(pipe);
    return 0;
  }
  return (uint64_t)(uintptr_t)pipe;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_compute_pipeline_create(uint64_t dev_p,
                                                               const uint8_t *cs, int32_t cs_len,
                                                               int32_t cbv_count,
                                                               int32_t uav_tables,
                                                               int32_t accel_tables,
                                                               int32_t push_bytes) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxPipeline *pipe;
  ID3DBlob *rs_blob = NULL;
  ID3DBlob *rs_err = NULL;
  D3D12_VERSIONED_ROOT_SIGNATURE_DESC rs_desc;
  D3D12_ROOT_PARAMETER root_params[TYCHO_DX12_MAX_ROOT_CBVS + 18];
  D3D12_DESCRIPTOR_RANGE uav_ranges[8];
  D3D12_DESCRIPTOR_RANGE accel_ranges[8];
  D3D12_COMPUTE_PIPELINE_STATE_DESC pso_desc;
  HRESULT hr;
  int i;
  if (!dev || !cs || cs_len <= 0) return 0;
  if (cbv_count < 0 || cbv_count > TYCHO_DX12_MAX_ROOT_CBVS) return 0;
  if (uav_tables < 0 || uav_tables > 8) return 0;
  if (accel_tables < 0 || accel_tables > 8) return 0;
  if (push_bytes < 0 || push_bytes > 256 || (push_bytes % 4) != 0) return 0;

  pipe = (TychoDxPipeline *)calloc(1, sizeof(TychoDxPipeline));
  if (!pipe) return 0;

  memset(root_params, 0, sizeof root_params);
  for (i = 0; i < cbv_count; i++) {
    root_params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[i].Descriptor.ShaderRegister = (UINT)i;
    root_params[i].Descriptor.RegisterSpace = 0;
    root_params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  }
  memset(&rs_desc, 0, sizeof rs_desc);
  rs_desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
  // One single-descriptor table per UAV slot (u0..u(n-1), space 0), mirroring
  // the graphics SRV layout so individual storage buffers/images do not have to
  // occupy contiguous heap descriptors.
  for (i = 0; i < uav_tables; i++) {
    memset(&uav_ranges[i], 0, sizeof uav_ranges[i]);
    uav_ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    uav_ranges[i].NumDescriptors = 1;
    uav_ranges[i].BaseShaderRegister = (UINT)i;
    uav_ranges[i].RegisterSpace = 0;
    uav_ranges[i].OffsetInDescriptorsFromTableStart = 0;
    root_params[cbv_count + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[cbv_count + i].DescriptorTable.NumDescriptorRanges = 1;
    root_params[cbv_count + i].DescriptorTable.pDescriptorRanges = &uav_ranges[i];
    root_params[cbv_count + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  }
  // One single-descriptor SRV table per acceleration structure (t0..t(m-1)).
  for (i = 0; i < accel_tables; i++) {
    memset(&accel_ranges[i], 0, sizeof accel_ranges[i]);
    accel_ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    accel_ranges[i].NumDescriptors = 1;
    accel_ranges[i].BaseShaderRegister = (UINT)i;
    accel_ranges[i].RegisterSpace = 0;
    accel_ranges[i].OffsetInDescriptorsFromTableStart = 0;
    root_params[cbv_count + uav_tables + i].ParameterType =
        D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[cbv_count + uav_tables + i].DescriptorTable.NumDescriptorRanges = 1;
    root_params[cbv_count + uav_tables + i].DescriptorTable.pDescriptorRanges = &accel_ranges[i];
    root_params[cbv_count + uav_tables + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  }
  {
    // Same convention as the graphics path: push constants live at `b15, space0`.
    int push_index = cbv_count + uav_tables + accel_tables;
    if (push_bytes > 0) {
      root_params[push_index].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
      root_params[push_index].Constants.ShaderRegister = 15;
      root_params[push_index].Constants.RegisterSpace = 0;
      root_params[push_index].Constants.Num32BitValues = (UINT)(push_bytes / 4);
      root_params[push_index].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    }
  }
  rs_desc.Desc_1_0.NumParameters =
      (UINT)(cbv_count + uav_tables + accel_tables + (push_bytes > 0 ? 1 : 0));
  rs_desc.Desc_1_0.pParameters = rs_desc.Desc_1_0.NumParameters > 0 ? root_params : NULL;
  rs_desc.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
  hr = g_serialize_rs(&rs_desc, &rs_blob, &rs_err);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] compute root signature serialise failed: 0x%08lX\n",
            (unsigned long)hr);
    if (rs_err) {
      fprintf(stderr, "[tycho-dx12] %s\n", (const char *)rs_err->lpVtbl->GetBufferPointer(rs_err));
      rs_err->lpVtbl->Release(rs_err);
    }
    free(pipe);
    return 0;
  }
  hr = dev->device->lpVtbl->CreateRootSignature(
      dev->device, 0, rs_blob->lpVtbl->GetBufferPointer(rs_blob),
      rs_blob->lpVtbl->GetBufferSize(rs_blob), &kIID_ID3D12RootSignature,
      (void **)&pipe->root_signature);
  set_hr(hr);
  rs_blob->lpVtbl->Release(rs_blob);
  if (FAILED(hr)) {
    dump_info_queue(dev, "CreateRootSignature(compute)");
    free(pipe);
    return 0;
  }

  memset(&pso_desc, 0, sizeof pso_desc);
  pso_desc.pRootSignature = pipe->root_signature;
  pso_desc.CS.pShaderBytecode = cs;
  pso_desc.CS.BytecodeLength = (SIZE_T)cs_len;
  hr = dev->device->lpVtbl->CreateComputePipelineState(dev->device, &pso_desc,
                                                       &kIID_ID3D12PipelineState,
                                                       (void **)&pipe->pso);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] CreateComputePipelineState failed: 0x%08lX\n", (unsigned long)hr);
    dump_info_queue(dev, "CreateComputePipelineState");
    pipe->root_signature->lpVtbl->Release(pipe->root_signature);
    free(pipe);
    return 0;
  }
  return (uint64_t)(uintptr_t)pipe;
}

// Compute work uses the compute root signature / descriptor tables, which is a
// different set of D3D12 calls from the graphics ones, hence separate entry
// points instead of one "set pipeline".
MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_pipeline(uint64_t cmd_p, uint64_t pipe_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxPipeline *pipe = as_pipeline(pipe_p);
  if (!cmds || !pipe) return 0;
  cmds->list->lpVtbl->SetComputeRootSignature(cmds->list, pipe->root_signature);
  cmds->list->lpVtbl->SetPipelineState(cmds->list, pipe->pso);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_uav(uint64_t cmd_p, int32_t root_index,
                                                  uint64_t tex_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxTexture *tex = as_texture(tex_p);
  D3D12_GPU_DESCRIPTOR_HANDLE gpu;
  if (!cmds || !cmds->dev || !tex || !tex->has_uav || root_index < 0) {
    return 0;
  }
  texture_transition(tex, TYCHO_DX12_STATE_UNORDERED_ACCESS, cmds->list);
  dx12_bind_descriptor_heaps(cmds);
  cmds->dev->srv_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &gpu);
  gpu.ptr += (SIZE_T)tex->uav_slot * cmds->dev->srv_increment;
  cmds->list->lpVtbl->SetComputeRootDescriptorTable(cmds->list, (UINT)root_index, gpu);
  return 1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_dispatch(uint64_t cmd_p, int32_t x, int32_t y,
                                                   int32_t z) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  if (!cmds || x <= 0 || y <= 0 || z <= 0) return 0;
  cmds->list->lpVtbl->Dispatch(cmds->list, (UINT)x, (UINT)y, (UINT)z);
  return 1;
}

// ---------------------------------------------------------------------------
// DXGI flip-model swapchain (window presentation)
// ---------------------------------------------------------------------------

static void swapchain_release_views(TychoDxSwapchain *sc) {
  if (!sc) return;
  if (sc->rtv_heap) {
    sc->rtv_heap->lpVtbl->Release(sc->rtv_heap);
    sc->rtv_heap = NULL;
  }
  sc->has_views = 0;
}

static int swapchain_create_views(TychoDxDevice *dev, TychoDxSwapchain *sc) {
  D3D12_DESCRIPTOR_HEAP_DESC heap_desc;
  HRESULT hr;
  UINT increment;
  UINT i;

  swapchain_release_views(sc);
  memset(&heap_desc, 0, sizeof heap_desc);
  heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  heap_desc.NumDescriptors = TYCHO_DX12_FRAME_COUNT;
  heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
  hr = dev->device->lpVtbl->CreateDescriptorHeap(dev->device, &heap_desc,
                                                 &kIID_ID3D12DescriptorHeap,
                                                 (void **)&sc->rtv_heap);
  set_hr(hr);
  if (FAILED(hr)) return 0;

  increment = dev->device->lpVtbl->GetDescriptorHandleIncrementSize(
      dev->device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
  for (i = 0; i < TYCHO_DX12_FRAME_COUNT; i++) {
    ID3D12Resource *buffer = NULL;
    D3D12_RENDER_TARGET_VIEW_DESC rtv_desc;
    D3D12_CPU_DESCRIPTOR_HANDLE handle;
    hr = sc->swapchain->lpVtbl->GetBuffer(sc->swapchain, i, &kIID_ID3D12Resource,
                                          (void **)&buffer);
    set_hr(hr);
    if (FAILED(hr)) {
      swapchain_release_views(sc);
      return 0;
    }
    {
      D3D12_CPU_DESCRIPTOR_HANDLE base;
      sc->rtv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(sc->rtv_heap, &base);
      handle.ptr = base.ptr + (SIZE_T)i * increment;
    }
    sc->rtv[i] = handle;
    memset(&rtv_desc, 0, sizeof rtv_desc);
    rtv_desc.Format = TYCHO_DX12_RT_FORMAT;
    rtv_desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    dev->device->lpVtbl->CreateRenderTargetView(dev->device, buffer, &rtv_desc, handle);
    buffer->lpVtbl->Release(buffer);
  }
  sc->has_views = 1;
  return 1;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_swapchain_create(uint64_t dev_p, uint64_t hwnd,
                                                        int32_t width, int32_t height) {
  TychoDxDevice *dev = as_device(dev_p);
  DXGI_SWAP_CHAIN_DESC1 desc;
  IDXGISwapChain1 *swapchain1 = NULL;
  TychoDxSwapchain *sc;
  HRESULT hr;
  if (!dev || !dev->factory || !hwnd || width <= 0 || height <= 0) return 0;

  sc = (TychoDxSwapchain *)calloc(1, sizeof(TychoDxSwapchain));
  if (!sc) return 0;

  memset(&desc, 0, sizeof desc);
  desc.Width = (UINT)width;
  desc.Height = (UINT)height;
  desc.Format = TYCHO_DX12_RT_FORMAT;
  desc.Stereo = FALSE;
  desc.SampleDesc.Count = 1;
  desc.SampleDesc.Quality = 0;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = TYCHO_DX12_FRAME_COUNT;
  desc.Scaling = DXGI_SCALING_STRETCH;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
  desc.Flags = 0;

  hr = dev->factory->lpVtbl->CreateSwapChainForHwnd(dev->factory, (IUnknown *)dev->queue,
                                                    (HWND)(uintptr_t)hwnd, &desc, NULL, NULL,
                                                    &swapchain1);
  set_hr(hr);
  if (FAILED(hr)) {
    free(sc);
    return 0;
  }
  // A test window must not be thrown into exclusive fullscreen by Alt+Enter.
  dev->factory->lpVtbl->MakeWindowAssociation(dev->factory, (HWND)(uintptr_t)hwnd,
                                              DXGI_MWA_NO_ALT_ENTER);
  hr = swapchain1->lpVtbl->QueryInterface(swapchain1, &kIID_IDXGISwapChain3,
                                          (void **)&sc->swapchain);
  swapchain1->lpVtbl->Release(swapchain1);
  set_hr(hr);
  if (FAILED(hr)) {
    free(sc);
    return 0;
  }
  sc->width = (UINT)width;
  sc->height = (UINT)height;
  if (!swapchain_create_views(dev, sc)) {
    sc->swapchain->lpVtbl->Release(sc->swapchain);
    free(sc);
    return 0;
  }
  return (uint64_t)(uintptr_t)sc;
}

MOONBIT_FFI_EXPORT void tycho_dx12_swapchain_destroy(uint64_t p) {
  TychoDxSwapchain *sc = as_swapchain(p);
  if (!sc) return;
  swapchain_release_views(sc);
  if (sc->swapchain) sc->swapchain->lpVtbl->Release(sc->swapchain);
  free(sc);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_width(uint64_t p) {
  TychoDxSwapchain *sc = as_swapchain(p);
  return sc ? (int32_t)sc->width : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_height(uint64_t p) {
  TychoDxSwapchain *sc = as_swapchain(p);
  return sc ? (int32_t)sc->height : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_current_index(uint64_t p) {
  TychoDxSwapchain *sc = as_swapchain(p);
  return sc ? (int32_t)sc->swapchain->lpVtbl->GetCurrentBackBufferIndex(sc->swapchain) : -1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_present(uint64_t p) {
  TychoDxSwapchain *sc = as_swapchain(p);
  HRESULT hr;
  if (!sc) return 0;
  hr = sc->swapchain->lpVtbl->Present(sc->swapchain, 1, 0);
  if (hr == DXGI_STATUS_OCCLUDED) {
    return 2;  // presented, but the window is not visible: not an error
  }
  set_hr(hr);
  return SUCCEEDED(hr) ? 1 : 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_swapchain_target(uint64_t p, int32_t index) {
  TychoDxSwapchain *sc = as_swapchain(p);
  ID3D12Resource *buffer = NULL;
  TychoDxTexture *tex;
  HRESULT hr;
  if (!sc || !sc->has_views || index < 0 || index >= TYCHO_DX12_FRAME_COUNT) return 0;
  hr = sc->swapchain->lpVtbl->GetBuffer(sc->swapchain, (UINT)index, &kIID_ID3D12Resource,
                                        (void **)&buffer);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  tex = (TychoDxTexture *)calloc(1, sizeof(TychoDxTexture));
  if (!tex) {
    buffer->lpVtbl->Release(buffer);
    return 0;
  }
  // Borrowed view: the swapchain owns the resource and the descriptor heap, and
  // a freshly presented back buffer is already in the PRESENT state.
  tex->resource = buffer;
  tex->rtv = sc->rtv[index];
  tex->format = TYCHO_DX12_RT_FORMAT;
  tex->state = D3D12_RESOURCE_STATE_PRESENT;
  tex->state_tag = TYCHO_DX12_STATE_PRESENT;
  tex->width = (int)sc->width;
  tex->height = (int)sc->height;
  tex->owned = 0;
  // The wrapper no longer owns the reference GetBuffer just handed out.
  buffer->lpVtbl->Release(buffer);
  return (uint64_t)(uintptr_t)tex;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_resize(uint64_t dev_p, uint64_t p, int32_t width,
                                                       int32_t height) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxSwapchain *sc = as_swapchain(p);
  HRESULT hr;
  DWORD wait_result;
  if (!dev || !sc || width <= 0 || height <= 0) return 0;

  // All back buffers must be released before ResizeBuffers.
  swapchain_release_views(sc);
  dev->fence_value += 1;
  hr = dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  if (dev->fence->lpVtbl->GetCompletedValue(dev->fence) < dev->fence_value) {
    hr = dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value, dev->fence_event);
    set_hr(hr);
    if (FAILED(hr)) return 0;
    wait_result = WaitForSingleObject(dev->fence_event, 30000);
    if (wait_result != WAIT_OBJECT_0) {
      g_last_hr = (HRESULT)0x80004004;
      return 0;
    }
  }

  hr = sc->swapchain->lpVtbl->ResizeBuffers(sc->swapchain, 0, (UINT)width, (UINT)height,
                                            DXGI_FORMAT_UNKNOWN, 0);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  sc->width = (UINT)width;
  sc->height = (UINT)height;
  return swapchain_create_views(dev, sc) ? 1 : 0;
}

// ---------------------------------------------------------------------------
// Acceleration structures (ray queries; no state objects / SBT)
// ---------------------------------------------------------------------------

typedef struct TychoDxAccelStruct {
  ID3D12Resource *resource;
  // Identity 3x4 transform for triangle geometry: D3D12 wants a GPU address here,
  // so the identity is uploaded instead of relying on a "0 means identity" rule.
  ID3D12Resource *transform;
  D3D12_GPU_VIRTUAL_ADDRESS gpu_address;
  UINT srv_slot;
  int has_srv;
  struct TychoDxDevice *dev;
} TychoDxAccelStruct;

static TychoDxAccelStruct *as_accel(uint64_t p) {
  return (TychoDxAccelStruct *)(uintptr_t)p;
}

static ID3D12Resource *rt_buffer_create(TychoDxDevice *dev, UINT64 size, D3D12_HEAP_TYPE heap_type,
                                        D3D12_RESOURCE_STATES initial_state) {
  D3D12_HEAP_PROPERTIES heap;
  D3D12_RESOURCE_DESC desc;
  ID3D12Resource *resource = NULL;
  HRESULT hr;
  if (!dev || size == 0) return NULL;
  memset(&heap, 0, sizeof heap);
  heap.Type = heap_type;
  heap.CreationNodeMask = 1;
  heap.VisibleNodeMask = 1;
  memset(&desc, 0, sizeof desc);
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = size;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_UNKNOWN;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  // Acceleration structure buffers (result and scratch alike) are UAV-visible.
  // Without the flag the result buffer is rejected with E_INVALIDARG and the
  // scratch buffer faults the GPU during the build (device removed).
  desc.Flags = heap_type == D3D12_HEAP_TYPE_DEFAULT
                   ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS
                   : D3D12_RESOURCE_FLAG_NONE;
  hr = dev->device->lpVtbl->CreateCommittedResource(dev->device, &heap, D3D12_HEAP_FLAG_NONE,
                                                    &desc, initial_state, NULL,
                                                    &kIID_ID3D12Resource, (void **)&resource);
  set_hr(hr);
  if (FAILED(hr)) {
    fprintf(stderr, "[tycho-dx12] rt_buffer_create failed: 0x%08lX (heap=%d size=%llu state=%d)\n",
            (unsigned long)hr, (int)heap_type, (unsigned long long)size, (int)initial_state);
    return NULL;
  }
  return resource;
}

// Runs `record` on a throwaway command list and waits for the queue. Acceleration
// structure builds have no render pass, so this is the whole submission path.
static int rt_submit(TychoDxDevice *dev,
                     void (*record)(ID3D12GraphicsCommandList *list, void *ctx), void *ctx) {
  ID3D12CommandAllocator *allocator = NULL;
  ID3D12GraphicsCommandList *list = NULL;
  ID3D12CommandList *lists[1];
  HRESULT hr;
  int ok = 0;
  hr = dev->device->lpVtbl->CreateCommandAllocator(dev->device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                   &kIID_ID3D12CommandAllocator,
                                                   (void **)&allocator);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  hr = dev->device->lpVtbl->CreateCommandList(dev->device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                              allocator, NULL,
                                              &kIID_ID3D12GraphicsCommandList, (void **)&list);
  set_hr(hr);
  if (SUCCEEDED(hr) && list) {
    record(list, ctx);
    hr = list->lpVtbl->Close(list);
    set_hr(hr);
    if (SUCCEEDED(hr)) {
      lists[0] = (ID3D12CommandList *)list;
      dev->queue->lpVtbl->ExecuteCommandLists(dev->queue, 1, lists);
      dev->fence_value += 1;
      hr = dev->queue->lpVtbl->Signal(dev->queue, dev->fence, dev->fence_value);
      set_hr(hr);
      if (SUCCEEDED(hr) && dev->fence->lpVtbl->GetCompletedValue(dev->fence) < dev->fence_value) {
        hr = dev->fence->lpVtbl->SetEventOnCompletion(dev->fence, dev->fence_value,
                                                     dev->fence_event);
        if (FAILED(hr) || WaitForSingleObject(dev->fence_event, 30000) != WAIT_OBJECT_0) {
          hr = E_FAIL;
        }
      }
      ok = SUCCEEDED(hr);
    }
  }
  if (list) list->lpVtbl->Release(list);
  if (allocator) allocator->lpVtbl->Release(allocator);
  return ok;
}

typedef struct {
  ID3D12Resource *dst;
  ID3D12Resource *src;
  UINT64 size;
} TychoRtCopy;

static void rt_record_copy(ID3D12GraphicsCommandList *list, void *ctx) {
  TychoRtCopy *copy = (TychoRtCopy *)ctx;
  list->lpVtbl->CopyBufferRegion(list, copy->dst, 0, copy->src, 0, copy->size);
}

typedef struct {
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC *desc;
  ID3D12Resource *dest;
} TychoRtBuild;

static void rt_record_build(ID3D12GraphicsCommandList *list, void *ctx) {
  TychoRtBuild *build = (TychoRtBuild *)ctx;
  ID3D12GraphicsCommandList4 *list4 = NULL;
  D3D12_RESOURCE_BARRIER uav;
  HRESULT hr;
  // The build entry point lives on GraphicsCommandList4, not the base list.
  hr = list->lpVtbl->QueryInterface(list, &kIID_ID3D12GraphicsCommandList4,
                                    (void **)&list4);
  if (FAILED(hr) || !list4) {
    fprintf(stderr, "[tycho-dx12] GraphicsCommandList4 is unavailable; acceleration structures need it\n");
    return;
  }
  list4->lpVtbl->BuildRaytracingAccelerationStructure(list4, build->desc, 0, NULL);
  list4->lpVtbl->Release(list4);
  memset(&uav, 0, sizeof uav);
  uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
  uav.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
  uav.UAV.pResource = build->dest;
  list->lpVtbl->ResourceBarrier(list, 1, &uav);
}

// Allocates the result buffer, builds, and installs an SRV for ray queries.
static uint64_t accel_build(TychoDxDevice *dev,
                            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS *inputs) {
  ID3D12Device5 *device5 = ensure_device5(dev);
  TychoDxAccelStruct *accel;
  D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info;
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc;
  TychoRtBuild build;
  D3D12_SHADER_RESOURCE_VIEW_DESC srv;
  D3D12_CPU_DESCRIPTOR_HANDLE handle;
  ID3D12Resource *scratch = NULL;
  UINT slot;
  if (!device5) {
    fprintf(stderr, "[tycho-dx12] ID3D12Device5 is unavailable; ray queries need it\n");
    return 0;
  }
  if (!ensure_srv_heap(dev)) return 0;

  memset(&info, 0, sizeof info);
  device5->lpVtbl->GetRaytracingAccelerationStructurePrebuildInfo(device5, inputs, &info);
  if (info.ResultDataMaxSizeInBytes == 0) {
    fprintf(stderr, "[tycho-dx12] acceleration structure prebuild info is empty\n");
    return 0;
  }

  accel = (TychoDxAccelStruct *)calloc(1, sizeof(TychoDxAccelStruct));
  if (!accel) return 0;
  accel->dev = dev;
  accel->resource = rt_buffer_create(dev, info.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                                     D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
  scratch = rt_buffer_create(dev, info.ScratchDataSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                             D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  if (!accel->resource || !scratch) {
    if (accel->resource) accel->resource->lpVtbl->Release(accel->resource);
    if (scratch) scratch->lpVtbl->Release(scratch);
    free(accel);
    return 0;
  }
  accel->gpu_address =
      accel->resource->lpVtbl->GetGPUVirtualAddress(accel->resource);

  memset(&desc, 0, sizeof desc);
  desc.DestAccelerationStructureData = accel->gpu_address;
  desc.Inputs = *inputs;
  desc.SourceAccelerationStructureData = 0;
  desc.ScratchAccelerationStructureData =
      scratch->lpVtbl->GetGPUVirtualAddress(scratch);
  build.desc = &desc;
  build.dest = accel->resource;
  if (!rt_submit(dev, rt_record_build, &build)) {
    fprintf(stderr, "[tycho-dx12] BuildRaytracingAccelerationStructure failed: 0x%08lX\n",
            (unsigned long)g_last_hr);
    dump_info_queue(dev, "BuildRaytracingAccelerationStructure");
    accel->resource->lpVtbl->Release(accel->resource);
    scratch->lpVtbl->Release(scratch);
    free(accel);
    return 0;
  }
  scratch->lpVtbl->Release(scratch);
  {
    // A build that faults the GPU reports success here and only surfaces on the
    // next call, so ask the device directly while the context is still obvious.
    HRESULT removed = dev->device->lpVtbl->GetDeviceRemovedReason(dev->device);
    if (removed != S_OK) {
      fprintf(stderr, "[tycho-dx12] device removed after accel build: 0x%08lX\n",
              (unsigned long)removed);
      dump_info_queue(dev, "accel build");
      {
        ID3D12DeviceRemovedExtendedData *dred = NULL;
        if (SUCCEEDED(dev->device->lpVtbl->QueryInterface(
                dev->device, &kIID_ID3D12DeviceRemovedExtendedData, (void **)&dred)) &&
            dred) {
          D3D12_DRED_PAGE_FAULT_OUTPUT fault;
          memset(&fault, 0, sizeof fault);
          if (SUCCEEDED(dred->lpVtbl->GetPageFaultAllocationOutput(dred, &fault))) {
            fprintf(stderr, "[tycho-dx12] DRED page fault va=0x%llX\n",
                    (unsigned long long)fault.PageFaultVA);
            if (fault.pHeadExistingAllocationNode) {
              fprintf(stderr, "[tycho-dx12] DRED existing allocation: %s\n",
                      fault.pHeadExistingAllocationNode->ObjectNameA);
            }
          }
          dred->lpVtbl->Release(dred);
        }
      }
    }
  }

  if (dev->srv_free_count > 0) {
    dev->srv_free_count -= 1;
    slot = dev->srv_free[dev->srv_free_count];
  } else if (dev->srv_used < dev->srv_capacity) {
    slot = dev->srv_used++;
  } else {
    g_last_hr = (HRESULT)0x8007000E;
    accel->resource->lpVtbl->Release(accel->resource);
    free(accel);
    return 0;
  }
  dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(dev->srv_heap, &handle);
  handle.ptr += (SIZE_T)slot * dev->srv_increment;
  memset(&srv, 0, sizeof srv);
  srv.Format = DXGI_FORMAT_UNKNOWN;
  srv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
  srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srv.RaytracingAccelerationStructure.Location = accel->gpu_address;
  dev->device->lpVtbl->CreateShaderResourceView(dev->device, NULL, &srv, handle);
  accel->srv_slot = slot;
  accel->has_srv = 1;
  return (uint64_t)(uintptr_t)accel;
}

// One triangle geometry: the RHI raises for more than one, so the shim stays
// single-geometry until a real scene needs otherwise.
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_blas_create(uint64_t dev_p, uint64_t vertex_address,
                                                   int32_t vertex_count, int32_t vertex_stride,
                                                   uint64_t index_address, int32_t index_count,
                                                   int32_t index32, int32_t opaque) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxAccelStruct *accel;
  D3D12_RAYTRACING_GEOMETRY_DESC geometry;
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs;
  float *identity;
  void *mapped = NULL;
  if (!dev || vertex_address == 0 || vertex_count < 3 || vertex_stride <= 0) return 0;

  // Identity 3x4 (row-major), uploaded because Transform3x4 is a GPU address.
  accel = NULL;
  {
    ID3D12Resource *transform = rt_buffer_create(dev, 48, D3D12_HEAP_TYPE_UPLOAD,
                                                 D3D12_RESOURCE_STATE_GENERIC_READ);
    if (!transform) return 0;
    if (FAILED(transform->lpVtbl->Map(transform, 0, NULL, &mapped)) || !mapped) {
      transform->lpVtbl->Release(transform);
      return 0;
    }
    identity = (float *)mapped;
    identity[0] = 1.0f; identity[1] = 0.0f; identity[2] = 0.0f; identity[3] = 0.0f;
    identity[4] = 0.0f; identity[5] = 1.0f; identity[6] = 0.0f; identity[7] = 0.0f;
    identity[8] = 0.0f; identity[9] = 0.0f; identity[10] = 1.0f; identity[11] = 0.0f;

    memset(&geometry, 0, sizeof geometry);
    geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geometry.Flags = opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE
                            : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
    // 0 means identity: passing an explicit matrix is legal but makes the builder
    // consume a second buffer, and a bad address there surfaces as a TDR.
    geometry.Triangles.Transform3x4 = 0;
    geometry.Triangles.IndexFormat =
        index_count > 0 ? (index32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT)
                        : DXGI_FORMAT_UNKNOWN;
    geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    geometry.Triangles.IndexCount = (UINT)(index_count > 0 ? index_count : 0);
    geometry.Triangles.VertexCount = (UINT)vertex_count;
    geometry.Triangles.IndexBuffer = index_address;
    geometry.Triangles.VertexBuffer.StartAddress = vertex_address;
    geometry.Triangles.VertexBuffer.StrideInBytes = (UINT64)vertex_stride;

    memset(&inputs, 0, sizeof inputs);
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.NumDescs = 1;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = &geometry;

    {
      uint64_t built = accel_build(dev, &inputs);
      if (built == 0) {
        transform->lpVtbl->Release(transform);
        return 0;
      }
      accel = as_accel(built);
      accel->transform = transform;
    }
  }
  return (uint64_t)(uintptr_t)accel;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_tlas_create(uint64_t dev_p, uint64_t blas_address,
                                                   const float *transform12, int32_t custom_index,
                                                   int32_t mask) {
  TychoDxDevice *dev = as_device(dev_p);
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs;
  D3D12_RAYTRACING_INSTANCE_DESC *instance;
  ID3D12Resource *instances = NULL;
  void *mapped = NULL;
  uint64_t result;
  const UINT64 kInstanceBytes = sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
  if (!dev || blas_address == 0 || !transform12) return 0;

  // D3D12 explicitly accepts UPLOAD-heap buffers in GENERIC_READ for TLAS InstanceDescs.
  instances = rt_buffer_create(dev, kInstanceBytes, D3D12_HEAP_TYPE_UPLOAD,
                               D3D12_RESOURCE_STATE_GENERIC_READ);
  if (!instances) goto fail;
  if (FAILED(instances->lpVtbl->Map(instances, 0, NULL, &mapped)) || !mapped) goto fail;
  instance = (D3D12_RAYTRACING_INSTANCE_DESC *)mapped;
  memset(instance, 0, (size_t)kInstanceBytes);
  // `transform12` is 3x4 row-major, matching FLOAT Transform[3][4].
  memcpy(instance->Transform, transform12, sizeof(float) * 12);
  instance->InstanceID = (UINT)(custom_index & 0xFFFFFF);
  instance->InstanceMask = (UINT)(mask & 0xFF);
  instance->InstanceContributionToHitGroupIndex = 0;
  instance->Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
  instance->AccelerationStructure = blas_address;
  instances->lpVtbl->Unmap(instances, 0, NULL);

  memset(&inputs, 0, sizeof inputs);
  inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
  inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
  inputs.NumDescs = 1;
  inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
  inputs.InstanceDescs = instances->lpVtbl->GetGPUVirtualAddress(instances);

  result = accel_build(dev, &inputs);
  instances->lpVtbl->Release(instances);
  return result;

fail:
  if (instances) instances->lpVtbl->Release(instances);
  fprintf(stderr, "[tycho-dx12] TLAS instance buffer setup failed\n");
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_accel_gpu_address(uint64_t accel_p) {
  TychoDxAccelStruct *accel = as_accel(accel_p);
  return accel ? (uint64_t)accel->gpu_address : 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_accel(uint64_t cmd_p, int32_t root_index,
                                                    uint64_t accel_p, int32_t compute) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxAccelStruct *accel = as_accel(accel_p);
  D3D12_GPU_DESCRIPTOR_HANDLE gpu;
  if (!cmds || !cmds->dev || !accel || !accel->has_srv || root_index < 0) return 0;
  dx12_bind_descriptor_heaps(cmds);
  cmds->dev->srv_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &gpu);
  gpu.ptr += (SIZE_T)accel->srv_slot * cmds->dev->srv_increment;
  if (compute) {
    cmds->list->lpVtbl->SetComputeRootDescriptorTable(cmds->list, (UINT)root_index, gpu);
  } else {
    cmds->list->lpVtbl->SetGraphicsRootDescriptorTable(cmds->list, (UINT)root_index, gpu);
  }
  return 1;
}

MOONBIT_FFI_EXPORT void tycho_dx12_accel_destroy(uint64_t accel_p) {
  TychoDxAccelStruct *accel = as_accel(accel_p);
  if (!accel) return;
  if (accel->has_srv && accel->dev &&
      accel->dev->srv_free_count < TYCHO_DX12_SRV_HEAP_SIZE) {
    accel->dev->srv_free[accel->dev->srv_free_count] = accel->srv_slot;
    accel->dev->srv_free_count += 1;
  }
  if (accel->transform) accel->transform->lpVtbl->Release(accel->transform);
  if (accel->resource) accel->resource->lpVtbl->Release(accel->resource);
  free(accel);
}

// Multi-geometry BLAS build.
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_blas_create_multi(
    uint64_t dev_p, int32_t count, const uint64_t *vaddrs, const int32_t *vcounts,
    const int32_t *vstrides, const uint64_t *iaddrs, const int32_t *icounts,
    const int32_t *index32s, const int32_t *opaques) {
  TychoDxDevice *dev = as_device(dev_p);
  D3D12_RAYTRACING_GEOMETRY_DESC *geoms;
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs;
  uint64_t built;
  int i;
  if (!dev || count <= 0 || !vaddrs || !vcounts || !vstrides || !iaddrs || !icounts || !index32s ||
      !opaques) {
    return 0;
  }
  geoms = (D3D12_RAYTRACING_GEOMETRY_DESC *)calloc((size_t)count,
                                                   sizeof(D3D12_RAYTRACING_GEOMETRY_DESC));
  if (!geoms) return 0;
  for (i = 0; i < count; i++) {
    geoms[i].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geoms[i].Flags = opaques[i] ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE
                                : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
    geoms[i].Triangles.Transform3x4 = 0;
    geoms[i].Triangles.IndexFormat =
        icounts[i] > 0 ? (index32s[i] ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT)
                       : DXGI_FORMAT_UNKNOWN;
    geoms[i].Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    geoms[i].Triangles.IndexCount = (UINT)(icounts[i] > 0 ? icounts[i] : 0);
    geoms[i].Triangles.VertexCount = (UINT)vcounts[i];
    geoms[i].Triangles.IndexBuffer = iaddrs[i];
    geoms[i].Triangles.VertexBuffer.StartAddress = vaddrs[i];
    geoms[i].Triangles.VertexBuffer.StrideInBytes = (UINT64)vstrides[i];
  }
  memset(&inputs, 0, sizeof inputs);
  inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
  inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
  inputs.NumDescs = (UINT)count;
  inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
  inputs.pGeometryDescs = geoms;
  built = accel_build(dev, &inputs);
  free(geoms);
  return built;
}

// Multi-instance TLAS build.
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_tlas_create_multi(
    uint64_t dev_p, int32_t count, const uint64_t *blas_addrs, const float *transforms12,
    const int32_t *custom_indices, const int32_t *masks) {
  TychoDxDevice *dev = as_device(dev_p);
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs;
  D3D12_RAYTRACING_INSTANCE_DESC *inst;
  ID3D12Resource *instances = NULL;
  void *mapped = NULL;
  uint64_t result = 0;
  UINT64 total_bytes;
  int i;
  if (!dev || count <= 0 || !blas_addrs || !transforms12 || !custom_indices || !masks) return 0;
  total_bytes = (UINT64)count * (UINT64)sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
  instances = rt_buffer_create(dev, total_bytes, D3D12_HEAP_TYPE_UPLOAD,
                               D3D12_RESOURCE_STATE_GENERIC_READ);
  if (!instances) return 0;
  if (FAILED(instances->lpVtbl->Map(instances, 0, NULL, &mapped)) || !mapped) {
    instances->lpVtbl->Release(instances);
    return 0;
  }
  inst = (D3D12_RAYTRACING_INSTANCE_DESC *)mapped;
  memset(inst, 0, (size_t)total_bytes);
  for (i = 0; i < count; i++) {
    memcpy(inst[i].Transform, transforms12 + i * 12, sizeof(float) * 12);
    inst[i].InstanceID = (UINT)(custom_indices[i] & 0xFFFFFF);
    inst[i].InstanceMask = (UINT)(masks[i] & 0xFF);
    inst[i].InstanceContributionToHitGroupIndex = 0;
    inst[i].Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
    inst[i].AccelerationStructure = blas_addrs[i];
  }
  instances->lpVtbl->Unmap(instances, 0, NULL);
  memset(&inputs, 0, sizeof inputs);
  inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
  inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
  inputs.NumDescs = (UINT)count;
  inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
  inputs.InstanceDescs = instances->lpVtbl->GetGPUVirtualAddress(instances);
  result = accel_build(dev, &inputs);
  instances->lpVtbl->Release(instances);
  return result;
}

// ---------------------------------------------------------------------------
// Explicit Fences & Async Command Submission
// ---------------------------------------------------------------------------

typedef struct TychoDxFence {
  ID3D12Fence *fence;
  HANDLE event;
  UINT64 target;
} TychoDxFence;

static TychoDxFence *as_fence(uint64_t p) { return (TychoDxFence *)(uintptr_t)p; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_fence_create(uint64_t dev_p, int32_t signaled) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxFence *f;
  UINT64 init_val = signaled ? 1ULL : 0ULL;
  HRESULT hr;
  if (!dev || !dev->device) return 0;
  f = (TychoDxFence *)calloc(1, sizeof(TychoDxFence));
  if (!f) return 0;
  hr = dev->device->lpVtbl->CreateFence(dev->device, init_val, D3D12_FENCE_FLAG_NONE,
                                        &kIID_ID3D12Fence, (void **)&f->fence);
  set_hr(hr);
  if (FAILED(hr)) {
    free(f);
    return 0;
  }
  f->event = CreateEventW(NULL, FALSE, FALSE, NULL);
  if (!f->event) {
    f->fence->lpVtbl->Release(f->fence);
    free(f);
    return 0;
  }
  f->target = init_val;
  return (uint64_t)(uintptr_t)f;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fence_wait(uint64_t fence_p) {
  TychoDxFence *f = as_fence(fence_p);
  if (!f || !f->fence) return 0;
  if (f->fence->lpVtbl->GetCompletedValue(f->fence) < f->target) {
    HRESULT hr = f->fence->lpVtbl->SetEventOnCompletion(f->fence, f->target, f->event);
    set_hr(hr);
    if (FAILED(hr)) return 0;
    if (WaitForSingleObject(f->event, 30000) != WAIT_OBJECT_0) return 0;
  }
  return 1;
}

MOONBIT_FFI_EXPORT void tycho_dx12_fence_reset(uint64_t fence_p) {
  TychoDxFence *f = as_fence(fence_p);
  (void)f;
  // D3D12 fences are monotonically increasing; next submit bumps `target`.
}

MOONBIT_FFI_EXPORT void tycho_dx12_fence_destroy(uint64_t fence_p) {
  TychoDxFence *f = as_fence(fence_p);
  if (!f) return;
  if (f->event) CloseHandle(f->event);
  if (f->fence) f->fence->lpVtbl->Release(f->fence);
  free(f);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_commands_submit_fence(uint64_t dev_p, uint64_t cmd_p,
                                                            uint64_t fence_p) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxFence *f = as_fence(fence_p);
  HRESULT hr;
  if (!dev || !cmds) return 0;
  dx12_commands_reset_buffer_states(cmds);
  hr = cmds->list->lpVtbl->Close(cmds->list);
  set_hr(hr);
  if (FAILED(hr)) return 0;
  dev->queue->lpVtbl->ExecuteCommandLists(dev->queue, 1,
                                          (ID3D12CommandList *const *)&cmds->list);
  if (f && f->fence) {
    f->target += 1;
    hr = dev->queue->lpVtbl->Signal(dev->queue, f->fence, f->target);
    set_hr(hr);
    if (FAILED(hr)) return 0;
  }
  return 1;
}

// ---------------------------------------------------------------------------
// Bindless Descriptor Tables (contiguous block in device SRV + Sampler heaps)
// ---------------------------------------------------------------------------

typedef struct TychoDxBindlessHeap {
  TychoDxDevice *dev;
  UINT srv_base;
  UINT samp_base;
  UINT capacity;
  uint8_t *used;
  TychoDxTexture **textures;
} TychoDxBindlessHeap;

static TychoDxBindlessHeap *as_bindless(uint64_t p) {
  return (TychoDxBindlessHeap *)(uintptr_t)p;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_bindless_create(uint64_t dev_p, int32_t capacity) {
  TychoDxDevice *dev = as_device(dev_p);
  TychoDxBindlessHeap *bh;
  D3D12_CPU_DESCRIPTOR_HANDLE srv_start, samp_start;
  D3D12_SHADER_RESOURCE_VIEW_DESC null_srv;
  D3D12_SAMPLER_DESC def_samp;
  UINT srv_base = 0, samp_base = 0, eff_cap = 0, i;
  int reused = 0, fi;
  if (!dev || capacity <= 0) return 0;
  if (!ensure_srv_heap(dev)) return 0;

  for (fi = 0; fi < dev->bindless_free_count; fi++) {
    if (dev->bindless_free_cap[fi] >= (UINT)capacity) {
      srv_base = dev->bindless_free_srv[fi];
      samp_base = dev->bindless_free_samp[fi];
      eff_cap = dev->bindless_free_cap[fi];
      dev->bindless_free_count--;
      dev->bindless_free_srv[fi] = dev->bindless_free_srv[dev->bindless_free_count];
      dev->bindless_free_samp[fi] = dev->bindless_free_samp[dev->bindless_free_count];
      dev->bindless_free_cap[fi] = dev->bindless_free_cap[dev->bindless_free_count];
      reused = 1;
      break;
    }
  }
  if (!reused) {
    UINT srv_avail = dev->srv_used + 128U < dev->srv_capacity
                         ? (dev->srv_capacity - dev->srv_used - 128U)
                         : 0U;
    UINT samp_avail = dev->sampler_used + 32U < dev->sampler_capacity
                          ? (dev->sampler_capacity - dev->sampler_used - 32U)
                          : 0U;
    UINT avail = srv_avail < samp_avail ? srv_avail : samp_avail;
    eff_cap = (UINT)capacity <= avail ? (UINT)capacity : avail;
    if (eff_cap < 64U) {
      // Fall back to largest freed block if fresh space is exhausted.
      int best = -1;
      for (fi = 0; fi < dev->bindless_free_count; fi++) {
        if (best < 0 || dev->bindless_free_cap[fi] > dev->bindless_free_cap[best]) {
          best = fi;
        }
      }
      if (best >= 0 && dev->bindless_free_cap[best] >= 64U) {
        srv_base = dev->bindless_free_srv[best];
        samp_base = dev->bindless_free_samp[best];
        eff_cap = dev->bindless_free_cap[best];
        dev->bindless_free_count--;
        dev->bindless_free_srv[best] = dev->bindless_free_srv[dev->bindless_free_count];
        dev->bindless_free_samp[best] = dev->bindless_free_samp[dev->bindless_free_count];
        dev->bindless_free_cap[best] = dev->bindless_free_cap[dev->bindless_free_count];
        reused = 1;
      } else {
        g_last_hr = (HRESULT)0x8007000E;
        return 0;
      }
    }
    if (!reused) {
      srv_base = dev->srv_used;
      samp_base = dev->sampler_used;
      dev->srv_used += eff_cap;
      dev->sampler_used += eff_cap;
    }
  }

  bh = (TychoDxBindlessHeap *)calloc(1, sizeof(TychoDxBindlessHeap));
  if (!bh) return 0;
  bh->used = (uint8_t *)calloc((size_t)eff_cap, 1);
  bh->textures = (TychoDxTexture **)calloc((size_t)eff_cap, sizeof(TychoDxTexture *));
  if (!bh->used || !bh->textures) {
    free(bh->used);
    free(bh->textures);
    free(bh);
    return 0;
  }
  bh->dev = dev;
  bh->srv_base = srv_base;
  bh->samp_base = samp_base;
  bh->capacity = eff_cap;

  // Populate every slot with a valid null 2D SRV and default linear sampler so
  // unbounded space1 tables pass D3D12 Debug Layer validation.
  memset(&null_srv, 0, sizeof null_srv);
  null_srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  null_srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  null_srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  null_srv.Texture2D.MipLevels = 1;

  memset(&def_samp, 0, sizeof def_samp);
  def_samp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
  def_samp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  def_samp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  def_samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  def_samp.MaxAnisotropy = 1;
  def_samp.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
  def_samp.MaxLOD = D3D12_FLOAT32_MAX;

  dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(dev->srv_heap, &srv_start);
  dev->sampler_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(dev->sampler_heap, &samp_start);
  for (i = 0; i < bh->capacity; i++) {
    D3D12_CPU_DESCRIPTOR_HANDLE sh = srv_start;
    D3D12_CPU_DESCRIPTOR_HANDLE th = samp_start;
    sh.ptr += (SIZE_T)(bh->srv_base + i) * dev->srv_increment;
    th.ptr += (SIZE_T)(bh->samp_base + i) * dev->sampler_increment;
    dev->device->lpVtbl->CreateShaderResourceView(dev->device, NULL, &null_srv, sh);
    dev->device->lpVtbl->CreateSampler(dev->device, &def_samp, th);
  }
  return (uint64_t)(uintptr_t)bh;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_bindless_register(uint64_t heap_p, uint64_t tex_p,
                                                        uint64_t samp_p) {
  TychoDxBindlessHeap *bh = as_bindless(heap_p);
  TychoDxTexture *tex = as_texture(tex_p);
  TychoDxSampler *samp = as_sampler(samp_p);
  D3D12_CPU_DESCRIPTOR_HANDLE sh, th;
  D3D12_SHADER_RESOURCE_VIEW_DESC srv_desc;
  D3D12_SAMPLER_DESC def_samp;
  UINT idx;
  if (!bh || !bh->dev || !tex || !tex->resource) return -1;
  for (idx = 0; idx < bh->capacity; idx++) {
    if (!bh->used[idx]) break;
  }
  if (idx >= bh->capacity) return -1;
  bh->used[idx] = 1;
  bh->textures[idx] = tex;

  bh->dev->srv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(bh->dev->srv_heap, &sh);
  sh.ptr += (SIZE_T)(bh->srv_base + idx) * bh->dev->srv_increment;
  dx12_fill_texture_srv_desc(tex, &srv_desc);
  bh->dev->device->lpVtbl->CreateShaderResourceView(bh->dev->device, tex->resource, &srv_desc, sh);

  bh->dev->sampler_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(bh->dev->sampler_heap, &th);
  th.ptr += (SIZE_T)(bh->samp_base + idx) * bh->dev->sampler_increment;
  if (samp) {
    bh->dev->device->lpVtbl->CreateSampler(bh->dev->device, &samp->desc, th);
  } else {
    memset(&def_samp, 0, sizeof def_samp);
    def_samp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    def_samp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    def_samp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    def_samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    def_samp.MaxAnisotropy = 1;
    def_samp.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    def_samp.MaxLOD = D3D12_FLOAT32_MAX;
    bh->dev->device->lpVtbl->CreateSampler(bh->dev->device, &def_samp, th);
  }
  return (int32_t)idx;
}

MOONBIT_FFI_EXPORT void tycho_dx12_bindless_unregister(uint64_t heap_p, int32_t index) {
  TychoDxBindlessHeap *bh = as_bindless(heap_p);
  if (!bh || index < 0 || (UINT)index >= bh->capacity) return;
  bh->used[index] = 0;
  bh->textures[index] = NULL;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_bindless(uint64_t cmd_p, int32_t srv_root,
                                                       int32_t samp_root, uint64_t heap_p) {
  TychoDxCommands *cmds = as_commands(cmd_p);
  TychoDxBindlessHeap *bh = as_bindless(heap_p);
  D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu, samp_gpu;
  UINT i;
  if (!cmds || !cmds->dev || !bh || srv_root < 0 || samp_root < 0) return 0;
  for (i = 0; i < bh->capacity; i++) {
    TychoDxTexture *t = bh->textures[i];
    if (bh->used[i] && t && t->resource && t != cmds->depth &&
        t != cmds->targets[1] && t != cmds->targets[2] && t != cmds->targets[3]) {
      texture_transition(t, t->is_depth ? TYCHO_DX12_STATE_DEPTH_READ
                                        : TYCHO_DX12_STATE_SHADER_RESOURCE,
                         cmds->list);
    }
  }
  dx12_bind_descriptor_heaps(cmds);
  cmds->dev->srv_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->srv_heap, &srv_gpu);
  srv_gpu.ptr += (SIZE_T)bh->srv_base * cmds->dev->srv_increment;
  cmds->list->lpVtbl->SetGraphicsRootDescriptorTable(cmds->list, (UINT)srv_root, srv_gpu);
  cmds->dev->sampler_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(cmds->dev->sampler_heap,
                                                                      &samp_gpu);
  samp_gpu.ptr += (SIZE_T)bh->samp_base * cmds->dev->sampler_increment;
  cmds->list->lpVtbl->SetGraphicsRootDescriptorTable(cmds->list, (UINT)samp_root, samp_gpu);
  return 1;
}

MOONBIT_FFI_EXPORT void tycho_dx12_bindless_destroy(uint64_t heap_p) {
  TychoDxBindlessHeap *bh = as_bindless(heap_p);
  if (!bh) return;
  if (bh->dev) {
    if (bh->srv_base + bh->capacity == bh->dev->srv_used &&
        bh->samp_base + bh->capacity == bh->dev->sampler_used) {
      bh->dev->srv_used = bh->srv_base;
      bh->dev->sampler_used = bh->samp_base;
    } else if (bh->dev->bindless_free_count < 16) {
      int k = bh->dev->bindless_free_count++;
      bh->dev->bindless_free_srv[k] = bh->srv_base;
      bh->dev->bindless_free_samp[k] = bh->samp_base;
      bh->dev->bindless_free_cap[k] = bh->capacity;
    }
  }
  free(bh->used);
  free(bh->textures);
  free(bh);
}

#else  // !defined(_WIN32)

// Non-Windows hosts: keep the package buildable, every entry point reports
// "no Direct3D 12 here" so callers can SKIP instead of failing.

MOONBIT_FFI_EXPORT int32_t tycho_dx12_init(void) { return 0; }

MOONBIT_FFI_EXPORT int32_t tycho_dx12_last_error(void) { return 0; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_as_ptr(const void *p) {
  return (uint64_t)(uintptr_t)p;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_com_query_interface(uint64_t obj, uint64_t riid,
                                                          uint64_t ppv_out) {
  (void)obj;
  (void)riid;
  (void)ppv_out;
  return -1;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_com_add_ref(uint64_t obj) {
  (void)obj;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_com_release(uint64_t obj) {
  (void)obj;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_device(uint64_t adapter, int32_t feature_level,
                                                       uint64_t riid, uint64_t ppv) {
  (void)adapter; (void)feature_level; (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_get_debug_interface(uint64_t riid, uint64_t ppv) {
  (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_serialize_root_signature(uint64_t desc, int32_t version,
                                                                  uint64_t pp_blob,
                                                                  uint64_t pp_err) {
  (void)desc; (void)version; (void)pp_blob; (void)pp_err;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_root_signature_deserializer(
    uint64_t src, int64_t src_bytes, uint64_t riid, uint64_t ppv) {
  (void)src; (void)src_bytes; (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_serialize_versioned_root_signature(
    uint64_t desc, uint64_t pp_blob, uint64_t pp_err) {
  (void)desc; (void)pp_blob; (void)pp_err;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_versioned_root_signature_deserializer(
    uint64_t src, int64_t src_bytes, uint64_t riid, uint64_t ppv) {
  (void)src; (void)src_bytes; (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t
tycho_dx12_fn_create_versioned_root_signature_deserializer_from_subobject_in_library(
    uint64_t src, int64_t src_bytes, uint64_t name_wstr, uint64_t riid, uint64_t ppv) {
  (void)src; (void)src_bytes; (void)name_wstr; (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_enable_experimental_features(
    int32_t num, uint64_t riids, uint64_t configs, uint64_t config_sizes) {
  (void)num; (void)riids; (void)configs; (void)config_sizes;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_get_interface(uint64_t rclsid, uint64_t riid,
                                                       uint64_t ppv) {
  (void)rclsid; (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_dxgi_factory(uint64_t riid, uint64_t ppv) {
  (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_dxgi_factory1(uint64_t riid, uint64_t ppv) {
  (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_create_dxgi_factory2(int32_t flags, uint64_t riid,
                                                               uint64_t ppv) {
  (void)flags; (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_dxgi_get_debug_interface1(int32_t flags, uint64_t riid,
                                                                   uint64_t ppv) {
  (void)flags; (void)riid; (void)ppv;
  return -1;
}
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_dxgi_declare_adapter_removal_support(void) { return -1; }
MOONBIT_FFI_EXPORT int32_t tycho_dx12_fn_dxgi_disable_vblank_virtualization(void) { return -1; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_create_event(void) { return 0; }
MOONBIT_FFI_EXPORT int32_t tycho_dx12_wait_event(uint64_t h, int32_t timeout_ms) {
  (void)h; (void)timeout_ms;
  return -1;
}
MOONBIT_FFI_EXPORT void tycho_dx12_close_handle(uint64_t h) { (void)h; }
MOONBIT_FFI_EXPORT uint32_t tycho_dx12_read_u32(uint64_t ptr, int32_t byte_offset) {
  uint32_t val = 0;
  if (ptr) memcpy(&val, (const uint8_t *)(uintptr_t)ptr + byte_offset, sizeof val);
  return val;
}
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_read_u64(uint64_t ptr, int32_t byte_offset) {
  uint64_t val = 0;
  if (ptr) memcpy(&val, (const uint8_t *)(uintptr_t)ptr + byte_offset, sizeof val);
  return val;
}
MOONBIT_FFI_EXPORT void tycho_dx12_write_u32(uint64_t ptr, int32_t byte_offset, uint32_t val) {
  if (ptr) memcpy((uint8_t *)(uintptr_t)ptr + byte_offset, &val, sizeof val);
}
MOONBIT_FFI_EXPORT void tycho_dx12_write_u64(uint64_t ptr, int32_t byte_offset, uint64_t val) {
  if (ptr) memcpy((uint8_t *)(uintptr_t)ptr + byte_offset, &val, sizeof val);
}
MOONBIT_FFI_EXPORT void tycho_dx12_memcpy_ptr(uint64_t dst, uint64_t src, int32_t bytes) {
  if (dst && src && bytes > 0) memcpy((void *)(uintptr_t)dst, (const void *)(uintptr_t)src, (size_t)bytes);
}
MOONBIT_FFI_EXPORT uint64_t tycho_dx12_alloc(int32_t bytes) {
  if (bytes <= 0) return 0;
  return (uint64_t)(uintptr_t)calloc(1, (size_t)bytes);
}
MOONBIT_FFI_EXPORT void tycho_dx12_free(uint64_t ptr) {
  if (ptr) free((void *)(uintptr_t)ptr);
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_env_requests_warp(void) { return 0; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_device_create(int32_t use_warp, int32_t debug) {
  (void)use_warp;
  (void)debug;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_device_destroy(uint64_t p) { (void)p; }

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_validation_errors(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_wait_idle(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_is_warp(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_device_raw(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_shader_model(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_mesh_tier(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_device_raytracing_tier(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_commands_create(uint64_t dev) {
  (void)dev;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_commands_destroy(uint64_t p) { (void)p; }

MOONBIT_FFI_EXPORT int32_t tycho_dx12_commands_begin(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_transition(uint64_t cmd, uint64_t tex, int32_t state) {
  (void)cmd;
  (void)tex;
  (void)state;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_texture_state(uint64_t tex) {
  (void)tex;
  return -1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_clear(uint64_t cmd, uint64_t tex, float r, float g,
                                                float b, float a) {
  (void)cmd;
  (void)tex;
  (void)r;
  (void)g;
  (void)b;
  (void)a;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_pipeline(uint64_t cmd, uint64_t pipe) {
  (void)cmd;
  (void)pipe;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_draw(uint64_t cmd, uint64_t tex, int32_t vertices,
                                              int32_t instances, int32_t flip_y) {
  (void)cmd;
  (void)tex;
  (void)vertices;
  (void)instances;
  (void)flip_y;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_draw_instanced(uint64_t cmd, uint64_t tex,
                                                         int32_t vertices, int32_t instances,
                                                         int32_t first_vertex,
                                                         int32_t first_instance, int32_t flip_y) {
  (void)cmd;
  (void)tex;
  (void)vertices;
  (void)instances;
  (void)first_vertex;
  (void)first_instance;
  (void)flip_y;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_draw_indexed(uint64_t cmd, uint64_t tex,
                                                       int32_t index_count, int32_t instances,
                                                       int32_t first_index,
                                                       int32_t vertex_offset,
                                                       int32_t flip_y) {
  (void)cmd;
  (void)tex;
  (void)index_count;
  (void)instances;
  (void)first_index;
  (void)vertex_offset;
  (void)flip_y;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_draw_indexed_instanced(
    uint64_t cmd, uint64_t tex, int32_t index_count, int32_t instances, int32_t first_index,
    int32_t vertex_offset, int32_t first_instance, int32_t flip_y) {
  (void)cmd;
  (void)tex;
  (void)index_count;
  (void)instances;
  (void)first_index;
  (void)vertex_offset;
  (void)first_instance;
  (void)flip_y;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_extra_targets(uint64_t cmd, uint64_t t1,
                                                            uint64_t t2, uint64_t t3) {
  (void)cmd;
  (void)t1;
  (void)t2;
  (void)t3;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_bind_vertex(uint64_t cmd, int32_t slot,
                                                      uint64_t gpu_address, int32_t size,
                                                      int32_t stride) {
  (void)cmd;
  (void)slot;
  (void)gpu_address;
  (void)size;
  (void)stride;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_bind_index(uint64_t cmd, uint64_t gpu_address,
                                                     int32_t size, int32_t index32) {
  (void)cmd;
  (void)gpu_address;
  (void)size;
  (void)index32;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_cbv(uint64_t cmd, int32_t index,
                                                  uint64_t gpu_address) {
  (void)cmd;
  (void)index;
  (void)gpu_address;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_cbv(uint64_t cmd, int32_t index,
                                                          uint64_t gpu_address) {
  (void)cmd;
  (void)index;
  (void)gpu_address;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_buffer_create(uint64_t dev, int32_t size) {
  (void)dev;
  (void)size;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_buffer_write(uint64_t buf, int32_t offset,
                                                   const uint8_t *data, int32_t len) {
  (void)buf;
  (void)offset;
  (void)data;
  (void)len;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_buffer_write_floats(uint64_t buf, int32_t offset,
                                                          const float *data, int32_t count) {
  (void)buf;
  (void)offset;
  (void)data;
  (void)count;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_buffer_gpu_address(uint64_t buf) {
  (void)buf;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_buffer_size(uint64_t buf) {
  (void)buf;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_buffer_destroy(uint64_t buf) { (void)buf; }

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_root_constants_bytes(uint64_t cmd, int32_t index,
                                                                   const void *data,
                                                                   int32_t words) {
  (void)cmd;
  (void)index;
  (void)data;
  (void)words;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_root_constants_bytes_offset(
    uint64_t cmd, int32_t index, const void *data, int32_t words, int32_t word_offset) {
  (void)cmd;
  (void)index;
  (void)data;
  (void)words;
  (void)word_offset;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_root_constants_bytes(
    uint64_t cmd, int32_t index, const void *data, int32_t words) {
  (void)cmd;
  (void)index;
  (void)data;
  (void)words;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_root_constants_bytes_offset(
    uint64_t cmd, int32_t index, const void *data, int32_t words, int32_t word_offset) {
  (void)cmd;
  (void)index;
  (void)data;
  (void)words;
  (void)word_offset;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_buffer_download(uint64_t dev, uint64_t buf, uint8_t *dst,
                                                      int32_t size) {
  (void)dev;
  (void)buf;
  (void)dst;
  (void)size;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_root_constants(uint64_t cmd, int32_t index,
                                                             const uint32_t *data,
                                                             int32_t count) {
  (void)cmd;
  (void)index;
  (void)data;
  (void)count;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_root_constants_offset(uint64_t cmd, int32_t index,
                                                                    const uint32_t *data,
                                                                    int32_t count,
                                                                    int32_t word_offset) {
  (void)cmd;
  (void)index;
  (void)data;
  (void)count;
  (void)word_offset;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_root_constants(uint64_t cmd, int32_t index,
                                                                     const uint32_t *data,
                                                                     int32_t count) {
  (void)cmd;
  (void)index;
  (void)data;
  (void)count;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_root_constants_offset(
    uint64_t cmd, int32_t index, const uint32_t *data, int32_t count, int32_t word_offset) {
  (void)cmd;
  (void)index;
  (void)data;
  (void)count;
  (void)word_offset;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_storage_buffer_create(uint64_t dev, int32_t size) {
  (void)dev;
  (void)size;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_buffer_uav(uint64_t cmd, int32_t root_index,
                                                         uint64_t buf) {
  (void)cmd;
  (void)root_index;
  (void)buf;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_readback_buffer_create(uint64_t dev, int32_t size) {
  (void)dev;
  (void)size;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_copy_buffer(uint64_t cmd, uint64_t src, uint64_t dst,
                                                      int32_t size) {
  (void)cmd;
  (void)src;
  (void)dst;
  (void)size;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_execute_indirect_counted(
    uint64_t cmd, uint64_t tex, int32_t kind, uint64_t arg_buffer, int32_t arg_offset,
    int32_t max_count, uint64_t count_buffer, int32_t count_offset, int32_t flip_y) {
  (void)cmd;
  (void)tex;
  (void)kind;
  (void)arg_buffer;
  (void)arg_offset;
  (void)max_count;
  (void)count_buffer;
  (void)count_offset;
  (void)flip_y;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_mesh_pipeline_create(
    uint64_t dev, const uint8_t *ms, int32_t ms_len, const uint8_t *ps, int32_t ps_len,
    int32_t color_format, int32_t depth_enable, int32_t depth_write, int32_t flip_y) {
  (void)dev;
  (void)ms;
  (void)ms_len;
  (void)ps;
  (void)ps_len;
  (void)color_format;
  (void)depth_enable;
  (void)depth_write;
  (void)flip_y;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_dispatch_mesh(uint64_t cmd, uint64_t tex, int32_t x,
                                                        int32_t y, int32_t z, int32_t flip_y) {
  (void)cmd;
  (void)tex;
  (void)x;
  (void)y;
  (void)z;
  (void)flip_y;
  return 0;
}


MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_copy_to_readback(uint64_t cmd, uint64_t tex,
                                                           uint64_t rb) {
  (void)cmd;
  (void)tex;
  (void)rb;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_commands_execute_wait(uint64_t dev, uint64_t cmd) {
  (void)dev;
  (void)cmd;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_pipeline_create(uint64_t dev, const uint8_t *vs,
                                                       int32_t vs_len, const uint8_t *ps,
                                                       int32_t ps_len, int32_t cbv_count,
                                                       int32_t flip_y, int32_t depth_enable,
                                                       int32_t depth_write,
                                                       int32_t srv_tables,
                                                       int32_t push_bytes,
                                                       int32_t color_count,
                                                       const int32_t *color_formats,
                                                       int32_t input_count,
                                                       const int32_t *inputs) {
  (void)dev;
  (void)vs;
  (void)vs_len;
  (void)ps;
  (void)ps_len;
  (void)cbv_count;
  (void)flip_y;
  (void)depth_enable;
  (void)depth_write;
  (void)srv_tables;
  (void)push_bytes;
  (void)input_count;
  (void)inputs;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_pipeline_destroy(uint64_t p) { (void)p; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_texture_create(uint64_t dev, int32_t width,
                                                      int32_t height, int32_t format) {
  (void)dev;
  (void)width;
  (void)height;
  (void)format;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_texture_destroy(uint64_t p) { (void)p; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_depth_create(uint64_t dev, int32_t width, int32_t height,
                                                    int32_t format) {
  (void)dev;
  (void)width;
  (void)height;
  (void)format;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_depth(uint64_t cmd, uint64_t tex) {
  (void)cmd;
  (void)tex;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_clear_depth(uint64_t cmd, uint64_t tex, float depth) {
  (void)cmd;
  (void)tex;
  (void)depth;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_texture_create_uploaded(uint64_t dev, int32_t width,
                                                               int32_t height,
                                                               const uint8_t *pixels,
                                                               int32_t pixel_bytes,
                                                               int32_t format) {
  (void)dev;
  (void)width;
  (void)height;
  (void)pixels;
  (void)pixel_bytes;
  (void)format;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_texture(uint64_t cmd, int32_t root_index,
                                                      int32_t sampler_root, uint64_t tex,
                                                      uint64_t sampler) {
  (void)cmd;
  (void)root_index;
  (void)sampler_root;
  (void)tex;
  (void)sampler;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_sampler_create(uint64_t dev, int32_t filter,
                                                      int32_t address, float anisotropy,
                                                      float min_lod, float max_lod,
                                                      float mip_lod_bias) {
  (void)dev;
  (void)filter;
  (void)address;
  (void)anisotropy;
  (void)min_lod;
  (void)max_lod;
  (void)mip_lod_bias;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_sampler_destroy(uint64_t sampler) { (void)sampler; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_storage_texture_create(uint64_t dev, int32_t width,
                                                              int32_t height) {
  (void)dev;
  (void)width;
  (void)height;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_compute_pipeline_create(uint64_t dev, const uint8_t *cs,
                                                               int32_t cs_len, int32_t cbv_count,
                                                               int32_t uav_tables,
                                                               int32_t accel_tables,
                                                               int32_t push_bytes) {
  (void)dev;
  (void)cs;
  (void)cs_len;
  (void)cbv_count;
  (void)uav_tables;
  (void)accel_tables;
  (void)push_bytes;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_compute_pipeline(uint64_t cmd, uint64_t pipe) {
  (void)cmd;
  (void)pipe;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_uav(uint64_t cmd, int32_t root_index,
                                                  uint64_t tex) {
  (void)cmd;
  (void)root_index;
  (void)tex;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_dispatch(uint64_t cmd, int32_t x, int32_t y,
                                                   int32_t z) {
  (void)cmd;
  (void)x;
  (void)y;
  (void)z;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_buffer_heap_create(uint64_t dev, int32_t size) {
  (void)dev;
  (void)size;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_buffer_heap_destroy(uint64_t heap) { (void)heap; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_buffer_place(uint64_t heap, int32_t offset,
                                                    int32_t size) {
  (void)heap;
  (void)offset;
  (void)size;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_execute_indirect(uint64_t cmd, uint64_t tex,
                                                           int32_t kind, uint64_t arg_buffer,
                                                           int32_t arg_offset, int32_t max_count,
                                                           int32_t flip_y) {
  (void)cmd;
  (void)tex;
  (void)kind;
  (void)arg_buffer;
  (void)arg_offset;
  (void)max_count;
  (void)flip_y;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_timestamp_pool_create(uint64_t dev, int32_t count) {
  (void)dev;
  (void)count;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_write_timestamp(uint64_t cmd, uint64_t pool,
                                                          int32_t index) {
  (void)cmd;
  (void)pool;
  (void)index;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_resolve_timestamps(uint64_t cmd, uint64_t pool) {
  (void)cmd;
  (void)pool;
  return 0;
}

MOONBIT_FFI_EXPORT int64_t tycho_dx12_timestamp_read(uint64_t pool, int32_t index) {
  (void)pool;
  (void)index;
  return -1;
}

MOONBIT_FFI_EXPORT int64_t tycho_dx12_timestamp_frequency(uint64_t pool) {
  (void)pool;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_timestamp_pool_count(uint64_t pool) {
  (void)pool;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_timestamp_pool_destroy(uint64_t pool) { (void)pool; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_readback_create(uint64_t dev, int32_t width,
                                                       int32_t height) {
  (void)dev;
  (void)width;
  (void)height;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_readback_destroy(uint64_t p) { (void)p; }

MOONBIT_FFI_EXPORT moonbit_bytes_t tycho_dx12_readback_bytes(uint64_t p) {
  (void)p;
  return moonbit_make_bytes(0, 0);
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_swapchain_create(uint64_t dev, uint64_t hwnd,
                                                        int32_t width, int32_t height) {
  (void)dev;
  (void)hwnd;
  (void)width;
  (void)height;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_swapchain_destroy(uint64_t p) { (void)p; }

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_width(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_height(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_current_index(uint64_t p) {
  (void)p;
  return -1;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_present(uint64_t p) {
  (void)p;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_swapchain_target(uint64_t p, int32_t index) {
  (void)p;
  (void)index;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_swapchain_resize(uint64_t dev, uint64_t p, int32_t width,
                                                       int32_t height) {
  (void)dev;
  (void)p;
  (void)width;
  (void)height;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_blas_create(uint64_t dev, uint64_t vertex_address,
                                                   int32_t vertex_count, int32_t vertex_stride,
                                                   uint64_t index_address, int32_t index_count,
                                                   int32_t index32, int32_t opaque) {
  (void)dev;
  (void)vertex_address;
  (void)vertex_count;
  (void)vertex_stride;
  (void)index_address;
  (void)index_count;
  (void)index32;
  (void)opaque;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_tlas_create(uint64_t dev, uint64_t blas_address,
                                                   const float *transform12, int32_t custom_index,
                                                   int32_t mask) {
  (void)dev;
  (void)blas_address;
  (void)transform12;
  (void)custom_index;
  (void)mask;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_accel(uint64_t cmd, int32_t root_index,
                                                    uint64_t accel, int32_t compute) {
  (void)cmd;
  (void)root_index;
  (void)accel;
  (void)compute;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_accel_destroy(uint64_t accel) { (void)accel; }

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_accel_gpu_address(uint64_t accel) {
  (void)accel;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_blit(uint64_t cmd_p, uint64_t src_p, uint64_t dst_p,
                                               int32_t linear) {
  (void)cmd_p;
  (void)src_p;
  (void)dst_p;
  (void)linear;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_clear_depth_stencil(uint64_t cmd_p, uint64_t tex_p,
                                                              int32_t clear_depth, float depth,
                                                              int32_t clear_stencil,
                                                              int32_t stencil) {
  (void)cmd_p;
  (void)tex_p;
  (void)clear_depth;
  (void)depth;
  (void)clear_stencil;
  (void)stencil;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_copy_to_readback_mip(uint64_t cmd_p, uint64_t tex_p,
                                                               uint64_t rb_p, int32_t mip,
                                                               int32_t layer) {
  (void)cmd_p;
  (void)tex_p;
  (void)rb_p;
  (void)mip;
  (void)layer;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_reset_viewport_scissor(uint64_t cmd_p) {
  (void)cmd_p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_resolve(uint64_t cmd_p, uint64_t src_p, uint64_t dst_p) {
  (void)cmd_p;
  (void)src_p;
  (void)dst_p;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_buffer_srv(uint64_t cmd_p, int32_t root_index,
                                                         uint64_t buf_p, int32_t offset,
                                                         int32_t size, int32_t compute) {
  (void)cmd_p;
  (void)root_index;
  (void)buf_p;
  (void)offset;
  (void)size;
  (void)compute;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_buffer_uav_ex(uint64_t cmd_p, int32_t root_index,
                                                            uint64_t buf_p, int32_t offset,
                                                            int32_t size) {
  (void)cmd_p;
  (void)root_index;
  (void)buf_p;
  (void)offset;
  (void)size;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_scissor(uint64_t cmd_p, int32_t x, int32_t y,
                                                      int32_t w, int32_t h) {
  (void)cmd_p;
  (void)x;
  (void)y;
  (void)w;
  (void)h;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_stencil_ref(uint64_t cmd_p, int32_t ref_val) {
  (void)cmd_p;
  (void)ref_val;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_viewport(uint64_t cmd_p, float x, float y, float w,
                                                       float h, int32_t flip_y) {
  (void)cmd_p;
  (void)x;
  (void)y;
  (void)w;
  (void)h;
  (void)flip_y;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_uav_barrier(uint64_t cmd_p) {
  (void)cmd_p;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_compute_pipeline_create_ex(
    uint64_t dev_p, const uint8_t *cs, int32_t cs_len, int32_t cbv_count, const int32_t *cbv_regs,
    int32_t storage_count, const int32_t *storage_regs, int32_t storage_srv_mask,
    int32_t image_count, const int32_t *image_regs, int32_t accel_count, const int32_t *accel_regs,
    int32_t push_bytes) {
  (void)dev_p;
  (void)cs;
  (void)cs_len;
  (void)cbv_count;
  (void)cbv_regs;
  (void)storage_count;
  (void)storage_regs;
  (void)storage_srv_mask;
  (void)image_count;
  (void)image_regs;
  (void)accel_count;
  (void)accel_regs;
  (void)push_bytes;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_dxil_psv0_storage_srv_mask(const uint8_t *bc, int32_t len,
                                                                 const int32_t *regs,
                                                                 int32_t count) {
  (void)bc;
  (void)len;
  (void)regs;
  (void)count;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_dxil_reflect_compute(const uint8_t *bc, int32_t len,
                                                           int32_t *out) {
  (void)bc;
  (void)len;
  (void)out;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_pipeline_create_ex(
    uint64_t dev_p, const uint8_t *vs, int32_t vs_len, const uint8_t *ps, int32_t ps_len,
    const int32_t *regs, int32_t regs_len, const int32_t *state, int32_t state_len,
    float bias_constant, float bias_slope, int32_t color_count, const int32_t *color_formats,
    const int32_t *blend_params, int32_t input_count, const int32_t *inputs) {
  (void)dev_p;
  (void)vs;
  (void)vs_len;
  (void)ps;
  (void)ps_len;
  (void)regs;
  (void)regs_len;
  (void)state;
  (void)state_len;
  (void)bias_constant;
  (void)bias_slope;
  (void)color_count;
  (void)color_formats;
  (void)blend_params;
  (void)input_count;
  (void)inputs;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_readback_create_ex(uint64_t dev_p, int32_t width,
                                                          int32_t height, int32_t bpp) {
  (void)dev_p;
  (void)width;
  (void)height;
  (void)bpp;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_sampler_create_ex(
    uint64_t dev_p, int32_t mag, int32_t min_f, int32_t mip, int32_t address, int32_t border_color,
    float anisotropy, float min_lod, float max_lod, float mip_lod_bias, int32_t compare_op) {
  (void)dev_p;
  (void)mag;
  (void)min_f;
  (void)mip;
  (void)address;
  (void)border_color;
  (void)anisotropy;
  (void)min_lod;
  (void)max_lod;
  (void)mip_lod_bias;
  (void)compare_op;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_storage_texture_create_ex(uint64_t dev_p, int32_t width,
                                                                 int32_t height,
                                                                 int32_t format_code) {
  (void)dev_p;
  (void)width;
  (void)height;
  (void)format_code;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_texture_create_ex(uint64_t dev_p, int32_t width,
                                                         int32_t height, int32_t format_code,
                                                         int32_t flags, int32_t mip_levels,
                                                         int32_t array_layers, int32_t is_cube,
                                                         int32_t sample_count) {
  (void)dev_p;
  (void)width;
  (void)height;
  (void)format_code;
  (void)flags;
  (void)mip_levels;
  (void)array_layers;
  (void)is_cube;
  (void)sample_count;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_texture_upload_subregion(
    uint64_t dev_p, uint64_t tex_p, int32_t x, int32_t y, int32_t w, int32_t h,
    const uint8_t *pixels, int32_t pixel_bytes, int32_t layer, int32_t mip) {
  (void)dev_p;
  (void)tex_p;
  (void)x;
  (void)y;
  (void)w;
  (void)h;
  (void)pixels;
  (void)pixel_bytes;
  (void)layer;
  (void)mip;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_blas_create_multi(
    uint64_t dev_p, int32_t count, const uint64_t *vaddrs, const int32_t *vcounts,
    const int32_t *vstrides, const uint64_t *iaddrs, const int32_t *icounts,
    const int32_t *index32s, const int32_t *opaques) {
  (void)dev_p;
  (void)count;
  (void)vaddrs;
  (void)vcounts;
  (void)vstrides;
  (void)iaddrs;
  (void)icounts;
  (void)index32s;
  (void)opaques;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_tlas_create_multi(
    uint64_t dev_p, int32_t count, const uint64_t *blas_addrs, const float *transforms12,
    const int32_t *custom_indices, const int32_t *masks) {
  (void)dev_p;
  (void)count;
  (void)blas_addrs;
  (void)transforms12;
  (void)custom_indices;
  (void)masks;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_fence_create(uint64_t dev_p, int32_t signaled) {
  (void)dev_p;
  (void)signaled;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_fence_wait(uint64_t fence_p) {
  (void)fence_p;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_fence_reset(uint64_t fence_p) { (void)fence_p; }

MOONBIT_FFI_EXPORT void tycho_dx12_fence_destroy(uint64_t fence_p) { (void)fence_p; }

MOONBIT_FFI_EXPORT int32_t tycho_dx12_commands_submit_fence(uint64_t dev_p, uint64_t cmd_p,
                                                            uint64_t fence_p) {
  (void)dev_p;
  (void)cmd_p;
  (void)fence_p;
  return 0;
}

MOONBIT_FFI_EXPORT uint64_t tycho_dx12_bindless_create(uint64_t dev_p, int32_t capacity) {
  (void)dev_p;
  (void)capacity;
  return 0;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_bindless_register(uint64_t heap_p, uint64_t tex_p,
                                                        uint64_t samp_p) {
  (void)heap_p;
  (void)tex_p;
  (void)samp_p;
  return -1;
}

MOONBIT_FFI_EXPORT void tycho_dx12_bindless_unregister(uint64_t heap_p, int32_t index) {
  (void)heap_p;
  (void)index;
}

MOONBIT_FFI_EXPORT int32_t tycho_dx12_cmd_set_bindless(uint64_t cmd_p, int32_t srv_root,
                                                       int32_t samp_root, uint64_t heap_p) {
  (void)cmd_p;
  (void)srv_root;
  (void)samp_root;
  (void)heap_p;
  return 0;
}

MOONBIT_FFI_EXPORT void tycho_dx12_bindless_destroy(uint64_t heap_p) { (void)heap_p; }

#endif  // defined(_WIN32)
