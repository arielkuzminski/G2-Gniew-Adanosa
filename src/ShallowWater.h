// Gniew Adanosa (Tsunami Mod) - "Woda 2.0": symulacja płytkiej wody (SWE).
//
// Plik bez zależności od Gothica (da się go skompilować i przetestować
// osobno). Włączany z Plugin.ipp. Rozszerzenie .h, a nie .ipp, bo CMake
// zamienia każdy src/*.ipp w osobną jednostkę kompilacji.
//
// Metoda: "wirtualne rury" (Mei, Decaudin, Hu 2007) na siatce wysokości.
// Każda komórka ma cztery strumienie WYPŁYWU (w lewo, w prawo, w dół i w
// górę osi Z), zawsze >= 0. Strumień rośnie z różnicy poziomów wody
// (przyspieszenie grawitacyjne), a gdy komórka miałaby oddać więcej wody,
// niż ma, wszystkie jej wypływy są proporcjonalnie zmniejszane - dlatego
// głębokość nigdy nie spada poniżej zera, a masa wody jest zachowana
// (poza strefami wymuszania i wsiąkaniem).
//
// Przekrój rury = szerokość komórki x głębokość wody nad progiem między
// komórkami (wyższe z dwóch den). Dzięki temu fala biegnie z prędkością
// sqrt(g * h) jak w prawdziwych równaniach płytkiej wody, a ściana budynku
// (dno komórki wyżej niż lustro wody) po prostu nie przepuszcza wody -
// fala się od niej odbija.
//
// Fala tsunami: model rur nie przenosi pędu wody (brak adwekcji), więc
// sam z siebie nie utrzyma stromego czoła - łagodne wezbranie zostałoby
// łagodne. Dlatego nad otwartym morzem wymuszamy kształt fali ze wzoru
// (ten sam profil: schodek tanh + grzbiet sech², z tablicy od gry) razem
// z prędkością wody w stronę lądu (u = A * sqrt(g / h)). Ściana wody
// dochodzi do brzegu dokładnie jak dawna fala, a na lądzie (nabrzeże,
// ulice, domy) płynie już sama symulacja.
//
// Jednostki jak w silniku: centymetry, sekundy. Oś Y w górę.
// Indeks komórki: i = z * nx + x; środek komórki (x, z) leży w
// (originX + (x + 0.5) * cell, originZ + (z + 0.5) * cell).

#pragma once

#include <vector>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <algorithm>

// Parametry jednego zlecenia dla wątku symulacji (jedna klatka gry).
struct TsunamiSweParams
{
	float frameDt      = 0.0f;  // ile czasu gry zasymulować (s)
	float seaTarget    = 0.0f;  // poziom pasa morskiego i morza, gdy nie ma fali (przypływ / powódź)
	float edgeTarget   = 0.0f;  // poziom na brzegach siatki (morze albo powódź)
	float landLevel    = 0.0f;  // dno powyżej tego poziomu = ląd (do wsiąkania)
	float restLevel    = 0.0f;  // naturalny poziom morza
	float infiltration = 0.0f;  // wsiąkanie na lądzie (cm/s), 0 = brak
	float floodLevel   = -1.0e9f; // powódź narasta: miasto dopełniamy do tego poziomu (-1e9 = brak)

	// Fala ze wzoru (wymuszana nad morzem). Profil z tablicy co lutStep cm
	// wzdłuż ruchu, od u = lutStart (u = odległość przed czołem).
	bool  wave         = false;
	float waveOriginX  = 0.0f, waveOriginZ = 0.0f;
	float waveDirX     = 0.0f, waveDirZ = 0.0f;
	float waveFrontEnd = 0.0f;  // czoło na koniec klatki (cm od startu)
	float waveSpeed    = 0.0f;  // cm/s
	float waveBase     = 0.0f;  // baseY + extra
	float waveSink     = 0.0f;  // o ile grzbiet schował się pod wodę
	float waveHalfWidth = 0.0f, waveEdgeFade = 1.0f;
	float lutStart     = 0.0f, lutStep = 50.0f;
	std::vector<float> lutBore, lutCrest;
};

