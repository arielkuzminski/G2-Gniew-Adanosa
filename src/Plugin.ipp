// This file is included separately for each engine version

#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <vector>
#include <chrono>
#include <climits>
#include "ShallowWater.h"
#include "TsunamiHeightfield.h"
#include "GdxDynamicWater.h"

namespace GOTHIC_NAMESPACE
{
	// NOTE! Callbacks won't be called by default, you need to uncomment
	// hooks that will call specific callback

	void Game_EntryPoint()
	{

	}

	void Game_Init()
	{

	}

	static void Tsunami_GdxWaterClear();

	void Game_Exit()
	{
		Tsunami_GdxWaterClear(); // (hook CGameManager::Done jest wyłączony - przy wyjściu i tak sprząta proces)
	}

	static void Tsunami_UpdateSurface();
	static void Tsunami_UpdateFloaters();
	static void Tsunami_UpdateStorm();
	static void Tsunami_UpdateSerpent();
	static void Tsunami_SerpentRemove(bool worldAlive);
	static void Tsunami_StormRelease(bool sky);
	static void Tsunami_StormSaveBegin();
	static void Tsunami_ParkFloaters();

	// Przed renderowaniem klatki: tworzenie/przesuwanie tafli wody.
	// (Nie w trakcie renderu - dodawanie obiektów do świata w środku
	// rysowania mogłoby namieszać w drzewie BSP.)
	static void Tsunami_UpdateNpcs();
	static void Tsunami_FixStuckWalkModes();
	static void Tsunami_UpdateWave();
	static void Tsunami_StopWave();
	static void Tsunami_UpdateRise();
	static void Tsunami_ResetPanic();
	static void Tsunami_UpdateSim();
	static bool Tsunami_SimRunning();
	static bool Tsunami_SimHoldFlood(float dt);
	static bool Tsunami_HideOldWater();
	static void Tsunami_UpdateLog();
	static void Tsunami_LogEvent(const char* fmt, ...);

	void Game_PreLoop()
	{
		Tsunami_UpdateRise();
		Tsunami_UpdateWave();
		Tsunami_UpdateSim();
		Tsunami_UpdateSurface();
		Tsunami_UpdateFloaters();
		Tsunami_UpdateStorm();
		Tsunami_UpdateSerpent();
		Tsunami_UpdateNpcs();
		Tsunami_FixStuckWalkModes();
		Tsunami_UpdateLog(); // dziennik diagnostyczny (prawy Ctrl + Scroll Lock)
	}

	// ------------------------------------------------------------------
	// Tsunami, krok 1: podgląd stanu wody bohatera.
	// F9 włącza/wyłącza napis w lewym górnym rogu ekranu.
	// ------------------------------------------------------------------
	static bool Tsunami_ShowDebug = true;

	// ------------------------------------------------------------------
	// Tsunami, krok 2: globalny poziom powodzi.
	// Silnik dla każdej postaci (bohater i NPC) wywołuje
	// zCCollObjectCharacter::FindFloorWaterCeiling, która szuka podłogi,
	// tafli wody i sufitu nad/pod postacią. Po oryginalnym wywołaniu
	// podnosimy znalezioną taflę (m_fWaterY) do poziomu powodzi, więc
	// silnik sam przełącza postać w brodzenie/pływanie/nurkowanie.
	//   F10       - włącz/wyłącz powódź (startuje 3 m nad stopami bohatera)
	//   PgUp/PgDn - podnieś/obniż wodę o 50 cm
	// ------------------------------------------------------------------
	static bool       Tsunami_FloodOn    = false;
	static float      Tsunami_FloodY     = 0.0f;
	static zCPolygon* Tsunami_WaterPoly  = nullptr; // prawdziwy wielokąt wody z mapy, do m_poWaterPoly
	static zCWorld*   Tsunami_PolyWorld  = nullptr; // świat, z którego pochodzi Tsunami_WaterPoly
	static int        Tsunami_HookCalls  = 0;       // ile razy hook zadziałał w tej klatce (debug)
	static int        Tsunami_HookCallsShown = 0;

	static zCMaterial* Tsunami_SeaMaterial = nullptr; // materiał morza (najczęstszy materiał wody na mapie)
	static float       Tsunami_SeaLevel    = 0.0f;    // naturalny poziom morza na mapie
	static bool        Tsunami_SeaLevelKnown = false;

	// ------------------------------------------------------------------
	// Tryby rozgrywki (F11), start/stop klawiszem T:
	//  PRZYPLYW - woda rośnie od poziomu morza w tempie z numerycznego +/-,
	//             dochodzi do 5000, stoi chwilę i odpływa z powrotem do morza;
	//  TSUNAMI  - fala z morza (8 m + grzbiet 7 m) zalewa dolne miasto,
	//             a potem woda dalej rośnie jak przy przypływie do 5000,
	//             stoi i odpływa do morza.
	// F10 to ręczna powódź do testów: stoi, dopóki jej nie wyłączysz
	// (rośnie tylko, gdy ustawione jest tempo przypływu).
	// ------------------------------------------------------------------
	enum TsunamiMode { MODE_TIDE, MODE_TSUNAMI };
	static int Tsunami_Mode = MODE_TSUNAMI;

	struct TsunamiRiseRate { float cmPerSec; const char* label; };
	static const TsunamiRiseRate TSUNAMI_RISE_RATES[] = {
		{ 0.0f,           "stoi" },
		{ 100.0f / 60.0f, "1 m / 60 s" },
		{ 100.0f / 30.0f, "1 m / 30 s" },
		{ 100.0f / 10.0f, "1 m / 10 s" },
		{ 100.0f / 5.0f,  "1 m / 5 s" },
	};
	static const int TSUNAMI_RISE_RATE_COUNT = sizeof(TSUNAMI_RISE_RATES) / sizeof(TSUNAMI_RISE_RATES[0]);
	static int Tsunami_RiseIdx = 3; // domyślnie 1 m / 10 s

	enum TsunamiFloodPhase { FLOOD_RISING, FLOOD_PEAK, FLOOD_RECEDING, FLOOD_MANUAL };
	static const float TSUNAMI_TIDE_PEAK_Y      = 5000.0f;        // szczyt przypływu (wysokość w świecie)
	static const float TSUNAMI_TIDE_PEAK_SECS   = 20.0f;          // ile woda stoi na szczycie przypływu
	static const float TSUNAMI_TIDE_RECEDE_MIN  = 100.0f / 30.0f; // odpływ co najmniej 1 m / 30 s

	static int   Tsunami_FloodPhase     = FLOOD_MANUAL;
	static float Tsunami_FloodPhaseTime = 0.0f;
	static float Tsunami_FloodPeakY     = 0.0f; // dokąd rośnie woda w tym zdarzeniu
	static float Tsunami_FloodHoldSecs  = 0.0f; // ile stoi na szczycie
	static float Tsunami_FloodRecede    = 0.0f; // tempo odpływu (cm/s); 0 = jak przypływ
	static float Tsunami_FloodStartY    = 0.0f; // poziom startu - zapas, gdy nie znamy poziomu morza

	static void Tsunami_ResetUnderwaterFX();
	static bool Tsunami_FloodFromWave = false; // trwająca powódź to woda niesiona przez tsunami

	// Ręczna powódź (F10): stoi na danym poziomie.
	static void Tsunami_StartManualFlood(float level)
	{
		Tsunami_FloodOn = true;
		Tsunami_FloodFromWave = false;
		Tsunami_FloodY = level;
		Tsunami_FloodStartY = level;
		Tsunami_FloodPhase = FLOOD_MANUAL;
		Tsunami_FloodPhaseTime = 0.0f;
	}

	// Zdarzenie: woda od 'level' rośnie (albo od razu stoi, gdy rise=false)
	// do 'peak', stoi 'hold' sekund, potem odpływa do morza.
	static void Tsunami_StartFloodEvent(float level, float peak, bool rise, float hold, float recede)
	{
		Tsunami_FloodOn = true;
		Tsunami_FloodFromWave = false; // fala ustawia to sama po przejęciu wody
		Tsunami_FloodY = level;
		Tsunami_FloodStartY = level;
		Tsunami_FloodPeakY = peak;
		Tsunami_FloodHoldSecs = hold;
		Tsunami_FloodRecede = recede;
		Tsunami_FloodPhase = rise ? FLOOD_RISING : FLOOD_PEAK;
		Tsunami_FloodPhaseTime = 0.0f;
	}

	static float Tsunami_NaturalLevel()
	{
		return Tsunami_SeaLevelKnown ? Tsunami_SeaLevel : Tsunami_FloodStartY;
	}

	static void Tsunami_UpdateRise()
	{
		if (!Tsunami_FloodOn || !ztimer)
			return;

		const float dt = ztimer->frameTimeFloatSecs;
		const float rate = TSUNAMI_RISE_RATES[Tsunami_RiseIdx].cmPerSec;
		Tsunami_FloodPhaseTime += dt;

		switch (Tsunami_FloodPhase)
		{
		case FLOOD_MANUAL:
			Tsunami_FloodY += rate * dt;
			break;

		case FLOOD_RISING:
			Tsunami_FloodY += rate * dt;
			if (Tsunami_FloodY >= Tsunami_FloodPeakY)
			{
				Tsunami_FloodY = Tsunami_FloodPeakY;
				Tsunami_FloodPhase = FLOOD_PEAK;
				Tsunami_FloodPhaseTime = 0.0f;
			}
			break;

		case FLOOD_PEAK:
			if (Tsunami_FloodPhaseTime >= Tsunami_FloodHoldSecs)
			{
				Tsunami_FloodPhase = FLOOD_RECEDING;
				Tsunami_FloodPhaseTime = 0.0f;
			}
			break;

		case FLOOD_RECEDING:
		{
			const float speed = Tsunami_FloodRecede > 0.0f ? Tsunami_FloodRecede : (std::max)(rate, TSUNAMI_TIDE_RECEDE_MIN);
			Tsunami_FloodY -= speed * dt;
			if (Tsunami_FloodY <= Tsunami_NaturalLevel())
			{
				// Woda 2.0: poziom na brzegach doszedł do morza, ale w mieście
				// woda jeszcze spływa ulicami - powódź trwa, dopóki nie spłynie.
				if (Tsunami_SimHoldFlood(dt))
				{
					Tsunami_FloodY = Tsunami_NaturalLevel();
					break;
				}
				// Woda wróciła do morza - koniec powodzi.
				Tsunami_FloodOn = false;
				Tsunami_FloodFromWave = false;
				Tsunami_FloodPhase = FLOOD_MANUAL;
				Tsunami_ResetUnderwaterFX();
			}
			break;
		}
		}
	}

	static const char* Tsunami_FloodPhaseName()
	{
		if (!Tsunami_FloodOn)
			return "-";
		switch (Tsunami_FloodPhase)
		{
		case FLOOD_RISING:    return "wzrost";
		case FLOOD_PEAK:      return "SZCZYT";
		case FLOOD_RECEDING:  return "ODPLYW";
		default:              return "reczna";
		}
	}

	// Szuka w statycznej siatce świata materiału morza: spośród wielokątów
	// z grupą WATER wybiera materiał, który występuje najczęściej (ocean ma
	// zdecydowanie najwięcej wielokątów; rzeki i jeziorka mniej).
	// Zapamiętuje też jeden wielokąt z tym materiałem - silnik może odczytywać
	// m_poWaterPoly (np. materiał do dźwięku), więc podajemy prawdziwy wielokąt.
	static zCPolygon* Tsunami_FindAnyWaterPoly()
	{
		if (!ogame)
			return nullptr;

		zCWorld* world = ogame->GetGameWorld();
		if (!world)
			return nullptr;

		if (world == Tsunami_PolyWorld)
			return Tsunami_WaterPoly;

		Tsunami_PolyWorld = world;
		Tsunami_WaterPoly = nullptr;
		Tsunami_SeaMaterial = nullptr;
		Tsunami_SeaLevelKnown = false;

		zCBspTree& bsp = world->bspTree;
		zCPolygon** list = bsp.treePolyList;
		int count = bsp.numPolys;
		if (!list && bsp.mesh)
		{
			list = bsp.mesh->polyList;
			count = bsp.mesh->numPoly;
		}

		// Mała lista (materiał, liczba wielokątów, przykładowy wielokąt).
		struct Entry { zCMaterial* mat; int count; zCPolygon* poly; };
		Entry entries[64];
		int numEntries = 0;

		for (int i = 0; list && i < count; i++)
		{
			zCPolygon* poly = list[i];
			if (!poly || !poly->material || poly->material->matGroup != zMAT_GROUP_WATER)
				continue;

			int k = 0;
			while (k < numEntries && entries[k].mat != poly->material)
				k++;
			if (k == numEntries)
			{
				if (numEntries == 64)
					continue;
				entries[numEntries++] = { poly->material, 0, poly };
			}
			entries[k].count++;
		}

		int best = -1;
		for (int k = 0; k < numEntries; k++)
			if (best < 0 || entries[k].count > entries[best].count)
				best = k;

		if (best >= 0)
		{
			Tsunami_SeaMaterial = entries[best].mat;
			Tsunami_WaterPoly = entries[best].poly;

			// Naturalny poziom morza: najczęstsza wysokość (co 50 cm) wierzchołków
			// wielokątów morza - ocean jest płaski, więc wygrywa jego poziom.
			std::unordered_map<int, int> heights;
			for (int i = 0; i < count; i++)
			{
				zCPolygon* poly = list[i];
				if (!poly || poly->material != Tsunami_SeaMaterial || !poly->vertex || poly->polyNumVert == 0 || !poly->vertex[0])
					continue;
				heights[(int)floorf(poly->vertex[0]->position[1] / 50.0f)]++;
			}
			int bestBin = 0, bestCount = 0;
			for (const auto& h : heights)
				if (h.second > bestCount)
				{
					bestBin = h.first;
					bestCount = h.second;
				}
			Tsunami_SeaLevelKnown = bestCount > 0;
			Tsunami_SeaLevel = (bestBin + 0.5f) * 50.0f;
		}

		return Tsunami_WaterPoly;
	}

	// ------------------------------------------------------------------
	// Tsunami, krok 3: widoczna tafla wody.
	// Budujemy w kodzie płaską siatkę (64 x 64 pól po 5 m = 320 x 320 m)
	// z materiałem morza, zamieniamy ją na zCProgMeshProto (format modeli
	// 3D, który rysuje też GD3D11) i wstawiamy do świata jako zwykły obiekt
	// (vob) na wysokości powodzi. Tafla ma dwie strony: z góry i spod wody.
	// Gdy bohater odejdzie od środka tafli, przesuwamy ją za nim (skokami
	// o pełne pola, żeby tekstura się nie przesuwała).
	// ------------------------------------------------------------------
	// Tafla jest płaska, więc nie potrzebuje gęstej siatki: 16 x 16 pól po
	// 60 m (960 x 960 m, ~4 tys. trójkątów). Gęsta siatka (37 tys. trójkątów)
	// budowała się kilka sekund - stąd zacięcie gry na końcu fali.
	static const int   TSUNAMI_SURF_CELLS = 16;
	static const float TSUNAMI_SURF_CELL  = 6000.0f; // 60 m
	static const float TSUNAMI_SURF_UV    = 12.0f;   // tekstura powtarza się co 5 m (całkowita liczba na pole)

	static zCVob* Tsunami_SurfaceVob = nullptr;
	static float  Tsunami_SurfaceX   = 0.0f;
	static float  Tsunami_SurfaceZ   = 0.0f;

	static zCProgMeshProto* Tsunami_BuildSurfaceVisual(zCMaterial* material)
	{
		// UWAGA: nie używamy zCMesh::AddPoly(pozycje, UV) - w silniku ta
		// wersja ustawia UV (SetMapping) zanim przydzieli wierzchołki
		// wielokąta, co kończy się Access Violation. Dlatego: najpierw
		// wierzchołki, potem wielokąt z gotowych wierzchołków, na końcu UV.
		zCMesh* mesh = new zCMesh();
		const int   n    = TSUNAMI_SURF_CELLS;
		const float half = n * TSUNAMI_SURF_CELL * 0.5f;

		// Siatka (n+1) x (n+1) wspólnych wierzchołków.
		zCVertex** verts = new zCVertex*[(n + 1) * (n + 1)];
		for (int i = 0; i <= n; i++)
		{
			for (int j = 0; j <= n; j++)
			{
				zVEC3 p(-half + i * TSUNAMI_SURF_CELL, 0.0f, -half + j * TSUNAMI_SURF_CELL);
				verts[i * (n + 1) + j] = mesh->AddVertex(p);
			}
		}

		auto addTri = [mesh](zCVertex* v0, zCVertex* v1, zCVertex* v2,
		                     const zVEC2& t0, const zVEC2& t1, const zVEC2& t2)
		{
			zCPolygon* poly = mesh->AddPoly(v0, v1, v2);
			if (poly)
				poly->SetMapping(t0, t1, t2);
		};

		for (int i = 0; i < n; i++)
		{
			for (int j = 0; j < n; j++)
			{
				zCVertex* a = verts[i * (n + 1) + j];
				zCVertex* b = verts[(i + 1) * (n + 1) + j];
				zCVertex* c = verts[(i + 1) * (n + 1) + j + 1];
				zCVertex* d = verts[i * (n + 1) + j + 1];

				const float k = TSUNAMI_SURF_UV;
				const zVEC2 ua(i * k, j * k), ub((i + 1) * k, j * k);
				const zVEC2 uc((i + 1) * k, (j + 1) * k), ud(i * k, (j + 1) * k);

				// strona górna i dolna (odwrotna kolejność wierzchołków)
				addTri(a, b, c, ua, ub, uc);
				addTri(a, c, d, ua, uc, ud);
				addTri(a, c, b, ua, uc, ub);
				addTri(a, d, c, ua, ud, uc);
			}
		}
		delete[] verts;

		mesh->SetMaterial(material);
		mesh->CalcNormals();
		mesh->CalcBBox3D(FALSE);

		zCProgMeshProto* proto = new zCProgMeshProto();
		zCProgMeshProto::BuildProgMeshProto(mesh, proto, nullptr, zPM_BUILD_FLAG_NO_LOD);
		mesh->Release();
		return proto;
	}

	// Zdejmuje taflę ze świata i zwalnia ją (np. przy wyłączeniu powodzi albo wczytaniu gry).
	static void Tsunami_DestroySurface()
	{
		if (!Tsunami_SurfaceVob)
			return;

		if (Tsunami_SurfaceVob->homeWorld)
			Tsunami_SurfaceVob->homeWorld->RemoveVob(Tsunami_SurfaceVob);

		Tsunami_SurfaceVob->Release();
		Tsunami_SurfaceVob = nullptr;
	}

	static float Tsunami_Snap(float v)
	{
		return floorf(v / TSUNAMI_SURF_CELL + 0.5f) * TSUNAMI_SURF_CELL;
	}

	// Ważne dla GD3D11: obiekt dodany w trakcie gry jest rysowany tylko,
	// gdy jego PUNKT ZACZEPIENIA (pozycja vob) jest bliżej kamery niż
	// OutdoorVobDrawRadius - dla Khorinis 300 m (GD3D11/ZENResources/
	// NEWWORLD.INI). Rozmiar siatki nie ma znaczenia. Dlatego każda
	// widoczna woda trzyma punkt zaczepienia blisko bohatera.
	static bool Tsunami_SurfaceRotated = false;
	static bool Tsunami_BehindSurfacePlacement(float& x, float& y, float& z, float& dirX, float& dirZ);

	// Tworzy taflę (jeśli trzeba) i ustawia ją: na wysokości powodzi wokół
	// bohatera albo - podczas fali - jako wodę za czołem fali.
	static void Tsunami_UpdateSurface()
	{
		float bx = 0, by = 0, bz = 0, bdx = 0, bdz = 1;
		const bool behind = Tsunami_BehindSurfacePlacement(bx, by, bz, bdx, bdz);
		// Woda 2.0: wodę pokazują kafle symulacji albo renderer GD3D11 - płaska tafla by się dublowała.
		if ((!Tsunami_FloodOn && !behind) || !ogame || !player || Tsunami_HideOldWater())
		{
			Tsunami_DestroySurface();
			return;
		}

		zCWorld* world = ogame->GetGameWorld();
		Tsunami_FindAnyWaterPoly();
		if (!world || !Tsunami_SeaMaterial)
			return;

		const zVEC3 heroPos = player->GetPositionWorld();

		if (!Tsunami_SurfaceVob)
		{
			zCProgMeshProto* visual = Tsunami_BuildSurfaceVisual(Tsunami_SeaMaterial);

			zCVob* vob = new zCVob();
			Tsunami_SurfaceVob = vob; // od razu: hook CalcGroundPoly musi go rozpoznać już przy AddVob
			vob->SetVisual(visual);
			visual->Release(); // vob trzyma własną referencję
			vob->SetCollDet(FALSE);
			vob->dontWriteIntoArchive = TRUE; // nie trafia do zapisu gry

			Tsunami_SurfaceX = Tsunami_Snap(heroPos[0]);
			Tsunami_SurfaceZ = Tsunami_Snap(heroPos[2]);
			vob->SetPositionWorld(zVEC3(Tsunami_SurfaceX, behind ? by : Tsunami_FloodY, Tsunami_SurfaceZ));
			world->AddVob(vob);
			Tsunami_SurfaceRotated = false;
		}

		// Woda za czołem fali: tafla obrócona w kierunku ruchu fali, przednią
		// krawędzią tuż za czołem (nie wychodzi przed falę).
		if (behind)
		{
			Tsunami_SurfaceVob->SetHeadingAtWorld(zVEC3(bdx, 0.0f, bdz));
			Tsunami_SurfaceVob->SetPositionWorld(zVEC3(bx, by, bz));
			Tsunami_SurfaceRotated = true;
			return;
		}
		if (Tsunami_SurfaceRotated)
		{
			Tsunami_SurfaceVob->SetHeadingAtWorld(zVEC3(0.0f, 0.0f, 1.0f));
			Tsunami_SurfaceRotated = false;
			Tsunami_SurfaceX = Tsunami_Snap(heroPos[0]);
			Tsunami_SurfaceZ = Tsunami_Snap(heroPos[2]);
		}

		// Przesuń taflę za bohaterem co pole (60 m) - punkt zaczepienia musi
		// zostać blisko kamery (patrz wyżej), a tekstura się nie przesuwa.
		if (fabsf(heroPos[0] - Tsunami_SurfaceX) > TSUNAMI_SURF_CELL || fabsf(heroPos[2] - Tsunami_SurfaceZ) > TSUNAMI_SURF_CELL)
		{
			Tsunami_SurfaceX = Tsunami_Snap(heroPos[0]);
			Tsunami_SurfaceZ = Tsunami_Snap(heroPos[2]);
		}

		const zVEC3 wanted(Tsunami_SurfaceX, Tsunami_FloodY, Tsunami_SurfaceZ);
		const zVEC3 current = Tsunami_SurfaceVob->GetPositionWorld();
		if (current[0] != wanted[0] || current[1] != wanted[1] || current[2] != wanted[2])
			Tsunami_SurfaceVob->SetPositionWorld(wanted);
	}

	// ------------------------------------------------------------------
	// Tsunami, krok 5: fala tsunami.
	//
	// Profil wody względem czoła fali (u = odległość przed czołem, w cm):
	//   h(u) = R * 0.5 * (1 - tanh(u / Lb))      <- "schodek": za falą woda
	//                                              stoi R wyżej, przed nią sucho
	//        + A * sech²(u / Lc)                 <- grzbiet na czole (fala samotna)
	// Czoło idzie z prędkością fali samotnej c = sqrt(g * (h0 + A)).
	// Boki fali łagodnie opadają (smoothstep), żeby nie była "ucięta".
	//
	// Fala startuje TSUNAMI_WAVE_START_DIST przed bohaterem, tam gdzie
	// patrzy kamera, i idzie w stronę bohatera. Po przejściu 300 m za
	// bohatera staje, woda stoi 40 s, potem przez 30 s opada i fala znika.
	//
	// Ta sama funkcja (Tsunami_WaveHeightAt) zasila fizykę (pływanie),
	// kamerę (filtr pod wodą), ucieczkę NPC i kształt widocznej siatki.
	// Siatkę budujemy raz, już obróconą w kierunku ruchu - potem tylko ją
	// przesuwamy (GD3D11 dobrze znosi ruch obiektu, gorzej zmianę kształtu).
	//
	// Jednostki silnika: 1 = 1 cm.
	// ------------------------------------------------------------------
	static const float TSUNAMI_WAVE_START_DIST = 40000.0f; // start 400 m przed bohaterem
	static const float TSUNAMI_WAVE_OVERSHOOT  = 70000.0f; // powódź przejmuje wodę, gdy czoło minie bohatera o 700 m
	                                                       // (dalej niż sięga tafla powodzi - brak przeskoku w obrazie)
	static const float TSUNAMI_WAVE_SKIRT      = 2500.0f;  // przed czołem i na bokach siatka schodzi 25 m w dół,
	                                                       // żeby po podniesieniu fali jej brzegi nie wisiały w powietrzu
	static const float TSUNAMI_WAVE_AMPLITUDE  = 700.0f;   // A: grzbiet 7 m ponad wodę za falą
	static const float TSUNAMI_WAVE_RISE       = 800.0f;   // R: za falą woda 8 m nad morzem
	static const float TSUNAMI_WAVE_SPEED_SCALE = 0.5f;    // do testów: połowa prędkości z wzoru
	static const float TSUNAMI_WAVE_CREST_LEN  = 2500.0f;  // Lc: szerokość grzbietu
	static const float TSUNAMI_WAVE_BORE_LEN   = 1500.0f;  // Lb: łagodność schodka
	static const float TSUNAMI_WAVE_WIDTH      = 120000.0f; // szerokość czoła: 1,2 km (szersza niż tafla powodzi)
	static const float TSUNAMI_WAVE_EDGE_FADE  = 10000.0f; // boki opadają na ostatnich 100 m
	static const float TSUNAMI_WAVE_DEPTH      = 2000.0f;  // h0: "głębokość morza" do wzoru na prędkość
	static const float TSUNAMI_GRAVITY         = 981.0f;   // g w cm/s²
	static const float TSUNAMI_WAVE_AHEAD      = 8000.0f;  // siatka sięga 80 m przed czoło (ogon grzbietu)
	static const float TSUNAMI_WAVE_BEHIND     = 80000.0f; // i 800 m za czoło
	static const float TSUNAMI_WAVE_FADE_SPEED = 100.0f;   // grzbiet odpływającej fali chowa się pod taflę 1 m/s
	static const float TSUNAMI_BEHIND_FROM     = 25000.0f; // tafla przejmuje wodę za falą, gdy czoło jest 250 m za bohaterem
	static const float TSUNAMI_SURF_HALF       = 48000.0f; // połowa boku tafli (16 x 60 m / 2)
	static const float TSUNAMI_PIVOT_MAX       = 25000.0f; // punkt zaczepienia najwyżej 250 m od bohatera (zasięg 300 m)

	struct TsunamiWave
	{
		bool   active    = false;
		float  originX   = 0.0f, originZ = 0.0f; // punkt startu
		float  dirX      = 0.0f, dirZ    = 0.0f; // kierunek ruchu (poziomo, długość 1)
		float  baseY     = 0.0f;                 // poziom morza
		float  rise      = 0.0f;                 // R: o ile woda za falą stoi nad morzem
		float  amplitude = 0.0f;                 // A: grzbiet ponad wodę za falą
		float  time      = 0.0f;                 // sekundy od startu
		float  extra     = 0.0f;                 // o ile woda za falą już podrosła (przypływ niesiony przez falę)
		float  heroAlong = 0.0f;                 // gdzie jest bohater wzdłuż ruchu fali (liczone co klatkę)
		float  heroLat   = 0.0f;                 // i w bok
		float  behindStart = -1.0f;              // od kiedy wodę za falą pokazuje tafla przy bohaterze (-1 = jeszcze nie)
		float  travelEnd = 0.0f;                 // dystans, gdy czoło minęło bohatera o 300 m
		bool   converted = false;                // woda za falą przeszła już w powódź
		zCVob* vob       = nullptr;              // widoczna siatka fali
	};
	static TsunamiWave Tsunami_Wave;
	static bool  Tsunami_EventRequest = false; // klawisz T wciśnięty - obsłużymy przed renderem

	// Zdejmuje niebieski filtr "pod wodą"; jeśli bohater nurkuje w prawdziwym
	// morzu, oryginalna logika kamery włączy go z powrotem.
	static void Tsunami_ResetUnderwaterFX()
	{
		if (!zCAICamera::current || !ogame || !ogame->GetGameWorld())
			return;
		zCSkyControler* sky = ogame->GetGameWorld()->GetActiveSkyControler();
		zCAICamera::current->underWater = 0;
		if (sky)
			sky->SetUnderwaterFX(0);
	}

	// Prędkość fali samotnej c = sqrt(g (h0 + A)). Przy brzegu tsunami
	// zwalnia do kilkudziesięciu km/h (na otwartym oceanie ~700 km/h).
	static float Tsunami_WaveSpeed()
	{
		return TSUNAMI_WAVE_SPEED_SCALE * sqrtf(TSUNAMI_GRAVITY * (TSUNAMI_WAVE_DEPTH + Tsunami_Wave.amplitude));
	}

	static float Tsunami_Sech2(float x)
	{
		const float c = coshf(x);
		return 1.0f / (c * c);
	}

	// Wysokość wody nad morzem w odległości u przed czołem.
	static float Tsunami_WaveProfile(float u)
	{
		const float bore  = Tsunami_Wave.rise * 0.5f * (1.0f - tanhf(u / TSUNAMI_WAVE_BORE_LEN));
		const float crest = Tsunami_Wave.amplitude * Tsunami_Sech2(u / TSUNAMI_WAVE_CREST_LEN);
		return bore + crest;
	}

	// 1 w środku czoła, łagodnie do 0 na bokach.
	static float Tsunami_WaveEdgeFade(float lateral)
	{
		const float half = TSUNAMI_WAVE_WIDTH * 0.5f;
		const float a = fabsf(lateral);
		if (a >= half)
			return 0.0f;
		if (a <= half - TSUNAMI_WAVE_EDGE_FADE)
			return 1.0f;
		const float t = (half - a) / TSUNAMI_WAVE_EDGE_FADE;
		return t * t * (3.0f - 2.0f * t);
	}

	// Chwila, gdy czoło mija bohatera o 300 m: woda za falą przechodzi
	// w powódź, a fala płynie dalej i jej grzbiet opada 1 m/s, aż schowa
	// się pod powodzią - bez "przeskoku" w obrazie.
	static float Tsunami_WaveStopTime()
	{
		return Tsunami_Wave.travelEnd / Tsunami_WaveSpeed();
	}

