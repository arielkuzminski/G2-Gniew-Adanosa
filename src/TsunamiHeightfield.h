// Gniew Adanosa (Tsunami Mod) - publiczny opis siatki wody z symulacji
// (Woda 2.0) dla innych modułów, np. renderera GD3D11 (etap B).
//
// Użycie z innego DLL-a (np. ddraw.dll GD3D11):
//   HMODULE m = GetModuleHandleA("Tsunami.dll");
//   auto get = (const TsunamiHeightfield* (__cdecl*)())GetProcAddress(m, "Tsunami_GetHeightfield");
//   const TsunamiHeightfield* hf = get ? get() : nullptr;
//   if (hf && hf->version == TSUNAMI_HEIGHTFIELD_VERSION && hf->active) { ... }
//
// Zasady:
//  - wskaźnik zwracany przez Tsunami_GetHeightfield jest stały przez cały
//    czas życia procesu; zmieniają się pola w środku;
//  - dane czytamy w wątku gry (tam, gdzie Gothic woła renderowanie) - plugin
//    podmienia je na początku klatki (oCGame::Render, przed rysowaniem);
//  - tablice (surface, depth, ...) są ważne do następnej klatki albo do
//    zmiany pola 'frame'; gdy active == 0, wskaźniki mogą być nullptr;
//  - jednostki silnika: centymetry, oś Y w górę; indeks komórki z * nx + x,
//    środek komórki (x, z) = (originX + (x + 0.5) * cellSize, originZ + (z + 0.5) * cellSize).

#pragma once

#include <cstdint>

#define TSUNAMI_HEIGHTFIELD_VERSION 1

struct TsunamiHeightfield
{
	uint32_t     structSize;   // sizeof(TsunamiHeightfield)
	uint32_t     version;      // TSUNAMI_HEIGHTFIELD_VERSION
	uint32_t     frame;        // rośnie przy każdym nowym wyniku symulacji
	int32_t      active;       // 1 = symulacja działa, dane ważne
	int32_t      nx, nz;       // liczba komórek w osi X i Z
	float        originX;      // róg komórki (0, 0) w świecie (cm)
	float        originZ;
	float        cellSize;     // bok komórki (cm)
	float        seaLevel;     // naturalny poziom morza (cm)
	float        wetThreshold; // od tej głębokości komórka jest mokra (cm)
	float        simTime;      // czas symulacji (s) - do animacji
	const float* surface;      // nx*nz: lustro wody Y (cm); na suchej komórce = dno
	const float* depth;        // nx*nz: głębokość wody (cm)
	const float* bed;          // nx*nz: dno / teren / dachy (cm)
	const float* velX;         // nx*nz: prędkość wody w osi X (cm/s)
	const float* velZ;         // nx*nz: prędkość wody w osi Z (cm/s)
};

// Wypełniane przez plugin co klatkę (TsunamiExport.cpp).
extern TsunamiHeightfield Tsunami_HeightfieldData;

extern "C" __declspec(dllexport) const TsunamiHeightfield* __cdecl Tsunami_GetHeightfield();