// Gotowy stan wody do odczytu przez wątek gry (podwójne buforowanie:
// wątek symulacji pisze do jednego, gra czyta drugi).
struct TsunamiSweOutput
{
	std::vector<float> surface;       // lustro wody (Y); na suchej komórce = dno
	std::vector<float> depth;         // głębokość (cm)
	std::vector<float> interior;      // sucha komórka: poziom wody "w budynku" (najwyższe lustro w promieniu ~12 m), -1e9 = brak
	std::vector<float> renderSurface; // dla renderera: lustro, a pod dachem poziom wody w środku
	std::vector<float> renderDepth;   // dla renderera: głębokość; spokojna woda z mapy = 0 (rysuje ją gra)
	std::vector<uint8_t> renderLayer; // dla renderera: 0 = na zewnątrz, 1 = w budynku (nie łączyć siatką tych dwóch)
	std::vector<float> velX;          // prędkość wody w środku komórki (cm/s)
	std::vector<float> velZ;
	float maxDepth     = 0.0f;  // największa głębokość w całej siatce
	float maxDepthLand = 0.0f;  // największa głębokość na lądzie
	float maxSurface   = -1.0e9f; // najwyższe lustro wody
	float volume       = 0.0f;  // objętość wody (m³)
	int   wetCells     = 0;     // komórek z wodą > TSUNAMI_SWE_WET
	int   renderCells  = 0;     // komórek, które dostaje renderer (mokre)
	int   interiorCells = 0;    // z tego pod dachem (woda w budynkach)
	int   steps        = 0;     // ile kroków solvera w ostatnim zleceniu
	float jobMs        = 0.0f;  // czas ostatniego zlecenia (ms, wątek symulacji)
	float simTime      = 0.0f;  // czas symulacji od startu (s)
	float lostTime     = 0.0f;  // ile czasu gry pominięto, bo solver nie nadążał (s)
	// wymuszanie (ostatni krok): pas morski i morze z falą
	int   forceWaveCells = 0;   // komórek morza, którym fala ze wzoru daje cel
	float forceWaveTargetMax = -1.0e9f, forceWaveSurfMax = -1.0e9f; // najwyższy cel i najwyższe lustro tam
	float forceWaveErr   = 0.0f; // średnia |cel - lustro| (cm)
	float forceBandTarget = 0.0f, forceBandSurf = 0.0f; // pas morski: średni cel i średnie lustro
};

static const float TSUNAMI_SWE_G        = 981.0f;  // g (cm/s²)
static const float TSUNAMI_SWE_WET      = 3.0f;    // od tylu cm komórka jest "mokra"
static const float TSUNAMI_SWE_UMAX     = 1500.0f; // limit prędkości przepływu (15 m/s)
static const float TSUNAMI_SWE_COURANT  = 0.45f;   // zapas stabilności (warunek CFL)
static const int   TSUNAMI_SWE_MAXSTEPS = 6;       // najwięcej kroków na klatkę
static const float TSUNAMI_SWE_DAMP     = 0.05f;   // tłumienie liniowe (1/s) - gasi wieczne kołysanie
static const float TSUNAMI_SWE_FRICTION = 0.01f;   // tarcie o dno (kwadratowe, bezwymiarowe)
static const float TSUNAMI_SWE_CALM     = 10.0f;   // woda z mapy do 10 cm nad spoczynkiem = spokojna
static const int   TSUNAMI_SWE_INDOOR_R = 6;       // w budynku: woda z komórek w promieniu 6 (12 m)
static const float TSUNAMI_SWE_INDOOR_FILL  = 35.0f; // cm/s: tak szybko woda wlewa się do budynku
static const float TSUNAMI_SWE_INDOOR_DRAIN = 20.0f; // cm/s: tak szybko z niego uchodzi
static const float TSUNAMI_SWE_TAU_WAVE = 0.15f;   // fala nad morzem: ścisłe śledzenie kształtu (s)
static const float TSUNAMI_SWE_TAU_SEA  = 0.8f;    // pas morski bez fali (s)
static const float TSUNAMI_SWE_TAU_EDGE = 2.0f;    // brzegi siatki i morze przy przypływie (s)
static const float TSUNAMI_SWE_TAU_FILL = 4.0f;    // dopełnianie miasta do poziomu powodzi (s)
static const float TSUNAMI_SWE_BORE_PUSH = 0.5f;   // ile pędu daje schodek za grzbietem (grzbiet = 1)

// Rodzaje stref wymuszania.
enum { TSUNAMI_FORCE_EDGE = 0, TSUNAMI_FORCE_BAND = 1, TSUNAMI_FORCE_SEA = 2 };

class TsunamiSwe
{
public:
	int   nx = 0, nz = 0;
	float cell = 200.0f;
	float originX = 0.0f, originZ = 0.0f;