	static float Tsunami_WaveFront()
	{
		return Tsunami_WaveSpeed() * Tsunami_Wave.time;
	}

	// O ile siatka fali schowała się pod taflę (tylko grzbiet; poziom wody
	// za falą trzyma tafla przy bohaterze).
	static float Tsunami_WaveSink()
	{
		if (Tsunami_Wave.behindStart < 0.0f)
			return 0.0f;
		return (Tsunami_Wave.time - Tsunami_Wave.behindStart) * TSUNAMI_WAVE_FADE_SPEED;
	}

	// Gdzie stoi tafla "za falą" (patrz Tsunami_UpdateSurface).
	static bool Tsunami_BehindSurfacePlacement(float& x, float& y, float& z, float& dirX, float& dirZ)
	{
		if (!Tsunami_Wave.active || Tsunami_Wave.converted || Tsunami_Wave.behindStart < 0.0f || Tsunami_FloodOn)
			return false;

		const float front = Tsunami_WaveFront();
		// Środek: przednia krawędź ~100 m za czołem, ale punkt zaczepienia
		// najwyżej 250 m od bohatera.
		float center = front - 10000.0f - TSUNAMI_SURF_HALF;
		center = (std::max)(center, Tsunami_Wave.heroAlong - TSUNAMI_PIVOT_MAX);
		center = (std::min)(center, Tsunami_Wave.heroAlong + TSUNAMI_PIVOT_MAX);

		const float rightX = Tsunami_Wave.dirZ, rightZ = -Tsunami_Wave.dirX;
		x = Tsunami_Wave.originX + Tsunami_Wave.dirX * center + rightX * Tsunami_Wave.heroLat;
		z = Tsunami_Wave.originZ + Tsunami_Wave.dirZ * center + rightZ * Tsunami_Wave.heroLat;
		// 15 cm pod poziomem z fizyki: tam, gdzie siatka fali jeszcze jest,
		// wygrywa ona i nic nie migocze.
		y = Tsunami_Wave.baseY + Tsunami_Wave.rise + Tsunami_Wave.extra - 15.0f;
		dirX = Tsunami_Wave.dirX;
		dirZ = Tsunami_Wave.dirZ;
		return true;
	}

	// Poziom wody fali w punkcie (x, z). false = fala tu nie sięga.
	static bool Tsunami_WaveHeightAt(float x, float z, float& outY)
	{
		if (!Tsunami_Wave.active)
			return false;

		const float dx = x - Tsunami_Wave.originX;
		const float dz = z - Tsunami_Wave.originZ;
		const float along   = dx * Tsunami_Wave.dirX + dz * Tsunami_Wave.dirZ;  // wzdłuż ruchu
		const float lateral = dx * Tsunami_Wave.dirZ - dz * Tsunami_Wave.dirX;  // w bok
		const float u = along - Tsunami_WaveFront();

		// Dokładnie ten sam zasięg co widoczna siatka.
		if (u > TSUNAMI_WAVE_AHEAD || u < -TSUNAMI_WAVE_BEHIND)
			return false;

		const float fade  = Tsunami_WaveEdgeFade(lateral);
		const float bore  = Tsunami_Wave.rise * 0.5f * (1.0f - tanhf(u / TSUNAMI_WAVE_BORE_LEN)) * fade;
		const float crest = Tsunami_Wave.amplitude * Tsunami_Sech2(u / TSUNAMI_WAVE_CREST_LEN) * fade;
		if (bore + crest < 5.0f)
			return false;

		// Chowa się tylko grzbiet - woda za falą zostaje na swoim poziomie.
		outY = Tsunami_Wave.baseY + Tsunami_Wave.extra + bore + (std::max)(crest - Tsunami_WaveSink(), 0.0f);
		return true;
	}

	// ------------------------------------------------------------------
	// Woda 2.0: symulacja płytkiej wody (solver w ShallowWater.h).
	//
	// Na starcie zdarzenia wypalamy siatkę 512 x 512 komórek po 2 m
	// (~1 km²) wokół bohatera, przesuniętą o 150 m w stronę morza: dla
	// każdej komórki najwyższa powierzchnia statycznej siatki świata nad
	// jej środkiem (dachy i mury budynków = przeszkody), a pod wodą z mapy
	// - dno. Potem woda płynie po tej siatce: fala wchodzi od morza (pas
	// morski ~420 m od bohatera ściąga wodę do poziomu fali), rozbija się
	// o ściany i odbija, płynie ulicami, za budynkami zostaje sucho;
	// powódź wlewa się ulicami i spływa z powrotem do morza.
	//
	// Solver liczy osobny wątek (równolegle z renderowaniem), gra czyta
	// gotowy poprzedni wynik. Fizyka (pływanie), kamera, pływające
	// przedmioty i ucieczka NPC czytają wodę przez Tsunami_WaterHeightAt -
	// w siatce z symulacji, poza nią ze wzoru (jak dotąd).
	// F8: symulacja / dawna woda ze wzoru (bez zmian).
	// ------------------------------------------------------------------
	static const int   TSUNAMI_SIM_N         = 512;      // komórek na bok
	static const float TSUNAMI_SIM_CELL      = 200.0f;   // bok komórki: 2 m
	static const float TSUNAMI_SIM_SHIFT     = 15000.0f; // środek siatki 150 m od bohatera w stronę morza
	static const float TSUNAMI_SIM_SNAP      = 5000.0f;  // róg siatki co 50 m (ta sama siatka = wypalanie z pamięci)
	static const float TSUNAMI_SIM_SEA_FROM  = 42000.0f; // pas morski od 420 m od bohatera (fala startuje 400 m)
	static const float TSUNAMI_SIM_SEA_RAMP  = 6000.0f;  // waga pasa rośnie na pierwszych 60 m
	static const int   TSUNAMI_SIM_EDGE      = 10;       // brzeg siatki: 10 komórek (20 m) wymuszania
	static const float TSUNAMI_SIM_BAKE_MS   = 4.0f;     // budżet wypalania na klatkę (ms)
	static const int   TSUNAMI_SIM_INDOOR_R  = 6;        // w budynku: woda z komórek w promieniu 12 m
	static const float TSUNAMI_SIM_WAVE_RAMP = 8.0f;     // fala z pasa morskiego narasta przez 8 s
	static const float TSUNAMI_SIM_CREST_T   = 5.0f;     // grzbiet fali: szczyt po 5 s
	static const float TSUNAMI_SIM_CREST_W   = 2.5f;     // i szerokość w czasie
	static const float TSUNAMI_SIM_SOAK      = 4.0f;     // wsiąkanie przy odpływie (cm/s) - kałuże w zaułkach
	static const float TSUNAMI_SIM_SOAK_END  = 10.0f;    // i gdy morze już opadło
	static const float TSUNAMI_SIM_DRAIN_MAX = 90.0f;    // najdłużej tyle s czekamy, aż miasto obeschnie
	static const float TSUNAMI_SIM_DRY_LAND  = 30.0f;    // "obeschło": najgłębsza woda na lądzie < 30 cm
	static const float TSUNAMI_SIM_RECENTER  = 12000.0f; // bohater 120 m od brzegu siatki = siatka idzie za nim

	// SIM_ANALYTIC: siatka wypalona, ale woda ze wzoru (F8) - tylko dla renderera GD3D11.
	enum TsunamiSimStateId { SIM_OFF, SIM_BAKING, SIM_RUNNING, SIM_ANALYTIC };

	struct TsunamiSim
	{
		int      state   = SIM_OFF;
		zCWorld* world   = nullptr;
		int      nx      = 0, nz = 0;
		float    cell    = TSUNAMI_SIM_CELL;
		float    originX = 0.0f, originZ = 0.0f;
		float    heroX   = 0.0f, heroZ = 0.0f;   // bohater przy starcie (od niego liczymy pas morski)
		float    seaDirX = 0.0f, seaDirZ = 0.0f; // w stronę morza; (0, 0) = bez pasa morskiego

		// wypalanie
		std::vector<float> bakeBed, bakeWater;   // najwyższa powierzchnia / woda z mapy (-1e9 = brak)
		std::vector<float> bakeFloor;            // najniższa pozioma powierzchnia (+1e9 = brak)
		int      bakeNext  = 0, bakeTotal = 0;   // postęp po liście wielokątów świata
		int      bakeTris  = 0;
		float    bakeCpuMs = 0.0f;               // czas CPU wypalania (suma po klatkach)
		DWORD    bakeStart = 0;
		float    bakeSecs  = 0.0f;               // czas od startu do końca (zegar ścienny)
		bool     bakeCached = false;
		std::vector<float> bed;                  // gotowe dno (po wypaleniu; solver ma własną kopię)
		std::vector<float> rest;                 // spokojne lustro wody z mapy (morze, staw); -1e9 = ląd
		std::vector<float> floorLow;             // podłoga pod dachem (-1e9 = komórka bez dachu)
		int      roofCells = 0;                  // komórek pod dachem / nawisem
		int      seaCells  = 0;                  // komórek morza, nad którymi wymuszamy falę
		int      clampedCells = 0;               // komórek z dnem podniesionym do 30 m pod morzem
		int      recenters = 0;                  // ile razy siatka poszła za bohaterem

		// kontrola: te same komórki promieniem w dół (jak Tsunami_RoomAbove)
		float    rayUs = 0.0f;
		int      rayChecked = 0, rayMatched = 0;

		// praca solvera
		float    pendingDt = 0.0f;               // czas gry czekający na wątek symulacji
		bool     kicked    = false;              // zlecenie w toku
		float    mainMs    = 0.0f;               // koszt w wątku gry (bez wypalania)
		float    drainTime = 0.0f;               // ile czekamy na spłynięcie wody
		unsigned frame     = 0;
		bool     newFrame  = false;              // nowy wynik solvera do wysłania rendererowi
	};
	static TsunamiSim Tsunami_Sim;
	static TsunamiSwe Tsunami_Swe;

	// Ostatnie wypalanie (ta sama siatka przy kolejnym zdarzeniu = od razu gotowe).
	struct TsunamiSimCache
	{
		zCWorld* world = nullptr;
		float    originX = 0.0f, originZ = 0.0f;
		int      n = 0;
		std::vector<float> bed, water, floor;
	};
	static TsunamiSimCache Tsunami_SimCache;

	static bool Tsunami_SimRunning()
	{
		return Tsunami_Sim.state == SIM_RUNNING;
	}

	// Gotowy wynik symulacji (do odczytu w wątku gry) albo nullptr.
	static const TsunamiSweOutput* Tsunami_SimOutput()
	{
		return Tsunami_SimRunning() ? &Tsunami_Swe.out[Tsunami_Swe.front] : nullptr;
	}

	// Współrzędne w siatce: fx, fz = indeksy komórek liczone od środków.
	static bool Tsunami_SimGridPos(float x, float z, float& fx, float& fz)
	{
		fx = (x - Tsunami_Swe.originX) / Tsunami_Swe.cell - 0.5f;
		fz = (z - Tsunami_Swe.originZ) / Tsunami_Swe.cell - 0.5f;
		return fx >= 0.0f && fz >= 0.0f && fx <= (float)(Tsunami_Swe.nx - 1) && fz <= (float)(Tsunami_Swe.nz - 1);
	}

	// Lustro wody z symulacji w punkcie (x, z).
	//  -1: punkt poza siatką albo symulacja nie działa (wtedy woda ze wzoru),
	//   0: sucho,
	//   1: woda na wysokości outY.
	// Interpolacja dwuliniowa tylko po mokrych komórkach (płynne lustro).
	// hasY: znana wysokość punktu. Pod dachem / w budynku / pod łukiem
	// (punkt niżej niż powierzchnia komórki, a komórka sucha) woda "wchodzi
	// drzwiami": poziom = najwyższe lustro mokrych komórek w promieniu 12 m.
	static int Tsunami_SimSurfaceAt(float x, float z, bool hasY, float y, float& outY)
	{
		const TsunamiSweOutput* o = Tsunami_SimOutput();
		float fx, fz;
		if (!o || !Tsunami_SimGridPos(x, z, fx, fz))
			return -1;

		const int nx = Tsunami_Swe.nx, nz = Tsunami_Swe.nz;
		const float* depth = o->depth.data();
		const float* surf  = o->surface.data();

		const int cx = (int)(fx + 0.5f), cz = (int)(fz + 0.5f);
		const int c  = cz * nx + cx;
		if (hasY && depth[c] < TSUNAMI_SWE_WET && y < Tsunami_Swe.bed[c] - 100.0f)
		{
			// Ten sam poziom "wody w budynku" dostaje renderer (solver liczy
			// go raz na klatkę: najwyższe mokre lustro w promieniu 12 m).
			const float level = o->interior.size() == o->depth.size() ? o->interior[c] : -1.0e9f;
			if (level < -1.0e8f)
				return 0;
			outY = level;
			return 1;
		}

		int ix = (int)fx, iz = (int)fz;
		ix = (std::min)(ix, nx - 2);
		iz = (std::min)(iz, nz - 2);
		const float tx = fx - ix, tz = fz - iz;
		const int   idx[4] = { iz * nx + ix, iz * nx + ix + 1, (iz + 1) * nx + ix, (iz + 1) * nx + ix + 1 };
		const float w[4]   = { (1 - tx) * (1 - tz), tx * (1 - tz), (1 - tx) * tz, tx * tz };
		float sum = 0.0f, wsum = 0.0f;
		for (int k = 0; k < 4; k++)
			if (depth[idx[k]] >= TSUNAMI_SWE_WET)
			{
				sum += surf[idx[k]] * w[k];
				wsum += w[k];
			}
		if (wsum < 1.0e-3f)
			return 0;
		outY = sum / wsum;
		return 1;
	}

	// Prędkość wody (cm/s) w punkcie - do dryfu przedmiotów, rozbryzgów itp.
	// false: poza siatką, sucho albo symulacja nie działa.
	static bool Tsunami_SimVelocityAt(float x, float z, float& vx, float& vz)
	{
		const TsunamiSweOutput* o = Tsunami_SimOutput();
		float fx, fz;
		if (!o || !Tsunami_SimGridPos(x, z, fx, fz))
			return false;
		const int nx = Tsunami_Swe.nx, nz = Tsunami_Swe.nz;
		int ix = (std::min)((int)fx, nx - 2), iz = (std::min)((int)fz, nz - 2);
		const float tx = fx - ix, tz = fz - iz;
		const int   idx[4] = { iz * nx + ix, iz * nx + ix + 1, (iz + 1) * nx + ix, (iz + 1) * nx + ix + 1 };
		const float w[4]   = { (1 - tx) * (1 - tz), tx * (1 - tz), (1 - tx) * tz, tx * tz };
		float sx = 0.0f, sz = 0.0f, wsum = 0.0f;
		for (int k = 0; k < 4; k++)
			if (o->depth[idx[k]] >= TSUNAMI_SWE_WET)
			{
				sx += o->velX[idx[k]] * w[k];
				sz += o->velZ[idx[k]] * w[k];
				wsum += w[k];
			}
		if (wsum < 1.0e-3f)
			return false;
		vx = sx / wsum;
		vz = sz / wsum;
		return true;
	}

	// Woda ze wzoru (dawne zachowanie): powódź i fala - wygrywa wyższa.
	static bool Tsunami_AnalyticWaterHeightAt(float x, float z, float& outY);

	// Poziom wody w punkcie o znanej wysokości (pływanie, kamera, przedmioty):
	// w siatce symulacji z symulacji (także w budynkach), poza nią ze wzoru.
	static bool Tsunami_WaterHeightAtPos(const zVEC3& pos, float& outY)
	{
		const int sim = Tsunami_SimSurfaceAt(pos[0], pos[2], true, pos[1], outY);
		if (sim >= 0)
			return sim == 1;
		return Tsunami_AnalyticWaterHeightAt(pos[0], pos[2], outY);
	}

	// Poziom wody w punkcie (x, z) - lustro wody z góry.
	static bool Tsunami_WaterHeightAt(float x, float z, float& outY)
	{
		const int sim = Tsunami_SimSurfaceAt(x, z, false, 0.0f, outY);
		if (sim >= 0)
			return sim == 1;
		return Tsunami_AnalyticWaterHeightAt(x, z, outY);
	}

	// Poziom wody ze wzoru: powódź i fala - wygrywa wyższa.
	static bool Tsunami_AnalyticWaterHeightAt(float x, float z, float& outY)
	{
		bool has = false;
		if (Tsunami_FloodOn)
		{
			outY = Tsunami_FloodY;
			has = true;
		}

		float waveY;
		if (Tsunami_WaveHeightAt(x, z, waveY) && (!has || waveY > outY))
		{
			outY = waveY;
			has = true;
		}
		return has;
	}

	static bool Tsunami_AnyWater()
	{
		return Tsunami_FloodOn || Tsunami_Wave.active;
	}

	// Poziom, poniżej którego NPC nie są bezpieczni (do wyboru suchego celu).
	static float Tsunami_DangerLevel()
	{
		float level = -1.0e9f;
		if (Tsunami_FloodOn)
			level = Tsunami_FloodY;
		if (Tsunami_Wave.active)
			level = (std::max)(level, Tsunami_Wave.baseY + Tsunami_Wave.rise + Tsunami_Wave.extra);
		return level;
	}

	// Siatka fali: wzdłuż ruchu gęsto przy czole (co 3 m), rzadko za nim
	// (co 50 m, tam woda jest płaska); w poprzek co 40 m. Wierzchołki są
	// już obrócone w kierunku ruchu (w lokalnym układzie obiektu bez obrotu).
	static zCProgMeshProto* Tsunami_BuildWaveVisual(zCMaterial* material, float dirX, float dirZ)
	{
		float alongSamples[128];
		int nu = 0;
		for (float u = -TSUNAMI_WAVE_BEHIND; u < -6000.0f && nu < 100; u += 5000.0f)
			alongSamples[nu++] = u;
		for (float u = -6000.0f; u <= TSUNAMI_WAVE_AHEAD + 1.0f && nu < 128; u += 300.0f)
			alongSamples[nu++] = u;

		const int   nl   = 21;
		const float half = TSUNAMI_WAVE_WIDTH * 0.5f;
		const float step = TSUNAMI_WAVE_WIDTH / (nl - 1);

		// Prawy wektor (prostopadły do ruchu, poziomy) - zgodny z "lateral" w fizyce.
		const float rightX = dirZ, rightZ = -dirX;

		zCMesh* mesh = new zCMesh();
		zCVertex** verts = new zCVertex*[nu * nl];
		for (int i = 0; i < nu; i++)
		{
			const float u = alongSamples[i];
			for (int j = 0; j < nl; j++)
			{
				const float lat = -half + j * step;
				const float h = Tsunami_WaveProfile(u) * Tsunami_WaveEdgeFade(lat);
				// Tam, gdzie fala zanika (przed czołem, na bokach), siatka schodzi
				// stromo w dół ("fartuch"): nie migocze razem z taflą morza, a gdy
				// cała fala podnosi się z przypływem, jej brzegi nie wiszą w powietrzu.
				// Powyżej 60 cm kształt bez zmian.
				const float y = h < 60.0f ? h - TSUNAMI_WAVE_SKIRT * (1.0f - h / 60.0f) : h;
				zVEC3 p(dirX * u + rightX * lat, y, dirZ * u + rightZ * lat);
				verts[i * nl + j] = mesh->AddVertex(p);
			}
		}

		for (int i = 0; i + 1 < nu; i++)
		{
			for (int j = 0; j + 1 < nl; j++)
			{
				zCVertex* a = verts[i * nl + j];
				zCVertex* b = verts[(i + 1) * nl + j];
				zCVertex* c = verts[(i + 1) * nl + j + 1];
				zCVertex* d = verts[i * nl + j + 1];

				// UV w skali ~5 m na powtórzenie tekstury, jak tafla powodzi.
				const zVEC2 ua(alongSamples[i] / 500.0f,     (j * step) / 500.0f);
				const zVEC2 ub(alongSamples[i + 1] / 500.0f, (j * step) / 500.0f);
				const zVEC2 uc(alongSamples[i + 1] / 500.0f, ((j + 1) * step) / 500.0f);
				const zVEC2 ud(alongSamples[i] / 500.0f,     ((j + 1) * step) / 500.0f);

				zCPolygon* p;
				if ((p = mesh->AddPoly(a, b, c))) p->SetMapping(ua, ub, uc);
				if ((p = mesh->AddPoly(a, c, d))) p->SetMapping(ua, uc, ud);
				if ((p = mesh->AddPoly(a, c, b))) p->SetMapping(ua, uc, ub);
				if ((p = mesh->AddPoly(a, d, c))) p->SetMapping(ua, ud, uc);
			}
		}
		delete[] verts;

		mesh->SetMaterial(material);
		mesh->CalcNormals();
		mesh->CalcBBox3D(FALSE);

		zCProgMeshProto* proto = new zCProgMeshProto();
		zCProgMeshProto::BuildProgMeshProto(mesh, proto, nullptr, zPM_BUILD_FLAG_NO_LOD);
		mesh->Release();
		return proto;
	}

	static void Tsunami_DestroyWaveVob()
	{
		if (Tsunami_Wave.vob)
		{
			if (Tsunami_Wave.vob->homeWorld)
				Tsunami_Wave.vob->homeWorld->RemoveVob(Tsunami_Wave.vob);
			Tsunami_Wave.vob->Release();
			Tsunami_Wave.vob = nullptr;
		}
	}

	static void Tsunami_StopWave()
	{
		Tsunami_DestroyWaveVob();
		Tsunami_Wave.active = false;
	}

	// Widoczna siatka fali (już obrócona w kierunku ruchu), na czole fali.
	static void Tsunami_CreateWaveVob(zCWorld* world)
	{
		if (Tsunami_Wave.vob || !world || !Tsunami_SeaMaterial)
			return;
		zCProgMeshProto* visual = Tsunami_BuildWaveVisual(Tsunami_SeaMaterial, Tsunami_Wave.dirX, Tsunami_Wave.dirZ);
		zCVob* vob = new zCVob();
		Tsunami_Wave.vob = vob; // od razu: hook CalcGroundPoly musi go rozpoznać już przy AddVob
		vob->SetVisual(visual);
		visual->Release();
		vob->SetCollDet(FALSE);
		vob->dontWriteIntoArchive = TRUE; // nie trafia do zapisu gry
		const float front = Tsunami_Wave.active ? Tsunami_WaveFront() : 0.0f;
		vob->SetPositionWorld(zVEC3(Tsunami_Wave.originX + Tsunami_Wave.dirX * front, Tsunami_Wave.baseY,
			Tsunami_Wave.originZ + Tsunami_Wave.dirZ * front));
		world->AddVob(vob);
	}

	// Kierunek od bohatera w stronę otwartego morza: suma kierunków do
	// wielokątów morza (na poziomie morza) w promieniu 1,5 km, ważona ich
	// powierzchnią. W porcie Khorinis wskazuje zawsze wyjście na ocean.
	static float Tsunami_SeaDirX = 0.0f, Tsunami_SeaDirZ = 0.0f;
	static bool  Tsunami_SeaDirFound = false;

	static bool Tsunami_FindSeaDirection(zCWorld* world, const zVEC3& hero, float& outX, float& outZ)
	{
		if (!world || !Tsunami_SeaMaterial || !Tsunami_SeaLevelKnown)
			return false;

		zCBspTree& bsp = world->bspTree;
		zCPolygon** list = bsp.treePolyList;
		int count = bsp.numPolys;
		if (!list && bsp.mesh)
		{
			list = bsp.mesh->polyList;
			count = bsp.mesh->numPoly;
		}

		const float radius2 = 150000.0f * 150000.0f;
		double sumX = 0.0, sumZ = 0.0;
		for (int i = 0; list && i < count; i++)
		{
			zCPolygon* poly = list[i];
			if (!poly || poly->material != Tsunami_SeaMaterial || !poly->vertex || poly->polyNumVert < 3)
				continue;

			// środek i powierzchnia (wachlarz trójkątów, rzut na poziom)
			float cx = 0.0f, cy = 0.0f, cz = 0.0f, area = 0.0f;
			const zVEC3& v0 = poly->vertex[0]->position;
			for (int k = 0; k < poly->polyNumVert; k++)
			{
				const zVEC3& v = poly->vertex[k]->position;
				cx += v[0]; cy += v[1]; cz += v[2];
				if (k >= 2)
				{
					const zVEC3& a = poly->vertex[k - 1]->position;
					area += 0.5f * fabsf((a[0] - v0[0]) * (v[2] - v0[2]) - (v[0] - v0[0]) * (a[2] - v0[2]));
				}
			}
			cx /= poly->polyNumVert; cy /= poly->polyNumVert; cz /= poly->polyNumVert;
			if (fabsf(cy - Tsunami_SeaLevel) > 200.0f)
				continue; // to nie ocean (np. rzeka wyżej)

			const float dx = cx - hero[0], dz = cz - hero[2];
			const float d2 = dx * dx + dz * dz;
			if (d2 > radius2 || d2 < 1.0f)
				continue;
			const float d = sqrtf(d2);
			sumX += dx / d * area;
			sumZ += dz / d * area;
		}

		const double len = sqrt(sumX * sumX + sumZ * sumZ);
		if (len < 1.0)
			return false;
		outX = (float)(sumX / len);
		outZ = (float)(sumZ / len);
		return true;
	}

	// Start fali: TSUNAMI_WAVE_START_DIST od bohatera, od strony morza
	// (gdy morza nie ma w pobliżu - z kierunku, w który patrzy kamera).
	static void Tsunami_StartWave()
	{
		Tsunami_StopWave();
		if (!ogame || !player || !player->anictrl)
			return;

		zCWorld* world = ogame->GetGameWorld();
		Tsunami_FindAnyWaterPoly();
		if (!world || !Tsunami_SeaMaterial)
			return;

		const zVEC3 hero = player->GetPositionWorld();

		// Fala zawsze od morza. Zapas: kierunek patrzenia kamery.
		float lx, lz;
		Tsunami_SeaDirFound = Tsunami_FindSeaDirection(world, hero, lx, lz);
		if (!Tsunami_SeaDirFound)
		{
			zVEC3 look = (zCAICamera::current && zCAICamera::current->camVob)
				? zCAICamera::current->camVob->GetAtVectorWorld()
				: player->GetAtVectorWorld();
			lx = look[0];
			lz = look[2];
			const float len = sqrtf(lx * lx + lz * lz);
			if (len < 0.001f)
				return;
			lx /= len;
			lz /= len;
		}
		Tsunami_SeaDirX = lx;
		Tsunami_SeaDirZ = lz;
		// Fala rośnie z morza (zapas: 1 m pod stopami bohatera, gdy morza nie znaleźliśmy).
		const float seaY = Tsunami_SeaLevelKnown ? Tsunami_SeaLevel : player->anictrl->feetY - 100.0f;

		Tsunami_Wave.originX   = hero[0] + lx * TSUNAMI_WAVE_START_DIST;
		Tsunami_Wave.originZ   = hero[2] + lz * TSUNAMI_WAVE_START_DIST;
		Tsunami_Wave.dirX      = -lx; // fala idzie na bohatera
		Tsunami_Wave.dirZ      = -lz;
		Tsunami_Wave.baseY     = seaY;
		Tsunami_Wave.rise      = TSUNAMI_WAVE_RISE;
		Tsunami_Wave.amplitude = TSUNAMI_WAVE_AMPLITUDE;
		Tsunami_Wave.time      = 0.0f;
		Tsunami_Wave.extra     = 0.0f;
		Tsunami_Wave.behindStart = -1.0f;
		Tsunami_Wave.heroAlong = TSUNAMI_WAVE_START_DIST;
		Tsunami_Wave.heroLat   = 0.0f;
		Tsunami_Wave.travelEnd = TSUNAMI_WAVE_START_DIST + TSUNAMI_WAVE_OVERSHOOT;
		Tsunami_Wave.converted = false;
		Tsunami_ResetPanic();

		Tsunami_CreateWaveVob(world);
		Tsunami_Wave.active = true;
	}

	static bool Tsunami_EventRunning()
	{
		return Tsunami_Wave.active || (Tsunami_FloodOn && Tsunami_FloodPhase != FLOOD_MANUAL);
	}

	static void Tsunami_StopEverything()
	{
		Tsunami_StopWave();
		Tsunami_FloodOn = false;
		Tsunami_FloodFromWave = false;
		Tsunami_FloodPhase = FLOOD_MANUAL;
		Tsunami_ResetUnderwaterFX();
	}

	// T: start zdarzenia w wybranym trybie albo przerwanie trwającego.
	static void Tsunami_StartEvent()
	{
		if (!player || !player->anictrl)
			return;

		Tsunami_FindAnyWaterPoly();
		if (Tsunami_RiseIdx == 0)
			Tsunami_RiseIdx = 3; // "stoi" nic by nie dało - 1 m / 10 s

		if (Tsunami_Mode == MODE_TSUNAMI)
		{
			Tsunami_StartWave();
			return;
		}

		// Przypływ: od poziomu morza w górę do 5000.
		const float seaY = Tsunami_SeaLevelKnown ? Tsunami_SeaLevel : player->anictrl->feetY - 100.0f;
		Tsunami_StartFloodEvent(seaY, TSUNAMI_TIDE_PEAK_Y, true, TSUNAMI_TIDE_PEAK_SECS, 0.0f);
	}

