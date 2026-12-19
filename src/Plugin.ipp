// This file is included separately for each engine version

#include <unordered_map>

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

	// Przed renderowaniem klatki: tworzenie/przesuwanie tafli wody.
	// (Nie w trakcie renderu - dodawanie obiektów do świata w środku
	// rysowania mogłoby namieszać w drzewie BSP.)
	static void Tsunami_UpdateNpcs();

	void Game_PreLoop()
	{
		Tsunami_UpdateSurface();
		Tsunami_UpdateNpcs();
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
	static const int   TSUNAMI_SURF_CELLS = 64;
	static const float TSUNAMI_SURF_CELL  = 500.0f; // 5 m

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

				const zVEC2 ua((float)i, (float)j), ub((float)i + 1, (float)j);
				const zVEC2 uc((float)i + 1, (float)j + 1), ud((float)i, (float)j + 1);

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

	// Tworzy taflę (jeśli trzeba) i ustawia ją na wysokości powodzi.
	static void Tsunami_UpdateSurface()
	{
		if (!Tsunami_FloodOn || !ogame || !player)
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
			vob->SetVisual(visual);
			visual->Release(); // vob trzyma własną referencję
			vob->SetCollDet(FALSE);

			Tsunami_SurfaceX = Tsunami_Snap(heroPos[0]);
			Tsunami_SurfaceZ = Tsunami_Snap(heroPos[2]);
			vob->SetPositionWorld(zVEC3(Tsunami_SurfaceX, Tsunami_FloodY, Tsunami_SurfaceZ));
			world->AddVob(vob);
			Tsunami_SurfaceVob = vob;
			return;
		}

		// Przesuń taflę za bohaterem, gdy odejdzie dalej niż 1/4 jej szerokości.
		const float quarter = TSUNAMI_SURF_CELLS * TSUNAMI_SURF_CELL * 0.25f;
		if (fabsf(heroPos[0] - Tsunami_SurfaceX) > quarter || fabsf(heroPos[2] - Tsunami_SurfaceZ) > quarter)
		{
			Tsunami_SurfaceX = Tsunami_Snap(heroPos[0]);
			Tsunami_SurfaceZ = Tsunami_Snap(heroPos[2]);
		}

		const zVEC3 wanted(Tsunami_SurfaceX, Tsunami_FloodY, Tsunami_SurfaceZ);
		const zVEC3 current = Tsunami_SurfaceVob->GetPositionWorld();
		if (current[0] != wanted[0] || current[1] != wanted[1] || current[2] != wanted[2])
			Tsunami_SurfaceVob->SetPositionWorld(wanted);
	}

	void __fastcall zCCollObjectCharacter_FindFloorWaterCeiling(zCCollObjectCharacter* self, zVEC3 const& pos, zCCollObjectCharacter::zTSpatialState& state);
	auto Hook_zCCollObjectCharacter_FindFloorWaterCeiling = Union::CreateHook(
		SIGNATURE_OF(&zCCollObjectCharacter::FindFloorWaterCeiling),
		&zCCollObjectCharacter_FindFloorWaterCeiling,
		Union::HookType::Hook_Detours);

	void __fastcall zCCollObjectCharacter_FindFloorWaterCeiling(zCCollObjectCharacter* self, zVEC3 const& pos, zCCollObjectCharacter::zTSpatialState& state)
	{
		Hook_zCCollObjectCharacter_FindFloorWaterCeiling(self, pos, state);

		if (!Tsunami_FloodOn)
			return;

		// Woda tylko wtedy, gdy powódź jest nad podłogą i wyżej niż ewentualna woda z mapy.
		if (Tsunami_FloodY <= state.m_fFloorY)
			return;
		if (state.m_poWaterPoly && state.m_fWaterY >= Tsunami_FloodY)
			return;

		zCPolygon* waterPoly = state.m_poWaterPoly ? state.m_poWaterPoly : Tsunami_FindAnyWaterPoly();
		if (!waterPoly)
			return; // bez wielokąta wody nie ryzykujemy (silnik mógłby go odczytać)

		state.m_fWaterY = Tsunami_FloodY;
		state.m_poWaterPoly = waterPoly;
		Tsunami_HookCalls++;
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

		if (!Tsunami_FloodOn || !self || !self->camVob || !ogame)
			return result;

		zCWorld* world = ogame->GetGameWorld();
		zCSkyControler* sky = world ? world->GetActiveSkyControler() : nullptr;
		if (!sky)
			return result;

		const float camY = self->camVob->GetPositionWorld()[1];
		const int under = camY < Tsunami_FloodY ? 1 : 0;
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
	static const float TSUNAMI_WP_CROWD_PENALTY = 600.0f; // +6 m "odległości" za każdą osobę już w drodze
	static const float TSUNAMI_WP_RANDOM        = 300.0f; // do 3 m losowości, żeby grupy się rozchodziły

	// Wybiera suchy waypoint (nad poziomem wody) w promieniu 80 m, ważąc
	// odległość, zatłoczenie i odrobinę losowości. Jeśli suchego nie ma,
	// bierze najwyżej położony (też z karą za tłok, żeby nie wszyscy w jeden).
	static zCWaypoint* Tsunami_FindDryWaypoint(zCWorld* world, const zVEC3& from)
	{
		if (!world || !world->wayNet)
			return nullptr;

		const float maxDist2 = 8000.0f * 8000.0f; // 80 m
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

			if (p[1] > Tsunami_FloodY + 50.0f)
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

	static bool Tsunami_IsFleeing(oCNpc* npc)
	{
		const zSTRING& name = npc->state.curState.name;
		return npc->state.curState.valid && name.Search("ZS_FLEETOWP", 0) >= 0;
	}

	static void Tsunami_OrderFlee(oCNpc* npc, zCWorld* world)
	{
		zCWaypoint* wp = Tsunami_FindDryWaypoint(world, npc->GetPositionWorld());
		if (!wp)
			return;

		Tsunami_AssignTarget(npc, wp);
		npc->wpname = wp->name;   // pole "wp" ze skryptów - cel stanu ZS_FLEETOWP
		npc->ClearEM();           // przerwij bieżące akcje (rozmowa, animacje)
		npc->state.StartAIState(zSTRING("ZS_FLEETOWP"), TRUE, 0, 0.0f, FALSE);
		Tsunami_NpcOrdersFrame++;
	}

	// Po opadnięciu wody: NPC wracają do swojej rutyny dnia.
	static void Tsunami_ReleaseNpcs()
	{
		Tsunami_WpLoad.clear();
		Tsunami_NpcTarget.clear();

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
				if (!npc || !Tsunami_NpcLastOrder.count(npc) || !npc->homeWorld || npc->IsDead())
					continue;
				if (Tsunami_IsFleeing(npc))
				{
					npc->ClearEM();
					npc->state.ClearAIState();
				}
			}
		}
		Tsunami_NpcLastOrder.clear();
	}

	static void Tsunami_UpdateNpcs()
	{
		Tsunami_NpcFleeing = 0;
		Tsunami_NpcOrdersFrame = 0;

		if (!Tsunami_FloodOn || !ogame)
		{
			Tsunami_ReleaseNpcs();
			return;
		}

		oCWorld* world = ogame->GetGameWorld();
		if (!world || !world->voblist_npcs)
			return;

		const DWORD now = GetTickCount();

		for (zCListSort<oCNpc>* node = world->voblist_npcs->next; node; node = node->next)
		{
			oCNpc* npc = node->data;
			if (!npc || npc == player)
				continue;

			// NPC daleko od bohatera są zdejmowani ze świata (homeWorld == nullptr),
			// ale zostają na liście - nie ruszamy ich.
			if (!npc->homeWorld || npc->IsDead())
				continue;

			oCAniCtrl_Human* ai = npc->anictrl;
			if (!ai || !ai->world)
				continue;

			const bool fleeing = Tsunami_IsFleeing(npc);
			if (fleeing)
				Tsunami_NpcFleeing++;

			// Rozkaz tylko dla NPC w głębokiej wodzie, którzy jeszcze nie uciekają.
			if (ai->waterLevel != 2 || fleeing)
				continue;

			auto it = Tsunami_NpcLastOrder.find(npc);
			if (it != Tsunami_NpcLastOrder.end() && now - it->second < TSUNAMI_NPC_RETHINK_MS)
				continue;
			Tsunami_NpcLastOrder[npc] = now;

			Tsunami_OrderFlee(npc, world);
		}
	}

	static void Tsunami_HandleKeys()
	{
		if (!zinput)
			return;

		if (zinput->KeyToggled(KEY_F10))
		{
			Tsunami_FloodOn = !Tsunami_FloodOn;
			if (Tsunami_FloodOn && player && player->anictrl)
				Tsunami_FloodY = player->anictrl->feetY + 300.0f;

			// Po wyłączeniu powodzi zdejmujemy filtr; jeśli bohater nurkuje
			// w prawdziwym morzu, oryginalna logika kamery włączy go z powrotem.
			if (!Tsunami_FloodOn && zCAICamera::current && ogame && ogame->GetGameWorld())
			{
				zCSkyControler* sky = ogame->GetGameWorld()->GetActiveSkyControler();
				zCAICamera::current->underWater = 0;
				if (sky)
					sky->SetUnderwaterFX(0);
			}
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
			"Tsunami | waterLevel=%d  feetY=%.0f  headY=%.0f  aboveFloor=%.0f",
			ai->waterLevel, ai->feetY, ai->headY, ai->aboveFloor);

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

	}

	void Game_SaveEnd()
	{

	}

	// Przed wczytaniem gry / zmianą świata: wyłącz powódź, zdejmij taflę
	// ze starego świata i zapomnij wielokąty wody (nowy świat = nowe dane).
	void LoadBegin()
	{
		Tsunami_FloodOn = false;
		Tsunami_NpcLastOrder.clear(); // wskaźniki NPC i waypointów ze starego świata
		Tsunami_NpcTarget.clear();
		Tsunami_WpLoad.clear();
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