	std::vector<float> bed;  // dno / dach / teren (stałe po wypaleniu)
	std::vector<float> d;    // głębokość wody
	std::vector<float> fL, fR, fD, fU; // wypływy (cm³/s): -x, +x, -z, +z
	std::vector<uint8_t> keep; // 1 = stała woda z mapy (morze, staw): bez wsiąkania, nie liczy się jako ląd
	std::vector<float>   rest; // spokojne lustro wody z mapy (gdzie keep), do renderDepth
	std::vector<float>   floorLow; // pod dachem / nawisem: najniższa podłoga (-1e9 = komórka bez dachu)
	std::vector<float>   indoor;   // poziom wody w budynku (stan): wlewa się drzwiami stopniowo, -1e9 = sucho

	// Strefy wymuszania (relaksacja do poziomu docelowego).
	std::vector<int>     forceIdx;
	std::vector<float>   forceW;    // waga 0..1
	std::vector<uint8_t> forceKind; // TSUNAMI_FORCE_*
	std::vector<float>   forceX, forceZ; // środek komórki w świecie (do fali ze wzoru)

	TsunamiSweOutput out[2];
	int front = 0; // bufor czytany przez grę; wątek symulacji pisze do 1 - front

	float simTime   = 0.0f;
	float lastMaxDepth = 100.0f;

	void Init(int w, int h, float cellSize, float ox, float oz, std::vector<float>&& bedIn, const std::vector<float>& depthIn)
	{
		nx = w; nz = h; cell = cellSize; originX = ox; originZ = oz;
		bed = std::move(bedIn);
		const size_t n = (size_t)nx * nz;
		d = depthIn;
		d.resize(n, 0.0f);
		fL.assign(n, 0.0f); fR.assign(n, 0.0f); fD.assign(n, 0.0f); fU.assign(n, 0.0f);
		indoor.assign(n, -1.0e9f);
		for (TsunamiSweOutput& o : out)
		{
			o.surface.assign(n, 0.0f);
			o.depth.assign(n, 0.0f);
			o.interior.assign(n, -1.0e9f);
			o.renderSurface.assign(n, 0.0f);
			o.renderDepth.assign(n, 0.0f);
			o.renderLayer.assign(n, 0);
			o.velX.assign(n, 0.0f);
			o.velZ.assign(n, 0.0f);
		}
		tmpA.assign(n, 0.0f);
		tmpG.assign((std::max)(nx, nz), 0.0f);
		tmpH.assign((std::max)(nx, nz), 0.0f);
		simTime = 0.0f;
		lastMaxDepth = 100.0f;
		for (size_t i = 0; i < n; i++)
			lastMaxDepth = (std::max)(lastMaxDepth, d[i]);
		TsunamiSweParams p0;
		p0.landLevel = 1.0e9f;
		p0.restLevel = 1.0e9f; // na starcie bez wody w budynkach
		WriteOutput(out[0], 0, 0.0f, p0);
		WriteOutput(out[1], 0, 0.0f, p0);
	}

	void Free()
	{
		std::vector<float>().swap(bed);
		std::vector<float>().swap(d);
		std::vector<float>().swap(fL); std::vector<float>().swap(fR);
		std::vector<float>().swap(fD); std::vector<float>().swap(fU);
		std::vector<int>().swap(forceIdx);
		std::vector<float>().swap(forceW);
		std::vector<uint8_t>().swap(forceKind);
		std::vector<float>().swap(forceX);
		std::vector<float>().swap(forceZ);
		std::vector<uint8_t>().swap(keep);
		std::vector<float>().swap(rest);
		std::vector<float>().swap(floorLow);
		std::vector<float>().swap(tmpA);
		std::vector<float>().swap(tmpG);
		std::vector<float>().swap(tmpH);
		std::vector<uint8_t>().swap(tmpWet);
		for (TsunamiSweOutput& o : out)
			o = TsunamiSweOutput();
		nx = nz = 0;
	}

	// Jedna klatka gry: kilka kroków solvera (CFL) + zapis wyniku do bufora 'back'.
	void RunFrame(const TsunamiSweParams& p, int back)
	{
		const auto t0 = std::chrono::steady_clock::now();
		const float total = (std::min)((std::max)(p.frameDt, 0.0f), 0.1f);
		float remaining = total;
		float lost = (std::max)(p.frameDt - 0.1f, 0.0f);
		int steps = 0;
		while (remaining > 1.0e-5f)
		{
			const float c = sqrtf(TSUNAMI_SWE_G * (std::max)(lastMaxDepth, 100.0f)) + TSUNAMI_SWE_UMAX;
			const float dtMax = TSUNAMI_SWE_COURANT * cell / c;
			if (steps == TSUNAMI_SWE_MAXSTEPS)
			{
				// Solver nie nadąża (bardzo niski FPS): woda zwalnia zamiast wybuchać.
				lost += remaining;
				break;
			}
			const float dt = (std::min)(remaining, dtMax);
			remaining -= dt;
			// czoło fali na koniec tego kroku (fala idzie dalej w trakcie klatki)
			const float waveFront = p.waveFrontEnd - p.waveSpeed * remaining;
			Step(dt, p, waveFront);
			steps++;
		}
		const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
		WriteOutput(out[back], steps, ms, p);
		out[back].lostTime = out[1 - back].lostTime + lost;
	}