	// Co klatkę (przed renderem): żądania z klawiatury, czas fali, przejście w powódź.
	static void Tsunami_UpdateWave()
	{
		if (Tsunami_EventRequest)
		{
			Tsunami_EventRequest = false;
			if (Tsunami_EventRunning())
				Tsunami_StopEverything();
			else
				Tsunami_StartEvent();
		}

		if (!Tsunami_Wave.active)
			return;

		const float dt = ztimer ? ztimer->frameTimeFloatSecs : 0.0f;
		Tsunami_Wave.time += dt;

		// Bohater we współrzędnych fali (może się ruszać).
		if (player)
		{
			const zVEC3 hero = player->GetPositionWorld();
			const float dx = hero[0] - Tsunami_Wave.originX, dz = hero[2] - Tsunami_Wave.originZ;
			Tsunami_Wave.heroAlong = dx * Tsunami_Wave.dirX + dz * Tsunami_Wave.dirZ;
			Tsunami_Wave.heroLat   = dx * Tsunami_Wave.dirZ - dz * Tsunami_Wave.dirX;
		}
		const float frontPastHero = Tsunami_WaveFront() - Tsunami_Wave.heroAlong;

		// Czoło 250 m za bohaterem: wodę za falą przejmuje tafla przy bohaterze,
		// a siatka fali (punkt zaczepienia na czole) zaczyna chować grzbiet,
		// zanim GD3D11 przestanie ją rysować (300 m).
		if (Tsunami_Wave.behindStart < 0.0f && frontPastHero >= TSUNAMI_BEHIND_FROM)
			Tsunami_Wave.behindStart = Tsunami_Wave.time;

		// Gdy czoło minie bohatera, woda za falą od razu zaczyna rosnąć
		// w tempie przypływu - fala niesie podnoszącą się wodę ze sobą.
		if (!Tsunami_Wave.converted && frontPastHero >= 0.0f)
		{
			const float maxExtra = TSUNAMI_TIDE_PEAK_Y - (Tsunami_Wave.baseY + Tsunami_Wave.rise);
			Tsunami_Wave.extra = (std::min)(Tsunami_Wave.extra + TSUNAMI_RISE_RATES[Tsunami_RiseIdx].cmPerSec * dt, (std::max)(maxExtra, 0.0f));
		}

		// Czoło jest 700 m za bohaterem: zwykła powódź przejmuje wodę na tym
		// samym poziomie i w tym samym tempie - w obrazie nic nie przeskakuje.
		// Potem rośnie do 5000, stoi i odpływa do morza.
		if (!Tsunami_Wave.converted && frontPastHero >= TSUNAMI_WAVE_OVERSHOOT)
		{
			const float level = Tsunami_Wave.baseY + Tsunami_Wave.rise + Tsunami_Wave.extra;
			if (!Tsunami_FloodOn || Tsunami_FloodY < level)
				Tsunami_StartFloodEvent(level, TSUNAMI_TIDE_PEAK_Y, true, TSUNAMI_TIDE_PEAK_SECS, 0.0f);
			Tsunami_FloodFromWave = true;
			Tsunami_Wave.converted = true;
			// Siatka fali jest już daleko (i niewidoczna) - koniec fali.
			Tsunami_StopWave();
			return;
		}

		// Zabezpieczenie: fala, która z jakiegoś powodu nie dotarła (np. bohater
		// biegnie razem z nią), znika po 10 minutach.
		if (Tsunami_Wave.time > 600.0f)
		{
			Tsunami_StopWave();
			if (!Tsunami_FloodOn)
				Tsunami_ResetUnderwaterFX();
			return;
		}

		// Woda 2.0: falę pokazuje symulacja albo renderer GD3D11 - siatka
		// fali znika (wraca, gdy znów potrzebna).
		if (Tsunami_HideOldWater())
			Tsunami_DestroyWaveVob();
		else if (!Tsunami_Wave.vob && ogame)
			Tsunami_CreateWaveVob(ogame->GetGameWorld());

		if (Tsunami_Wave.vob)
		{
			const float front = Tsunami_WaveFront();
			const zVEC3 pos(
				Tsunami_Wave.originX + Tsunami_Wave.dirX * front,
				Tsunami_Wave.baseY + Tsunami_Wave.extra - Tsunami_WaveSink(),
				Tsunami_Wave.originZ + Tsunami_Wave.dirZ * front);
			Tsunami_Wave.vob->SetPositionWorld(pos);
		}
	}

	// ------------------------------------------------------------------
	// Woda 2.0: wypalanie siatki, sterowanie solverem, podgląd kafelkami.
	// ------------------------------------------------------------------
	static bool Tsunami_SimMode = true; // Scroll Lock: true = symulacja, false = dawna woda ze wzoru

	static float Tsunami_SimElapsedMs(std::chrono::steady_clock::time_point t0)
	{
		return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
	}

	// Poziom na brzegach siatki: morze, a w czasie powodzi jej poziom
	// (świat poza siatką "jest zalany" - woda wlewa się ulicami z każdej strony).
	static float Tsunami_SimEdgeTarget()
	{
		float level = Tsunami_NaturalLevel();
		if (Tsunami_FloodOn)
			level = (std::max)(level, Tsunami_FloodY);
		return level;
	}

	// Poziom w pasie morskim i na morzu poza falą: jak na brzegach.
	// Samą falę solver dostaje jako profil (Tsunami_SimWaveParams) i liczy
	// ją w każdej komórce morza osobno - ściana wody idzie przez morze
	// dokładnie jak dawna fala ze wzoru.
	static float Tsunami_SimSeaTarget()
	{
		return Tsunami_SimEdgeTarget();
	}

	// Profil fali (schodek tanh + grzbiet sech²) co 50 cm od ogona za
	// czołem do 80 m przed nim - ten sam wzór co Tsunami_WaveHeightAt.
	static std::vector<float> Tsunami_SimLutBore, Tsunami_SimLutCrest;
	static float Tsunami_SimLutRise = -1.0f, Tsunami_SimLutAmp = -1.0f;
	static const float TSUNAMI_SIM_LUT_STEP = 50.0f;

	static void Tsunami_SimWaveParams(TsunamiSweParams& p)
	{
		p.wave = Tsunami_Wave.active && !Tsunami_Wave.converted;
		if (!p.wave)
			return;
		if (Tsunami_SimLutRise != Tsunami_Wave.rise || Tsunami_SimLutAmp != Tsunami_Wave.amplitude || Tsunami_SimLutBore.empty())
		{
			const int nl = (int)((TSUNAMI_WAVE_AHEAD + TSUNAMI_WAVE_BEHIND) / TSUNAMI_SIM_LUT_STEP) + 1;
			Tsunami_SimLutBore.resize(nl);
			Tsunami_SimLutCrest.resize(nl);
			for (int k = 0; k < nl; k++)
			{
				const float u = -TSUNAMI_WAVE_BEHIND + k * TSUNAMI_SIM_LUT_STEP;
				Tsunami_SimLutBore[k]  = Tsunami_Wave.rise * 0.5f * (1.0f - tanhf(u / TSUNAMI_WAVE_BORE_LEN));
				Tsunami_SimLutCrest[k] = Tsunami_Wave.amplitude * Tsunami_Sech2(u / TSUNAMI_WAVE_CREST_LEN);
			}
			Tsunami_SimLutRise = Tsunami_Wave.rise;
			Tsunami_SimLutAmp = Tsunami_Wave.amplitude;
		}
		p.waveOriginX = Tsunami_Wave.originX;
		p.waveOriginZ = Tsunami_Wave.originZ;
		p.waveDirX = Tsunami_Wave.dirX;
		p.waveDirZ = Tsunami_Wave.dirZ;
		p.waveFrontEnd = Tsunami_WaveFront();
		p.waveSpeed = Tsunami_WaveSpeed();
		p.waveBase = Tsunami_Wave.baseY + Tsunami_Wave.extra;
		p.waveSink = Tsunami_WaveSink();
		p.waveHalfWidth = TSUNAMI_WAVE_WIDTH * 0.5f;
		p.waveEdgeFade = TSUNAMI_WAVE_EDGE_FADE;
		p.lutStart = -TSUNAMI_WAVE_BEHIND;
		p.lutStep = TSUNAMI_SIM_LUT_STEP;
		p.lutBore = Tsunami_SimLutBore;
		p.lutCrest = Tsunami_SimLutCrest;
	}

	// Trójkąt (rzut na poziom) do siatki: w każdej komórce, której środek
	// leży w trójkącie, zapamiętujemy najwyższy punkt - dokładnie to, co
	// trafiłby promień puszczony z góry w środek komórki.
	// lowest = true: zamiast najwyższego punktu najniższy (podłoga pod dachem).
	static void Tsunami_SimRasterTri(float* dst, const zVEC3& a, const zVEC3& b, const zVEC3& c, bool lowest = false)
	{
		const TsunamiSim& S = Tsunami_Sim;
		const float inv = 1.0f / S.cell;
		// współrzędne w komórkach, środki komórek na liczbach całkowitych
		const float ax = (a[0] - S.originX) * inv - 0.5f, az = (a[2] - S.originZ) * inv - 0.5f;
		const float bx = (b[0] - S.originX) * inv - 0.5f, bz = (b[2] - S.originZ) * inv - 0.5f;
		const float cx = (c[0] - S.originX) * inv - 0.5f, cz = (c[2] - S.originZ) * inv - 0.5f;

		const float area = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
		if (fabsf(area) < 1.0e-6f)
			return; // pionowa ściana - z góry jej nie widać (zasłania ją dach / korona muru)

		const int x0 = (std::max)((int)ceilf((std::min)((std::min)(ax, bx), cx)), 0);
		const int x1 = (std::min)((int)floorf((std::max)((std::max)(ax, bx), cx)), S.nx - 1);
		const int z0 = (std::max)((int)ceilf((std::min)((std::min)(az, bz), cz)), 0);
		const int z1 = (std::min)((int)floorf((std::max)((std::max)(az, bz), cz)), S.nz - 1);
		if (x0 > x1 || z0 > z1)
			return;

		const float invA = 1.0f / area;
		const float eps = -1.0e-4f;
		for (int z = z0; z <= z1; z++)
		{
			const float pz = (float)z;
			float* row = dst + z * S.nx;
			for (int x = x0; x <= x1; x++)
			{
				const float px = (float)x;
				const float wa = ((bx - px) * (cz - pz) - (bz - pz) * (cx - px)) * invA;
				const float wb = ((cx - px) * (az - pz) - (cz - pz) * (ax - px)) * invA;
				const float wc = 1.0f - wa - wb;
				if (wa < eps || wb < eps || wc < eps)
					continue;
				const float y = wa * a[1] + wb * b[1] + wc * c[1];
				if (lowest ? y < row[x] : y > row[x])
					row[x] = y;
			}
		}
	}

	static void Tsunami_SimRasterPoly(zCPolygon* poly)
	{
		if (!poly || !poly->vertex || poly->polyNumVert < 3)
			return;
		if (poly->flags.portalPoly || poly->flags.ghostOccluder)
			return; // niewidoczne wielokąty pomocnicze silnika
		zCMaterial* mat = poly->material;
		const bool water = mat && mat->matGroup == zMAT_GROUP_WATER;
		if (!water && mat && mat->noCollDet)
			return; // bez kolizji (liście, pajęczyny, chorągwie) - woda też przez nie przechodzi

		// Szybki test: czy wielokąt w ogóle leży nad siatką.
		const TsunamiSim& S = Tsunami_Sim;
		const float maxX = S.originX + S.nx * S.cell, maxZ = S.originZ + S.nz * S.cell;
		float mnx = 1.0e30f, mxx = -1.0e30f, mnz = 1.0e30f, mxz = -1.0e30f;
		for (int k = 0; k < poly->polyNumVert; k++)
		{
			if (!poly->vertex[k])
				return;
			const zVEC3& p = poly->vertex[k]->position;
			mnx = (std::min)(mnx, p[0]); mxx = (std::max)(mxx, p[0]);
			mnz = (std::min)(mnz, p[2]); mxz = (std::max)(mxz, p[2]);
		}
		if (mxx < S.originX || mnx > maxX || mxz < S.originZ || mnz > maxZ)
			return;

		float* dst = water ? Tsunami_Sim.bakeWater.data() : Tsunami_Sim.bakeBed.data();
		const zVEC3& v0 = poly->vertex[0]->position;

		// Druga warstwa: najniższa pozioma powierzchnia (podłoga, ulica, dno
		// pod pomostem). Komórka pod dachem ma ją dużo niżej niż wierzch -
		// tam renderer dostaje wodę "w środku". Normalna z wierzchołków,
		// |ny| bez znaku (kolejność wierzchołków nie ma znaczenia; sufit
		// i tak leży wyżej niż podłoga pod nim).
		bool floorPoly = false;
		if (!water)
		{
			const zVEC3& v1 = poly->vertex[1]->position;
			const zVEC3& v2 = poly->vertex[2]->position;
			const float ux = v1[0] - v0[0], uy = v1[1] - v0[1], uz = v1[2] - v0[2];
			const float wx = v2[0] - v0[0], wy = v2[1] - v0[1], wz = v2[2] - v0[2];
			const float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
			const float len2 = nx * nx + ny * ny + nz * nz;
			floorPoly = len2 > 1.0e-6f && ny * ny > 0.25f * len2; // nachylenie do 60°
		}
		for (int k = 2; k < poly->polyNumVert; k++)
		{
			Tsunami_SimRasterTri(dst, v0, poly->vertex[k - 1]->position, poly->vertex[k]->position);
			if (floorPoly)
				Tsunami_SimRasterTri(Tsunami_Sim.bakeFloor.data(), v0, poly->vertex[k - 1]->position, poly->vertex[k]->position, true);
			Tsunami_Sim.bakeTris++;
		}
	}

	static void Tsunami_SimWorldPolys(zCWorld* world, zCPolygon**& list, int& count)
	{
		zCBspTree& bsp = world->bspTree;
		list = bsp.treePolyList;
		count = bsp.numPolys;
		if (!list && bsp.mesh)
		{
			list = bsp.mesh->polyList;
			count = bsp.mesh->numPoly;
		}
		if (!list)
			count = 0;
	}

	static void Tsunami_SimBeginBake(zCWorld* world)
	{
		TsunamiSim& S = Tsunami_Sim;
		Tsunami_FindAnyWaterPoly();
		const zVEC3 hero = player->GetPositionWorld();

		// W stronę morza: przeciwnie do ruchu fali, a bez fali - kierunek morza.
		float sx = 0.0f, sz = 0.0f;
		if (Tsunami_Wave.active)
		{
			sx = -Tsunami_Wave.dirX;
			sz = -Tsunami_Wave.dirZ;
		}
		else if (!Tsunami_FindSeaDirection(world, hero, sx, sz))
			sx = sz = 0.0f;

		S.world = world;
		S.nx = S.nz = TSUNAMI_SIM_N;
		S.cell = TSUNAMI_SIM_CELL;
		S.heroX = hero[0];
		S.heroZ = hero[2];
		S.seaDirX = sx;
		S.seaDirZ = sz;
		const float half = S.nx * S.cell * 0.5f;
		S.originX = floorf((hero[0] + sx * TSUNAMI_SIM_SHIFT - half) / TSUNAMI_SIM_SNAP + 0.5f) * TSUNAMI_SIM_SNAP;
		S.originZ = floorf((hero[2] + sz * TSUNAMI_SIM_SHIFT - half) / TSUNAMI_SIM_SNAP + 0.5f) * TSUNAMI_SIM_SNAP;

		S.bakeCpuMs = 0.0f;
		S.bakeSecs = 0.0f;
		S.bakeStart = GetTickCount();
		S.bakeTris = 0;
		S.kicked = false;
		S.pendingDt = 0.0f;
		S.drainTime = 0.0f;

		zCPolygon** list;
		Tsunami_SimWorldPolys(world, list, S.bakeTotal);

		const int n = S.nx * S.nz;
		const TsunamiSimCache& C = Tsunami_SimCache;
		S.bakeCached = C.world == world && C.n == n && C.originX == S.originX && C.originZ == S.originZ;
		if (S.bakeCached)
		{
			S.bakeBed = C.bed;
			S.bakeWater = C.water;
			S.bakeFloor = C.floor;
			S.bakeNext = S.bakeTotal;
		}
		else
		{
			S.bakeBed.assign(n, -1.0e9f);
			S.bakeWater.assign(n, -1.0e9f);
			S.bakeFloor.assign(n, 1.0e9f);
			S.bakeNext = 0;
		}
		S.state = SIM_BAKING;
	}

	// Kawałek wypalania w tej klatce (budżet czasu). true = koniec.
	static bool Tsunami_SimBakeStep(zCWorld* world)
	{
		TsunamiSim& S = Tsunami_Sim;
		zCPolygon** list;
		int count;
		Tsunami_SimWorldPolys(world, list, count);
		if (count != S.bakeTotal && !S.bakeCached)
		{
			// lista wielokątów się zmieniła (nie powinna) - zaczynamy od nowa
			S.bakeTotal = count;
			S.bakeNext = 0;
			std::fill(S.bakeBed.begin(), S.bakeBed.end(), -1.0e9f);
			std::fill(S.bakeWater.begin(), S.bakeWater.end(), -1.0e9f);
			std::fill(S.bakeFloor.begin(), S.bakeFloor.end(), 1.0e9f);
		}

		const auto t0 = std::chrono::steady_clock::now();
		while (S.bakeNext < S.bakeTotal)
		{
			const int end = (std::min)(S.bakeNext + 512, S.bakeTotal);
			for (; S.bakeNext < end; S.bakeNext++)
				Tsunami_SimRasterPoly(list[S.bakeNext]);
			if (Tsunami_SimElapsedMs(t0) > TSUNAMI_SIM_BAKE_MS)
				break;
		}
		S.bakeCpuMs += Tsunami_SimElapsedMs(t0);
		return S.bakeNext >= S.bakeTotal;
	}

	// Kontrola wypalania: 256 losowych komórek promieniem z góry w dół
	// (jak Tsunami_RoomAbove). Mierzy koszt promienia i zgodność.
	static void Tsunami_SimCheckRays(zCWorld* world)
	{
		TsunamiSim& S = Tsunami_Sim;
		const int samples = 256;
		unsigned seed = 0x5EA5EA5Eu;
		int checked = 0, matched = 0;
		const auto t0 = std::chrono::steady_clock::now();
		for (int s = 0; s < samples; s++)
		{
			seed = seed * 1664525u + 1013904223u;
			const int ix = (int)((seed >> 8) % (unsigned)S.nx);
			seed = seed * 1664525u + 1013904223u;
			const int iz = (int)((seed >> 8) % (unsigned)S.nz);
			const float x = S.originX + (ix + 0.5f) * S.cell, z = S.originZ + (iz + 0.5f) * S.cell;
			const zVEC3 start(x, 60000.0f, z), ray(0.0f, -120000.0f, 0.0f);
			const bool hit = world->TraceRayNearestHit(start, ray, (zCVob*)nullptr,
				zTRACERAY_VOB_IGNORE | zTRACERAY_STAT_POLY | zTRACERAY_POLY_2SIDED) && world->traceRayReport.foundHit;
			const float bed = S.bakeBed[iz * S.nx + ix];
			const bool hasBed = bed > -1.0e8f;
			checked++;
			if (hit ? (hasBed && fabsf(world->traceRayReport.foundIntersection[1] - bed) < 30.0f) : !hasBed)
				matched++;
		}
		S.rayUs = Tsunami_SimElapsedMs(t0) * 1000.0f / samples;
		S.rayChecked = checked;
		S.rayMatched = matched;
	}

	static void Tsunami_SimPublish();
	static void Tsunami_SimStartSolver();

	// Koniec wypalania: dno, woda startowa, strefy wymuszania, start solvera.
	static void Tsunami_SimFinishBake(zCWorld* world)
	{
		TsunamiSim& S = Tsunami_Sim;
		const int nx = S.nx, nz = S.nz, n = nx * nz;
		S.bakeSecs = (GetTickCount() - S.bakeStart) / 1000.0f;

		if (!S.bakeCached)
		{
			Tsunami_SimCheckRays(world);
			Tsunami_SimCache.world = world;
			Tsunami_SimCache.originX = S.originX;
			Tsunami_SimCache.originZ = S.originZ;
			Tsunami_SimCache.n = n;
			Tsunami_SimCache.bed = S.bakeBed;
			Tsunami_SimCache.water = S.bakeWater;
			Tsunami_SimCache.floor = S.bakeFloor;
		}

		// Dno i woda z mapy (morze, stawy): woda nad powierzchnią = mokra
		// komórka; dno najwyżej 30 m pod wodą (głębiej fali i tak nie widać,
		// a płytsze morze pozwala na dłuższe kroki solvera).
		// Wszędzie dno najwyżej 30 m pod naturalnym morzem: doły bez wody
		// z mapy (jaskinie, dziury pod światem) dawały 110 m "głębokości".
		const float natural = Tsunami_NaturalLevel();
		const float lowest = natural - 3000.0f;
		S.bed.assign(n, 0.0f);
		S.rest.assign(n, -1.0e9f);
		S.floorLow.assign(n, -1.0e9f);
		S.roofCells = 0;
		S.clampedCells = 0;
		for (int i = 0; i < n; i++)
		{
			float b = S.bakeBed[i];
			const float w = S.bakeWater[i];
			const bool hasB = b > -1.0e8f, hasW = w > -1.0e8f;
			if (hasW && (!hasB || w > b))
			{
				b = hasB ? (std::max)(b, w - 3000.0f) : w - 3000.0f;
				S.rest[i] = w;
			}
			else if (!hasB)
				b = 100000.0f; // dziura w siatce świata (poza mapą) = mur
			if (b < lowest)
			{
				b = lowest;
				S.clampedCells++;
			}
			S.bed[i] = b;
			// Pod dachem: najniższa podłoga co najmniej 2,5 m pod wierzchem.
			const float fl = S.bakeFloor.empty() ? 1.0e9f : S.bakeFloor[i];
			if (hasB && b < 50000.0f && fl < 1.0e8f && fl < b - 250.0f)
			{
				S.floorLow[i] = (std::max)(fl, lowest);
				S.roofCells++;
			}
		}
		std::vector<float>().swap(S.bakeBed);
		std::vector<float>().swap(S.bakeWater);
		std::vector<float>().swap(S.bakeFloor);

		// Symulacja (F8) albo tylko woda ze wzoru dla renderera GD3D11.
		if (Tsunami_SimMode)
			Tsunami_SimStartSolver();
		else
			S.state = SIM_ANALYTIC;
	}

	// Start solvera na wypalonej siatce (koniec wypalania albo F8 w trakcie zdarzenia).
	static void Tsunami_SimStartSolver()
	{
		TsunamiSim& S = Tsunami_Sim;
		const int nx = S.nx, nz = S.nz, n = nx * nz;

		// Woda startowa: woda z mapy w spoczynku.
		std::vector<float>   bed = S.bed, depth(n, 0.0f);
		std::vector<uint8_t> keep(n, 0);
		for (int i = 0; i < n; i++)
			if (S.rest[i] > -1.0e8f)
			{
				depth[i] = (std::max)(S.rest[i] - bed[i], 0.0f);
				keep[i] = 1;
			}

		// Strefy wymuszania: pas morski (od 420 m w stronę morza), otwarte
		// morze (tu fala ze wzoru prowadzi ścianę wody aż do nabrzeża)
		// i brzegi siatki.
		std::vector<int>     fIdx;
		std::vector<float>   fW;
		std::vector<uint8_t> fSea;
		std::vector<float>   fX, fZ;
		const bool hasSea = S.seaDirX != 0.0f || S.seaDirZ != 0.0f;
		const float natural = Tsunami_NaturalLevel();
		S.seaCells = 0;
		for (int z = 0; z < nz; z++)
			for (int x = 0; x < nx; x++)
			{
				const int i = z * nx + x;
				float wSea = 0.0f;
				if (hasSea)
				{
					const float px = S.originX + (x + 0.5f) * S.cell, pz = S.originZ + (z + 0.5f) * S.cell;
					const float along = (px - S.heroX) * S.seaDirX + (pz - S.heroZ) * S.seaDirZ;
					float t = (along - TSUNAMI_SIM_SEA_FROM) / TSUNAMI_SIM_SEA_RAMP;
					t = (std::min)((std::max)(t, 0.0f), 1.0f);
					wSea = t * t * (3.0f - 2.0f * t);
				}
				const int e = (std::min)((std::min)(x, nx - 1 - x), (std::min)(z, nz - 1 - z));
				float wEdge = 0.0f;
				if (e < TSUNAMI_SIM_EDGE)
				{
					const float t = 1.0f - (float)e / TSUNAMI_SIM_EDGE;
					wEdge = t * t * (3.0f - 2.0f * t);
				}
				// Morze: woda z mapy na poziomie morza, co najmniej 1,5 m (pełna waga od 3 m).
				float wOpen = 0.0f;
				if (keep[i] && fabsf(S.rest[i] - natural) < 200.0f)
				{
					const float t = (std::min)((std::max)((S.rest[i] - bed[i] - 150.0f) / 150.0f, 0.0f), 1.0f);
					wOpen = t * t * (3.0f - 2.0f * t);
				}
				const float px = S.originX + (x + 0.5f) * S.cell, pz = S.originZ + (z + 0.5f) * S.cell;
				int kind = -1;
				float w = 0.0f;
				if (wSea > 0.01f)
				{
					kind = TSUNAMI_FORCE_BAND; w = wSea;
				}
				else if (wOpen > 0.01f)
				{
					kind = TSUNAMI_FORCE_SEA; w = wOpen;
					S.seaCells++;
				}
				else if (wEdge > 0.01f)
				{
					kind = TSUNAMI_FORCE_EDGE; w = wEdge;
				}
				if (kind >= 0)
				{
					fIdx.push_back(i); fW.push_back(w); fSea.push_back((uint8_t)kind);
					fX.push_back(px); fZ.push_back(pz);
				}
			}

		// Powódź już trwa (przypływ, F10, późne wypalanie, F8 w trakcie):
		// zalewamy od razu wszystko, co jest połączone z brzegami siatki
		// i leży niżej niż woda.
		const float level = Tsunami_SimEdgeTarget();
		if (level > Tsunami_NaturalLevel() + 5.0f)
		{
			std::vector<uint8_t> seen(n, 0);
			std::vector<int> queue;
			queue.reserve(n / 4);
			for (int i : fIdx)
				if (bed[i] < level && !seen[i])
				{
					seen[i] = 1;
					queue.push_back(i);
				}
			for (size_t q = 0; q < queue.size(); q++)
			{
				const int i = queue[q];
				depth[i] = (std::max)(depth[i], level - bed[i]);
				const int x = i % nx, z = i / nx;
				const int nb[4] = { x > 0 ? i - 1 : -1, x < nx - 1 ? i + 1 : -1, z > 0 ? i - nx : -1, z < nz - 1 ? i + nx : -1 };
				for (int j : nb)
					if (j >= 0 && !seen[j] && bed[j] < level)
					{
						seen[j] = 1;
						queue.push_back(j);
					}
			}
		}

		Tsunami_Swe.keep = std::move(keep);
		Tsunami_Swe.rest = S.rest;
		Tsunami_Swe.floorLow = S.floorLow;
		Tsunami_Swe.Init(nx, nz, S.cell, S.originX, S.originZ, std::move(bed), depth);
		Tsunami_Swe.forceIdx = std::move(fIdx);
		Tsunami_Swe.forceW = std::move(fW);
		Tsunami_Swe.forceKind = std::move(fSea);
		Tsunami_Swe.forceX = std::move(fX);
		Tsunami_Swe.forceZ = std::move(fZ);
		Tsunami_Swe.front = 0;
		S.state = SIM_RUNNING;
		S.kicked = false;
		S.pendingDt = 0.0f;
		S.drainTime = 0.0f;
		S.newFrame = true;
		Tsunami_SimPublish();
	}

	// Zatrzymuje sam solver (wypalona siatka zostaje - np. F8 na wodę ze wzoru).
	static void Tsunami_SimStopSolver()
	{
		TsunamiSweWorker::Get().Wait();
		Tsunami_Swe.Free();
		Tsunami_Sim.kicked = false;
		Tsunami_Sim.pendingDt = 0.0f;
		if (Tsunami_Sim.state == SIM_RUNNING)
			Tsunami_Sim.state = SIM_ANALYTIC;
		Tsunami_SimPublish();
	}

	// Podaje wynik innym modułom (TsunamiHeightfield.h, etap B: renderer).
	static void Tsunami_SimPublish()
	{
		TsunamiHeightfield& h = Tsunami_HeightfieldData;
		h.structSize = sizeof(TsunamiHeightfield);
		h.version = TSUNAMI_HEIGHTFIELD_VERSION;
		const TsunamiSweOutput* o = Tsunami_SimOutput();
		if (!o)
		{
			h.active = 0;
			h.surface = h.depth = h.bed = h.velX = h.velZ = nullptr;
			h.frame++;
			return;
		}
		h.nx = Tsunami_Swe.nx;
		h.nz = Tsunami_Swe.nz;
		h.originX = Tsunami_Swe.originX;
		h.originZ = Tsunami_Swe.originZ;
		h.cellSize = Tsunami_Swe.cell;
		h.seaLevel = Tsunami_NaturalLevel();
		h.wetThreshold = TSUNAMI_SWE_WET;
		h.simTime = o->simTime;
		h.surface = o->surface.data();
		h.depth = o->depth.data();
		h.bed = Tsunami_Swe.bed.data();
		h.velX = o->velX.data();
		h.velZ = o->velZ.data();
		h.active = 1;
		h.frame++;
		Tsunami_Sim.frame = h.frame;
	}

	// ------------------------------------------------------------------
	// Renderer GD3D11 (etap B): dynamiczna powierzchnia wody.
	// Nasz GD3D11 eksportuje z ddraw.dll API "dynamic water": dostaje siatkę
	// wysokości (lustro + głębokość + prędkość) i rysuje ją prawdziwym
	// cieniowaniem wody (refrakcja, odbicia, piana, detal FFT oceanu) -
	// zamiast brzydkich płaskich vobów. Dane są kopiowane przy każdym
	// wywołaniu, więc wysyłamy je, gdy jest nowy wynik (symulacja) albo
	// co klatkę (woda ze wzoru). Gdy renderer naprawdę rysuje (D3D12/Vulkan),
	// chowamy wszystkie nasze vob-y wody: siatkę fali, taflę powodzi i kafle.
	// Na D3D11 / starym GD3D11 zostaje dawny podgląd.
	// Spokojna woda z mapy (morze w spoczynku) jest dla renderera "sucha" -
	// rysuje ją gra, a dwie powierzchnie w jednej płaszczyźnie by migotały.
	// ------------------------------------------------------------------
	struct TsunamiGdxWater
	{
		bool  tried      = false;
		GDX_Water_SetDynamicSurface_t        set      = nullptr;
		GDX_Water_ClearDynamicSurface_t      clear    = nullptr;
		GDX_Water_IsDynamicSurfaceRendered_t rendered = nullptr;
		bool  isRendered = false;       // w tej klatce: aktywny renderer rysuje dynamiczną wodę
		bool  active     = false;       // nasza powierzchnia siedzi w rendererze (ostatni Set = 0)
		DWORD lastCode   = 0xFFFFFFFFu; // ostatni kod Set / Clear
		float setMs      = 0.0f;        // koszt ostatniego Set (kopia po stronie renderera)
		float buildMs    = 0.0f;        // koszt zbudowania siatki wzoru
		int   sets       = 0;
		const char* source = "-";       // co ostatnio wysłaliśmy
	};
	static TsunamiGdxWater Tsunami_GdxWater;

	static bool Tsunami_GdxWaterLoad()
	{
		TsunamiGdxWater& g = Tsunami_GdxWater;
		if (!g.tried)
		{
			g.tried = true;
			if (HMODULE m = GetModuleHandleA("ddraw.dll"))
			{
				g.set      = (GDX_Water_SetDynamicSurface_t)GetProcAddress(m, "GDX_Water_SetDynamicSurface");
				g.clear    = (GDX_Water_ClearDynamicSurface_t)GetProcAddress(m, "GDX_Water_ClearDynamicSurface");
				g.rendered = (GDX_Water_IsDynamicSurfaceRendered_t)GetProcAddress(m, "GDX_Water_IsDynamicSurfaceRendered");
			}
		}
		return g.set && g.clear;
	}

