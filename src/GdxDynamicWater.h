#pragma once
// Dynamic water surface API: exports of ddraw.dll for an external simulation (docs/DYNAMIC_WATER.md).
// Plain C, no GD3D11 headers needed: copy this file into the plugin.
#include <windows.h>

#define GDX_DYNAMIC_WATER_VERSION 2u   // 1 is still accepted (no layer field)

#define GDX_DYNWATER_FLAG_OCEAN 0x1u   // ocean look (MT_Ocean shading, FFT detail when the sea is simulated); else lake

#define GDX_DYNWATER_OK            0u
#define GDX_DYNWATER_INVALID_ARG   1u
#define GDX_DYNWATER_BAD_VERSION   2u
#define GDX_DYNWATER_NOT_AVAILABLE 3u

#pragma pack( push, 4 )
typedef struct GDX_DynamicWaterDesc {
    DWORD version;            // GDX_DYNAMIC_WATER_VERSION
    DWORD flags;              // GDX_DYNWATER_FLAG_*
    float originX, originZ;   // world cm, corner of cell (0,0); sample (i,j) sits at the centre of cell (i,j)
    float cellSize;           // cm, > 0
    DWORD width, height;      // samples (cells), each >= 2, width * height <= 1048576
    const float* surfaceY;    // width*height, row-major (index = j * width + i): world Y of the water surface (cm)
    const float* depth;       // width*height: water depth (cm); <= minDepth means dry
    const float* velocityX;   // optional (may be null): depth-averaged flow, cm/s, drives the foam
    const float* velocityZ;   // optional (may be null)
    float minDepth;           // cm, e.g. 3
    void* material;           // optional zCMaterial* whose texture the surface uses; null = the frame's sea/lake texture
    float foamScale;          // 0 = default (1); scales the flow/steepness foam
    float uvScale;            // 0 = default; texture repeats per world cm (1/800 by default)
    // version >= 2
    const unsigned char* layer;   // optional (null = all 0): width*height, 0 = outdoor, 1 = interior (under a roof)
} GDX_DynamicWaterDesc;
#pragma pack( pop )

#ifdef __cplusplus
extern "C" {
#endif
    // Copies the surface; drawn from the next rendered frame until replaced or cleared. Game (main) thread, e.g. Game_PreLoop.
    typedef DWORD( __cdecl* GDX_Water_SetDynamicSurface_t )( const GDX_DynamicWaterDesc* desc );
    // Removes the surface.
    typedef DWORD( __cdecl* GDX_Water_ClearDynamicSurface_t )();
    // 1 when the active renderer draws the surface (D3D12/Vulkan), 0 otherwise (D3D11: the API only stores it).
    typedef DWORD( __cdecl* GDX_Water_IsDynamicSurfaceRendered_t )();
#ifdef GDX_DYNAMIC_WATER_IMPLEMENTATION
    __declspec( dllexport ) DWORD __cdecl GDX_Water_SetDynamicSurface( const GDX_DynamicWaterDesc* desc );
    __declspec( dllexport ) DWORD __cdecl GDX_Water_ClearDynamicSurface();
    __declspec( dllexport ) DWORD __cdecl GDX_Water_IsDynamicSurfaceRendered();
#endif
#ifdef __cplusplus
}
#endif
