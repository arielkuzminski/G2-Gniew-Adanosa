// This file is included separately for each engine version

#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <vector>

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

	void Game_Exit()
	{

	}

	static void Tsunami_UpdateSurface();
	static void Tsunami_UpdateFloaters();
	static void Tsunami_UpdateStorm();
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

	void Game_PreLoop()
	{
		Tsunami_UpdateRise();
		Tsunami_UpdateWave();
		Tsunami_UpdateSurface();
		Tsunami_UpdateFloaters();
		Tsunami_UpdateStorm();
		Tsunami_UpdateNpcs();
		Tsunami_FixStuckWalkModes();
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
		if ((!Tsunami_FloodOn && !behind) || !ogame || !player)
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

	// Poziom wody w punkcie: powódź i fala - wygrywa wyższa.
	static bool Tsunami_WaterHeightAt(float x, float z, float& outY)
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

	static void Tsunami_StopWave()
	{
		if (Tsunami_Wave.vob)
		{
			if (Tsunami_Wave.vob->homeWorld)
				Tsunami_Wave.vob->homeWorld->RemoveVob(Tsunami_Wave.vob);
			Tsunami_Wave.vob->Release();
			Tsunami_Wave.vob = nullptr;
		}
		Tsunami_Wave.active = false;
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

		zCProgMeshProto* visual = Tsunami_BuildWaveVisual(Tsunami_SeaMaterial, Tsunami_Wave.dirX, Tsunami_Wave.dirZ);
		zCVob* vob = new zCVob();
		Tsunami_Wave.vob = vob; // od razu: hook CalcGroundPoly musi go rozpoznać już przy AddVob
		vob->SetVisual(visual);
		visual->Release();
		vob->SetCollDet(FALSE);
		vob->SetPositionWorld(zVEC3(Tsunami_Wave.originX, Tsunami_Wave.baseY, Tsunami_Wave.originZ));
		world->AddVob(vob);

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

	void __fastcall zCCollObjectCharacter_FindFloorWaterCeiling(zCCollObjectCharacter* self, zVEC3 const& pos, zCCollObjectCharacter::zTSpatialState& state);
	auto Hook_zCCollObjectCharacter_FindFloorWaterCeiling = Union::CreateHook(
		SIGNATURE_OF(&zCCollObjectCharacter::FindFloorWaterCeiling),
		&zCCollObjectCharacter_FindFloorWaterCeiling,
		Union::HookType::Hook_Detours);

	void __fastcall zCCollObjectCharacter_FindFloorWaterCeiling(zCCollObjectCharacter* self, zVEC3 const& pos, zCCollObjectCharacter::zTSpatialState& state)
	{
		Hook_zCCollObjectCharacter_FindFloorWaterCeiling(self, pos, state);

		// Poziom wody w tym miejscu: powódź (F10) i/lub fala (T).
		float waterY;
		if (!Tsunami_WaterHeightAt(pos[0], pos[2], waterY))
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
									f.floatY = bb.mins[1] + (std::min)((std::max)(height * 0.35f, 10.0f), boat ? 100.0f : 60.0f);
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

			float waterY = -1.0e9f;
			const float target = (water && Tsunami_WaterHeightAt(x, z, waterY))
				? (std::min)((std::max)(waterY - f.floatY, 0.0f), f.maxLift) : 0.0f;
			float lift = f.lift;
			if (target > lift)
				lift = (std::min)(target, lift + TSUNAMI_FLOAT_UP_SPEED * dt);
			else
				lift = (std::max)(target, lift - TSUNAMI_FLOAT_DOWN_SPEED * dt);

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
		if (self && (self == Tsunami_SurfaceVob || self == Tsunami_Wave.vob))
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
		const int under = (Tsunami_WaterHeightAt(cam[0], cam[2], waterY) && cam[1] < waterY) ? 1 : 0;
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
	static zCWaypoint* Tsunami_FindDryWaypoint(zCWorld* world, const zVEC3& from, float minY = -1.0e9f)
	{
		if (!world || !world->wayNet)
			return nullptr;
		const float safe = (std::max)(Tsunami_SafeLevel(), minY);

		const float maxDist2 = 15000.0f * 15000.0f; // 150 m
		zCWaypoint* bestDry = nullptr;
		float bestDryScore = 0.0f;
		zCWaypoint* bestHigh = nullptr;
		float bestHighScore = 0.0f;

		for (zCListSort<zCWaypoint>* node = world->wayNet->wplist.next; node; node = node->next)
		{
			zCWaypoint* wp = node->data;
			if (!wp)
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
		zCWaypoint* wp = Tsunami_FindDryWaypoint(world, npc->GetPositionWorld());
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

			// Najwyżej kilka rozkazów na klatkę - gdy woda zaleje całe miasto
			// naraz, reszta NPC dostanie swoje w kolejnych klatkach.
			if (Tsunami_NpcOrdersFrame >= 6)
				continue;

			auto it = Tsunami_NpcLastOrder.find(npc);
			const DWORD cooldown = fleeing ? 5000 : TSUNAMI_NPC_RETHINK_MS;
			if (it != Tsunami_NpcLastOrder.end() && now - it->second < cooldown)
				continue;
			Tsunami_NpcLastOrder[npc] = now;

			Tsunami_OrderFlee(npc, world);
		}

		Tsunami_InWorldPrev.swap(Tsunami_InWorldNow);
		Tsunami_InWorldNow.clear();
		Tsunami_InWorldTracked = true;
	}

	static void Tsunami_HandleKeys()
	{
		if (!zinput)
			return;

		// T - start/stop zdarzenia w wybranym trybie.
		if (zinput->KeyToggled(KEY_T))
			Tsunami_EventRequest = true;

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

		char line7[256];
		snprintf(line7, sizeof(line7),
			"PANIKA: %s=%d  %s=%d  %s=%d  %s=%d  %s=%d  | spawn %.0f m  spoznieni=%d (teleport %d)  czeka na powrot=%d  | plywa %d/%d",
			TSUNAMI_REACTION_NAMES[0], Tsunami_ReactionCount[0], TSUNAMI_REACTION_NAMES[1], Tsunami_ReactionCount[1],
			TSUNAMI_REACTION_NAMES[2], Tsunami_ReactionCount[2], TSUNAMI_REACTION_NAMES[3], Tsunami_ReactionCount[3],
			TSUNAMI_REACTION_NAMES[4], Tsunami_ReactionCount[4],
			oCSpawnManager::GetInsertRange() / 100.0f, Tsunami_LateAware, Tsunami_Beamed, (int)Tsunami_PendingRelease.size(),
			Tsunami_FloatingNow, (int)Tsunami_Floaters.size());
		screen->Print(100, 1400, zSTRING(line7));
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
		Tsunami_FloodOn = false;
		Tsunami_FloodPhase = FLOOD_MANUAL;
		Tsunami_EventRequest = false;
		Tsunami_StopWave();
		Tsunami_NpcLastOrder.clear(); // wskaźniki NPC i waypointów ze starego świata
		Tsunami_StuckWater.clear();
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
		Tsunami_FloodFromWave = false;
		Tsunami_SetEventSpawnRange(false);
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