	// Raz na klatkę: czy renderer rysuje dynamiczną wodę.
	static bool Tsunami_GdxWaterCheck()
	{
		TsunamiGdxWater& g = Tsunami_GdxWater;
		g.isRendered = Tsunami_GdxWaterLoad() && g.rendered && g.rendered() == 1;
		return g.isRendered;
	}

	static void Tsunami_GdxWaterClear()
	{
		TsunamiGdxWater& g = Tsunami_GdxWater;
		if (g.active && g.clear)
			g.lastCode = g.clear();
		g.active = false;
		g.source = "-";
	}

	// Czy wodę rysuje renderer (wtedy nasze vob-y wody znikają).
	static bool Tsunami_GdxWaterDrawn()
	{
		return Tsunami_GdxWater.active && Tsunami_GdxWater.isRendered;
	}

	static bool Tsunami_HideOldWater()
	{
		return Tsunami_SimRunning() || Tsunami_GdxWaterDrawn();
	}

	// GD3D11 bez warstw (API v1) odrzuca v2 kodem BAD_VERSION - wtedy dalej v1.
	static bool Tsunami_GdxWaterV1Only = false;

	static void Tsunami_GdxWaterSet(const float* surface, const float* depth, const float* velX, const float* velZ,
		int width, int height, float originX, float originZ, float cell, const char* source,
		const unsigned char* layer = nullptr)
	{
		TsunamiGdxWater& g = Tsunami_GdxWater;
		if (!g.set)
			return;
		GDX_DynamicWaterDesc d = {};
		d.version   = Tsunami_GdxWaterV1Only ? 1u : GDX_DYNAMIC_WATER_VERSION;
		d.layer     = layer; // v2: 0 = na zewnątrz, 1 = w budynku (renderer nie łączy ich siatką)
		d.flags     = GDX_DYNWATER_FLAG_OCEAN;
		d.originX   = originX;
		d.originZ   = originZ;
		d.cellSize  = cell;
		d.width     = (DWORD)width;
		d.height    = (DWORD)height;
		d.surfaceY  = surface;
		d.depth     = depth;
		d.velocityX = velX;
		d.velocityZ = velZ;
		d.minDepth  = TSUNAMI_SWE_WET;
		d.material  = Tsunami_SeaMaterial;
		d.foamScale = 1.0f;
		d.uvScale   = 0.0f;
		const auto t0 = std::chrono::steady_clock::now();
		g.lastCode = g.set(&d);
		if (g.lastCode == GDX_DYNWATER_BAD_VERSION && !Tsunami_GdxWaterV1Only)
		{
			Tsunami_GdxWaterV1Only = true;
			d.version = 1u;
			g.lastCode = g.set(&d);
		}
		g.setMs = Tsunami_SimElapsedMs(t0);
		g.active = g.lastCode == GDX_DYNWATER_OK;
		g.sets++;
		g.source = source;
	}

	// Woda ze wzoru (F8) dla renderera: siatka 256 x 256 po 4 m (2 x 2
	// komórki wypalania) - lustro z fali i powodzi ze wzoru, głębokość nad
	// najniższym dnem z czterech komórek (ulica obok domu jest mokra, a mury
	// i tak tnie test głębokości). Profil fali z tablicy liczonej raz na klatkę.
	static const int TSUNAMI_AF_DS = 2;
	static std::vector<float> Tsunami_AfBed, Tsunami_AfRest, Tsunami_AfSurf, Tsunami_AfDepth, Tsunami_AfVelX, Tsunami_AfVelZ;
	static std::vector<float> Tsunami_AfLutBore, Tsunami_AfLutCrest;
	static int Tsunami_AfW = 0, Tsunami_AfH = 0;

	static void Tsunami_AnalyticFieldFree()
	{
		for (std::vector<float>* v : { &Tsunami_AfBed, &Tsunami_AfRest, &Tsunami_AfSurf, &Tsunami_AfDepth, &Tsunami_AfVelX, &Tsunami_AfVelZ })
			std::vector<float>().swap(*v);
		Tsunami_AfW = Tsunami_AfH = 0;
	}

	static void Tsunami_AnalyticFieldBuild()
	{
		const TsunamiSim& S = Tsunami_Sim;
		const int D = TSUNAMI_AF_DS, W = S.nx / D, H = S.nz / D, n = W * H;
		if ((int)S.bed.size() != S.nx * S.nz || n <= 0)
			return;
		if (Tsunami_AfW != W || Tsunami_AfH != H || (int)Tsunami_AfBed.size() != n)
		{
			// Raz na wypalenie: dno = najniższe z 2 x 2, spokojna woda z mapy = najwyższa.
			Tsunami_AfW = W;
			Tsunami_AfH = H;
			Tsunami_AfBed.assign(n, 1.0e9f);
			Tsunami_AfRest.assign(n, -1.0e9f);
			Tsunami_AfSurf.assign(n, 0.0f);
			Tsunami_AfDepth.assign(n, 0.0f);
			Tsunami_AfVelX.assign(n, 0.0f);
			Tsunami_AfVelZ.assign(n, 0.0f);
			for (int z = 0; z < S.nz; z++)
				for (int x = 0; x < S.nx; x++)
				{
					const int c = (z / D) * W + x / D, i = z * S.nx + x;
					Tsunami_AfBed[c] = (std::min)(Tsunami_AfBed[c], S.bed[i]);
					Tsunami_AfRest[c] = (std::max)(Tsunami_AfRest[c], S.rest[i]);
				}
		}

		// Profil fali (jak Tsunami_WaveHeightAt) co 50 cm wzdłuż ruchu.
		const bool wave = Tsunami_Wave.active;
		const float lutStep = 50.0f;
		float front = 0.0f, sink = 0.0f, speed = 0.0f;
		if (wave)
		{
			const int nl = (int)((TSUNAMI_WAVE_AHEAD + TSUNAMI_WAVE_BEHIND) / lutStep) + 2;
			Tsunami_AfLutBore.resize(nl);
			Tsunami_AfLutCrest.resize(nl);
			for (int k = 0; k < nl; k++)
			{
				const float u = -TSUNAMI_WAVE_BEHIND + k * lutStep;
				Tsunami_AfLutBore[k] = Tsunami_Wave.rise * 0.5f * (1.0f - tanhf(u / TSUNAMI_WAVE_BORE_LEN));
				Tsunami_AfLutCrest[k] = Tsunami_Wave.amplitude * Tsunami_Sech2(u / TSUNAMI_WAVE_CREST_LEN);
			}
			front = Tsunami_WaveFront();
			sink = Tsunami_WaveSink();
			speed = Tsunami_WaveSpeed();
		}
		const int nl = (int)Tsunami_AfLutBore.size();
		const float cell = S.cell * D;
		const float invAmp = 1.0f / (std::max)(Tsunami_Wave.amplitude, 1.0f);

		for (int z = 0; z < H; z++)
		{
			const float pz = S.originZ + (z + 0.5f) * cell;
			for (int x = 0; x < W; x++)
			{
				const int c = z * W + x;
				const float px = S.originX + (x + 0.5f) * cell;
				float y = Tsunami_FloodOn ? Tsunami_FloodY : -1.0e9f;
				float vx = 0.0f, vz = 0.0f;
				if (wave)
				{
					const float dx = px - Tsunami_Wave.originX, dz = pz - Tsunami_Wave.originZ;
					const float u = dx * Tsunami_Wave.dirX + dz * Tsunami_Wave.dirZ - front;
					if (u <= TSUNAMI_WAVE_AHEAD && u >= -TSUNAMI_WAVE_BEHIND)
					{
						const float fade = Tsunami_WaveEdgeFade(dx * Tsunami_Wave.dirZ - dz * Tsunami_Wave.dirX);
						if (fade > 0.0f)
						{
							const float fk = (u + TSUNAMI_WAVE_BEHIND) / lutStep;
							const int   k  = (std::min)((int)fk, nl - 2);
							const float t  = fk - k;
							const float bore  = (Tsunami_AfLutBore[k] + (Tsunami_AfLutBore[k + 1] - Tsunami_AfLutBore[k]) * t) * fade;
							const float crest = (Tsunami_AfLutCrest[k] + (Tsunami_AfLutCrest[k + 1] - Tsunami_AfLutCrest[k]) * t) * fade;
							if (bore + crest >= 5.0f)
							{
								const float wy = Tsunami_Wave.baseY + Tsunami_Wave.extra + bore + (std::max)(crest - sink, 0.0f);
								if (wy > y)
								{
									y = wy;
									// Woda pędzi z czołem fali - piana na grzbiecie.
									const float k2 = speed * crest * invAmp;
									vx = Tsunami_Wave.dirX * k2;
									vz = Tsunami_Wave.dirZ * k2;
								}
							}
						}
					}
				}
				const float b = Tsunami_AfBed[c];
				float dep = y > b ? y - b : 0.0f;
				if (dep > 0.0f && Tsunami_AfRest[c] > -1.0e8f && y <= Tsunami_AfRest[c] + TSUNAMI_SWE_CALM)
					dep = 0.0f; // spokojne morze z mapy - rysuje je gra
				Tsunami_AfSurf[c] = dep > 0.0f ? y : b;
				Tsunami_AfDepth[c] = dep;
				Tsunami_AfVelX[c] = vx;
				Tsunami_AfVelZ[c] = vz;
			}
		}
	}

	// ------------------------------------------------------------------
	// Tymczasowy podgląd symulacji (do etapu B - prawdziwego renderera):
	// kafle 8 x 8 m (4 x 4 komórki) w oknie 31 x 31 wokół bohatera
	// (~±124 m - punkty zaczepienia daleko w zasięgu 300 m GD3D11). Każdy
	// kafel to płaski kwadrat z materiałem morza, ustawiony na średnim
	// lustrze wody swoich mokrych komórek i pochylony jak ono (płaszczyzna
	// dopasowana metodą najmniejszych kwadratów); suchy kafel jest ukryty.
	// GD3D11 nie widzi zmian kształtu siatki, ale przesunięcia/obroty tak.
	// Przestawiamy najwyżej ~120 kafli na klatkę (najpierw te bliskie
	// i z największym błędem).
	// ------------------------------------------------------------------
	static const int   TSUNAMI_TILE_CELLS   = 4;
	static const int   TSUNAMI_TILE_WIN     = 31;
	static const int   TSUNAMI_TILE_UPDATES = 120;
	static const int   TSUNAMI_TILE_CREATE  = 120;
	static const float TSUNAMI_TILE_OVERLAP = 1.08f; // kafle lekko na zakładkę - bez szpar przy pochyleniu
	static const float TSUNAMI_TILE_UV      = 400.0f; // tekstura co 4 m

	struct TsunamiTile
	{
		zCVob* vob   = nullptr;
		int    tx    = INT_MIN, tz = INT_MIN;
		bool   shown = false;
		float  y = 0.0f, gx = 0.0f, gz = 0.0f;
	};
	struct TsunamiTileTarget
	{
		int   tx = 0, tz = 0;
		bool  visible = false;
		float y = 0.0f, gx = 0.0f, gz = 0.0f;
	};
	static std::vector<TsunamiTile> Tsunami_Tiles;
	static zCProgMeshProto*         Tsunami_TileProto = nullptr;
	static int                      Tsunami_TilesShown = 0;
	static int                      Tsunami_TilesMoved = 0;

	static zCProgMeshProto* Tsunami_BuildTileVisual(zCMaterial* material)
	{
		zCMesh* mesh = new zCMesh();
		const float h = TSUNAMI_TILE_CELLS * TSUNAMI_SIM_CELL * 0.5f * TSUNAMI_TILE_OVERLAP;
		zVEC3 pa(-h, 0.0f, -h), pb(h, 0.0f, -h), pc(h, 0.0f, h), pd(-h, 0.0f, h);
		zCVertex* a = mesh->AddVertex(pa);
		zCVertex* b = mesh->AddVertex(pb);
		zCVertex* c = mesh->AddVertex(pc);
		zCVertex* d = mesh->AddVertex(pd);
		const float k = 2.0f * h / TSUNAMI_TILE_UV;
		const zVEC2 ua(0.0f, 0.0f), ub(k, 0.0f), uc(k, k), ud(0.0f, k);
		zCPolygon* p;
		// strona górna i dolna (jak tafla powodzi - UV dopiero po wierzchołkach)
		if ((p = mesh->AddPoly(a, b, c))) p->SetMapping(ua, ub, uc);
		if ((p = mesh->AddPoly(a, c, d))) p->SetMapping(ua, uc, ud);
		if ((p = mesh->AddPoly(a, c, b))) p->SetMapping(ua, uc, ub);
		if ((p = mesh->AddPoly(a, d, c))) p->SetMapping(ua, ud, uc);
		mesh->SetMaterial(material);
		mesh->CalcNormals();
		mesh->CalcBBox3D(FALSE);
		zCProgMeshProto* proto = new zCProgMeshProto();
		zCProgMeshProto::BuildProgMeshProto(mesh, proto, nullptr, zPM_BUILD_FLAG_NO_LOD);
		mesh->Release();
		return proto;
	}

	static void Tsunami_DestroyTiles()
	{
		for (TsunamiTile& t : Tsunami_Tiles)
			if (t.vob)
			{
				if (t.vob->homeWorld)
					t.vob->homeWorld->RemoveVob(t.vob);
				t.vob->Release();
				t.vob = nullptr;
			}
		Tsunami_Tiles.clear();
		if (Tsunami_TileProto)
		{
			Tsunami_TileProto->Release();
			Tsunami_TileProto = nullptr;
		}
		Tsunami_TilesShown = 0;
	}

	// Gdzie i jak ustawić kafel (tx, tz): płaszczyzna lustra jego mokrych komórek.
	static void Tsunami_TileTargetFor(const TsunamiSweOutput& o, int tx, int tz, TsunamiTileTarget& t)
	{
		t.tx = tx;
		t.tz = tz;
		t.visible = false;
		t.y = t.gx = t.gz = 0.0f;
		const int C = TSUNAMI_TILE_CELLS, nx = Tsunami_Swe.nx, nz = Tsunami_Swe.nz;
		const int x0 = tx * C, z0 = tz * C;
		if (x0 < 0 || z0 < 0 || x0 + C > nx || z0 + C > nz)
			return;

		int n = 0, moving = 0;
		const float* rest = Tsunami_Sim.rest.size() == o.depth.size() ? Tsunami_Sim.rest.data() : nullptr;
		float sx = 0, sz = 0, sy = 0, sxx = 0, szz = 0, sxz = 0, sxy = 0, szy = 0;
		for (int dz = 0; dz < C; dz++)
			for (int dx = 0; dx < C; dx++)
			{
				const int i = (z0 + dz) * nx + x0 + dx;
				if (o.depth[i] < TSUNAMI_SWE_WET)
					continue;
				const float x = (float)dx, z = (float)dz, y = o.surface[i];
				// Woda inna niż spokojne morze z mapy (powódź na lądzie, fala nad morzem).
				if (!rest || y > rest[i] + 20.0f)
					moving++;
				n++;
				sx += x; sz += z; sy += y;
				sxx += x * x; szz += z * z; sxz += x * z;
				sxy += x * y; szy += z * y;
			}
		if (n < 3)
			return; // prawie sucho (np. sama krawędź ulicy pod dachem)
		if (moving == 0)
			return; // spokojne morze z mapy - rysuje je gra (kafel migotałby z nim w jednej płaszczyźnie)

		const float inv = 1.0f / n;
		const float mx = sx * inv, mz = sz * inv, my = sy * inv;
		const float cxx = sxx * inv - mx * mx, czz = szz * inv - mz * mz, cxz = sxz * inv - mx * mz;
		const float cxy = sxy * inv - mx * my, czy = szy * inv - mz * my;
		float gx = 0.0f, gz = 0.0f; // nachylenie na komórkę
		const float det = cxx * czz - cxz * cxz;
		if (det > 1.0e-3f)
		{
			gx = (cxy * czz - czy * cxz) / det;
			gz = (czy * cxx - cxy * cxz) / det;
		}
		else if (cxx > 1.0e-3f)
			gx = cxy / cxx;
		else if (czz > 1.0e-3f)
			gz = czy / czz;

		const float cell = Tsunami_Swe.cell;
		gx /= cell;
		gz /= cell;
		const float g = sqrtf(gx * gx + gz * gz);
		if (g > 1.2f)
		{
			gx *= 1.2f / g;
			gz *= 1.2f / g;
		}
		const float c = (C - 1) * 0.5f; // środek kafla w komórkach
		t.y = my + (gx * (c - mx) + gz * (c - mz)) * cell;
		t.gx = gx;
		t.gz = gz;
		t.visible = true;
	}

	static void Tsunami_PlaceTile(TsunamiTile& tile, const TsunamiTileTarget& t)
	{
		const float size = TSUNAMI_TILE_CELLS * Tsunami_Swe.cell;
		const float px = Tsunami_Swe.originX + (t.tx + 0.5f) * size;
		const float pz = Tsunami_Swe.originZ + (t.tz + 0.5f) * size;

		// Baza: "w górę" = normalna lustra, "w prawo" w płaszczyźnie XY lustra.
		float ux = -t.gx, uy = 1.0f, uz = -t.gz;
		float ul = 1.0f / sqrtf(ux * ux + uy * uy + uz * uz);
		ux *= ul; uy *= ul; uz *= ul;
		float rx = 1.0f, ry = t.gx, rz = 0.0f;
		const float rl = 1.0f / sqrtf(rx * rx + ry * ry);
		rx *= rl; ry *= rl;
		const float ax = ry * uz - rz * uy, ay = rz * ux - rx * uz, az = rx * uy - ry * ux; // at = right x up

		zMAT4 m = tile.vob->trafoObjToWorld;
		m[0][0] = rx; m[0][1] = ux; m[0][2] = ax; m[0][3] = px;
		m[1][0] = ry; m[1][1] = uy; m[1][2] = ay; m[1][3] = t.y;
		m[2][0] = rz; m[2][1] = uz; m[2][2] = az; m[2][3] = pz;
		m[3][0] = 0.0f; m[3][1] = 0.0f; m[3][2] = 0.0f; m[3][3] = 1.0f;
		tile.vob->SetTrafoObjToWorld(m);
	}

	static void Tsunami_UpdateTiles(zCWorld* world)
	{
		const TsunamiSweOutput* o = Tsunami_SimOutput();
		if (!o || !player || !Tsunami_SeaMaterial)
			return;
		if (!Tsunami_TileProto)
			Tsunami_TileProto = Tsunami_BuildTileVisual(Tsunami_SeaMaterial);
		const int W = TSUNAMI_TILE_WIN;
		if (Tsunami_Tiles.empty())
			Tsunami_Tiles.resize(W * W);

		const zVEC3 hero = player->GetPositionWorld();

		// Nowe kafle - po kilkadziesiąt na klatkę (bez zacięcia).
		int created = 0;
		for (TsunamiTile& t : Tsunami_Tiles)
		{
			if (t.vob)
				continue;
			if (created++ >= TSUNAMI_TILE_CREATE)
				break;
			zCVob* vob = new zCVob();
			t.vob = vob; // od razu: hook CalcGroundPoly rozpoznaje kafle po wspólnym visualu
			vob->SetVisual(Tsunami_TileProto);
			vob->SetCollDet(FALSE);
			vob->dontWriteIntoArchive = TRUE;
			vob->ignoredByTraceRay = TRUE;
			vob->showVisual = FALSE;
			vob->SetPositionWorld(hero);
			world->AddVob(vob);
			t.shown = false;
			t.tx = t.tz = INT_MIN;
		}

		// Okno kafli wokół bohatera; slot (sx, sz) obsługuje kafel o tych samych
		// resztach z dzielenia przez W - przy ruchu bohatera przestawiamy tylko
		// kafle, które wypadły z okna.
		const float size = TSUNAMI_TILE_CELLS * Tsunami_Swe.cell;
		const int hx = (int)floorf((hero[0] - Tsunami_Swe.originX) / size);
		const int hz = (int)floorf((hero[2] - Tsunami_Swe.originZ) / size);
		const int bx = hx - W / 2, bz = hz - W / 2;

		static std::vector<TsunamiTileTarget> targets;
		static std::vector<std::pair<float, int>> queue;
		targets.resize(W * W);
		queue.clear();
		int shown = 0;
		for (int s = 0; s < W * W; s++)
		{
			TsunamiTile& t = Tsunami_Tiles[s];
			if (!t.vob)
				continue;
			const int sx = s % W, sz = s / W;
			const int tx = bx + ((sx - bx) % W + W) % W;
			const int tz = bz + ((sz - bz) % W + W) % W;
			TsunamiTileTarget& g = targets[s];
			Tsunami_TileTargetFor(*o, tx, tz, g);

			if (!g.visible && !t.shown)
			{
				t.tx = tx;
				t.tz = tz;
				continue;
			}
			float err;
			if (g.visible != t.shown || tx != t.tx || tz != t.tz)
				err = 100000.0f;
			else
				err = fabsf(g.y - t.y) + (fabsf(g.gx - t.gx) + fabsf(g.gz - t.gz)) * size * 0.5f;
			if (t.shown)
				shown++;
			if (err < 2.0f)
				continue;
			const float ddx = (float)(tx - hx), ddz = (float)(tz - hz);
			queue.push_back({ err / (1.0f + (ddx * ddx + ddz * ddz) * 0.05f), s });
		}

		const int updates = (std::min)((int)queue.size(), TSUNAMI_TILE_UPDATES);
		std::partial_sort(queue.begin(), queue.begin() + updates, queue.end(),
			[](const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first > b.first; });
		for (int k = 0; k < updates; k++)
		{
			const int s = queue[k].second;
			TsunamiTile& t = Tsunami_Tiles[s];
			const TsunamiTileTarget& g = targets[s];
			if (g.visible)
			{
				Tsunami_PlaceTile(t, g);
				t.vob->showVisual = TRUE;
				t.y = g.y;
				t.gx = g.gx;
				t.gz = g.gz;
			}
			else
				t.vob->showVisual = FALSE;
			if (g.visible != t.shown)
				shown += g.visible ? 1 : -1;
			t.shown = g.visible;
			t.tx = g.tx;
			t.tz = g.tz;
		}
		Tsunami_TilesShown = shown;
		Tsunami_TilesMoved = updates;
	}

	// Koniec symulacji: czekamy na wątek, zdejmujemy kafle, zwalniamy siatkę.
	static void Tsunami_SimStop()
	{
		TsunamiSweWorker::Get().Wait();
		Tsunami_GdxWaterClear();
		Tsunami_DestroyTiles();
		Tsunami_Swe.Free();
		Tsunami_AnalyticFieldFree();
		std::vector<float>().swap(Tsunami_Sim.bed);
		std::vector<float>().swap(Tsunami_Sim.bakeBed);
		std::vector<float>().swap(Tsunami_Sim.bakeWater);
		std::vector<float>().swap(Tsunami_Sim.rest);
		std::vector<float>().swap(Tsunami_Sim.bakeFloor);
		std::vector<float>().swap(Tsunami_Sim.floorLow);
		Tsunami_Sim.state = SIM_OFF;
		Tsunami_Sim.world = nullptr;
		Tsunami_Sim.kicked = false;
		Tsunami_Sim.pendingDt = 0.0f;
		Tsunami_SimPublish();
	}

	// Odpływ: brzegi siatki są już na poziomie morza, ale w mieście jeszcze
	// stoi woda - powódź (i burza, i ucieczka NPC) trwa, aż spłynie.
	static bool Tsunami_SimHoldFlood(float dt)
	{
		const TsunamiSweOutput* o = Tsunami_SimOutput();
		if (!o)
			return false;
		Tsunami_Sim.drainTime += dt;
		return o->maxDepthLand > TSUNAMI_SIM_DRY_LAND && Tsunami_Sim.drainTime < TSUNAMI_SIM_DRAIN_MAX;
	}

	// Co klatkę (przed renderem, po fali i przypływie).
	static void Tsunami_UpdateSim()
	{
		const auto t0 = std::chrono::steady_clock::now();
		TsunamiSim& S = Tsunami_Sim;
		zCWorld* world = ogame ? ogame->GetGameWorld() : nullptr;
		// Siatkę wypalamy dla symulacji, a przy wodzie ze wzoru (F8) - gdy
		// renderer GD3D11 umie narysować dynamiczną wodę (potrzebuje dna).
		const bool rendered = Tsunami_GdxWaterCheck();
		const bool want = world && player && Tsunami_AnyWater() && (Tsunami_SimMode || rendered);
		if (!want || (S.state != SIM_OFF && S.world != world))
		{
			if (S.state != SIM_OFF)
				Tsunami_SimStop();
			else
				Tsunami_GdxWaterClear();
			return;
		}
		if (!rendered && Tsunami_GdxWater.active)
			Tsunami_GdxWaterClear(); // renderer przestał rysować (np. D3D11) - wracają nasze vob-y

		if (S.state == SIM_OFF)
			Tsunami_SimBeginBake(world);
		if (S.state == SIM_BAKING)
		{
			if (Tsunami_SimBakeStep(world))
				Tsunami_SimFinishBake(world);
			return;
		}

		// F8 w trakcie zdarzenia: wypalona siatka zostaje, zmienia się tylko źródło wody.
		if (S.state == SIM_RUNNING && !Tsunami_SimMode)
			Tsunami_SimStopSolver();
		else if (S.state == SIM_ANALYTIC && Tsunami_SimMode)
			Tsunami_SimStartSolver();

		if (S.state == SIM_ANALYTIC)
		{
			// Woda ze wzoru, ale narysowana przez renderer GD3D11.
			Tsunami_DestroyTiles();
			if (rendered)
			{
				const auto tb = std::chrono::steady_clock::now();
				Tsunami_AnalyticFieldBuild();
				Tsunami_GdxWater.buildMs = Tsunami_SimElapsedMs(tb);
				if (Tsunami_AfW > 0)
					Tsunami_GdxWaterSet(Tsunami_AfSurf.data(), Tsunami_AfDepth.data(), Tsunami_AfVelX.data(), Tsunami_AfVelZ.data(),
						Tsunami_AfW, Tsunami_AfH, S.originX, S.originZ, S.cell * TSUNAMI_AF_DS, "wzor");
			}
			S.mainMs = S.mainMs * 0.9f + Tsunami_SimElapsedMs(t0) * 0.1f;
			return;
		}

		// Bohater dochodzi do brzegu siatki (albo już za nim jest - wtedy
		// fizyka brałaby wodę ze wzoru, a renderer nic by nie rysował): siatka
		// idzie za nim. Nie w trakcie fali (zgubilibyśmy ją) - po fali woda
		// w siatce i tak stoi na poziomie powodzi, nowa siatka startuje
		// zalana do tego poziomu. Obraz renderera zostaje do nowej klatki.
		if (!(Tsunami_Wave.active && !Tsunami_Wave.converted))
		{
			const zVEC3 hero = player->GetPositionWorld();
			float fx, fz;
			const bool inside = Tsunami_SimGridPos(hero[0], hero[2], fx, fz);
			const float margin = inside
				? (std::min)((std::min)(fx, (float)(Tsunami_Swe.nx - 1) - fx), (std::min)(fz, (float)(Tsunami_Swe.nz - 1) - fz)) * Tsunami_Swe.cell
				: -1.0f;
			if (margin < TSUNAMI_SIM_RECENTER)
			{
				Tsunami_LogEvent("SIATKA idzie za bohaterem: bohater X=%.0f Z=%.0f %s (do brzegu %.0f m), stary rog X=%.0f Z=%.0f",
					hero[0], hero[2], inside ? "w siatce" : "POZA siatka", margin / 100.0f, S.originX, S.originZ);
				TsunamiSweWorker::Get().Wait();
				Tsunami_Swe.Free();
				Tsunami_DestroyTiles();
				std::vector<float>().swap(S.bed);
				std::vector<float>().swap(S.rest);
				std::vector<float>().swap(S.floorLow);
				S.kicked = false;
				S.pendingDt = 0.0f;
				S.recenters++;
				S.state = SIM_OFF;
				Tsunami_SimPublish();
				Tsunami_SimBeginBake(world);
				S.mainMs = S.mainMs * 0.9f + Tsunami_SimElapsedMs(t0) * 0.1f;
				return;
			}
		}

		// Wątek symulacji: odbierz gotową klatkę i zleć następną. Jeśli
		// jeszcze liczy - nie czekamy (czas się sumuje do następnego zlecenia).
		S.pendingDt += ztimer ? (std::min)((std::max)(ztimer->frameTimeFloatSecs, 0.0f), 0.5f) : 0.0f;
		TsunamiSweWorker& worker = TsunamiSweWorker::Get();
		if (!worker.Busy())
		{
			if (S.kicked)
			{
				Tsunami_Swe.front = 1 - Tsunami_Swe.front;
				S.kicked = false;
				S.newFrame = true;
				Tsunami_SimPublish();
			}
			if (S.pendingDt > 1.0e-4f)
			{
				const float natural = Tsunami_NaturalLevel();
				const bool receding = Tsunami_FloodOn && Tsunami_FloodPhase == FLOOD_RECEDING;
				TsunamiSweParams p;
				p.frameDt = S.pendingDt;
				p.seaTarget = Tsunami_SimSeaTarget();
				p.edgeTarget = Tsunami_SimEdgeTarget();
				p.landLevel = natural + 50.0f;
				p.restLevel = natural;
				// Powódź narasta / stoi: miasto dopełniane do jej poziomu (fizyka
				// i obraz zgodne z wodą ze wzoru). Przy odpływie woda spływa sama.
				p.floodLevel = Tsunami_FloodOn && !receding ? Tsunami_FloodY : -1.0e9f;
				Tsunami_SimWaveParams(p);
				p.infiltration = !receding ? 0.0f : (Tsunami_FloodY <= natural + 1.0f ? TSUNAMI_SIM_SOAK_END : TSUNAMI_SIM_SOAK);
				worker.Kick(&Tsunami_Swe, p, 1 - Tsunami_Swe.front);
				S.kicked = true;
				S.pendingDt = 0.0f;
			}
		}

		// Nowy wynik do renderera GD3D11 (kopiuje dane; rysuje do następnej zmiany).
		if (rendered && S.newFrame)
		{
			if (const TsunamiSweOutput* o = Tsunami_SimOutput())
				Tsunami_GdxWaterSet(o->renderSurface.data(), o->renderDepth.data(), o->velX.data(), o->velZ.data(),
					Tsunami_Swe.nx, Tsunami_Swe.nz, Tsunami_Swe.originX, Tsunami_Swe.originZ, Tsunami_Swe.cell, "symulacja",
					o->renderLayer.size() == o->renderDepth.size() ? o->renderLayer.data() : nullptr);
			S.newFrame = false;
		}

		// Renderer rysuje wodę - kafle niepotrzebne; inaczej tymczasowy podgląd.
		if (Tsunami_GdxWaterDrawn())
			Tsunami_DestroyTiles();
		else
			Tsunami_UpdateTiles(world);
		S.mainMs = S.mainMs * 0.9f + Tsunami_SimElapsedMs(t0) * 0.1f;
	}