	// Jeden krok: strumienie -> głębokości -> wymuszanie.
	void Step(float dt, const TsunamiSweParams& p, float waveFront)
	{
		FluxPass(dt);
		float maxD = DepthPass(dt, p);
		FillPass(dt, p);
		ForcePass(dt, p, waveFront);
		lastMaxDepth = (std::max)(maxD, 100.0f);
		simTime += dt;
	}

	// Poziom fali ze wzoru w punkcie (dokładnie jak Tsunami_WaveHeightAt).
	static bool WaveTargetAt(const TsunamiSweParams& p, float waveFront, float x, float z, float& outY, float& crestOut)
	{
		const float dx = x - p.waveOriginX, dz = z - p.waveOriginZ;
		const float u = dx * p.waveDirX + dz * p.waveDirZ - waveFront;
		const int nl = (int)p.lutBore.size();
		const float fk = (u - p.lutStart) / p.lutStep;
		if (nl < 2 || fk > (float)(nl - 1))
			return false; // przed czołem (dalej niż ogon grzbietu)
		const float fkc = (std::max)(fk, 0.0f); // daleko za czołem: pełny schodek
		const float lat = fabsf(dx * p.waveDirZ - dz * p.waveDirX);
		if (lat >= p.waveHalfWidth)
			return false;
		float fade = 1.0f;
		if (lat > p.waveHalfWidth - p.waveEdgeFade)
		{
			const float t = (p.waveHalfWidth - lat) / p.waveEdgeFade;
			fade = t * t * (3.0f - 2.0f * t);
		}
		const int   k = (std::min)((int)fkc, nl - 2);
		const float t = fkc - k;
		const float bore  = (p.lutBore[k] + (p.lutBore[k + 1] - p.lutBore[k]) * t) * fade;
		const float crest = (p.lutCrest[k] + (p.lutCrest[k + 1] - p.lutCrest[k]) * t) * fade;
		if (bore + crest < 5.0f)
			return false;
		outY = p.waveBase + bore + (std::max)(crest - p.waveSink, 0.0f);
		crestOut = crest;
		return true;
	}

private:
	void FluxPass(float dt)
	{
		const int W = nx, H = nz;
		const float* __restrict b = bed.data();
		const float* __restrict dd = d.data();
		float* __restrict l = fL.data();
		float* __restrict r = fR.data();
		float* __restrict dn = fD.data();
		float* __restrict up = fU.data();
		const float gdt = TSUNAMI_SWE_G * dt;
		const float damp = 1.0f / (1.0f + TSUNAMI_SWE_DAMP * dt);
		const float area = cell * cell;
		const float fricK = dt * TSUNAMI_SWE_FRICTION / cell; // * |f| / h²
		const float umaxCell = TSUNAMI_SWE_UMAX * cell;

		// Nowy strumień jednej rury: przyspieszenie z różnicy poziomów,
		// tarcie (rośnie w płytkiej wodzie), limit prędkości.
		auto pipe = [&](float fOld, float hi, float bi, int j) -> float
		{
			const float bj = b[j];
			const float hf = hi - (bi > bj ? bi : bj); // woda nad progiem
			if (hf <= 0.0f)
				return 0.0f;
			const float dh = hi - (bj + dd[j]);
			const float hfc = hf > 1.0f ? hf : 1.0f;
			float f = (fOld * damp + gdt * hf * dh) / (1.0f + fricK * fOld / (hfc * hfc));
			if (f <= 0.0f)
				return 0.0f;
			const float fmax = umaxCell * hf;
			return f < fmax ? f : fmax;
		};

		for (int z = 0; z < H; z++)
		{
			const int row = z * W;
			for (int x = 0; x < W; x++)
			{
				const int i = row + x;
				const float di = dd[i];
				if (di <= 0.0f)
				{
					l[i] = r[i] = dn[i] = up[i] = 0.0f;
					continue;
				}
				const float bi = b[i];
				const float hi = bi + di;
				float fl = x > 0     ? pipe(l[i],  hi, bi, i - 1) : 0.0f;
				float fr = x < W - 1 ? pipe(r[i],  hi, bi, i + 1) : 0.0f;
				float fd = z > 0     ? pipe(dn[i], hi, bi, i - W) : 0.0f;
				float fu = z < H - 1 ? pipe(up[i], hi, bi, i + W) : 0.0f;

				// Nie oddamy więcej wody, niż jest w komórce.
				const float sum = (fl + fr + fd + fu) * dt;
				const float vol = di * area;
				if (sum > vol)
				{
					const float k = vol / sum;
					fl *= k; fr *= k; fd *= k; fu *= k;
				}
				l[i] = fl; r[i] = fr; dn[i] = fd; up[i] = fu;
			}
		}
	}