	void __fastcall zCCollObjectCharacter_FindFloorWaterCeiling(zCCollObjectCharacter* self, zVEC3 const& pos, zCCollObjectCharacter::zTSpatialState& state);
	auto Hook_zCCollObjectCharacter_FindFloorWaterCeiling = Union::CreateHook(
		SIGNATURE_OF(&zCCollObjectCharacter::FindFloorWaterCeiling),
		&zCCollObjectCharacter_FindFloorWaterCeiling,
		Union::HookType::Hook_Detours);

	void __fastcall zCCollObjectCharacter_FindFloorWaterCeiling(zCCollObjectCharacter* self, zVEC3 const& pos, zCCollObjectCharacter::zTSpatialState& state)
	{
		Hook_zCCollObjectCharacter_FindFloorWaterCeiling(self, pos, state);

		// Poziom wody w tym miejscu: symulacja (Woda 2.0) albo powódź (F10) i/lub fala (T).
		float waterY;
		if (!Tsunami_WaterHeightAtPos(pos, waterY))
			return;

		// Woda tylko wtedy, gdy jest nad podłogą i wyżej niż ewentualna woda z mapy.
		if (waterY <= state.m_fFloorY)
			return;
		if (state.m_poWaterPoly && state.m_fWaterY >= waterY)
			return;

		zCPolygon* waterPoly = state.m_poWaterPoly ? state.m_poWaterPoly : Tsunami_FindAnyWaterPoly();
		if (!waterPoly)
			return; // bez wielokąta wody nie ryzykujemy (silnik mógłby go odczytać)

		state.m_fWaterY = waterY;
		state.m_poWaterPoly = waterPoly;
		Tsunami_HookCalls++;
	}

	// ------------------------------------------------------------------
	// Pływające przedmioty: beczki, skrzynki, kosze, deski, ławy, łódki.
	// W Khorinis prawie wszystko poza budynkami i ziemią to osobne obiekty
	// (zCVob), które da się przesuwać; w siatkę świata wtopione są tylko
	// części mapy (zCVobLevelCompo) - m.in. kadłub Esmeraldy.
	// Na początku zdarzenia wybieramy obiekty po nazwie modelu i rozmiarze.
	// Każdy zaczyna pływać, gdy woda sięgnie jego "linii wodnej", unosi się
	// z nią (także na grzbiecie fali) i lekko kołysze; pod dachem zatrzymuje
	// się na suficie. Po powodzi osiada w tym samym miejscu i wraca do
	// dokładnie tej samej pozycji. Łódki w porcie to movery (same się
	// kołyszą z klatek kluczowych) - przesuwamy je razem z ich klatkami.
	// ------------------------------------------------------------------
	struct TsunamiFloater
	{
		zCVob*     vob      = nullptr;
		zCMover*   mover    = nullptr;
		zMAT4      trafo0;
		zCPolygon* ground0  = nullptr; // podłoże z miejsca startu (do oświetlenia w GD3D11)
		float      floatY   = 0.0f;    // poziom wody, przy którym zaczyna pływać
		float      maxLift  = 0.0f;    // ile może się unieść (sufit nad nim)
		float      lift     = 0.0f;    // o ile jest teraz uniesiony
		float      phase    = 0.0f;
		float      lastTime = 0.0f;
		bool       boat     = false;
		std::vector<zVEC3> keys0;      // mover: pozycje klatek kluczowych
	};
	static std::vector<TsunamiFloater> Tsunami_Floaters;
	static std::unordered_map<zCVob*, zCPolygon*> Tsunami_FloaterGround;
	static bool  Tsunami_FloatersScanned = false;
	static float Tsunami_FloatClock      = 0.0f;
	static int   Tsunami_FloatingNow     = 0;

	static const float TSUNAMI_FLOAT_SCAN_RADIUS = 80000.0f; // obiekty do 800 m od bohatera
	static const float TSUNAMI_FLOAT_NEAR        = 20000.0f; // bliżej niż 200 m: co klatkę, dalej co 0,25 s
	static const float TSUNAMI_FLOAT_UP_SPEED    = 400.0f;   // cm/s
	static const float TSUNAMI_FLOAT_DOWN_SPEED  = 250.0f;   // cm/s
	static const float TSUNAMI_FLOAT_BOB         = 8.0f;     // kołysanie góra-dół (cm)
	static const float TSUNAMI_FLOAT_TILT        = 0.06f;    // przechył (rad, ok. 3,5 stopnia)

	static const char* const TSUNAMI_FLOAT_PROPS[] = {
		"BARREL", "FASS", "CRATE", "KISTE", "_BOX", "CHEST", "BASKET", "SACK",
		"PLANK", "BRETT", "BUCKET", "EIMER", "BENCH", "CHAIR", "STOOL", "TABLE", nullptr };
	static const char* const TSUNAMI_FLOAT_BOATS[] = { "BOAT", "SHIP", nullptr };
	static const char* const TSUNAMI_FLOAT_EXCLUDE[] = {
		"STABLE", "STAIRS", "NAVROOM", "MAST", "WRECK", "PART_", nullptr };

	static bool Tsunami_NameHas(const char* name, const char* const* words)
	{
		for (; *words; ++words)
			if (strstr(name, *words))
				return true;
		return false;
	}

	// Ile miejsca nad obiektem: promień w górę do najbliższego sufitu / dachu.
	static float Tsunami_RoomAbove(zCWorld* world, const zVEC3& top)
	{
		const zVEC3 start(top[0], top[1] + 5.0f, top[2]);
		const zVEC3 ray(0.0f, 8000.0f, 0.0f);
		if (world->TraceRayNearestHit(start, ray, (zCVob*)nullptr,
			zTRACERAY_VOB_IGNORE | zTRACERAY_STAT_POLY | zTRACERAY_POLY_2SIDED) && world->traceRayReport.foundHit)
			return (std::max)(world->traceRayReport.foundIntersection[1] - top[1] - 10.0f, 0.0f);
		return 1.0e9f;
	}

	static int Tsunami_FloatLiftLogs = 0; // ile startów unoszenia zapisano do dziennika (limit na zdarzenie)

	static void Tsunami_ScanFloaters(zCWorld* world)
	{
		Tsunami_FloatersScanned = true;
		if (!world || !player)
			return;
		const zVEC3 hero = player->GetPositionWorld();
		const float sea = Tsunami_SeaLevelKnown ? Tsunami_SeaLevel : Tsunami_FloodStartY;

		// Przejście po drzewie obiektów świata (bez rekurencji).
		zCTree<zCVob>* node = world->globalVobTree.firstChild;
		while (node)
		{
			zCVob* vob = node->data;
			if (vob && vob->visual && vob->homeWorld == world)
			{
				zCClassDef* cls = vob->_GetClassDef();
				const bool isMover = cls == zCMover::classDef;
				if (cls == zCVob::classDef || isMover)
				{
					const zVEC3 pos = vob->GetPositionWorld();
					const float dx = pos[0] - hero[0], dz = pos[2] - hero[2];
					const zTBBox3D& bb = vob->bbox3D;
					const float sizeX = bb.maxs[0] - bb.mins[0], sizeZ = bb.maxs[2] - bb.mins[2];
					const float sizeH = (std::max)(sizeX, sizeZ), height = bb.maxs[1] - bb.mins[1];

					if (dx * dx + dz * dz < TSUNAMI_FLOAT_SCAN_RADIUS * TSUNAMI_FLOAT_SCAN_RADIUS
						&& bb.mins[1] < TSUNAMI_TIDE_PEAK_Y && height > 1.0f)
					{
						zSTRING vname = vob->visual->GetVisualName();
						vname.Upper();
						const char* name = vname.ToChar();
						if (name && !Tsunami_NameHas(name, TSUNAMI_FLOAT_EXCLUDE))
						{
							const bool boat = Tsunami_NameHas(name, TSUNAMI_FLOAT_BOATS) && sizeH >= 300.0f && sizeH <= 3000.0f;
							const bool prop = !isMover && Tsunami_NameHas(name, TSUNAMI_FLOAT_PROPS) && sizeH <= 500.0f && height <= 400.0f;
							if (boat || prop)
							{
								TsunamiFloater f;
								f.vob = vob;
								f.mover = isMover ? static_cast<zCMover*>(vob) : nullptr;
								f.trafo0 = vob->trafoObjToWorld;
								f.ground0 = vob->groundPoly;
								f.boat = boat;
								f.phase = (rand() / (float)RAND_MAX) * 6.2832f;
								if (boat && bb.mins[1] < sea)
									f.floatY = sea; // już pływa na morzu
								else
									// Łódź pływa od razu; skrzynia / beczka dopiero, gdy woda sięga
									// ponad połowę jej wysokości. Cienka, szybka warstwa wody przed
									// ścianą fali (10-30 cm, prawie niewidoczna) unosiła je ok. 1 s
									// przed falą, a bohater ruszał dopiero ze ścianą.
									f.floatY = bb.mins[1] + (boat
										? (std::min)((std::max)(height * 0.35f, 10.0f), 100.0f)
										: (std::min)((std::max)(height * 0.55f, 40.0f), 120.0f));
								f.floatY = (std::max)(f.floatY, sea + 5.0f); // przy zwykłym morzu nic się nie rusza
								f.maxLift = Tsunami_RoomAbove(world, zVEC3((bb.mins[0] + bb.maxs[0]) * 0.5f, bb.maxs[1], (bb.mins[2] + bb.maxs[2]) * 0.5f));
								if (f.mover)
									for (int k = 0; k < f.mover->keyframeList.GetNum(); k++)
										f.keys0.push_back(f.mover->keyframeList[k].pos);
								Tsunami_Floaters.push_back(f);
							}
						}
					}
				}
			}

			// następny węzeł: dziecko, rodzeństwo albo rodzeństwo przodka
			if (node->firstChild)
				node = node->firstChild;
			else
			{
				while (node && !node->next)
					node = node->parent;
				node = node ? node->next : nullptr;
			}
		}
	}

	// Ustawia obiekt na uniesieniu 'lift' z kołysaniem (bez kolizji w trakcie).
	static void Tsunami_PlaceFloater(TsunamiFloater& f, float lift, float bobY, float tiltX, float tiltZ)
	{
		zCVob* vob = f.vob;
		const bool collStat = vob->collDetectionStatic, collDyn = vob->collDetectionDynamic;
		if (collStat) vob->SetCollDetStat(FALSE);
		if (collDyn)  vob->SetCollDetDyn(FALSE);

		if (f.mover)
		{
			// Mover sam liczy pozycję z klatek kluczowych: przesuwamy klatki
			// i bieżącą pozycję o tyle, o ile zmieniło się uniesienie.
			const float delta = lift - f.lift;
			for (int k = 0; k < f.mover->keyframeList.GetNum() && k < (int)f.keys0.size(); k++)
				f.mover->keyframeList[k].pos[1] = f.keys0[k][1] + lift;
			zVEC3 pos = vob->GetPositionWorld();
			pos[1] += delta;
			vob->SetPositionWorld(pos);
		}
		else
		{
			// Obrót o przechył (w osiach świata) nałożony na pierwotną orientację.
			const float cx = cosf(tiltX), sx = sinf(tiltX), cz = cosf(tiltZ), sz = sinf(tiltZ);
			const float r[3][3] = { // Rx * Rz
				{ cz,       -sz,      0.0f },
				{ cx * sz,  cx * cz, -sx   },
				{ sx * sz,  sx * cz,  cx   } };
			zMAT4 m = f.trafo0;
			for (int col = 0; col < 3; col++)
				for (int row = 0; row < 3; row++)
					m[row][col] = r[row][0] * f.trafo0[0][col] + r[row][1] * f.trafo0[1][col] + r[row][2] * f.trafo0[2][col];
			m[1][3] = f.trafo0[1][3] + lift + bobY;
			vob->SetTrafoObjToWorld(m);
		}
		f.lift = lift;

		if (collStat) vob->SetCollDetStat(TRUE);
		if (collDyn)  vob->SetCollDetDyn(TRUE);
	}

	// Wszystko na pierwotne miejsca (zapis gry, koniec zdarzenia).
	static void Tsunami_ParkFloaters()
	{
		for (TsunamiFloater& f : Tsunami_Floaters)
			if (f.vob && f.vob->homeWorld && (f.lift != 0.0f || !f.mover))
			{
				if (f.mover)
					Tsunami_PlaceFloater(f, 0.0f, 0.0f, 0.0f, 0.0f);
				else
				{
					const bool collStat = f.vob->collDetectionStatic, collDyn = f.vob->collDetectionDynamic;
					if (collStat) f.vob->SetCollDetStat(FALSE);
					if (collDyn)  f.vob->SetCollDetDyn(FALSE);
					f.vob->SetTrafoObjToWorld(f.trafo0);
					if (collStat) f.vob->SetCollDetStat(TRUE);
					if (collDyn)  f.vob->SetCollDetDyn(TRUE);
					f.lift = 0.0f;
				}
			}
	}

	static void Tsunami_UpdateFloaters()
	{
		Tsunami_FloatingNow = 0;
		if (!ogame || !ztimer || !player)
			return;
		zCWorld* world = ogame->GetGameWorld();
		if (!world)
			return;

		const bool water = Tsunami_AnyWater();
		if (water && !Tsunami_FloatersScanned)
		{
			Tsunami_ScanFloaters(world);
			Tsunami_FloatLiftLogs = 0;
			for (const TsunamiFloater& f : Tsunami_Floaters)
				Tsunami_FloaterGround[f.vob] = f.ground0;
		}
		if (Tsunami_Floaters.empty())
		{
			if (!water)
				Tsunami_FloatersScanned = false;
			return;
		}

		Tsunami_FloatClock += ztimer->frameTimeFloatSecs;
		const float now = Tsunami_FloatClock;
		const zVEC3 hero = player->GetPositionWorld();
		bool anyLifted = false;

		for (TsunamiFloater& f : Tsunami_Floaters)
		{
			if (!f.vob || f.vob->homeWorld != world)
				continue;
			const float x = f.trafo0[0][3], z = f.trafo0[2][3];
			const float dx = x - hero[0], dz = z - hero[2];
			const bool isNear = dx * dx + dz * dz < TSUNAMI_FLOAT_NEAR * TSUNAMI_FLOAT_NEAR;
			if (!isNear && now - f.lastTime < 0.25f)
			{
				anyLifted |= f.lift > 0.0f;
				continue;
			}
			const float dt = (std::min)(now - f.lastTime, 1.0f);
			f.lastTime = now;

			// W trybie symulacji przedmiot czyta tylko wodę z symulacji - tę samą,
			// którą rysuje renderer. Poza siatką (ok. 1 km) renderer nic nie rysuje,
			// a woda "ze wzoru" wyprzedza tam symulowaną falę - beczki unosiły się
			// w powietrzu, zanim doszła do nich widoczna woda. Leżą więc na miejscu.
			// W trakcie wypalania siatki (przestawianie za bohaterem) - bez zmian.
			float waterY = -1.0e9f;
			bool hasWater = false;
			if (water)
			{
				float gx, gz;
				if (!Tsunami_SimMode)
					hasWater = Tsunami_WaterHeightAtPos(zVEC3(x, f.trafo0[1][3], z), waterY);
				else if (!Tsunami_SimOutput())
				{
					anyLifted |= f.lift > 0.0f;
					continue;
				}
				else if (Tsunami_SimGridPos(x, z, gx, gz))
					hasWater = Tsunami_WaterHeightAtPos(zVEC3(x, f.trafo0[1][3], z), waterY);
			}
			const float target = hasWater ? (std::min)((std::max)(waterY - f.floatY, 0.0f), f.maxLift) : 0.0f;
			float lift = f.lift;
			if (target > lift)
				lift = (std::min)(target, lift + TSUNAMI_FLOAT_UP_SPEED * dt);
			else
				lift = (std::max)(target, lift - TSUNAMI_FLOAT_DOWN_SPEED * dt);

			if (lift > 0.0f && f.lift <= 0.0f && Tsunami_FloatLiftLogs < 80)
			{
				// Dziennik: kto i przy jakiej wodzie zaczyna się unosić (rozjazd fizyka/obraz).
				Tsunami_FloatLiftLogs++;
				float simY = 0.0f, anaY = 0.0f, gx, gz;
				const bool inGrid = Tsunami_SimGridPos(x, z, gx, gz);
				const int sim = Tsunami_SimSurfaceAt(x, z, true, f.trafo0[1][3], simY);
				const bool ana = Tsunami_AnalyticWaterHeightAt(x, z, anaY);
				const zSTRING vname = f.vob->visual ? f.vob->visual->GetVisualName() : zSTRING("?");
				Tsunami_LogEvent("PLYWA start: %s X=%.0f Y=%.0f Z=%.0f floatY=%.0f woda=%.0f (%s) | siatka %s, sym %s %.0f, wzor %s %.0f, do bohatera %.0f m",
					vname.ToChar(), x, f.trafo0[1][3], z, f.floatY, waterY, Tsunami_SimMode ? "symulacja" : "wzor",
					inGrid ? "tak" : "nie", sim == 1 ? "mokro" : sim == 0 ? "sucho" : "brak", simY, ana ? "jest" : "brak", anaY,
					sqrtf(dx * dx + dz * dz) / 100.0f);
			}
			if (lift <= 0.0f && f.lift <= 0.0f)
				continue; // leży na swoim miejscu

			// Kołysanie rośnie z głębokością pod obiektem (pierwsze 0,5 m).
			const float k = (std::min)(lift / 50.0f, 1.0f);
			const float bob  = f.mover ? 0.0f : sinf(now * 1.3f + f.phase) * TSUNAMI_FLOAT_BOB * k;
			const float tilt = f.boat ? 0.4f : 1.0f;
			const float tx = sinf(now * 0.9f + f.phase) * TSUNAMI_FLOAT_TILT * tilt * k;
			const float tz = sinf(now * 1.1f + f.phase * 1.7f) * TSUNAMI_FLOAT_TILT * tilt * k;
			if (lift <= 0.0f)
				Tsunami_PlaceFloater(f, 0.0f, 0.0f, 0.0f, 0.0f);
			else
				Tsunami_PlaceFloater(f, lift, bob, tx, tz);

			if (f.lift > 0.0f)
			{
				anyLifted = true;
				Tsunami_FloatingNow++;
			}
		}

		// Po zdarzeniu, gdy wszystko osiadło: dokładnie pierwotne pozycje i koniec.
		if (!water && !anyLifted)
		{
			Tsunami_ParkFloaters();
			Tsunami_Floaters.clear();
			Tsunami_FloaterGround.clear();
			Tsunami_FloatersScanned = false;
		}
	}

	// ------------------------------------------------------------------
	// Gniew Adanosa: burza. Gdy nadciąga fala, zrywa się burza z deszczem
	// i piorunami, wiatr wieje w stronę lądu, niebo ciemnieje, a morze się
	// wzburza; w czasie powodzi pada i mgła ogranicza widoczność. Gdy woda
	// opada, wszystko płynnie wraca do ustawień gracza.
	//  - Deszcz i pioruny: kontroler nieba Gothica (rainFX). GD3D11 sam
	//    wzburza morze przy deszczu (stan 2) i burzy z piorunami (stan 3).
	//  - Słońce, mgła, wiatr, skos deszczu, symulacja oceanu: Settings API
	//    GD3D11 (eksporty ddraw.dll). Zmiany nie trafiają do ini, chyba że
	//    gracz kliknie Save w menu F11 w trakcie burzy.
	// ------------------------------------------------------------------
	struct TsunamiGdxApi
	{
		bool tried = false, ok = false;
		DWORD (__cdecl* getIndex)(const char*) = nullptr;
		float (__cdecl* getFloat)(DWORD) = nullptr;
		DWORD (__cdecl* setFloat)(DWORD, float) = nullptr;
		DWORD (__cdecl* getDword)(DWORD) = nullptr;
		DWORD (__cdecl* setDword)(DWORD, DWORD) = nullptr;
	};
	static TsunamiGdxApi Tsunami_Gdx;

	static bool Tsunami_GdxReady()
	{
		if (!Tsunami_Gdx.tried)
		{
			Tsunami_Gdx.tried = true;
			if (HMODULE m = GetModuleHandleA("ddraw.dll"))
			{
				Tsunami_Gdx.getIndex = (DWORD (__cdecl*)(const char*))GetProcAddress(m, "GDX_Settings_GetKeyIndex");
				Tsunami_Gdx.getFloat = (float (__cdecl*)(DWORD))GetProcAddress(m, "GDX_Settings_GetFloatIndexed");
				Tsunami_Gdx.setFloat = (DWORD (__cdecl*)(DWORD, float))GetProcAddress(m, "GDX_Settings_SetFloatIndexed");
				Tsunami_Gdx.getDword = (DWORD (__cdecl*)(DWORD))GetProcAddress(m, "GDX_Settings_GetDwordIndexed");
				Tsunami_Gdx.setDword = (DWORD (__cdecl*)(DWORD, DWORD))GetProcAddress(m, "GDX_Settings_SetDwordIndexed");
				Tsunami_Gdx.ok = Tsunami_Gdx.getIndex && Tsunami_Gdx.getFloat && Tsunami_Gdx.setFloat
					&& Tsunami_Gdx.getDword && Tsunami_Gdx.setDword;
			}
		}
		return Tsunami_Gdx.ok;
	}

	struct TsunamiGdxFloat
	{
		const char* key;
		DWORD idx  = 0xFFFFFFFFu;
		float orig = 0.0f;
		float last = 0.0f;
	};
	enum { GF_SUN, GF_FOG, GF_RAIN_VX, GF_RAIN_VZ, GF_WIND, GF_COUNT };
	static TsunamiGdxFloat Tsunami_GdxF[GF_COUNT] = {
		{ "SunLightStrength" }, { "FogGlobalDensity" }, { "RainGlobalVelocity.x" }, { "RainGlobalVelocity.z" }, { "WaterWindAngle" } };
	static DWORD Tsunami_GdxSimIdx  = 0xFFFFFFFFu;
	static DWORD Tsunami_GdxSimOrig = 0;
	static bool  Tsunami_GdxSimSet  = false;
	static bool  Tsunami_GdxSaved   = false; // pierwotne wartości zapamiętane

	static void Tsunami_GdxSet(int i, float v)
	{
		TsunamiGdxFloat& f = Tsunami_GdxF[i];
		if (f.idx == 0xFFFFFFFFu)
			return;
		if (fabsf(v - f.last) <= fabsf(f.orig) * 0.002f + 1.0e-9f)
			return; // bez zmian - nie zasypujemy kolejki GD3D11
		Tsunami_Gdx.setFloat(f.idx, v);
		f.last = v;
	}

	static void Tsunami_GdxSaveOriginals()
	{
		if (Tsunami_GdxSaved || !Tsunami_GdxReady())
			return;
		for (TsunamiGdxFloat& f : Tsunami_GdxF)
		{
			f.idx = Tsunami_Gdx.getIndex(f.key);
			if (f.idx != 0xFFFFFFFFu)
				f.orig = f.last = Tsunami_Gdx.getFloat(f.idx);
		}
		Tsunami_GdxSimIdx = Tsunami_Gdx.getIndex("WaterSimulation");
		Tsunami_GdxSimSet = false;
		if (Tsunami_GdxSimIdx != 0xFFFFFFFFu)
		{
			// Wzburzone morze (fale FFT) tylko z symulacją oceanu - włączamy ją
			// na czas burzy, jeśli gracz jej nie ma.
			Tsunami_GdxSimOrig = Tsunami_Gdx.getDword(Tsunami_GdxSimIdx);
			if (Tsunami_GdxSimOrig == 0)
			{
				Tsunami_Gdx.setDword(Tsunami_GdxSimIdx, 2);
				Tsunami_GdxSimSet = true;
			}
		}
		Tsunami_GdxSaved = true;
	}

	static void Tsunami_GdxRestore()
	{
		if (!Tsunami_GdxSaved)
			return;
		for (TsunamiGdxFloat& f : Tsunami_GdxF)
			if (f.idx != 0xFFFFFFFFu)
			{
				Tsunami_Gdx.setFloat(f.idx, f.orig);
				f.last = f.orig;
			}
		if (Tsunami_GdxSimSet)
			Tsunami_Gdx.setDword(Tsunami_GdxSimIdx, Tsunami_GdxSimOrig);
		Tsunami_GdxSimSet = false;
		Tsunami_GdxSaved = false;
	}

	// Kontroler nieba Gothica: deszcz to okno czasu [timeStartRain, timeStopRain]
	// (ułamki doby); siła rośnie przez pierwsze 20% okna (ProcessRainFX).
	// Co klatkę ustawiamy okno tak, by siła deszczu = burza.
	static bool  Tsunami_SkyControlled    = false;
	static float Tsunami_SkyOrigStart     = 0.0f;
	static float Tsunami_SkyOrigStop      = 0.0f;
	static int   Tsunami_SkyOrigLightning = 0;
	static int   Tsunami_SkyOrigWeather   = 0;

	static float Tsunami_Storm = 0.0f; // 0..1: deszcz, pioruny, ciemne niebo, wiatr
	static float Tsunami_Fog   = 0.0f; // 0..1: gęsta mgła powodzi

	static zCSkyControler_Outdoor* Tsunami_GetSky()
	{
		zCWorld* world = ogame ? ogame->GetGameWorld() : nullptr;
		return world ? zDYNAMIC_CAST<zCSkyControler_Outdoor>(world->skyControlerOutdoor) : nullptr;
	}

	static void Tsunami_SkyRestore(zCSkyControler_Outdoor* sky)
	{
		if (!Tsunami_SkyControlled || !sky)
			return;
		sky->rainFX.timeStartRain = Tsunami_SkyOrigStart;
		sky->rainFX.timeStopRain = Tsunami_SkyOrigStop;
		sky->rainFX.renderLightning = Tsunami_SkyOrigLightning;
		sky->m_enuWeather = (zTWeather)Tsunami_SkyOrigWeather;
	}

	// Koniec burzy (lub wczytanie gry): wszystko na ustawienia gracza.
	static void Tsunami_StormRelease(bool sky)
	{
		if (sky)
			Tsunami_SkyRestore(Tsunami_GetSky());
		Tsunami_SkyControlled = false;
		Tsunami_GdxRestore();
		Tsunami_Storm = 0.0f;
		Tsunami_Fog = 0.0f;
	}

	// Zapis gry w trakcie burzy: w zapisie niebo ma mieć zwykłą pogodę
	// (następna klatka i tak ustawi burzę z powrotem).
	static void Tsunami_StormSaveBegin()
	{
		Tsunami_SkyRestore(Tsunami_GetSky());
	}

	static void Tsunami_UpdateStorm()
	{
		if (!ogame || !ztimer)
			return;
		const float dt = (std::min)(ztimer->frameTimeFloatSecs, 0.1f);

		// Cele: burza od chwili, gdy rusza fala (albo przypływ), do opadania
		// wody; mgła w czasie powodzi. Ręczna powódź (F10) bez burzy.
		const bool wave    = Tsunami_Wave.active && !Tsunami_Wave.converted;
		const bool event   = Tsunami_FloodOn && Tsunami_FloodPhase != FLOOD_MANUAL;
		const bool receding = event && Tsunami_FloodPhase == FLOOD_RECEDING;
		float stormTarget = 0.0f, fogTarget = 0.0f;
		if (wave)
		{
			stormTarget = 1.0f;
			fogTarget = 0.15f; // fala ma być widać
		}
		if (event)
		{
			stormTarget = (std::max)(stormTarget, receding ? 0.35f : 1.0f);
			fogTarget = (std::max)(fogTarget, receding ? 0.4f : 1.0f);
		}

		// Narastanie ~12 s (mgła ~20 s), wyciszanie ~45 s (mgła ~60 s).
		Tsunami_Storm = stormTarget > Tsunami_Storm
			? (std::min)(stormTarget, Tsunami_Storm + dt / 12.0f)
			: (std::max)(stormTarget, Tsunami_Storm - dt / 45.0f);
		Tsunami_Fog = fogTarget > Tsunami_Fog
			? (std::min)(fogTarget, Tsunami_Fog + dt / 20.0f)
			: (std::max)(fogTarget, Tsunami_Fog - dt / 60.0f);

		if (Tsunami_Storm <= 0.0f && Tsunami_Fog <= 0.0f)
		{
			if (Tsunami_SkyControlled || Tsunami_GdxSaved)
				Tsunami_StormRelease(true);
			return;
		}

		// Deszcz i pioruny Gothica.
		if (zCSkyControler_Outdoor* sky = Tsunami_GetSky())
		{
			if (!Tsunami_SkyControlled)
			{
				Tsunami_SkyOrigStart = sky->rainFX.timeStartRain;
				Tsunami_SkyOrigStop = sky->rainFX.timeStopRain;
				Tsunami_SkyOrigLightning = sky->rainFX.renderLightning;
				Tsunami_SkyOrigWeather = sky->m_enuWeather;
				Tsunami_SkyControlled = true;
			}
			const float window = 0.04f;
			const float pos = (std::min)((std::max)(Tsunami_Storm * 0.2f, 0.0005f), 0.2f);
			sky->m_enuWeather = zTWEATHER_RAIN;
			sky->rainFX.timeStartRain = sky->masterTime - pos * window;
			sky->rainFX.timeStopRain = sky->masterTime + (1.0f - pos) * window;
			sky->rainFX.renderLightning = Tsunami_Storm > 0.55f ? 1 : 0;
		}

		// GD3D11: ciemniejsze słońce, mgła, wiatr i deszcz w stronę lądu.
		Tsunami_GdxSaveOriginals();
		if (Tsunami_GdxSaved)
		{
			Tsunami_GdxSet(GF_SUN, Tsunami_GdxF[GF_SUN].orig * (1.0f - 0.6f * Tsunami_Storm));
			Tsunami_GdxSet(GF_FOG, Tsunami_GdxF[GF_FOG].orig * (1.0f + 4.0f * Tsunami_Fog));
			const float len = sqrtf(Tsunami_Wave.dirX * Tsunami_Wave.dirX + Tsunami_Wave.dirZ * Tsunami_Wave.dirZ);
			if (len > 0.5f)
			{
				const float wx = Tsunami_Wave.dirX / len, wz = Tsunami_Wave.dirZ / len; // kierunek fali = w stronę lądu
				Tsunami_GdxSet(GF_RAIN_VX, Tsunami_GdxF[GF_RAIN_VX].orig + wx * 900.0f * Tsunami_Storm);
				Tsunami_GdxSet(GF_RAIN_VZ, Tsunami_GdxF[GF_RAIN_VZ].orig + wz * 900.0f * Tsunami_Storm);
				Tsunami_GdxSet(GF_WIND, atan2f(wz, wx) * 57.29578f); // GD3D11: x = cos, z = sin
			}
		}
	}

#include "SeaSerpent.inl"

	// Ciemna woda: GD3D11 rysuje nasze siatki jak zwykłe obiekty i całą
	// siatkę oświetla jednym kolorem - światłem wielokąta "pod" punktem
	// zaczepienia (zCVob::groundPoly, liczony w CalcGroundPoly promieniem
	// w dół przy każdym ruchu). Nad dnem morza, pod dachem czy w zaułku
	// cała tafla robiła się szaro-czarna. Dla naszych siatek nie ma
	// "podłoża": groundPoly = nullptr, a GD3D11 bierze wtedy pełne światło.
	void __fastcall zCVob_CalcGroundPoly(zCVob* self, void* edx);
	auto Hook_zCVob_CalcGroundPoly = Union::CreateHook(
		SIGNATURE_OF(&zCVob::CalcGroundPoly),
		&zCVob_CalcGroundPoly,
		Union::HookType::Hook_Detours);

	void __fastcall zCVob_CalcGroundPoly(zCVob* self, void* edx)
	{
		if (self && (self == Tsunami_SurfaceVob || self == Tsunami_Wave.vob
			|| (Tsunami_TileProto && self->visual == Tsunami_TileProto)))
		{
			self->groundPoly = nullptr;
			return;
		}
		// Pływający przedmiot: oświetlenie jak w miejscu, gdzie stał
		// (nad wodą promień trafiałby w ciemne dno).
		if (!Tsunami_FloaterGround.empty())
		{
			auto it = Tsunami_FloaterGround.find(self);
			if (it != Tsunami_FloaterGround.end())
			{
				self->groundPoly = it->second;
				return;
			}
		}
		Hook_zCVob_CalcGroundPoly(self, edx);
	}

	// Kamera w oryginale włącza niebieski filtr "pod wodą", gdy bohater ma
	// waterLevel == 2, a wyłącza go dopiero przy waterLevel == 0 (wyjście
	// z wody). W powodzi bohater przy powierzchni dalej ma waterLevel == 2,
	// więc filtr się zacinał. Przy włączonej powodzi decydujemy sami:
	// kamera poniżej poziomu powodzi = filtr, powyżej = brak filtra.
	int __fastcall zCAICamera_CheckUnderWaterFX(zCAICamera* self, void* edx);
	auto Hook_zCAICamera_CheckUnderWaterFX = Union::CreateHook(
		SIGNATURE_OF(&zCAICamera::CheckUnderWaterFX),
		&zCAICamera_CheckUnderWaterFX,
		Union::HookType::Hook_Detours);

	int __fastcall zCAICamera_CheckUnderWaterFX(zCAICamera* self, void* edx)
	{
		int result = Hook_zCAICamera_CheckUnderWaterFX(self, edx);

		if (!Tsunami_AnyWater() || !self || !self->camVob || !ogame)
			return result;

		zCWorld* world = ogame->GetGameWorld();
		zCSkyControler* sky = world ? world->GetActiveSkyControler() : nullptr;
		if (!sky)
			return result;

		const zVEC3 cam = self->camVob->GetPositionWorld();
		float waterY;
		const int under = (Tsunami_WaterHeightAtPos(cam, waterY) && cam[1] < waterY) ? 1 : 0;
		if (self->underWater != under)
		{
			self->underWater = under;
			sky->SetUnderwaterFX(under);
		}
		return result;
	}

	// ------------------------------------------------------------------
	// Tsunami, krok 4: NPC w głębokiej wodzie uciekają na suche miejsce.
	// Fizyka trzyma NPC przy tafli, ale NPC zajęci czynnością (rozmowa,
	// kazanie) dalej grają animacje stania - "stoją" w wodzie. Wymuszanie
	// samej animacji pływania (HackNPCToSwim) przegrywało ze stanem AI:
	// sekunda migania + dźwięk w pętli, T-pose, powrót do stania.
	// Dlatego zmieniamy to, CO NPC robi: dostaje stan ZS_FLEETOWP (ucieczka
	// do waypointu) z celem w najbliższym waypoincie powyżej tafli.
	// Ruch w wodzie silnik sam zamienia na pływanie (jak u bohatera).
	// Po wyłączeniu powodzi przywracamy NPC ich zwykłe zajęcia.
	// ------------------------------------------------------------------
	static const DWORD TSUNAMI_NPC_RETHINK_MS = 3000; // co ile NPC może dostać nowy cel
	static std::unordered_map<oCNpc*, DWORD> Tsunami_NpcLastOrder; // NPC, którym daliśmy ucieczkę
	static int Tsunami_NpcFleeing = 0;     // ilu NPC ucieka (debug)
	static int Tsunami_NpcOrdersFrame = 0; // ile rozkazów w tej klatce (debug)

	// Rozkładanie tłumu: ile NPC wysłaliśmy do każdego waypointu i dokąd
	// idzie każdy NPC. Bez tego wszyscy z jednej grupy wybierali ten sam
	// "najbliższy suchy" punkt i stawali jeden w drugim.
	static std::unordered_map<zCWaypoint*, int>     Tsunami_WpLoad;
	static std::unordered_map<oCNpc*, zCWaypoint*>  Tsunami_NpcTarget;

	// Pływacy, którzy utknęli: NPC płynie do suchego punktu w linii prostej,
	// a gdy ten leży na szczycie urwiska, wbija się w skałę (i co 5 s
	// dostawał ten sam cel). Co 4 s sprawdzamy, czy się przesunął; jeśli nie,
	// jego cel trafia na czarną listę i szukamy innego - takiego, do którego
	// da się dopłynąć i wyjść z wody (plaża, schody, łagodny brzeg).
	struct TsunamiNpcProgress { zVEC3 pos; DWORD time; };
	static std::unordered_map<oCNpc*, TsunamiNpcProgress> Tsunami_NpcProgress;
	static std::unordered_map<oCNpc*, std::unordered_set<zCWaypoint*>> Tsunami_NpcBlockedWp;
	static int Tsunami_NpcUnstuck = 0; // ile razy odblokowaliśmy pływaka (debug)

	// Śledzenie NPC wchodzących do świata (opis przy Tsunami_UpdateNpcs).
	static std::unordered_set<oCNpc*> Tsunami_InWorldPrev; // NPC w świecie w poprzedniej klatce
	static std::unordered_set<oCNpc*> Tsunami_InWorldNow;
	static bool Tsunami_InWorldTracked = false;
	static std::unordered_map<oCNpc*, DWORD> Tsunami_Newcomers;  // wstawieni do świata już po fali: kiedy
	static std::unordered_set<oCNpc*> Tsunami_PendingRelease;    // uciekali, gdy zdjęto ich ze świata
	static const float TSUNAMI_WP_CROWD_PENALTY = 600.0f; // +6 m "odległości" za każdą osobę już w drodze
	static const float TSUNAMI_WP_RANDOM        = 300.0f; // do 3 m losowości, żeby grupy się rozchodziły

	// Wybiera suchy waypoint (nad poziomem wody) w promieniu 80 m, ważąc
	// odległość, zatłoczenie i odrobinę losowości. Jeśli suchego nie ma,
	// bierze najwyżej położony (też z karą za tłok, żeby nie wszyscy w jeden).
	// Poziom, nad którym jest bezpiecznie nie tylko teraz, ale i za chwilę:
	// przy rosnącej wodzie doliczamy 30 s przypływu, a przed nadchodzącą
	// falą - wodę za falą i połowę grzbietu.
	static float Tsunami_SafeLevel()
	{
		float level = Tsunami_DangerLevel();
		if (Tsunami_FloodOn && Tsunami_FloodPhase == FLOOD_RISING)
			level += TSUNAMI_RISE_RATES[Tsunami_RiseIdx].cmPerSec * 30.0f;
		if (Tsunami_Wave.active && !Tsunami_Wave.converted)
			level = (std::max)(level, Tsunami_Wave.baseY + Tsunami_Wave.rise + Tsunami_Wave.amplitude * 0.5f);
		return level + 100.0f;
	}

	// minY: dodatkowy wymóg wysokości (np. szczyt powodzi - schronienie,
	// które zostanie suche do końca zdarzenia).
	// Czy pływak dopłynie do waypointu i wyjdzie z wody: promień tuż nad
	// lustrem wody od NPC do celu. Jeśli po drodze nic nie ma albo przeszkoda
	// to łagodny brzeg (normalna w górę) lub sam cel - da się. Pionowa ściana
	// daleko od celu = urwisko, przez które nie przepłynie.
	static bool Tsunami_SwimReachable(zCWorld* world, const zVEC3& from, float waterY, zCWaypoint* wp)
	{
		const zVEC3 start(from[0], waterY + 40.0f, from[2]);
		const zVEC3 ray(wp->pos[0] - from[0], 0.0f, wp->pos[2] - from[2]);
		if (ray[0] * ray[0] + ray[2] * ray[2] < 1.0f)
			return true;
		if (!world->TraceRayNearestHit(start, ray, (zCVob*)nullptr, zTRACERAY_VOB_IGNORE | zTRACERAY_STAT_POLY | zTRACERAY_POLY_2SIDED))
			return true;
		const zVEC3& hit = world->traceRayReport.foundIntersection;
		const float dx = hit[0] - wp->pos[0], dz = hit[2] - wp->pos[2];
		if (dx * dx + dz * dz < 400.0f * 400.0f)
			return true;
		return fabsf(world->traceRayReport.foundPolyNormal[1]) > 0.6f;
	}

	static zCWaypoint* Tsunami_FindDryWaypoint(zCWorld* world, const zVEC3& from, float minY = -1.0e9f, oCNpc* npc = nullptr)
	{
		if (!world || !world->wayNet)
			return nullptr;
		const float safe = (std::max)(Tsunami_SafeLevel(), minY);

		// Pływak: pomijamy cele z jego czarnej listy i sprawdzamy, czy dopłynie.
		const std::unordered_set<zCWaypoint*>* blocked = nullptr;
		float swimWaterY = 0.0f;
		const bool swimmer = npc && npc->anictrl && npc->anictrl->waterLevel == 2
			&& Tsunami_WaterHeightAt(from[0], from[2], swimWaterY);
		if (npc)
		{
			auto b = Tsunami_NpcBlockedWp.find(npc);
			if (b != Tsunami_NpcBlockedWp.end())
				blocked = &b->second;
		}
		static std::vector<std::pair<float, zCWaypoint*>> dryList;
		dryList.clear();

		const float maxDist2 = 15000.0f * 15000.0f; // 150 m
		zCWaypoint* bestDry = nullptr;
		float bestDryScore = 0.0f;
		zCWaypoint* bestHigh = nullptr;
		float bestHighScore = 0.0f;

		for (zCListSort<zCWaypoint>* node = world->wayNet->wplist.next; node; node = node->next)
		{
			zCWaypoint* wp = node->data;
			if (!wp || (blocked && blocked->count(wp)))
				continue;

			const zVEC3& p = wp->pos;
			const float dx = p[0] - from[0], dy = p[1] - from[1], dz = p[2] - from[2];
			const float d2 = dx * dx + dy * dy + dz * dz;
			if (d2 > maxDist2)
				continue;

			auto load = Tsunami_WpLoad.find(wp);
			const float crowd = (load != Tsunami_WpLoad.end() ? load->second : 0) * TSUNAMI_WP_CROWD_PENALTY;
			const float jitter = (rand() / (float)RAND_MAX) * TSUNAMI_WP_RANDOM;

			if (p[1] > safe)
			{
				const float score = sqrtf(d2) + crowd + jitter;
				if (swimmer)
					dryList.emplace_back(score, wp);
				if (!bestDry || score < bestDryScore)
				{
					bestDry = wp;
					bestDryScore = score;
				}
			}
			else
			{
				// zalany: im wyżej, tym lepiej
				const float score = -p[1] + crowd + jitter;
				if (!bestHigh || score < bestHighScore)
				{
					bestHigh = wp;
					bestHighScore = score;
				}
			}
		}

		// Pływak: z kilku najlepszych suchych celów pierwszy, do którego dopłynie.
		if (swimmer && !dryList.empty())
		{
			const size_t n = (std::min)(dryList.size(), (size_t)8);
			std::partial_sort(dryList.begin(), dryList.begin() + n, dryList.end(),
				[](const std::pair<float, zCWaypoint*>& a, const std::pair<float, zCWaypoint*>& b) { return a.first < b.first; });
			for (size_t i = 0; i < n; i++)
				if (Tsunami_SwimReachable(world, from, swimWaterY, dryList[i].second))
					return dryList[i].second;
		}

		return bestDry ? bestDry : bestHigh;
	}

	static void Tsunami_AssignTarget(oCNpc* npc, zCWaypoint* wp)
	{
		auto old = Tsunami_NpcTarget.find(npc);
		if (old != Tsunami_NpcTarget.end() && old->second)
		{
			auto load = Tsunami_WpLoad.find(old->second);
			if (load != Tsunami_WpLoad.end() && --load->second <= 0)
				Tsunami_WpLoad.erase(load);
		}
		Tsunami_NpcTarget[npc] = wp;
		Tsunami_WpLoad[wp]++;
	}

	static bool Tsunami_InState(oCNpc* npc, const char* stateName)
	{
		// Uwaga: zSTRING::Search(tekst, n) szuka n-tego wystąpienia - z n = 0
		// nigdy nic nie znajdowało. Zwykłe strstr jest pewniejsze.
		const char* name = npc->state.curState.name.ToChar();
		return npc->state.curState.valid && name && strstr(name, stateName) != nullptr;
	}

	static bool Tsunami_IsFleeing(oCNpc* npc)
	{
		return Tsunami_InState(npc, "ZS_FLEETOWP");
	}

	// NPC rozmawia z bohaterem albo do niego idzie, żeby zagadać.
	// Takiego nie ruszamy: ClearEM / zmiana stanu w środku rozmowy
	// zostawiały otwarte okno dialogu bez rozmówcy i blokowały grę.
	// Zajmiemy się nim, gdy rozmowa się skończy.
	static bool Tsunami_IsTalkingToHero(oCNpc* npc)
	{
		oCInformationManager& im = oCInformationManager::GetInformationManager();
		if (!im.IsDone && im.Npc == npc)
			return true;
		if (player && npc->talkOther == player)
			return true;
		return Tsunami_InState(npc, "ZS_TALK");
	}

	// Przerywa to, co NPC robi. Kto pracuje przy obiekcie (cieśla przy pile,
	// kowal przy kowadle, ktoś na ławce), najpierw od niego odchodzi - jak
	// AI_UseMob(self, "", -1) w skryptach. Bez tego zmiana stanu AI nic nie
	// dawała i dalej piłował / kuł w zalanym mieście.
	static void Tsunami_InterruptNpc(oCNpc* npc)
	{
		npc->ClearEM();
		if (npc->GetInteractMob())
			if (zCEventManager* em = npc->GetEM(0))
				em->OnMessage(new oCMsgManipulate(oCMsgManipulate::EV_USEMOB, zSTRING(""), -1), npc);
	}

	// Ucieczka (stan ZS_FLEETOWP) do podanego waypointu.
	static void Tsunami_SendToWaypoint(oCNpc* npc, zCWaypoint* wp)
	{
		Tsunami_AssignTarget(npc, wp);
		npc->wpname = wp->name;   // pole "wp" ze skryptów - cel stanu ZS_FLEETOWP
		Tsunami_InterruptNpc(npc); // przerwij bieżące akcje (rozmowa, praca, animacje)
		npc->state.StartAIState(zSTRING("ZS_FLEETOWP"), TRUE, 0, 0.0f, FALSE);
		Tsunami_NpcOrdersFrame++;
	}

	static void Tsunami_OrderFlee(oCNpc* npc, zCWorld* world)
	{
		zCWaypoint* wp = Tsunami_FindDryWaypoint(world, npc->GetPositionWorld(), -1.0e9f, npc);
		if (wp)
			Tsunami_SendToWaypoint(npc, wp);
	}

	// Najbliższy waypoint (dowolny) albo losowy w pierścieniu minDist..maxDist.
	static zCWaypoint* Tsunami_PickWaypoint(zCWorld* world, const zVEC3& from, float minDist, float maxDist)
	{
		if (!world || !world->wayNet)
			return nullptr;
		zCWaypoint* nearest = nullptr;
		float nearestD2 = 0.0f;
		zCWaypoint* chosen = nullptr;
		int seen = 0;
		for (zCListSort<zCWaypoint>* node = world->wayNet->wplist.next; node; node = node->next)
		{
			zCWaypoint* wp = node->data;
			if (!wp)
				continue;
			const float dx = wp->pos[0] - from[0], dy = wp->pos[1] - from[1], dz = wp->pos[2] - from[2];
			const float d2 = dx * dx + dy * dy + dz * dz;
			if (!nearest || d2 < nearestD2)
			{
				nearest = wp;
				nearestD2 = d2;
			}
			if (d2 >= minDist * minDist && d2 <= maxDist * maxDist && rand() % (++seen) == 0)
				chosen = wp; // losowanie "reservoir": każdy pasujący ma równą szansę
		}
		return maxDist > 0.0f ? (chosen ? chosen : nearest) : nearest;
	}

	// Okrzyk z głosów Gothica (SVM), jak AI_OutputSVM_Overlay w skryptach:
	// NPC mówi go "w tle", nie przerywając ruchu. Np. "$ALARM", "$HELP".
	static void Tsunami_Say(oCNpc* npc, const char* svm)
	{
		zCEventManager* em = npc->GetEM(0);
		if (!em)
			return;
		oCMsgConversation* msg = new oCMsgConversation(oCMsgConversation::EV_OUTPUTSVM_OVERLAY, zSTRING(svm));
		msg->target = player ? static_cast<zCVob*>(player) : static_cast<zCVob*>(npc);
		em->OnMessage(msg, npc);
	}

	// Animacja jak AI_PlayAni w skryptach (np. "T_POINT").
	static void Tsunami_PlayAni(oCNpc* npc, const char* ani)
	{
		zCEventManager* em = npc->GetEM(0);
		if (em)
			em->OnMessage(new oCMsgConversation(oCMsgConversation::EV_PLAYANI_NOOVERLAY, zSTRING(ani)), npc);
	}

	static void Tsunami_TurnTo(oCNpc* npc, const zVEC3& pos)
	{
		zCEventManager* em = npc->GetEM(0);
		if (em)
			em->OnMessage(new oCMsgMovement(oCMsgMovement::EV_TURNTOPOS, pos), npc);
	}

	// ------------------------------------------------------------------
	// Tsunami, krok 6: panika przed nadchodzącą falą.
	// Każdy człowiek dostaje losowy próg 100-250 m: gdy czoło fali się
	// zbliży, "widzi" ją i reaguje (raz na falę):
	//   50% UCIECZKA  - rozsądnie, na najbliższe wyżej położone miejsce;
	//   25% PANIKA    - biega na oślep od punktu do punktu i krzyczy;
	//   15% MODLITWA  - klęka i modli się do Innosa;
	//   10% OSŁUPIENIE - staje, odwraca się do fali, pokazuje ją palcem.
	// Strażnicy (milicja, paladyni) najpierw krzyczą "Alarm!", potem uciekają.
	// Gdy woda dojdzie do kogokolwiek, i tak ucieka (krok 4).
	// ------------------------------------------------------------------
	enum TsunamiReaction { REACT_FLEE, REACT_PANIC, REACT_PRAY, REACT_FREEZE, REACT_ALARM, REACT_COUNT };
	static const char* TSUNAMI_REACTION_NAMES[REACT_COUNT] = { "ucieka", "panika", "modli", "oslupial", "alarm" };
	struct TsunamiPanic
	{
		float threshold = 0.0f; // przy jakiej odległości czoła NPC "widzi" falę
		bool  triggered = false;
		int   reaction  = REACT_FLEE;
		DWORD nextAct   = 0;    // kiedy kolejny krok reakcji
	};
	static std::unordered_map<oCNpc*, TsunamiPanic> Tsunami_Panic;
	static int Tsunami_ReactionCount[REACT_COUNT] = {};

	static const int GUILD_PAL = 1, GUILD_MIL = 2; // gildie strażników w G2

	static float Tsunami_Rand01() { return rand() / (float)RAND_MAX; }

	// Nowa fala = nowe losowanie reakcji.
	static void Tsunami_ResetPanic()
	{
		Tsunami_Panic.clear();
		for (int& c : Tsunami_ReactionCount)
			c = 0;
	}

	// Punkt na czole fali naprzeciw NPC (tam patrzy i pokazuje).
	static zVEC3 Tsunami_WaveFrontPointFor(const zVEC3& pos, float u)
	{
		return zVEC3(pos[0] - Tsunami_Wave.dirX * u, pos[1] + 500.0f, pos[2] - Tsunami_Wave.dirZ * u);
	}

	static void Tsunami_StartReaction(oCNpc* npc, TsunamiPanic& info, zCWorld* world, const zVEC3& pos, float u, DWORD now)
	{
		const zVEC3 front = Tsunami_WaveFrontPointFor(pos, u);
		Tsunami_ReactionCount[info.reaction]++;

		switch (info.reaction)
		{
		case REACT_FLEE:
			Tsunami_OrderFlee(npc, world);
			if (Tsunami_Rand01() < 0.6f)
				Tsunami_Say(npc, Tsunami_Rand01() < 0.7f ? "$RUNAWAY" : "$HELP"); // "Cholera! Trzeba uciekać!" / "Pomocy!" 
			break;

		case REACT_PANIC:
			if (zCWaypoint* wp = Tsunami_PickWaypoint(world, pos, 1500.0f, 6000.0f))
				Tsunami_SendToWaypoint(npc, wp);
			Tsunami_Say(npc, Tsunami_Rand01() < 0.5f ? "$HELP" : "$GUARDS"); // "Pomocy!" / "STRAŻ!"
			info.nextAct = now + 3000 + rand() % 4000;
			break;

		case REACT_PRAY:
			// Stan modlitwy ze skryptów; cel "wp" = najbliższy punkt, żeby nie szedł daleko.
			if (zCWaypoint* wp = Tsunami_PickWaypoint(world, pos, 0.0f, 0.0f))
				npc->wpname = wp->name;
			Tsunami_InterruptNpc(npc);
			npc->state.StartAIState(zSTRING("ZS_PRAY_INNOS"), TRUE, 0, 0.0f, FALSE);
			// Modli się w ciszy. (Kwestie OOH01-03 to okrzyki kibiców bójki
			// - "Oddaj cios!", "Paruj!" - nie pasują do tsunami.)
			break;

		case REACT_FREEZE:
		case REACT_ALARM:
			// "Ucieczka" do najbliższego punktu = zostaje na miejscu, bez
			// codziennych zajęć; potem odwraca się do fali i reaguje.
			if (zCWaypoint* wp = Tsunami_PickWaypoint(world, pos, 0.0f, 0.0f))
				Tsunami_SendToWaypoint(npc, wp);
			Tsunami_TurnTo(npc, front);
			if (info.reaction == REACT_ALARM)
			{
				Tsunami_PlayAni(npc, "T_ALARM");
				Tsunami_Say(npc, "$ALARM");
				info.nextAct = now + 3500; // potem ucieka
			}
			else
			{
				Tsunami_PlayAni(npc, Tsunami_Rand01() < 0.6f ? "T_POINT" : "T_WATCHFIGHT_OHNO");
				if (Tsunami_Rand01() < 0.6f)
					Tsunami_Say(npc, "$WHATWASTHAT"); // "Co TO było!?" 
				info.nextAct = now + 4000 + rand() % 3000;
			}
			break;
		}
	}

	// Kolejne kroki reakcji (co kilka sekund).
	static void Tsunami_ContinueReaction(oCNpc* npc, TsunamiPanic& info, zCWorld* world, const zVEC3& pos, float u, DWORD now)
	{
		if (!info.nextAct || now < info.nextAct)
			return;

		switch (info.reaction)
		{
		case REACT_PANIC:
			if (zCWaypoint* wp = Tsunami_PickWaypoint(world, pos, 1500.0f, 6000.0f))
				Tsunami_SendToWaypoint(npc, wp);
			if (Tsunami_Rand01() < 0.6f)
			{
				static const char* screams[] = { "$AARGH_1", "$AARGH_2", "$AARGH_3", "$HELP", "$GUARDS" };
				Tsunami_Say(npc, screams[rand() % 5]);
			}
			info.nextAct = now + 3000 + rand() % 4000;
			break;

		case REACT_ALARM:
			info.reaction = REACT_FLEE;
			info.nextAct = 0;
			Tsunami_OrderFlee(npc, world);
			break;

		case REACT_FREEZE:
			Tsunami_TurnTo(npc, Tsunami_WaveFrontPointFor(pos, u));
			Tsunami_PlayAni(npc, Tsunami_Rand01() < 0.5f ? "T_POINT" : "T_WATCHFIGHT_OHNO");
			info.nextAct = now + 4000 + rand() % 3000;
			break;
		}
	}

	static void Tsunami_UpdatePanic(oCWorld* world, DWORD now)
	{
		// Panika tylko, gdy fala nadciąga. Potem rządzi woda (krok 4).
		if (!Tsunami_Wave.active || Tsunami_Wave.converted)
			return;

		const float front = Tsunami_WaveFront();
		for (zCListSort<oCNpc>* node = world->voblist_npcs->next; node; node = node->next)
		{
			oCNpc* npc = node->data;
			if (!npc || npc == player || !npc->homeWorld || npc->IsDead() || !npc->IsHuman())
				continue;
			if (!npc->anictrl || !npc->anictrl->world || npc->anictrl->waterLevel == 2)
				continue;
			if (Tsunami_IsTalkingToHero(npc))
				continue;

			const zVEC3 pos = npc->GetPositionWorld();
			const float dx = pos[0] - Tsunami_Wave.originX, dz = pos[2] - Tsunami_Wave.originZ;
			const float u = dx * Tsunami_Wave.dirX + dz * Tsunami_Wave.dirZ - front; // > 0: fala jeszcze przed nim
			if (u <= 0.0f)
				continue;

			auto it = Tsunami_Panic.find(npc);
			if (it == Tsunami_Panic.end())
			{
				TsunamiPanic info;
				info.threshold = 10000.0f + Tsunami_Rand01() * 15000.0f; // 100-250 m
				const int guild = npc->guild;
				if ((guild == GUILD_MIL || guild == GUILD_PAL) && Tsunami_Rand01() < 0.7f)
					info.reaction = REACT_ALARM;
				else
				{
					const float r = Tsunami_Rand01();
					info.reaction = r < 0.50f ? REACT_FLEE : r < 0.75f ? REACT_PANIC : r < 0.90f ? REACT_PRAY : REACT_FREEZE;
				}
				it = Tsunami_Panic.emplace(npc, info).first;
			}

			TsunamiPanic& info = it->second;
			if (!info.triggered)
			{
				if (u > info.threshold || Tsunami_NpcOrdersFrame >= 6)
					continue;
				info.triggered = true;
				Tsunami_NpcLastOrder[npc] = now;
				Tsunami_StartReaction(npc, info, world, pos, u, now);
			}
			else
				Tsunami_ContinueReaction(npc, info, world, pos, u, now);
		}
	}

	// Po opadnięciu wody: NPC wracają do swojej rutyny dnia.
	static void Tsunami_ReleaseNpcs()
	{
		Tsunami_WpLoad.clear();
		Tsunami_NpcTarget.clear();
		Tsunami_NpcProgress.clear();
		Tsunami_NpcBlockedWp.clear();
		Tsunami_Panic.clear();
		Tsunami_InWorldPrev.clear();
		Tsunami_InWorldNow.clear();
		Tsunami_InWorldTracked = false;
		Tsunami_Newcomers.clear();

		if (Tsunami_NpcLastOrder.empty() || !ogame)
		{
			Tsunami_NpcLastOrder.clear();
			return;
		}

		oCWorld* world = ogame->GetGameWorld();
		if (world && world->voblist_npcs)
		{
			// Iterujemy po liście NPC świata (a nie po naszej mapie), żeby nie
			// dotykać wskaźników NPC, którzy w międzyczasie zniknęli.
			for (zCListSort<oCNpc>* node = world->voblist_npcs->next; node; node = node->next)
			{
				oCNpc* npc = node->data;
				if (!npc || !Tsunami_NpcLastOrder.count(npc) || npc->IsDead())
					continue;
				// Poza światem albo w rozmowie: zajmiemy się nim, gdy wróci / skończy.
				if (!npc->homeWorld || Tsunami_IsTalkingToHero(npc))
				{
					Tsunami_PendingRelease.insert(npc);
					continue;
				}
				if (Tsunami_IsFleeing(npc) || Tsunami_InState(npc, "ZS_PRAY_INNOS"))
				{
					npc->ClearEM();
					npc->state.ClearAIState();
				}
			}
		}
		Tsunami_NpcLastOrder.clear();
	}

	// Po opadnięciu wody fali silnik czasem nie wraca z trybu "brodzenie"
	// (ANI_ACTION_WATERWALK) do zwykłego chodu: bohater i NPC stoją na suchym
	// dachu, a chodzą jak w wodzie. Jeśli ktoś jest na suchym gruncie
	// (waterLevel 0, stopy na podłodze), a dalej ma tryb wodny dłużej niż
	// 0,75 s, przywracamy mu jego zwykły tryb chodu.
	static std::unordered_map<oCNpc*, float> Tsunami_StuckWater;
	static int Tsunami_WalkFixes = 0;

	static void Tsunami_FixStuckWalkModes()
	{
		if (!ogame || !ztimer)
			return;
		oCWorld* world = ogame->GetGameWorld();
		if (!world || !world->voblist_npcs)
			return;
		const float dt = ztimer->frameTimeFloatSecs;

		for (zCListSort<oCNpc>* node = world->voblist_npcs->next; node; node = node->next)
		{
			oCNpc* npc = node->GetData();
			oCAniCtrl_Human* ai = npc ? npc->anictrl : nullptr;
			if (!ai)
				continue;

			const bool waterMode = ai->actionMode >= ANI_ACTION_WATERWALK && ai->actionMode <= ANI_ACTION_DIVE;
			if (!waterMode || ai->waterLevel != 0 || ai->aboveFloor > 50.0f || npc->IsDead())
			{
				if (!Tsunami_StuckWater.empty())
					Tsunami_StuckWater.erase(npc);
				continue;
			}

			float& t = Tsunami_StuckWater[npc];
			t += dt;
			if (t < 0.75f)
				continue;

			const int mode = (ai->nextwalkmode >= ANI_WALKMODE_RUN && ai->nextwalkmode <= ANI_WALKMODE_SNEAK)
				? ai->nextwalkmode : ANI_WALKMODE_RUN;
			ai->SetWalkMode(mode);
			ai->SearchStandAni(TRUE);
			Tsunami_WalkFixes++;
			t = -2.0f; // jeśli nie pomogło, następna próba za ~3 s
		}
	}