	float DepthPass(float dt, const TsunamiSweParams& p)
	{
		const int W = nx, H = nz;
		const float* __restrict b = bed.data();
		float* __restrict dd = d.data();
		const float* __restrict l = fL.data();
		const float* __restrict r = fR.data();
		const float* __restrict dn = fD.data();
		const float* __restrict up = fU.data();
		const float k = dt / (cell * cell);
		const float soak = p.infiltration * dt;
		const float land = p.landLevel;
		const uint8_t* kp = keep.size() == d.size() ? keep.data() : nullptr;
		float maxD = 0.0f;

		for (int z = 0; z < H; z++)
		{
			const int row = z * W;
			for (int x = 0; x < W; x++)
			{
				const int i = row + x;
				float in = 0.0f;
				if (x > 0)     in += r[i - 1];
				if (x < W - 1) in += l[i + 1];
				if (z > 0)     in += up[i - W];
				if (z < H - 1) in += dn[i + W];
				const float outF = l[i] + r[i] + dn[i] + up[i];
				float v = dd[i] + k * (in - outF);
				if (soak > 0.0f && b[i] > land && !(kp && kp[i]))
					v -= soak;
				v = v > 0.0f ? v : 0.0f;
				dd[i] = v;
				maxD = v > maxD ? v : maxD;
			}
		}
		return maxD;
	}


	void ForcePass(float dt, const TsunamiSweParams& p, float waveFront)
	{
		// Fala nad morzem: ścisłe śledzenie kształtu ze wzoru i pęd wody
		// w stronę lądu. Pas morski bez fali ściąga szybko (przypływ wchodzi
		// do siatki), brzegi i morze przy powodzi wolniej (pochłaniają to,
		// co wypływa, albo wpuszczają wodę).
		const float aWave = 1.0f - expf(-dt / TSUNAMI_SWE_TAU_WAVE);
		const float aSea  = 1.0f - expf(-dt / TSUNAMI_SWE_TAU_SEA);
		const float aEdge = 1.0f - expf(-dt / TSUNAMI_SWE_TAU_EDGE);
		const int n = (int)forceIdx.size();
		float* __restrict dd = d.data();
		const float* __restrict b = bed.data();

		int   waveCells = 0, bandCells = 0;
		float waveTMax = -1.0e9f, waveSMax = -1.0e9f, waveErr = 0.0f, bandT = 0.0f, bandS = 0.0f;

		for (int k = 0; k < n; k++)
		{
			const int i = forceIdx[k];
			const int kind = forceKind[k];
			float target, a, crest = 0.0f;
			bool  push = false;
			if (kind == TSUNAMI_FORCE_EDGE)
			{
				target = p.edgeTarget;
				a = aEdge;
			}
			else
			{
				target = p.seaTarget;
				a = kind == TSUNAMI_FORCE_BAND ? aSea : aEdge;
				if (p.wave)
				{
					a = aWave; // przed czołem morze trzymane spokojnie, za nim kształt fali
					float wy;
					if (WaveTargetAt(p, waveFront, forceX[k], forceZ[k], wy, crest) && wy > target)
					{
						target = wy;
						push = true;
					}
				}
			}
			const float aw = a * forceW[k];
			const float hT = (std::max)(target - b[i], 0.0f);
			dd[i] += (hT - dd[i]) * aw;

			if (p.wave && kind != TSUNAMI_FORCE_EDGE)
			{
				// Pęd: w fali długiej woda płynie z prędkością u = A * sqrt(g / h).
				// Grzbiet pcha w pełni, schodek za nim tylko w połowie - inaczej
				// morze za falą bez końca tłoczyłoby wodę na ląd (miasto stałoby
				// kilka metrów wyżej niż woda za falą).
				float u = 0.0f;
				if (push && hT > 1.0f)
				{
					const float crestPart = (std::max)(crest - p.waveSink, 0.0f);
					const float borePart = (std::max)(target - p.waveBase - crestPart, 0.0f);
					const float excess = crestPart + TSUNAMI_SWE_BORE_PUSH * borePart;
					u = (std::min)(excess * sqrtf(TSUNAMI_SWE_G / (std::max)(hT, 100.0f)), TSUNAMI_SWE_UMAX);
				}
				const float q  = u * cell * hT;
				const float qx = q * p.waveDirX, qz = q * p.waveDirZ;
				fR[i] += ((qx > 0.0f ?  qx : 0.0f) - fR[i]) * aw;
				fL[i] += ((qx < 0.0f ? -qx : 0.0f) - fL[i]) * aw;
				fU[i] += ((qz > 0.0f ?  qz : 0.0f) - fU[i]) * aw;
				fD[i] += ((qz < 0.0f ? -qz : 0.0f) - fD[i]) * aw;
			}

			if (push && kind == TSUNAMI_FORCE_SEA)
			{
				const float s = b[i] + dd[i];
				waveCells++;
				waveTMax = (std::max)(waveTMax, target);
				waveSMax = (std::max)(waveSMax, s);
				waveErr += fabsf(target - s);
			}
			else if (kind == TSUNAMI_FORCE_BAND && forceW[k] > 0.99f)
			{
				bandCells++;
				bandT += target;
				bandS += b[i] + dd[i];
			}
		}

		statWaveCells = waveCells;
		statWaveTMax = waveTMax;
		statWaveSMax = waveSMax;
		statWaveErr = waveCells ? waveErr / waveCells : 0.0f;
		statBandT = bandCells ? bandT / bandCells : 0.0f;
		statBandS = bandCells ? bandS / bandCells : 0.0f;
	}