	// ------------------------------------------------------------------
	// NPC poza zasięgiem bohatera.
	// Gothic trzyma w świecie tylko NPC w promieniu 45 m od kamery
	// (oCSpawnManager: wstawia bliżej niż 45 m, zdejmuje dalej niż 50 m).
	// Reszta "nie żyje": fala ich nie widzi, a gdy bohater wraca, silnik
	// wstawia ich na miejsce z planu dnia - kowal znów kuje w zalanym mieście.
	//  1) Na czas zdarzenia zasięg rośnie do 150 m.
	//  2) Kto jest w świecie, a fala już przeszła przez jego miejsce (albo
	//     trwa powódź po fali), "wie" o tsunami: ucieka do schronienia, które
	//     zostanie suche do końca powodzi. Jeśli właśnie został wstawiony do
	//     świata, a schronienie jest w zasięgu - pojawia się od razu tam
	//     (uciekł, zanim przyszliśmy).
	//  3) Kogo zdjęto ze świata w trakcie ucieczki, po opadnięciu wody
	//     wraca do zajęć, gdy znowu się pojawi.
	// ------------------------------------------------------------------
	static const float TSUNAMI_EVENT_INSERT_RANGE = 15000.0f; // 150 m
	static const float TSUNAMI_EVENT_REMOVE_RANGE = 16000.0f; // 160 m
	static const DWORD TSUNAMI_BEAM_WINDOW_MS     = 2000;     // teleport tylko tuż po wstawieniu do świata
	static bool  Tsunami_RangesRaised    = false;
	static float Tsunami_OrigInsertRange = 4500.0f;
	static float Tsunami_OrigRemoveRange = 5000.0f;

	static int Tsunami_LateAware = 0; // ilu "spóźnionych" dostało ucieczkę (debug)
	static int Tsunami_Beamed    = 0; // ilu z nich pojawiło się od razu w schronieniu (debug)

	static void Tsunami_SetEventSpawnRange(bool on)
	{
		if (on == Tsunami_RangesRaised)
			return;
		if (on)
		{
			Tsunami_OrigInsertRange = oCSpawnManager::GetInsertRange();
			Tsunami_OrigRemoveRange = oCSpawnManager::GetRemoveRange();
			oCSpawnManager::SetInsertRange((std::max)(Tsunami_OrigInsertRange, TSUNAMI_EVENT_INSERT_RANGE));
			oCSpawnManager::SetRemoveRange((std::max)(Tsunami_OrigRemoveRange, TSUNAMI_EVENT_REMOVE_RANGE));
		}
		else
		{
			oCSpawnManager::SetInsertRange(Tsunami_OrigInsertRange);
			oCSpawnManager::SetRemoveRange(Tsunami_OrigRemoveRange);
		}
		Tsunami_RangesRaised = on;
	}

	// Czy w tym miejscu już "wiadomo" o tsunami: czoło fali przeszło
	// albo trwa powódź przyniesiona przez falę.
	static bool Tsunami_KnowsAboutWave(const zVEC3& pos)
	{
		if (Tsunami_FloodOn && Tsunami_FloodFromWave)
			return true;
		if (!Tsunami_Wave.active || Tsunami_Wave.converted)
			return false;
		const float dx = pos[0] - Tsunami_Wave.originX, dz = pos[2] - Tsunami_Wave.originZ;
		return dx * Tsunami_Wave.dirX + dz * Tsunami_Wave.dirZ <= Tsunami_WaveFront();
	}

	// Schronienie ma być suche do końca zdarzenia: ponad szczytem powodzi.
	static const float TSUNAMI_REFUGE_Y = TSUNAMI_TIDE_PEAK_Y + 100.0f;

	static void Tsunami_LateReaction(oCNpc* npc, oCWorld* world, bool canBeam)
	{
		zCWaypoint* wp = nullptr;
		auto old = Tsunami_NpcTarget.find(npc);
		if (old != Tsunami_NpcTarget.end() && old->second && old->second->pos[1] > TSUNAMI_REFUGE_Y)
			wp = old->second; // to samo schronienie co przed zniknięciem
		if (!wp)
			wp = Tsunami_FindDryWaypoint(world, npc->GetPositionWorld(), TSUNAMI_REFUGE_Y);
		if (!wp)
			return;
		Tsunami_LateAware++;

		// Teleport tylko do suchego miejsca i tylko w zasięgu wstawiania -
		// dalej silnik od razu zdjąłby go ze świata i wstawił z powrotem
		// na miejsce z planu dnia (pętla).
		if (canBeam && player && wp->pos[1] > Tsunami_SafeLevel())
		{
			const zVEC3 hero = player->GetPositionWorld();
			const float dx = wp->pos[0] - hero[0], dz = wp->pos[2] - hero[2];
			const float limit = oCSpawnManager::GetInsertRange() - 1000.0f;
			if (dx * dx + dz * dz < limit * limit && npc->BeamTo(wp->name))
				Tsunami_Beamed++;
		}
		Tsunami_SendToWaypoint(npc, wp);
	}

	// Po zdarzeniu: kto uciekał w chwili zdjęcia ze świata, po powrocie
	// do świata wraca do planu dnia.
	static void Tsunami_ProcessPendingRelease()
	{
		if (Tsunami_PendingRelease.empty() || !ogame)
			return;
		oCWorld* world = ogame->GetGameWorld();
		if (!world || !world->voblist_npcs)
			return;
		for (zCListSort<oCNpc>* node = world->voblist_npcs->next; node; node = node->next)
		{
			oCNpc* npc = node->data;
			if (!npc || !npc->homeWorld)
				continue;
			auto it = Tsunami_PendingRelease.find(npc);
			if (it == Tsunami_PendingRelease.end() || Tsunami_IsTalkingToHero(npc))
				continue;
			if (!npc->IsDead() && (Tsunami_IsFleeing(npc) || Tsunami_InState(npc, "ZS_PRAY_INNOS")))
			{
				npc->ClearEM();
				npc->state.ClearAIState();
			}
			Tsunami_PendingRelease.erase(it);
		}
	}

	static void Tsunami_UpdateNpcs()
	{
		Tsunami_NpcFleeing = 0;
		Tsunami_NpcOrdersFrame = 0;

		if (!Tsunami_AnyWater() || !ogame)
		{
			Tsunami_SetEventSpawnRange(false);
			Tsunami_ReleaseNpcs();
			Tsunami_ProcessPendingRelease();
			return;
		}
		Tsunami_SetEventSpawnRange(true);

		oCWorld* world = ogame->GetGameWorld();
		if (!world || !world->voblist_npcs)
			return;

		const DWORD now = GetTickCount();
		Tsunami_UpdatePanic(world, now);

		const bool rising = Tsunami_FloodOn && Tsunami_FloodPhase == FLOOD_RISING;
		const float danger = Tsunami_DangerLevel();

		for (zCListSort<oCNpc>* node = world->voblist_npcs->next; node; node = node->next)
		{
			oCNpc* npc = node->data;
			if (!npc || npc == player)
				continue;

			// NPC daleko od bohatera są zdejmowani ze świata (homeWorld == nullptr),
			// ale zostają na liście - nie ruszamy ich.
			if (!npc->homeWorld)
				continue;

			// Właśnie wstawiony do świata (silnik postawił go na miejscu z planu
			// dnia i zaczął plan od nowa): zapominamy jego dawną reakcję.
			Tsunami_InWorldNow.insert(npc);
			if (Tsunami_InWorldTracked && !Tsunami_InWorldPrev.count(npc))
			{
				Tsunami_Panic.erase(npc);
				if (Tsunami_KnowsAboutWave(npc->GetPositionWorld()))
					Tsunami_Newcomers[npc] = now;
			}

			if (npc->IsDead())
				continue;
			oCAniCtrl_Human* ai = npc->anictrl;
			if (!ai || !ai->world)
				continue;
			if (Tsunami_IsTalkingToHero(npc))
				continue;

			// Fala już tu była, a ten NPC jeszcze nie reagował (był poza
			// światem albo pominięty) - ucieka do schronienia.
			auto newcomer = Tsunami_Newcomers.find(npc);
			const bool isNewcomer = newcomer != Tsunami_Newcomers.end();
			if (npc->IsHuman() && (isNewcomer || !Tsunami_NpcLastOrder.count(npc)) && Tsunami_KnowsAboutWave(npc->GetPositionWorld()))
			{
				if (ai->feetY >= TSUNAMI_REFUGE_Y)
				{
					// stoi wyżej niż sięgnie woda - może dalej robić swoje
					if (isNewcomer)
						Tsunami_Newcomers.erase(newcomer);
				}
				else if (Tsunami_NpcOrdersFrame < 6)
				{
					const bool canBeam = isNewcomer && now - newcomer->second < TSUNAMI_BEAM_WINDOW_MS;
					if (isNewcomer)
						Tsunami_Newcomers.erase(newcomer);
					Tsunami_NpcLastOrder[npc] = now;
					Tsunami_LateReaction(npc, world, canBeam);
					continue;
				}
			}

			const bool fleeing = Tsunami_IsFleeing(npc);
			if (fleeing)
				Tsunami_NpcFleeing++;

			// Kto potrzebuje (nowego) celu ucieczki:
			//  - ktoś w głębokiej wodzie - także "uciekający", który doszedł
			//    do punktu, a woda go zalała (wcześniej stał tam w miejscu);
			//  - przy rosnącej wodzie: ktoś, komu woda podchodzi pod nogi
			//    (kowal przy kowadle też ma uciekać, zanim się zanurzy);
			//  - uciekający, którego cel właśnie zalało.
			bool needsOrder = ai->waterLevel == 2;
			if (!needsOrder && rising && ai->feetY < danger + 150.0f)
				needsOrder = true;
			if (!needsOrder && fleeing)
			{
				auto target = Tsunami_NpcTarget.find(npc);
				if (target != Tsunami_NpcTarget.end() && target->second && target->second->pos[1] < danger + 50.0f)
					needsOrder = true;
			}
			if (!needsOrder)
				continue;

			// Pływak w ucieczce: sprawdzamy postęp co 4 s. Kto płynie, zachowuje
			// cel (wcześniej co 5 s dostawał nowy rozkaz i potrafił się miotać
			// między dwoma punktami); kto stoi w miejscu, dostaje inny cel.
			bool stuck = false;
			if (fleeing && ai->waterLevel == 2)
			{
				const zVEC3 p = npc->GetPositionWorld();
				auto pr = Tsunami_NpcProgress.find(npc);
				if (pr == Tsunami_NpcProgress.end())
					Tsunami_NpcProgress[npc] = { p, now };
				else if (now - pr->second.time >= 4000)
				{
					const float mx = p[0] - pr->second.pos[0], mz = p[2] - pr->second.pos[2];
					if (mx * mx + mz * mz < 100.0f * 100.0f)
					{
						stuck = true;
						auto t = Tsunami_NpcTarget.find(npc);
						if (t != Tsunami_NpcTarget.end() && t->second)
							Tsunami_NpcBlockedWp[npc].insert(t->second);
						Tsunami_NpcUnstuck++;
						Tsunami_LogEvent("NPC utknal w wodzie: %s X=%.0f Y=%.0f Z=%.0f, cel %s (Y=%.0f) na czarnej liscie (%d), faza=%s",
							npc->GetName(0).ToChar(), p[0], p[1], p[2],
							t != Tsunami_NpcTarget.end() && t->second ? t->second->name.ToChar() : "-",
							t != Tsunami_NpcTarget.end() && t->second ? t->second->pos[1] : 0.0f,
							(int)Tsunami_NpcBlockedWp[npc].size(), Tsunami_FloodPhaseName());
					}
					pr->second = { p, now };
				}
				if (stuck && !rising && Tsunami_NpcBlockedWp[npc].size() >= 4)
				{
					// Woda opada, a do żadnego brzegu nie dopłynie: zostaje na
					// wodzie i czeka, aż opadnie (zamiast wbijać się w skały).
					npc->ClearEM();
					npc->state.ClearAIState();
					Tsunami_NpcLastOrder[npc] = now;
					Tsunami_NpcProgress.erase(npc);
					continue;
				}
				if (!stuck)
				{
					auto t = Tsunami_NpcTarget.find(npc);
					if (t != Tsunami_NpcTarget.end() && t->second && t->second->pos[1] >= danger + 50.0f)
						continue; // płynie do celu, który jest wciąż suchy
				}
			}

			// Najwyżej kilka rozkazów na klatkę - gdy woda zaleje całe miasto
			// naraz, reszta NPC dostanie swoje w kolejnych klatkach.
			if (Tsunami_NpcOrdersFrame >= 6)
				continue;

			auto it = Tsunami_NpcLastOrder.find(npc);
			const DWORD cooldown = fleeing ? 5000 : TSUNAMI_NPC_RETHINK_MS;
			if (!stuck && it != Tsunami_NpcLastOrder.end() && now - it->second < cooldown)
				continue;
			Tsunami_NpcLastOrder[npc] = now;

			Tsunami_OrderFlee(npc, world);
		}

		Tsunami_InWorldPrev.swap(Tsunami_InWorldNow);
		Tsunami_InWorldNow.clear();
		Tsunami_InWorldTracked = true;
	}

	// ------------------------------------------------------------------
	// Dziennik diagnostyczny (prawy Ctrl + Scroll Lock wł./wył., domyślnie włączony).
	// Plik Tsunami_debug.log obok Gothic2.exe (katalog System), czyszczony
	// przy każdym starcie gry. Dwa rodzaje wierszy:
	//   [czas] EVENT ...        - zdarzenia (fala, wypalanie, solver, fazy,
	//                             Scroll Lock, kody renderera, wąż, wczytanie,
	//                             przestawienie siatki),
	//   S,...                   - próbka co 0,2 s, gdy coś się dzieje
	//                             (kolumny opisuje wiersz H na początku).
	// Wysokości Y w cm (świat), odległości próbek w m wzdłuż fali
	// (ujemne = w stronę morza). Puste pole = brak wartości (sucho, poza siatką).
	// Limit 50 MB: potem dziennik milknie (jeden wpis LIMIT).
	// ------------------------------------------------------------------
	static bool   Tsunami_LogOn = true;
	static FILE*  Tsunami_LogFile = nullptr;
	static bool   Tsunami_LogOpenTried = false;
	static size_t Tsunami_LogBytes = 0;
	static bool   Tsunami_LogFull = false;
	static std::chrono::steady_clock::time_point Tsunami_LogT0;
	static DWORD  Tsunami_LogLastSample = 0, Tsunami_LogLastFlush = 0;
	static char   Tsunami_LogPath[MAX_PATH] = "";
	static const size_t TSUNAMI_LOG_MAX = 50u * 1024u * 1024u;
	static const float  TSUNAMI_LOG_PROBES[8] = { -400.0f, -300.0f, -200.0f, -100.0f, -50.0f, 0.0f, 50.0f, 100.0f };

	static float Tsunami_LogTime()
	{
		return std::chrono::duration<float>(std::chrono::steady_clock::now() - Tsunami_LogT0).count();
	}

	static void Tsunami_LogWrite(const char* text, bool flush)
	{
		if (!Tsunami_LogFile || Tsunami_LogFull)
			return;
		const size_t len = strlen(text);
		if (Tsunami_LogBytes + len > TSUNAMI_LOG_MAX)
		{
			fputs("LIMIT: 50 MB, dziennik zatrzymany\n", Tsunami_LogFile);
			fflush(Tsunami_LogFile);
			Tsunami_LogFull = true;
			return;
		}
		fwrite(text, 1, len, Tsunami_LogFile);
		Tsunami_LogBytes += len;
		if (flush)
		{
			fflush(Tsunami_LogFile);
			Tsunami_LogLastFlush = GetTickCount();
		}
	}

	static bool Tsunami_LogOpen()
	{
		if (Tsunami_LogFile)
			return true;
		if (Tsunami_LogOpenTried)
			return false;
		Tsunami_LogOpenTried = true;
		char exe[MAX_PATH] = "";
		GetModuleFileNameA(NULL, exe, MAX_PATH);
		char* slash = strrchr(exe, '\\');
		if (slash)
			slash[1] = 0;
		else
			exe[0] = 0;
		snprintf(Tsunami_LogPath, sizeof(Tsunami_LogPath), "%sTsunami_debug.log", exe);
		Tsunami_LogFile = fopen(Tsunami_LogPath, "w"); // "w" = czyści przy każdym starcie gry
		if (!Tsunami_LogFile)
			return false;
		Tsunami_LogT0 = std::chrono::steady_clock::now();
		char head[2048];
		snprintf(head, sizeof(head),
			"# Gniew Adanosa - dziennik symulacji wody (prawy Ctrl + Scroll Lock = wl/wyl). Wysokosci Y w cm, czas w s od startu gry.\n"
			"# Sondy p<odl>: punkty wzdluz kierunku fali przez bohatera, odl w m (ujemne = w strone morza);\n"
			"#   _s = lustro z symulacji, _d = glebokosc z symulacji, _a = woda ze wzoru (fala/powodz). Puste = sucho / brak.\n"
			"H,t,faza,powodz,floodY,naturalY,simStan,simTryb,fala,falaT,czoloDoBohatera_m,heroX,heroY,heroZ,heroWaterLevel,heroChod,heroAkcja,heroHP,"
			"heroFeetY,heroFizyka,hero_a,hero_s,hero_d,hero_vx,hero_vz,hero_wnetrze,hero_wSiatce,hero_dnoKomorki,hero_podlogaPodDachem,hero_doBrzeguSiatki_m");
		Tsunami_LogWrite(head, false);
		char col[64];
		for (float off : TSUNAMI_LOG_PROBES)
		{
			snprintf(col, sizeof(col), ",p%+.0f_s,p%+.0f_d,p%+.0f_a", off, off, off);
			Tsunami_LogWrite(col, false);
		}
		Tsunami_LogWrite(",pas_cel,pas_lustro,morzeFala_komorki,morzeFala_celMax,morzeFala_lustroMax,morzeFala_blad,"
			"maxLustro,maxGlebokosc,maxGlebLad,mokre,objetosc_m3,solver_ms,kroki,stracone_s,gra_ms,"
			"renderKomorki,renderWnetrza,dachy,gdxKod,gdxRysuje,gdxSety,"
			"waz,wazTryb,wazX,wazY,wazZ,wazNurkuje,wazUgryzienia,wazOstatnieObrazenia,wazPrzerwa,burza,mgla\n", true);
		return true;
	}

	static void Tsunami_LogEvent(const char* fmt, ...)
	{
		if (!Tsunami_LogOn || !Tsunami_LogOpen())
			return;
		char msg[768];
		va_list args;
		va_start(args, fmt);
		vsnprintf(msg, sizeof(msg), fmt, args);
		va_end(args);
		char line[800];
		snprintf(line, sizeof(line), "[%9.3f] EVENT %s\n", Tsunami_LogTime(), msg);
		Tsunami_LogWrite(line, true);
	}

	static const char* Tsunami_LogStateName(int s)
	{
		switch (s)
		{
		case SIM_BAKING:   return "wypalanie";
		case SIM_RUNNING:  return "symulacja";
		case SIM_ANALYTIC: return "wzor";
		default:           return "wyl";
		}
	}

	// Dopisuje do bufora pole CSV: liczba albo puste.
	static void Tsunami_LogField(char*& p, char* end, bool has, float v, int decimals = 0)
	{
		if (p >= end - 2)
			return;
		const int n = has ? snprintf(p, end - p, ",%.*f", decimals, v) : snprintf(p, end - p, ",");
		if (n > 0)
			p += (std::min)(n, (int)(end - p - 1));
	}

	// Śledzi zmiany stanu (zdarzenia) i co 0,2 s zapisuje próbkę.
	static void Tsunami_UpdateLog()
	{
		if (!Tsunami_LogOn)
			return;

		// --- zdarzenia: porównanie z poprzednią klatką ---
		static bool     prevWave = false, prevConverted = false, prevFlood = false, prevSimMode = true, prevSerpent = false;
		static int      prevPhase = -1, prevSimState = SIM_OFF, prevSerpMode = -1, prevBites = 0;
		static unsigned prevCode = 0xFFFFFFFFu;
		static bool     prevGdxActive = false, prevRendered = false;
		static bool     first = true;
		const TsunamiSim& S = Tsunami_Sim;
		const TsunamiGdxWater& g = Tsunami_GdxWater;
		const TsunamiSerpent& sp = Tsunami_Serpent;
		const zVEC3 hero = player ? player->GetPositionWorld() : zVEC3(0.0f, 0.0f, 0.0f);

		if (first)
		{
			first = false;
			Tsunami_LogEvent("START dziennika: plik %s, naturalny poziom morza %.0f%s, tryb wody %s",
				Tsunami_LogPath, Tsunami_NaturalLevel(), Tsunami_SeaLevelKnown ? "" : " (nieznany)",
				Tsunami_SimMode ? "symulacja" : "wzor");
		}

		if (Tsunami_Wave.active != prevWave)
		{
			if (Tsunami_Wave.active)
				Tsunami_LogEvent("FALA start: poczatek X=%.0f Z=%.0f, kierunek (%.3f, %.3f), morze Y=%.0f, R=%.0f A=%.0f, predkosc %.0f cm/s, bohater X=%.0f Y=%.0f Z=%.0f",
					Tsunami_Wave.originX, Tsunami_Wave.originZ, Tsunami_Wave.dirX, Tsunami_Wave.dirZ, Tsunami_Wave.baseY,
					Tsunami_Wave.rise, Tsunami_Wave.amplitude, Tsunami_WaveSpeed(), hero[0], hero[1], hero[2]);
			else
				Tsunami_LogEvent("FALA koniec (t=%.1f s)", Tsunami_Wave.time);
			prevWave = Tsunami_Wave.active;
			prevConverted = false;
		}
		if (Tsunami_Wave.active && Tsunami_Wave.converted != prevConverted)
		{
			prevConverted = Tsunami_Wave.converted;
			if (prevConverted)
				Tsunami_LogEvent("FALA przeszla w powodz (t=%.1f s, floodY=%.0f)", Tsunami_Wave.time, Tsunami_FloodY);
		}
		if (Tsunami_FloodOn != prevFlood || (Tsunami_FloodOn && (int)Tsunami_FloodPhase != prevPhase))
		{
			if (Tsunami_FloodOn)
				Tsunami_LogEvent("POWODZ faza=%s floodY=%.0f", Tsunami_FloodPhaseName(), Tsunami_FloodY);
			else
				Tsunami_LogEvent("POWODZ wylaczona");
			prevFlood = Tsunami_FloodOn;
			prevPhase = Tsunami_FloodOn ? (int)Tsunami_FloodPhase : -1;
		}
		if (Tsunami_SimMode != prevSimMode)
		{
			Tsunami_LogEvent("ScrollLock: tryb wody = %s", Tsunami_SimMode ? "symulacja" : "wzor");
			prevSimMode = Tsunami_SimMode;
		}
		if (S.state != prevSimState)
		{
			if (S.state == SIM_BAKING)
				Tsunami_LogEvent("WYPALANIE start: siatka %dx%d po %.0f cm, rog X=%.0f Z=%.0f, kierunek morza (%.3f, %.3f), %d wielokatow%s",
					S.nx, S.nz, S.cell, S.originX, S.originZ, S.seaDirX, S.seaDirZ, S.bakeTotal, S.bakeCached ? ", z pamieci" : "");
			else if (prevSimState == SIM_BAKING)
				Tsunami_LogEvent("WYPALANIE koniec: %.2f s (CPU %.0f ms, %d trojkatow%s), promienie %d/%d zgodne (%.1f us), dachy %d, morze z fala %d komorek, dno podniesione w %d",
					S.bakeSecs, S.bakeCpuMs, S.bakeTris, S.bakeCached ? ", z pamieci" : "", S.rayMatched, S.rayChecked, S.rayUs,
					S.roofCells, S.seaCells, S.clampedCells);
			if (S.state == SIM_RUNNING)
				Tsunami_LogEvent("SYMULACJA start (komorek wymuszanych %d, w tym morze %d)", (int)Tsunami_Swe.forceIdx.size(), S.seaCells);
			else if (prevSimState == SIM_RUNNING)
				Tsunami_LogEvent("SYMULACJA stop -> %s", Tsunami_LogStateName(S.state));
			if (S.state == SIM_ANALYTIC)
				Tsunami_LogEvent("WODA ZE WZORU dla renderera");
			if (S.state == SIM_OFF)
				Tsunami_LogEvent("SIATKA zwolniona");
			prevSimState = S.state;
		}
		if (g.lastCode != prevCode || g.active != prevGdxActive || g.isRendered != prevRendered)
		{
			Tsunami_LogEvent("GD3D11 woda: kod %d, aktywna %d, rysuje %d, zrodlo %s, setow %d (API set %s, clear %s)",
				g.lastCode == 0xFFFFFFFFu ? -1 : (int)g.lastCode, (int)g.active, (int)g.isRendered, g.active ? g.source : "-", g.sets,
				g.set ? "jest" : "brak", g.clear ? "jest" : "brak");
			prevCode = g.lastCode;
			prevGdxActive = g.active;
			prevRendered = g.isRendered;
		}
		const bool serpent = sp.vob != nullptr;
		if (serpent != prevSerpent)
		{
			if (serpent)
				Tsunami_LogEvent("WAZ pojawil sie: X=%.0f Y=%.0f Z=%.0f (%s), bohater X=%.0f Z=%.0f",
					sp.x, sp.y, sp.z, sp.manual ? "klawisz K" : "sam", hero[0], hero[2]);
			else
				Tsunami_LogEvent("WAZ zniknal (ugryzien %d)", sp.bites);
			prevSerpent = serpent;
		}
		if (serpent && sp.mode != prevSerpMode)
		{
			static const char* const modes[3] = { "krazy", "poluje", "odplywa" };
			Tsunami_LogEvent("WAZ tryb: %s (X=%.0f Y=%.0f Z=%.0f)", sp.mode >= 0 && sp.mode < 3 ? modes[sp.mode] : "?", sp.x, sp.y, sp.z);
		}
		prevSerpMode = serpent ? sp.mode : -1;
		if (sp.bites != prevBites)
		{
			if (sp.bites > prevBites)
				Tsunami_LogEvent("WAZ ugryzl: obrazenia %d, ugryzien %d, HP bohatera %d",
					sp.lastDamage, sp.bites, player ? player->GetAttribute(NPC_ATR_HITPOINTS) : -1);
			prevBites = sp.bites;
		}

		// --- próbka co 0,2 s, gdy coś się dzieje ---
		const DWORD now = GetTickCount();
		const bool busy = Tsunami_AnyWater() || S.state != SIM_OFF || serpent;
		if (busy && player && now - Tsunami_LogLastSample >= 200 && Tsunami_LogOpen())
		{
			Tsunami_LogLastSample = now;
			char buf[4096];
			char* p = buf;
			char* end = buf + sizeof(buf);
			oCAniCtrl_Human* ai = player->anictrl;

			// kierunek sond: ruch fali, a bez fali - od morza
			float dirX = 0.0f, dirZ = 0.0f;
			if (Tsunami_Wave.active)
			{
				dirX = Tsunami_Wave.dirX;
				dirZ = Tsunami_Wave.dirZ;
			}
			else if (S.seaDirX != 0.0f || S.seaDirZ != 0.0f)
			{
				dirX = -S.seaDirX;
				dirZ = -S.seaDirZ;
			}
			float toHero = 0.0f;
			if (Tsunami_Wave.active)
			{
				const float dx = hero[0] - Tsunami_Wave.originX, dz = hero[2] - Tsunami_Wave.originZ;
				toHero = (dx * Tsunami_Wave.dirX + dz * Tsunami_Wave.dirZ - Tsunami_WaveFront()) / 100.0f;
			}

			p += snprintf(p, end - p, "S,%.2f,%s,%d,%.0f,%.0f,%s,%d,%d,%.2f,%.1f,%.0f,%.0f,%.0f,%d,%d,%d,%d",
				Tsunami_LogTime(), Tsunami_FloodOn ? Tsunami_FloodPhaseName() : "-", (int)Tsunami_FloodOn, Tsunami_FloodY,
				Tsunami_NaturalLevel(), Tsunami_LogStateName(S.state), (int)Tsunami_SimMode,
				Tsunami_Wave.active ? (Tsunami_Wave.converted ? 2 : 1) : 0, Tsunami_Wave.time, toHero,
				hero[0], hero[1], hero[2], ai ? ai->waterLevel : -1, ai ? ai->walkmode : -1, ai ? ai->actionMode : -1,
				player->GetAttribute(NPC_ATR_HITPOINTS));

			const TsunamiSweOutput* o = Tsunami_SimOutput();
			auto cellAt = [&](float x, float z) -> int
			{
				float fx, fz;
				if (!o || !Tsunami_SimGridPos(x, z, fx, fz))
					return -1;
				return (int)(fz + 0.5f) * Tsunami_Swe.nx + (int)(fx + 0.5f);
			};
			auto probe = [&](float x, float z)
			{
				float a = 0.0f, s = 0.0f;
				const bool hasA = Tsunami_AnalyticWaterHeightAt(x, z, a);
				const bool hasS = Tsunami_SimSurfaceAt(x, z, false, 0.0f, s) == 1;
				const int c = cellAt(x, z);
				Tsunami_LogField(p, end, hasS, s);
				Tsunami_LogField(p, end, c >= 0, c >= 0 ? o->depth[c] : 0.0f);
				Tsunami_LogField(p, end, hasA, a);
			};

			// bohater: stopy, woda dla fizyki (to, co dostaje kolizja), wzór,
			// symulacja (lustro, głębokość), prędkość, woda "w budynku"
			{
				Tsunami_LogField(p, end, ai != nullptr, ai ? ai->feetY : 0.0f);
				float phys = 0.0f;
				const bool hasPhys = Tsunami_WaterHeightAtPos(ai ? zVEC3(hero[0], ai->feetY, hero[2]) : hero, phys);
				Tsunami_LogField(p, end, hasPhys, phys);
				float a = 0.0f, s = 0.0f, vx = 0.0f, vz = 0.0f;
				const bool hasA = Tsunami_AnalyticWaterHeightAt(hero[0], hero[2], a);
				const bool hasS = Tsunami_SimSurfaceAt(hero[0], hero[2], false, 0.0f, s) == 1;
				const int c = cellAt(hero[0], hero[2]);
				const bool hasV = Tsunami_SimVelocityAt(hero[0], hero[2], vx, vz);
				Tsunami_LogField(p, end, hasA, a);
				Tsunami_LogField(p, end, hasS, s);
				Tsunami_LogField(p, end, c >= 0, c >= 0 ? o->depth[c] : 0.0f);
				Tsunami_LogField(p, end, hasV, vx);
				Tsunami_LogField(p, end, hasV, vz);
				const bool hasIn = c >= 0 && o->interior[c] > -1.0e8f;
				Tsunami_LogField(p, end, hasIn, hasIn ? o->interior[c] : 0.0f);
				// siatka: czy bohater w niej jest, dno komórki, podłoga pod dachem, zapas do brzegu
				float fx = 0.0f, fz = 0.0f;
				const bool grid = Tsunami_Swe.nx > 0 && Tsunami_SimGridPos(hero[0], hero[2], fx, fz);
				Tsunami_LogField(p, end, true, grid ? 1.0f : 0.0f);
				const int gc = grid ? (int)(fz + 0.5f) * Tsunami_Swe.nx + (int)(fx + 0.5f) : -1;
				Tsunami_LogField(p, end, gc >= 0 && Tsunami_Swe.bed.size() > (size_t)gc, gc >= 0 && Tsunami_Swe.bed.size() > (size_t)gc ? Tsunami_Swe.bed[gc] : 0.0f);
				const bool hasFl = gc >= 0 && Tsunami_Swe.floorLow.size() > (size_t)gc && Tsunami_Swe.floorLow[gc] > -1.0e8f;
				Tsunami_LogField(p, end, hasFl, hasFl ? Tsunami_Swe.floorLow[gc] : 0.0f);
				Tsunami_LogField(p, end, grid, grid ? (std::min)((std::min)(fx, (float)(Tsunami_Swe.nx - 1) - fx), (std::min)(fz, (float)(Tsunami_Swe.nz - 1) - fz)) * Tsunami_Swe.cell / 100.0f : 0.0f);
			}
			for (float off : TSUNAMI_LOG_PROBES)
			{
				if (dirX == 0.0f && dirZ == 0.0f)
				{
					p += snprintf(p, end - p, ",,,");
					continue;
				}
				probe(hero[0] + dirX * off * 100.0f, hero[2] + dirZ * off * 100.0f);
			}

			// wymuszanie i statystyki solvera
			Tsunami_LogField(p, end, o != nullptr, o ? o->forceBandTarget : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? o->forceBandSurf : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? (float)o->forceWaveCells : 0.0f);
			Tsunami_LogField(p, end, o && o->forceWaveCells, o ? o->forceWaveTargetMax : 0.0f);
			Tsunami_LogField(p, end, o && o->forceWaveCells, o ? o->forceWaveSurfMax : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? o->forceWaveErr : 0.0f, 1);
			Tsunami_LogField(p, end, o && o->wetCells, o ? o->maxSurface : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? o->maxDepth : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? o->maxDepthLand : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? (float)o->wetCells : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? o->volume : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? o->jobMs : 0.0f, 2);
			Tsunami_LogField(p, end, o != nullptr, o ? (float)o->steps : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? o->lostTime : 0.0f, 2);
			Tsunami_LogField(p, end, true, S.mainMs, 2);
			Tsunami_LogField(p, end, o != nullptr, o ? (float)o->renderCells : 0.0f);
			Tsunami_LogField(p, end, o != nullptr, o ? (float)o->interiorCells : 0.0f);
			Tsunami_LogField(p, end, true, (float)S.roofCells);
			Tsunami_LogField(p, end, g.lastCode != 0xFFFFFFFFu, (float)g.lastCode);
			Tsunami_LogField(p, end, true, (float)g.isRendered);
			Tsunami_LogField(p, end, true, (float)g.sets);

			// wąż
			if (p < end - 64)
				p += snprintf(p, end - p, ",\"%s\"", Tsunami_SerpentState());
			Tsunami_LogField(p, end, serpent, (float)sp.mode);
			Tsunami_LogField(p, end, serpent, sp.x);
			Tsunami_LogField(p, end, serpent, sp.y);
			Tsunami_LogField(p, end, serpent, sp.z);
			Tsunami_LogField(p, end, serpent, (float)sp.diving);
			Tsunami_LogField(p, end, true, (float)sp.bites);
			Tsunami_LogField(p, end, true, (float)sp.lastDamage);
			Tsunami_LogField(p, end, true, sp.attackCooldown, 1);
			Tsunami_LogField(p, end, true, Tsunami_Storm, 2);
			Tsunami_LogField(p, end, true, Tsunami_Fog, 2);
			if (p < end - 2)
			{
				*p++ = '\n';
				*p = 0;
			}
			else
			{
				end[-2] = '\n';
				end[-1] = 0;
			}
			Tsunami_LogWrite(buf, false);
		}

		// zapis na dysk co sekundę (zdarzenia od razu)
		if (Tsunami_LogFile && now - Tsunami_LogLastFlush >= 1000)
		{
			fflush(Tsunami_LogFile);
			Tsunami_LogLastFlush = now;
		}
	}

	static void Tsunami_HandleKeys()
	{
		if (!zinput)
			return;

		// T - start/stop zdarzenia w wybranym trybie.
		if (zinput->KeyToggled(KEY_T))
			Tsunami_EventRequest = true;

		// Scroll Lock - Woda 2.0: symulacja płytkiej wody / dawna woda ze
		// wzoru (działa też w trakcie zdarzenia). Dawniej F8, ale F8 w trybie
		// Marvina leczy bohatera - gracz przełączał wodę, nie wiedząc o tym.
		// Scroll Lock nie ma przypisania w sterowaniu Gothica ani w trybie
		// Marvina (ten używa F1-F8 i liter), a my mamy T, K, F9-F11, PgUp/PgDn
		// i numeryczne +/-.
		// Prawy Ctrl + Scroll Lock - dziennik diagnostyczny wł./wył.
		if (zinput->KeyToggled(KEY_SCROLL))
		{
			if (zinput->KeyPressed(KEY_RCONTROL))
			{
				if (Tsunami_LogOn)
					Tsunami_LogEvent("PCtrl+ScrollLock: dziennik WYLACZONY");
				Tsunami_LogOn = !Tsunami_LogOn;
				if (Tsunami_LogOn)
					Tsunami_LogEvent("PCtrl+ScrollLock: dziennik wlaczony");
			}
			else
				Tsunami_SimMode = !Tsunami_SimMode;
		}

		// F11 - tryb: tsunami / przypływ (zmiana tylko, gdy nic nie trwa).
		if (zinput->KeyToggled(KEY_F11) && !Tsunami_EventRunning())
			Tsunami_Mode = Tsunami_Mode == MODE_TSUNAMI ? MODE_TIDE : MODE_TSUNAMI;

		// Numeryczne +/- : tempo przypływu.
		if (zinput->KeyToggled(KEY_NUMPADPLUS) && Tsunami_RiseIdx + 1 < TSUNAMI_RISE_RATE_COUNT)
			Tsunami_RiseIdx++;
		if (zinput->KeyToggled(KEY_NUMPADMINUS) && Tsunami_RiseIdx > 0)
			Tsunami_RiseIdx--;

		// F10 - ręczna powódź do testów (3 m nad stopami, stoi do wyłączenia).
		if (zinput->KeyToggled(KEY_F10))
		{
			if (Tsunami_FloodOn)
			{
				Tsunami_FloodOn = false;
				Tsunami_ResetUnderwaterFX();
			}
			else if (player && player->anictrl)
				Tsunami_StartManualFlood(player->anictrl->feetY + 300.0f);
		}

		if (Tsunami_FloodOn)
		{
			if (zinput->KeyToggled(KEY_PGUP))
				Tsunami_FloodY += 50.0f;
			if (zinput->KeyToggled(KEY_PGDN))
				Tsunami_FloodY -= 50.0f;
		}
	}

	static void Tsunami_DrawDebug()
	{
		if (!player || !screen)
			return;

		oCAniCtrl_Human* ai = player->anictrl;
		if (!ai)
			return;

		// waterLevel: 0 = sucho, 1 = woda do kolan (brodzenie), 2 = pływanie/nurkowanie
		char line1[256];
		snprintf(line1, sizeof(line1),
			"Gniew Adanosa (Tsunami Mod) | waterLevel=%d  feetY=%.0f  headY=%.0f  aboveFloor=%.0f  akcja=%d chod=%d  naprawy chodu=%d",
			ai->waterLevel, ai->feetY, ai->headY, ai->aboveFloor, ai->actionMode, ai->walkmode, Tsunami_WalkFixes);

		char line2[256];
		snprintf(line2, sizeof(line2),
			"progi: kolana=%.0f  klatka=%.0f  | pozycja X=%.0f Y=%.0f Z=%.0f  | F9 = ukryj",
			ai->config.zMV_WATER_DEPTH_KNEE, ai->config.zMV_WATER_DEPTH_CHEST,
			ai->centerPos[0], ai->centerPos[1], ai->centerPos[2]);

		char line3[256];
		zCCollObjectCharacter* coll = static_cast<zCCollObjectCharacter*>(player->m_poCollisionObject);
		if (coll)
		{
			const auto& st = coll->m_oSpatialState;
			snprintf(line3, sizeof(line3),
				"kolizja: podloga=%.0f  woda=%.0f (%s)  sufit=%.0f",
				st.m_fFloorY, st.m_fWaterY, st.m_poWaterPoly ? "jest" : "brak", st.m_fCeilingY);
		}
		else
			snprintf(line3, sizeof(line3), "kolizja: brak obiektu kolizji");

		char line4[256];
		snprintf(line4, sizeof(line4),
			"POWODZ: %s  poziom=%.0f  | F10 wl/wyl, PgUp/PgDn +-50  | hook/klatke=%d  NPC ucieka=%d (rozkazy=%d)  wielokat wody mapy: %s",
			Tsunami_FloodOn ? "WLACZONA" : "wylaczona", Tsunami_FloodY,
			Tsunami_HookCallsShown, Tsunami_NpcFleeing, Tsunami_NpcOrdersFrame, Tsunami_FindAnyWaterPoly() ? "OK" : "nie znaleziono");

		screen->Print(100, 200, zSTRING(line1));
		screen->Print(100, 400, zSTRING(line2));
		screen->Print(100, 600, zSTRING(line3));
		screen->Print(100, 800, zSTRING(line4));

		char line5[256];
		if (Tsunami_Wave.active)
		{
			const zVEC3 hero = player->GetPositionWorld();
			const float dx = hero[0] - Tsunami_Wave.originX, dz = hero[2] - Tsunami_Wave.originZ;
			const float toHero = (dx * Tsunami_Wave.dirX + dz * Tsunami_Wave.dirZ - Tsunami_WaveFront()) / 100.0f;
			float waterY = 0.0f;
			const bool wet = Tsunami_WaveHeightAt(hero[0], hero[2], waterY);
			snprintf(line5, sizeof(line5),
				"FALA: %.0f s  od %s  predkosc=%.0f m/s (%.0f km/h)  czolo %s %.0f m  woda tutaj=%s%.0f  opadanie=%.0f  | T = stop",
				Tsunami_Wave.time, Tsunami_SeaDirFound ? "morza" : "kamery (brak morza)",
				Tsunami_WaveSpeed() / 100.0f, Tsunami_WaveSpeed() * 0.036f,
				toHero > 0 ? "przed toba" : "za toba", fabsf(toHero),
				wet ? "" : "(brak) ", wet ? waterY : 0.0f, Tsunami_WaveSink());
		}
		else
		{
			// Kierunki w stopniach (0 = oś Z świata, zgodnie z ruchem wskazówek zegara):
			// kamera i wyliczony kierunek morza. Patrząc na morze powinny być zbliżone.
			// Kierunek morza liczymy co 2 s (przegląd wszystkich wielokątów mapy).
			static DWORD seaDirTick = 0;
			static bool  seaOk = false;
			static float seaDeg = 0.0f;
			const DWORD now = GetTickCount();
			if (now - seaDirTick > 2000 && ogame)
			{
				seaDirTick = now;
				float sx, sz;
				Tsunami_FindAnyWaterPoly();
				seaOk = Tsunami_FindSeaDirection(ogame->GetGameWorld(), player->GetPositionWorld(), sx, sz);
				if (seaOk)
					seaDeg = atan2f(sx, sz) * 57.29578f;
			}
			float camDeg = 0.0f;
			if (zCAICamera::current && zCAICamera::current->camVob)
			{
				const zVEC3 at = zCAICamera::current->camVob->GetAtVectorWorld();
				camDeg = atan2f(at[0], at[2]) * 57.29578f;
			}
			if (seaOk)
				snprintf(line5, sizeof(line5), "FALA: brak  | kierunek kamery=%.0f  kierunek morza=%.0f (stad przyjdzie fala)", camDeg, seaDeg);
			else
				snprintf(line5, sizeof(line5), "FALA: brak  | kierunek kamery=%.0f  morza nie widac w promieniu 1,5 km - fala z kierunku kamery", camDeg);
		}
		screen->Print(100, 1000, zSTRING(line5));

		char line6[256];
		snprintf(line6, sizeof(line6),
			"TRYB (F11) = %s  | T = %s  | przyplyw (num +/-) = %s  | faza=%s  morze=%.0f%s  | burza=%.2f mgla=%.2f%s",
			Tsunami_Mode == MODE_TSUNAMI ? "TSUNAMI + przyplyw do 5000" : "PRZYPLYW do 5000",
			Tsunami_EventRunning() ? "stop" : "start",
			TSUNAMI_RISE_RATES[Tsunami_RiseIdx].label,
			Tsunami_FloodPhaseName(), Tsunami_SeaLevel, Tsunami_SeaLevelKnown ? "" : "?",
			Tsunami_Storm, Tsunami_Fog, Tsunami_GdxReady() ? "" : " (bez GD3D11)");
		screen->Print(100, 1200, zSTRING(line6));

		char line7[400];
		snprintf(line7, sizeof(line7),
			"PANIKA: %s=%d  %s=%d  %s=%d  %s=%d  %s=%d  | spawn %.0f m  spoznieni=%d (teleport %d)  czeka na powrot=%d  | plywa %d/%d  | waz (K): %s",
			TSUNAMI_REACTION_NAMES[0], Tsunami_ReactionCount[0], TSUNAMI_REACTION_NAMES[1], Tsunami_ReactionCount[1],
			TSUNAMI_REACTION_NAMES[2], Tsunami_ReactionCount[2], TSUNAMI_REACTION_NAMES[3], Tsunami_ReactionCount[3],
			TSUNAMI_REACTION_NAMES[4], Tsunami_ReactionCount[4],
			oCSpawnManager::GetInsertRange() / 100.0f, Tsunami_LateAware, Tsunami_Beamed, (int)Tsunami_PendingRelease.size(),
			Tsunami_FloatingNow, (int)Tsunami_Floaters.size(), Tsunami_SerpentState());
		screen->Print(100, 1400, zSTRING(line7));

		char line8[512];
		const TsunamiSim& S = Tsunami_Sim;
		const char* simMode = Tsunami_SimMode ? "SYMULACJA" : "wzor (stara woda)";
		if (S.state == SIM_BAKING)
			snprintf(line8, sizeof(line8),
				"WODA 2.0 (ScrollLock): %s | wypalanie %d%% (%d/%d wielokatow, CPU %.0f ms)  siatka %dx%d po %.0f m",
				simMode, S.bakeTotal > 0 ? (int)(100.0 * S.bakeNext / S.bakeTotal) : 100, S.bakeNext, S.bakeTotal,
				S.bakeCpuMs, S.nx, S.nz, S.cell / 100.0f);
		else if (const TsunamiSweOutput* o = Tsunami_SimOutput())
			snprintf(line8, sizeof(line8),
				"WODA 2.0 (ScrollLock): %s | solver %.2f ms, %d krok (watek)  gra %.2f ms | max glebokosc %.1f m (na ladzie %.1f m)  mokre %d  w budynkach %d | fala nad morzem: cel %.1f m, woda %.1f m (%d komorek)  kafle %d/%d%s | dziennik (PCtrl+ScrollLock) %s",
				simMode, o->jobMs, o->steps, S.mainMs, o->maxDepth / 100.0f, o->maxDepthLand / 100.0f, o->wetCells, o->interiorCells,
				o->forceWaveCells ? (o->forceWaveTargetMax - Tsunami_NaturalLevel()) / 100.0f : 0.0f,
				o->forceWaveCells ? (o->forceWaveSurfMax - Tsunami_NaturalLevel()) / 100.0f : 0.0f, o->forceWaveCells,
				Tsunami_TilesShown, (int)Tsunami_Tiles.size(),
				o->lostTime > 0.05f ? " | NIE NADAZA" : "", Tsunami_LogOn ? "wl" : "wyl");
		else if (S.state == SIM_ANALYTIC)
			snprintf(line8, sizeof(line8), "WODA 2.0 (ScrollLock): %s | woda ze wzoru dla renderera: siatka %dx%d po %.0f m, budowa %.2f ms  gra %.2f ms",
				simMode, Tsunami_AfW, Tsunami_AfH, S.cell * TSUNAMI_AF_DS / 100.0f, Tsunami_GdxWater.buildMs, S.mainMs);
		else
			snprintf(line8, sizeof(line8), "WODA 2.0 (ScrollLock): %s | czeka na zdarzenie (T / F10)", simMode);
		screen->Print(100, 1600, zSTRING(line8));

		// Wypalanie siatki: czas, koszt i zgodność z promieniami (ostatnie wypalanie).
		if (S.state != SIM_OFF || S.rayChecked)
		{
			char line9[400];
			snprintf(line9, sizeof(line9),
				"  siatka %dx%d po %.0f m, rog X=%.0f Z=%.0f | wypalanie %.1f s (CPU %.0f ms, %d trojkatow%s) | promien w dol %.1f us/szt., zgodnosc %d/%d | dachy %d, morze %d, dno podniesione %d",
				S.nx, S.nz, S.cell / 100.0f, S.originX, S.originZ, S.bakeSecs, S.bakeCpuMs, S.bakeTris,
				S.bakeCached ? ", z pamieci" : "", S.rayUs, S.rayMatched, S.rayChecked, S.roofCells, S.seaCells, S.clampedCells);
			screen->Print(100, 1800, zSTRING(line9));
		}

		// Renderer GD3D11: czy rysuje dynamiczną wodę i co mu ostatnio wysłaliśmy.
		{
			const TsunamiGdxWater& g = Tsunami_GdxWater;
			char line10[256];
			char code[16];
			if (g.lastCode == 0xFFFFFFFFu)
				snprintf(code, sizeof(code), "-");
			else
				snprintf(code, sizeof(code), "%u", (unsigned)g.lastCode);
			snprintf(line10, sizeof(line10),
				"  GD3D11 woda dynamiczna: API %s | rysuje: %s | ostatni kod %s | wyslane: %s (%d razy, Set %.2f ms) | nasze vob-y wody: %s",
				!g.tried ? "?" : (g.set && g.clear) ? "jest" : "brak (stary GD3D11)",
				g.isRendered ? "TAK" : "NIE", code, g.active ? g.source : "nic", g.sets, g.setMs,
				Tsunami_HideOldWater() ? (Tsunami_GdxWaterDrawn() ? "ukryte" : "kafle") : "stare (fala/tafla)");
			screen->Print(100, 2000, zSTRING(line10));
		}
	}

	void Game_Loop()
	{
		Tsunami_HookCallsShown = Tsunami_HookCalls;
		Tsunami_HookCalls = 0;

		if (zinput && zinput->KeyToggled(KEY_F9))
			Tsunami_ShowDebug = !Tsunami_ShowDebug;

		Tsunami_HandleKeys();

		if (Tsunami_ShowDebug)
			Tsunami_DrawDebug();
	}

	void Game_PostLoop()
	{

	}

	void Game_MenuLoop()
	{

	}

	void Game_SaveBegin()
	{
		// W zapisie przedmioty mają stać na swoich miejscach (powodzi zapis nie pamięta).
		Tsunami_ParkFloaters();
		Tsunami_StormSaveBegin();

	}

	void Game_SaveEnd()
	{

	}

	// Przed wczytaniem gry / zmianą świata: wyłącz powódź, zdejmij taflę
	// ze starego świata i zapomnij wielokąty wody (nowy świat = nowe dane).
	void LoadBegin()
	{
		Tsunami_LogEvent("WCZYTANIE / zmiana swiata: zdarzenie, symulacja i waz zatrzymane");
		Tsunami_FloodOn = false;
		Tsunami_FloodPhase = FLOOD_MANUAL;
		Tsunami_EventRequest = false;
		Tsunami_StopWave();
		Tsunami_NpcLastOrder.clear(); // wskaźniki NPC i waypointów ze starego świata
		Tsunami_StuckWater.clear();
		Tsunami_NpcProgress.clear();
		Tsunami_NpcBlockedWp.clear();
		Tsunami_NpcTarget.clear();
		Tsunami_WpLoad.clear();
		Tsunami_Panic.clear();
		Tsunami_InWorldPrev.clear();
		Tsunami_InWorldNow.clear();
		Tsunami_InWorldTracked = false;
		Tsunami_Newcomers.clear();
		Tsunami_PendingRelease.clear();
		Tsunami_Floaters.clear(); // obiekty starego świata - nie ruszamy ich
		Tsunami_FloaterGround.clear();
		Tsunami_FloatersScanned = false;
		Tsunami_StormRelease(false); // niebo przyjdzie z zapisu; ustawienia GD3D11 przywracamy
		Tsunami_SerpentRemove(true);
		Tsunami_FloodFromWave = false;
		Tsunami_SetEventSpawnRange(false);
		Tsunami_SimStop(); // czeka na wątek symulacji, zdejmuje kafle ze starego świata
		Tsunami_SimCache = TsunamiSimCache();
		Tsunami_DestroySurface();
		Tsunami_PolyWorld = nullptr;
		Tsunami_WaterPoly = nullptr;
		Tsunami_SeaMaterial = nullptr;
	}

	void LoadEnd()
	{

	}

	void Game_LoadBegin_NewGame()
	{
		LoadBegin();
	}

	void Game_LoadEnd_NewGame()
	{
		LoadEnd();
	}

	void Game_LoadBegin_SaveGame()
	{
		LoadBegin();
	}

	void Game_LoadEnd_SaveGame()
	{
		LoadEnd();
	}

	void Game_LoadBegin_ChangeLevel()
	{
		LoadBegin();
	}

	void Game_LoadEnd_ChangeLevel()
	{
		LoadEnd();
	}

	void Game_LoadBegin_TriggerChangeLevel()
	{

	}

	void Game_LoadEnd_TriggerChangeLevel()
	{

	}

	void Game_Pause()
	{

	}

	void Game_Unpause()
	{

	}

	void Game_DefineExternals()
	{

	}

	void Game_ApplySettings()
	{

	}

	/*void __fastcall WinMain_EntryPoint(Union::Registers& reg);
	auto Partial_WinMain = Union::CreatePartialHook(reinterpret_cast<void*>(zSwitch(0x004F3E18, 0x00506816, 0x005000F8, 0x00502D7B)), &WinMain_EntryPoint);
	void __fastcall WinMain_EntryPoint(Union::Registers& reg)
	{
		Game_EntryPoint();
	}*/

	/*void __fastcall oCGame_Init(oCGame* self, void* vtable);
	auto Hook_oCGame_Init = Union::CreateHook(SIGNATURE_OF(&oCGame::Init), &oCGame_Init, Union::HookType::Hook_Detours);
	void __fastcall oCGame_Init(oCGame* self, void* vtable)
	{
		Hook_oCGame_Init(self, vtable);
		Game_Init();
	}*/

	/*void __fastcall CGameManager_Done(CGameManager* self, void* vtable);
	auto Hook_CGameManager_Done = Union::CreateHook(SIGNATURE_OF(&CGameManager::Done), &CGameManager_Done, Union::HookType::Hook_Detours);
	void __fastcall CGameManager_Done(CGameManager* self, void* vtable)
	{
		Game_Exit();
		Hook_CGameManager_Done(self, vtable);
	}*/

	void __fastcall oCGame_Render(oCGame* self, void* vtable);
	auto Hook_oCGame_Render = Union::CreateHook(SIGNATURE_OF(&oCGame::Render), &oCGame_Render, Union::HookType::Hook_Detours);
	void __fastcall oCGame_Render(oCGame* self, void* vtable)
	{
		Game_PreLoop();
		Hook_oCGame_Render(self, vtable);
		Game_PostLoop();
	}

	void __fastcall oCGame_MainWorld_Render(Union::Registers& reg);
	auto Partial_zCWorld_Render = Union::CreatePartialHook(reinterpret_cast<void*>(zSwitch(0x0063DC76, 0x0066498B, 0x0066BA76, 0x006C87EB)), &oCGame_MainWorld_Render);
	void __fastcall oCGame_MainWorld_Render(Union::Registers& reg)
	{
		Game_Loop();
	}

	/*void __fastcall zCMenu_Render(zCMenu* self, void* vtable);
	auto Hook_zCMenu_Render = Union::CreateHook(SIGNATURE_OF(&zCMenu::Render), &zCMenu_Render, Union::HookType::Hook_Detours);
	void __fastcall zCMenu_Render(zCMenu* self, void* vtable)
	{
		Hook_zCMenu_Render(self, vtable);
		Game_MenuLoop();
	}*/

	/*void __fastcall oCGame_WriteSaveGame(oCGame* self, void* vtable, int slot, zBOOL saveGlobals);
	auto Hook_oCGame_WriteSaveGame = Union::CreateHook(SIGNATURE_OF(&oCGame::WriteSavegame), &oCGame_WriteSaveGame, Union::HookType::Hook_Detours);
	void __fastcall oCGame_WriteSaveGame(oCGame* self, void* vtable, int slot, zBOOL saveGlobals)
	{
		Game_SaveBegin();
		Hook_oCGame_WriteSaveGame(self, vtable, slot, saveGlobals);
		Game_SaveEnd();
	}*/

	void __fastcall oCGame_LoadGame(oCGame* self, void* vtable, int slot, const zSTRING& levelPath);
	auto Hook_oCGame_LoadGame = Union::CreateHook(SIGNATURE_OF(&oCGame::LoadGame), &oCGame_LoadGame, Union::HookType::Hook_Detours);
	void __fastcall oCGame_LoadGame(oCGame* self, void* vtable, int slot, const zSTRING& levelPath)
	{
		Game_LoadBegin_NewGame();
		Hook_oCGame_LoadGame(self, vtable, slot, levelPath);
		Game_LoadEnd_NewGame();
	}

	void __fastcall oCGame_LoadSaveGame(oCGame* self, void* vtable, int slot, zBOOL loadGlobals);
	auto Hook_oCGame_LoadSaveGame = Union::CreateHook(SIGNATURE_OF(&oCGame::LoadSavegame), &oCGame_LoadSaveGame, Union::HookType::Hook_Detours);
	void __fastcall oCGame_LoadSaveGame(oCGame* self, void* vtable, int slot, zBOOL loadGlobals)
	{
		Game_LoadBegin_SaveGame();
		Hook_oCGame_LoadSaveGame(self, vtable, slot, loadGlobals);
		Game_LoadEnd_SaveGame();
	}

	void __fastcall oCGame_ChangeLevel(oCGame* self, void* vtable, const zSTRING& levelpath, const zSTRING& startpoint);
	auto Hook_oCGame_ChangeLevel = Union::CreateHook(SIGNATURE_OF(&oCGame::ChangeLevel), &oCGame_ChangeLevel, Union::HookType::Hook_Detours);
	void __fastcall oCGame_ChangeLevel(oCGame* self, void* vtable, const zSTRING& levelpath, const zSTRING& startpoint)
	{
		Game_LoadBegin_ChangeLevel();
		Hook_oCGame_ChangeLevel(self, vtable, levelpath, startpoint);
		Game_LoadEnd_ChangeLevel();
	}

	/*void __fastcall oCGame_TriggerChangeLevel(oCGame* self, void* vtable, const zSTRING& levelpath, const zSTRING& startpoint);
	auto Hook_oCGame_TriggerChangeLevel = Union::CreateHook(SIGNATURE_OF(&oCGame::TriggerChangeLevel), &oCGame_TriggerChangeLevel, Union::HookType::Hook_Detours);
	void __fastcall oCGame_TriggerChangeLevel(oCGame* self, void* vtable, const zSTRING& levelpath, const zSTRING& startpoint)
	{
		Game_LoadBegin_TriggerChangeLevel();
		Hook_oCGame_TriggerChangeLevel(self, vtable, levelpath, startpoint);
		Game_LoadEnd_TriggerChangeLevel();
	}*/

/*#if ENGINE <= Engine_G1A
	void __fastcall oCGame_Pause(oCGame* self, void* vtable);
#else
	void __fastcall oCGame_Pause(oCGame* self, void* vtable, zBOOL sessionPaused);
#endif
	auto Hook_oCGame_Pause = Union::CreateHook(SIGNATURE_OF(&oCGame::Pause), &oCGame_Pause, Union::HookType::Hook_Detours);
#if ENGINE <= Engine_G1A
	void __fastcall oCGame_Pause(oCGame* self, void* vtable)
#else
	void __fastcall oCGame_Pause(oCGame* self, void* vtable, zBOOL sessionPaused)
#endif
	{
#if ENGINE <= Engine_G1A
		Hook_oCGame_Pause(self, vtable);
#else
		Hook_oCGame_Pause(self, vtable, sessionPaused);
#endif
		Game_Pause();
	}*/

	/*void __fastcall oCGame_Unpause(oCGame* self, void* vtable);
	auto Hook_oCGame_Unpause = Union::CreateHook(SIGNATURE_OF(&oCGame::Unpause), &oCGame_Unpause, Union::HookType::Hook_Detours);
	void __fastcall oCGame_Unpause(oCGame* self, void* vtable)
	{
		Hook_oCGame_Unpause(self, vtable);
		Game_Unpause();
	}*/

	/*void __fastcall oCGame_DefineExternals_Ulfi(oCGame* self, void* vtable, zCParser* parser);
	auto Hook_oCGame_DefineExternals_Ulfi = Union::CreateHook(SIGNATURE_OF(&oCGame::DefineExternals_Ulfi), &oCGame_DefineExternals_Ulfi, Union::HookType::Hook_Detours);
	void __fastcall oCGame_DefineExternals_Ulfi(oCGame* self, void* vtable, zCParser* parser)
	{
		Hook_oCGame_DefineExternals_Ulfi(self, vtable, parser);
		Game_DefineExternals();
	}*/

	/*void __fastcall CGameManager_ApplySomeSettings(CGameManager* self, void* vtable);
	auto Hook_CGameManager_ApplySomeSettings = Union::CreateHook(SIGNATURE_OF(&CGameManager::ApplySomeSettings), &CGameManager_ApplySomeSettings, Union::HookType::Hook_Detours);
	void __fastcall CGameManager_ApplySomeSettings(CGameManager* self, void* vtable)
	{
		Hook_CGameManager_ApplySomeSettings(self, vtable);
		Game_ApplySettings();
	}*/
}