	// Powódź narasta: sam napływ przez brzegi siatki nie nadąża (cały
	// kilometr miasta przez wąskie uliczki), więc każdą komórkę, która jest
	// mokra albo graniczy z mokrą, łagodnie dopełniamy do poziomu powodzi.
	// Woda dalej omija mury i nie wchodzi do zamkniętych pomieszczeń;
	// front rozlewa się o jedną komórkę na krok. Tylko podnosi - przy
	// odpływie woda spływa sama.
	void FillPass(float dt, const TsunamiSweParams& p)
	{
		const float L = p.floodLevel;
		if (L < -1.0e8f)
			return;
		const int W = nx, H = nz;
		const size_t n = (size_t)W * H;
		if (tmpWet.size() != n)
			tmpWet.assign(n, 0);
		uint8_t* wet = tmpWet.data();
		float* __restrict dd = d.data();
		const float* __restrict b = bed.data();
		for (size_t i = 0; i < n; i++)
			wet[i] = dd[i] >= TSUNAMI_SWE_WET ? 1 : 0;
		const float a = 1.0f - expf(-dt / TSUNAMI_SWE_TAU_FILL);
		for (int z = 0; z < H; z++)
		{
			const int row = z * W;
			for (int x = 0; x < W; x++)
			{
				const int i = row + x;
				const float bi = b[i];
				if (bi >= L)
					continue;
				if (!wet[i])
				{
					const bool nb = (x > 0 && wet[i - 1]) || (x < W - 1 && wet[i + 1]) ||
						(z > 0 && wet[i - W]) || (z < H - 1 && wet[i + W]);
					if (!nb)
						continue;
				}
				const float s = bi + dd[i];
				if (s < L)
					dd[i] += (L - s) * a;
			}
		}
	}

	// Maksimum w oknie 2R+1 wzdłuż linii (van Herk / Gil-Werman, w miejscu).
	void MaxFilter(float* data, int n, int stride, int R)
	{
		const int w = 2 * R + 1;
		float* g = tmpG.data();
		float* h = tmpH.data();
		for (int i = 0; i < n; i++)
		{
			const float v = data[i * stride];
			g[i] = (i % w == 0) ? v : (std::max)(g[i - 1], v);
		}
		for (int i = n - 1; i >= 0; i--)
		{
			const float v = data[i * stride];
			h[i] = (i == n - 1 || i % w == w - 1) ? v : (std::max)(h[i + 1], v);
		}
		for (int i = 0; i < n; i++)
		{
			const int lo = (std::max)(i - R, 0), hi = (std::min)(i + R, n - 1);
			data[i * stride] = (std::max)(h[lo], g[hi]);
		}
	}

	void WriteOutput(TsunamiSweOutput& o, int steps, float ms, const TsunamiSweParams& p)
	{
		const int W = nx, H = nz;
		const size_t n = (size_t)W * H;
		if (o.surface.size() != n || tmpA.size() != n)
			return;
		const float* b = bed.data();
		const float* dd = d.data();
		const uint8_t* kp = keep.size() == d.size() ? keep.data() : nullptr;
		const float* rs = rest.size() == d.size() ? rest.data() : nullptr;
		const float* fl = floorLow.size() == d.size() ? floorLow.data() : nullptr;
		float* wetSurf = tmpA.data();
		int wet = 0;
		float maxD = 0.0f, maxLand = 0.0f, maxS = -1.0e9f;
		double vol = 0.0;
		const float invCell = 1.0f / cell;
		for (int z = 0; z < H; z++)
		{
			for (int x = 0; x < W; x++)
			{
				const int i = z * W + x;
				const float di = dd[i];
				const float s = b[i] + di;
				o.surface[i] = s;
				o.depth[i] = di;
				vol += di;
				if (di < TSUNAMI_SWE_WET)
				{
					wetSurf[i] = -1.0e9f;
					o.velX[i] = o.velZ[i] = 0.0f;
					continue;
				}
				wetSurf[i] = s;
				wet++;
				maxD = di > maxD ? di : maxD;
				maxS = s > maxS ? s : maxS;
				if (b[i] > p.landLevel && di > maxLand && !(kp && kp[i]))
					maxLand = di;
				// Strumień netto przez lewą i prawą (dolną i górną) ścianę, średnio.
				const float qR = fR[i] - (x < W - 1 ? fL[i + 1] : 0.0f);
				const float qL = (x > 0 ? fR[i - 1] : 0.0f) - fL[i];
				const float qU = fU[i] - (z < H - 1 ? fD[i + W] : 0.0f);
				const float qD = (z > 0 ? fU[i - W] : 0.0f) - fD[i];
				const float inv = invCell / di;
				float vx = 0.5f * (qR + qL) * inv;
				float vz = 0.5f * (qU + qD) * inv;
				vx = (std::min)((std::max)(vx, -TSUNAMI_SWE_UMAX), TSUNAMI_SWE_UMAX);
				vz = (std::min)((std::max)(vz, -TSUNAMI_SWE_UMAX), TSUNAMI_SWE_UMAX);
				o.velX[i] = vx;
				o.velZ[i] = vz;
			}
		}

		// Woda w budynkach: najwyższe mokre lustro w promieniu ~12 m (drzwi,
		// okna). Ten sam poziom czyta fizyka (pływanie) i dostaje renderer.
		for (int z = 0; z < H; z++)
			MaxFilter(wetSurf + z * W, W, 1, TSUNAMI_SWE_INDOOR_R);
		for (int x = 0; x < W; x++)
			MaxFilter(wetSurf + x, H, W, TSUNAMI_SWE_INDOOR_R);

		// Woda w budynku nie skacze od razu do poziomu z zewnątrz (wcześniej
		// grzbiet fali "przechodził" przez ściany): wlewa się z prędkością
		// TSUNAMI_SWE_INDOOR_FILL i wylewa z TSUNAMI_SWE_INDOOR_DRAIN, zaczynając od podłogi.
		const float idt = (std::min)((std::max)(p.frameDt, 0.0f), 0.1f);
		const bool hasIndoor = indoor.size() == n;
		int renderCells = 0, interiorCells = 0;
		for (size_t i = 0; i < n; i++)
		{
			const float di = dd[i];
			const float s = b[i] + di;
			o.renderSurface[i] = s;
			o.renderLayer[i] = 0;
			if (hasIndoor)
			{
				float& cur = indoor[i];
				if (di >= TSUNAMI_SWE_WET)
					cur = s; // budynek pod wodą: w środku pełno
				else
				{
					const float target = wetSurf[i];
					const float floorY = fl && fl[i] > -1.0e8f ? fl[i] : -1.0e9f;
					if (target < -1.0e8f || floorY < -1.0e8f)
					{
						if (cur > -1.0e8f)
						{
							cur -= TSUNAMI_SWE_INDOOR_DRAIN * idt;
							if (floorY < -1.0e8f || cur <= floorY)
								cur = -1.0e9f;
						}
					}
					else
					{
						if (cur < -1.0e8f)
							cur = floorY;
						cur = target > cur ? (std::min)(target, cur + TSUNAMI_SWE_INDOOR_FILL * idt)
						                   : (std::max)(target, cur - TSUNAMI_SWE_INDOOR_DRAIN * idt);
					}
					wetSurf[i] = cur;
				}
			}
			if (di >= TSUNAMI_SWE_WET)
			{
				o.interior[i] = -1.0e9f;
				// Spokojna woda z mapy: rysuje ją gra (dwie tafle w jednej płaszczyźnie migotałyby).
				const bool calm = kp && rs && kp[i] && s <= rs[i] + TSUNAMI_SWE_CALM;
				o.renderDepth[i] = calm ? 0.0f : di;
				if (!calm)
					renderCells++;
				continue;
			}
			const float in = wetSurf[i];
			o.interior[i] = in;
			o.renderDepth[i] = 0.0f;
			// Pod dachem: tafla na poziomie wody w środku, głębokość od podłogi.
			// Z zewnątrz zasłania ją dach i ściany (test głębokości renderera).
			if (fl && fl[i] > -1.0e8f && in > fl[i] + TSUNAMI_SWE_WET && in > p.restLevel + TSUNAMI_SWE_CALM && in < b[i])
			{
				o.renderSurface[i] = in;
				o.renderDepth[i] = in - fl[i];
				o.renderLayer[i] = 1;
				renderCells++;
				interiorCells++;
			}
		}

		o.wetCells = wet;
		o.maxDepth = maxD;
		o.maxDepthLand = maxLand;
		o.maxSurface = maxS;
		o.volume = (float)(vol * cell * cell / 1.0e6);
		o.renderCells = renderCells;
		o.interiorCells = interiorCells;
		o.steps = steps;
		o.jobMs = ms;
		o.simTime = simTime;
		o.forceWaveCells = statWaveCells;
		o.forceWaveTargetMax = statWaveTMax;
		o.forceWaveSurfMax = statWaveSMax;
		o.forceWaveErr = statWaveErr;
		o.forceBandTarget = statBandT;
		o.forceBandSurf = statBandS;
	}

	std::vector<float> tmpA, tmpG, tmpH; // robocze (wątek symulacji)
	std::vector<uint8_t> tmpWet;
	int   statWaveCells = 0;
	float statWaveTMax = -1.0e9f, statWaveSMax = -1.0e9f, statWaveErr = 0.0f, statBandT = 0.0f, statBandS = 0.0f;
};

// Wątek symulacji: liczy kolejną klatkę równolegle z renderowaniem gry.
// Gra (wątek główny) na początku klatki sprawdza, czy poprzednie zlecenie
// się skończyło; jeśli tak - zamienia bufory wyniku i zleca następne.
// Jeśli nie (solver nie nadąża) - nie czeka, tylko pomija tę klatkę.
// Obiekt i wątek żyją do końca procesu (nigdy nie niszczone: wątek
// w statycznym destruktorze przy zamykaniu gry skończyłby się std::terminate).
class TsunamiSweWorker
{
public:
	static TsunamiSweWorker& Get()
	{
		static TsunamiSweWorker* inst = new TsunamiSweWorker();
		return *inst;
	}

	bool Busy() const { return busy.load(std::memory_order_acquire); }

	// Czeka na koniec bieżącego zlecenia (przed zmianą/zwolnieniem symulacji).
	void Wait()
	{
		std::unique_lock<std::mutex> lock(m);
		cvDone.wait(lock, [this] { return !busy.load(std::memory_order_acquire); });
	}

	void Kick(TsunamiSwe* sim, const TsunamiSweParams& p, int back)
	{
		if (!thread)
			thread = new std::thread([this] { Loop(); });
		{
			std::lock_guard<std::mutex> lock(m);
			jobSim = sim;
			jobParams = p;
			jobBack = back;
			busy.store(true, std::memory_order_release);
			hasJob = true;
		}
		cvJob.notify_one();
	}

private:
	TsunamiSweWorker() = default;

	void Loop()
	{
		for (;;)
		{
			TsunamiSwe* sim;
			TsunamiSweParams p;
			int back;
			{
				std::unique_lock<std::mutex> lock(m);
				cvJob.wait(lock, [this] { return hasJob; });
				hasJob = false;
				sim = jobSim;
				p = jobParams;
				back = jobBack;
			}
			if (sim)
				sim->RunFrame(p, back);
			{
				std::lock_guard<std::mutex> lock(m);
				busy.store(false, std::memory_order_release);
			}
			cvDone.notify_all();
		}
	}

	std::thread*            thread = nullptr;
	std::mutex              m;
	std::condition_variable cvJob, cvDone;
	bool                    hasJob = false;
	std::atomic<bool>       busy{ false };
	TsunamiSwe*             jobSim = nullptr;
	TsunamiSweParams        jobParams;
	int                     jobBack = 1;
};
