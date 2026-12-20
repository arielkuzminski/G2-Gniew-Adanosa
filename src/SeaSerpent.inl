	// ------------------------------------------------------------------
	// Wąż morski Adanosa: powiększony bagienny rekin (SWAMPSHARK.MDS,
	// siatka SWA_BODY) pływa w głębokiej wodzie wokół bohatera, wynurza się
	// grzbietem i nurkuje. Nie jest NPC-em: zwykły vob z modelem, bez AI
	// i kolizji, sterowany stąd. Pojawia się sam w czasie burzy (fala lub
	// powódź), a klawisz K przywołuje go lub odsyła w każdej chwili.
	// Dołączany z Plugin.ipp (korzysta z jego funkcji wody i burzy).
	// ------------------------------------------------------------------
	static const float SERPENT_SCALE        = 6.0f;    // rekin bagienny ok. 4 m -> ok. 24 m
	static const float SERPENT_MIN_DIST     = 4500.0f; // pływa 45..100 m od bohatera
	static const float SERPENT_MAX_DIST     = 10000.0f;
	static const float SERPENT_MIN_DEPTH    = 450.0f;  // tam, gdzie woda ma co najmniej 4,5 m
	static const float SERPENT_SPEED        = 650.0f;  // cm/s
	static const float SERPENT_TURN_RATE    = 0.45f;   // rad/s
	static const float SERPENT_DRAW_RADIUS  = 14000.0f; // GD3D11 rysuje modele do 60 m: na czas węża 140 m

	struct TsunamiSerpent
	{
		zCVob*   vob = nullptr;
		zCModel* model = nullptr;
		bool  manual = false;     // przywołany klawiszem K
		bool  leaving = false;    // odpływa w głębinę, potem znika
		float leaveTimer = 0.0f;
		float x = 0.0f, y = 0.0f, z = 0.0f;
		float heading = 0.0f;     // kąt w płaszczyźnie XZ (0 = +X)
		float pitch = 0.0f;
		float tx = 0.0f, tz = 0.0f;
		bool  hasTarget = false;
		float retarget = 0.0f;
		bool  diving = false;
		float phaseLeft = 0.0f;   // czas do zmiany wynurzenie/nurkowanie
		float halfHeight = 150.0f, bottomOffset = 150.0f; // z bbox modelu
		bool  measured = false;
		float headOffset = 600.0f; // od środka (pivot) do pyska, z bbox modelu
		int   failedSpawns = 0;
		float spawnCooldown = 0.0f;
		// Polowanie na pływającego bohatera.
		int   mode = 0;              // 0 = krąży, 1 = poluje, 2 = odpływa po ataku
		float modeTime = 0.0f;
		float attackCooldown = 8.0f; // do następnego polowania
		float biteCooldown = 0.0f;   // do następnego ugryzienia
		int   bites = 0;
		float attackAniLeft = 0.0f;  // czas animacji ataku, potem znów pływanie
		int   lastDamage = 0;
	};
	static TsunamiSerpent Tsunami_Serpent;

	static DWORD Tsunami_SerpentRadiusIdx  = 0xFFFFFFFFu;
	static float Tsunami_SerpentRadiusOrig = 0.0f;
	static bool  Tsunami_SerpentRadiusSet  = false;

	static float Tsunami_SerpentRand01() { return rand() / (float)RAND_MAX; }

	// Poziom wody w punkcie: naturalne morze albo powódź / fala, co wyżej.
	static float Tsunami_SerpentWaterY(float x, float z)
	{
		float w = Tsunami_SeaLevelKnown ? Tsunami_SeaLevel : -725.0f;
		float f;
		if (Tsunami_WaterHeightAt(x, z, f) && f > w)
			w = f;
		return w;
	}

	// Dno pod punktem: promień w dół omija wodę (bez zTRACERAY_POLY_TEST_WATER),
	// więc trafia w dno morza, ziemię albo dach.
	static float Tsunami_SerpentGroundY(zCWorld* world, float x, float z, float fromY)
	{
		const zVEC3 start(x, fromY, z);
		const zVEC3 ray(0.0f, -20000.0f, 0.0f);
		if (world->TraceRayNearestHit(start, ray, (zCVob*)nullptr, zTRACERAY_VOB_IGNORE | zTRACERAY_STAT_POLY | zTRACERAY_POLY_2SIDED))
			return world->traceRayReport.foundIntersection[1];
		return fromY - 20000.0f;
	}

	static float Tsunami_SerpentDepthAt(zCWorld* world, float x, float z, float* outWater = nullptr)
	{
		const float w = Tsunami_SerpentWaterY(x, z);
		if (outWater)
			*outWater = w;
		return w - Tsunami_SerpentGroundY(world, x, z, w + 3000.0f);
	}

	// Czy da się przepłynąć z (x0,z0) do (x1,z1) w głębokiej wodzie (kilka próbek).
	static bool Tsunami_SerpentPathDeep(zCWorld* world, float x0, float z0, float x1, float z1, float minDepth)
	{
		for (int i = 1; i <= 4; i++)
		{
			const float t = i / 4.0f;
			if (Tsunami_SerpentDepthAt(world, x0 + (x1 - x0) * t, z0 + (z1 - z0) * t) < minDepth)
				return false;
		}
		return true;
	}

	// Losuje głęboki punkt w pierścieniu wokół bohatera (od strony morza, jeśli ją znamy).
	static bool Tsunami_SerpentPickPoint(zCWorld* world, const zVEC3& hero, float& outX, float& outZ, int tries)
	{
		float seaAngle = 0.0f;
		bool seaKnown = false;
		if (Tsunami_Wave.dirX * Tsunami_Wave.dirX + Tsunami_Wave.dirZ * Tsunami_Wave.dirZ > 0.25f)
		{
			seaAngle = atan2f(-Tsunami_Wave.dirZ, -Tsunami_Wave.dirX); // fala płynie z morza
			seaKnown = true;
		}
		for (int i = 0; i < tries; i++)
		{
			const float a = seaKnown && Tsunami_SerpentRand01() < 0.7f
				? seaAngle + (Tsunami_SerpentRand01() - 0.5f) * 2.4f
				: Tsunami_SerpentRand01() * 6.2831853f;
			const float r = SERPENT_MIN_DIST + Tsunami_SerpentRand01() * (SERPENT_MAX_DIST - SERPENT_MIN_DIST);
			const float x = hero[0] + cosf(a) * r, z = hero[2] + sinf(a) * r;
			if (Tsunami_SerpentDepthAt(world, x, z) >= SERPENT_MIN_DEPTH)
			{
				outX = x;
				outZ = z;
				return true;
			}
		}
		return false;
	}

	static const float SERPENT_HUNT_SPEED   = 1.8f;    // mnożnik prędkości przy polowaniu
	static const float SERPENT_BITE_REACH   = 380.0f;  // pysk tak blisko bohatera = ugryzienie
	static const int   SERPENT_BITES        = 3;       // tyle ugryzień, potem odpływa
	static const float SERPENT_BITE_PAUSE   = 3.5f;    // s między ugryzieniami
	static const float SERPENT_HUNT_PAUSE   = 25.0f;   // s między polowaniami
	static const float SERPENT_HERO_DEPTH   = 300.0f;  // poluje tylko, gdy pod bohaterem jest 3 m wody

	// Ryk/atak węża: dźwięki bagiennego rekina, niżej (wielkie cielsko) i słyszalne daleko.
	static void Tsunami_SerpentSound(const char* sfx)
	{
		if (!zsound || !Tsunami_Serpent.vob)
			return;
		zCSoundSystem::zTSound3DParams params;
		params.SetDefaults();
		params.radius = 9000.0f;
		params.volume = 1.0f;
		params.pitchOffset = -6.0f;
		zsound->PlaySound3D(zSTRING(sfx), Tsunami_Serpent.vob, 0, &params);
	}

	// Czy bohater pływa w głębokiej wodzie (cel polowania).
	static bool Tsunami_SerpentHeroPrey(zCWorld* world, oCNpc* hero, const zVEC3& pos)
	{
		if (!hero->anictrl || hero->anictrl->waterLevel != 2 || hero->IsDead() || hero->IsUnconscious())
			return false;
		return Tsunami_SerpentDepthAt(world, pos[0], pos[2]) >= SERPENT_HERO_DEPTH;
	}

	// Ugryzienie: obrażenia jak od potwora (bez zbroi), śmierć przy 0 HP.
	static void Tsunami_SerpentBite(oCNpc* hero)
	{
		const int maxHp = hero->GetAttribute(NPC_ATR_HITPOINTSMAX);
		const int dmg = 25 + maxHp * 15 / 100;
		// Uwaga: oCNpc::IsDead() to tylko "HP <= 0" - po odjęciu HP zwraca już
		// prawdę, więc o tym, czy zabić, decyduje stan sprzed ugryzienia
		// (wcześniej DoDie nie było wołane i bohater z 0 HP płynął dalej).
		const bool wasAlive = hero->GetAttribute(NPC_ATR_HITPOINTS) > 0;
		hero->ChangeAttribute(NPC_ATR_HITPOINTS, -dmg); // tryb boga / nieśmiertelność - bez obrażeń
		Tsunami_Serpent.lastDamage = dmg;
		if (wasAlive && hero->GetAttribute(NPC_ATR_HITPOINTS) <= 0)
		{
			const bool inWater = hero->anictrl && hero->anictrl->waterLevel == 2;
			hero->DoDie(nullptr);
			Tsunami_LogEvent("WAZ zabil bohatera (w wodzie: %s)", inWater ? "tak" : "nie");
			// Silnik odtwarza śmierć dopiero, gdy postać "stoi" (oCAniCtrl_Human::IsDead
			// czeka na IsStanding) - martwy pływak płynąłby dalej do brzegu. Animacja
			// tonięcia jest jednym z wyjątków IsDead: ciało od razu idzie pod wodę.
			if (inWater)
				if (zCModel* model = hero->GetModel())
					model->StartAni(zSTRING("T_DIVE_2_DROWNED"), 0);
		}
	}

	static void Tsunami_SerpentSetRadius(bool on)
	{
		if (!Tsunami_GdxReady())
			return;
		if (on && !Tsunami_SerpentRadiusSet)
		{
			Tsunami_SerpentRadiusIdx = Tsunami_Gdx.getIndex("SkeletalMeshDrawRadius");
			if (Tsunami_SerpentRadiusIdx == 0xFFFFFFFFu)
				return;
			Tsunami_SerpentRadiusOrig = Tsunami_Gdx.getFloat(Tsunami_SerpentRadiusIdx);
			if (Tsunami_SerpentRadiusOrig < SERPENT_DRAW_RADIUS)
				Tsunami_Gdx.setFloat(Tsunami_SerpentRadiusIdx, SERPENT_DRAW_RADIUS);
			Tsunami_SerpentRadiusSet = true;
		}
		else if (!on && Tsunami_SerpentRadiusSet)
		{
			Tsunami_Gdx.setFloat(Tsunami_SerpentRadiusIdx, Tsunami_SerpentRadiusOrig);
			Tsunami_SerpentRadiusSet = false;
		}
	}

	// Usuwa węża ze świata. worldAlive = false przy wczytywaniu (świat i tak znika).
	static void Tsunami_SerpentRemove(bool worldAlive)
	{
		TsunamiSerpent& s = Tsunami_Serpent;
		if (s.vob)
		{
			if (worldAlive && s.vob->homeWorld)
				s.vob->homeWorld->RemoveVob(s.vob);
			s.vob->Release();
		}
		s.vob = nullptr;
		s.model = nullptr;
		s.leaving = false;
		s.hasTarget = false;
		s.measured = false;
		Tsunami_SerpentSetRadius(false);
	}

	static bool Tsunami_SerpentSpawn(zCWorld* world, const zVEC3& hero)
	{
		TsunamiSerpent& s = Tsunami_Serpent;
		float x, z;
		if (!Tsunami_SerpentPickPoint(world, hero, x, z, 24))
			return false;

		zCVisual* visual = zCVisual::LoadVisual("SWAMPSHARK.MDS");
		zCModel* model = visual ? zDYNAMIC_CAST<zCModel>(visual) : nullptr;
		if (!model)
		{
			if (visual)
				visual->Release();
			return false;
		}
		if (model->meshSoftSkinList.GetNum() == 0)
			model->ApplyMeshLib("SWA_BODY");
		model->SetModelScale(zVEC3(SERPENT_SCALE, SERPENT_SCALE, SERPENT_SCALE));
		model->timeScale = 0.55f; // wielkie cielsko porusza się wolniej

		zCVob* vob = new zCVob();
		vob->SetVobName("TSUNAMI_WAZ_MORSKI");
		vob->SetVisual(model);
		visual->Release(); // vob trzyma własną referencję
		vob->SetCollDet(FALSE);
		vob->dontWriteIntoArchive = TRUE; // nie trafia do zapisu gry

		const float water = Tsunami_SerpentWaterY(x, z);
		s.x = x;
		s.z = z;
		s.y = water - 1500.0f; // wypływa z głębiny
		s.heading = Tsunami_SerpentRand01() * 6.2831853f;
		s.pitch = 0.0f;
		vob->SetPositionWorld(zVEC3(s.x, s.y, s.z));
		world->AddVob(vob);
		// Bez "budzenia": inaczej zCVob::DoFrameActivity przesuwałby voba ruchem
		// z animacji. Animację przesuwamy sami (AdvanceAnis) i sami go stawiamy.
		vob->SetSleeping(TRUE);
		model->StartAni(zSTRING("S_FISTWALKL"), 0);

		s.vob = vob;
		s.model = model;
		s.leaving = false;
		s.hasTarget = false;
		s.retarget = 0.0f;
		s.diving = false;
		s.phaseLeft = 6.0f; // najpierw się wynurza
		s.measured = false;
		s.mode = 0;
		s.modeTime = 0.0f;
		s.attackCooldown = 10.0f; // chwilę krąży, zanim zacznie polować
		s.biteCooldown = 0.0f;
		s.bites = 0;
		s.attackAniLeft = 0.0f;
		Tsunami_SerpentSetRadius(true);
		return true;
	}

	static void Tsunami_UpdateSerpent()
	{
		TsunamiSerpent& s = Tsunami_Serpent;
		oCNpc* hero = player;
		zCWorld* world = ogame ? ogame->GetGameWorld() : nullptr;
		if (!hero || !world || !ztimer)
			return;
		const float dt = (std::min)(ztimer->frameTimeFloatSecs, 0.1f);
		const zVEC3 heroPos = hero->GetPositionWorld();

		if (zinput->KeyToggled(KEY_K))
		{
			if (s.vob && !s.leaving)
			{
				s.manual = false;
				s.leaving = true; // odpływa
				s.leaveTimer = 10.0f;
			}
			else
			{
				s.manual = true;
				s.failedSpawns = 0;
				s.spawnCooldown = 0.0f;
			}
		}

		// Sam pojawia się w czasie burzy Adanosa (fala lub powódź z falą / przypływu).
		const bool wanted = s.manual || Tsunami_Storm > 0.6f;
		if (!s.vob)
		{
			if (!wanted)
				return;
			s.spawnCooldown -= dt;
			if (s.spawnCooldown > 0.0f)
				return;
			if (!Tsunami_SerpentSpawn(world, heroPos))
			{
				s.spawnCooldown = 2.0f; // brak głębokiej wody w pobliżu - próbuj co 2 s
				if (++s.failedSpawns >= 5 && s.manual)
					s.manual = false; // przywołany na lądzie: rezygnuje
				return;
			}
			s.failedSpawns = 0;
		}
		if (!wanted && !s.leaving)
		{
			s.leaving = true;
			s.leaveTimer = 10.0f;
		}

		// Rozmiar ciała (z bbox modelu po pierwszych klatkach animacji).
		s.model->AdvanceAnis();
		if (!s.measured)
		{
			const zTBBox3D bb = s.model->GetBBox3D();
			const float h = bb.maxs[1] - bb.mins[1];
			if (h > 10.0f)
			{
				s.halfHeight = h * 0.5f;
				s.bottomOffset = -bb.mins[1];
				s.headOffset = (std::max)(200.0f, (std::max)(bb.maxs[2], -bb.mins[2]));
				s.measured = true;
			}
		}

		// Polowanie: gdy bohater pływa w głębokiej wodzie, wąż rusza na niego.
		s.modeTime += dt;
		s.attackCooldown -= dt;
		s.biteCooldown -= dt;
		const bool prey = Tsunami_SerpentHeroPrey(world, hero, heroPos);
		if (s.mode == 0 && !s.leaving && s.attackCooldown <= 0.0f && prey)
		{
			s.mode = 1;
			s.modeTime = 0.0f;
			s.bites = 0;
			s.diving = false;
			s.phaseLeft = 60.0f;
			Tsunami_SerpentSound("SWA_AMBIENT"); // ryk: zauważył ofiarę
		}
		else if (s.mode == 1 && (!prey || s.leaving || s.modeTime > 45.0f))
		{
			// Bohater uciekł na płyciznę / ląd (albo za długo): odpuszcza.
			s.mode = 0;
			s.attackCooldown = SERPENT_HUNT_PAUSE * 0.6f;
			s.hasTarget = false;
		}
		else if (s.mode == 2 && s.modeTime > 12.0f)
		{
			s.mode = 0;
			s.attackCooldown = SERPENT_HUNT_PAUSE;
			s.hasTarget = false;
		}
		if (s.mode == 1)
		{
			s.tx = heroPos[0];
			s.tz = heroPos[2];
			s.hasTarget = true;
			s.retarget = 1.0f;
			const float fx = cosf(s.heading), fz = sinf(s.heading);
			const float mx = s.x + fx * s.headOffset - heroPos[0], mz = s.z + fz * s.headOffset - heroPos[2];
			if (s.biteCooldown <= 0.0f && mx * mx + mz * mz < SERPENT_BITE_REACH * SERPENT_BITE_REACH)
			{
				s.model->StartAni(zSTRING("S_FISTATTACK"), 0);
				s.attackAniLeft = 1.3f;
				Tsunami_SerpentSound("SWA_ATTACK");
				Tsunami_SerpentBite(hero);
				s.biteCooldown = SERPENT_BITE_PAUSE;
				if (++s.bites >= SERPENT_BITES || hero->IsDead())
				{
					// Najadł się: nurkuje i odpływa, wróci za jakiś czas.
					s.mode = 2;
					s.modeTime = 0.0f;
					s.diving = true;
					s.phaseLeft = 12.0f;
					s.hasTarget = false;
					s.retarget = 0.0f;
				}
			}
		}
		if (s.attackAniLeft > 0.0f)
		{
			s.attackAniLeft -= dt;
			if (s.attackAniLeft <= 0.0f)
				s.model->StartAni(zSTRING("S_FISTWALKL"), 0);
		}

		// Zbyt daleko (bohater odszedł / teleport): przenosimy go bliżej.
		const float hdx = s.x - heroPos[0], hdz = s.z - heroPos[2];
		if (hdx * hdx + hdz * hdz > (SERPENT_MAX_DIST * 1.6f) * (SERPENT_MAX_DIST * 1.6f))
		{
			Tsunami_SerpentRemove(true);
			return;
		}

		// Cel: losowy głęboki punkt w pierścieniu wokół bohatera.
		s.retarget -= dt;
		const float tdx = s.tx - s.x, tdz = s.tz - s.z;
		if (s.mode != 1 && (!s.hasTarget || s.retarget <= 0.0f || tdx * tdx + tdz * tdz < 1500.0f * 1500.0f))
		{
			float nx, nz;
			if (Tsunami_SerpentPickPoint(world, heroPos, nx, nz, 3)
				&& Tsunami_SerpentPathDeep(world, s.x, s.z, nx, nz, SERPENT_MIN_DEPTH * 0.6f))
			{
				s.tx = nx;
				s.tz = nz;
				s.hasTarget = true;
				s.retarget = 25.0f + Tsunami_SerpentRand01() * 15.0f;
			}
			else if (!s.hasTarget)
			{
				// Krąży w miejscu, dopóki nie znajdzie drogi.
				s.tx = s.x + cosf(s.heading + 0.6f) * 3000.0f;
				s.tz = s.z + sinf(s.heading + 0.6f) * 3000.0f;
			}
		}

		// Skręt w stronę celu z ograniczoną prędkością kątową.
		float want = atan2f(s.tz - s.z, s.tx - s.x);
		float diff = want - s.heading;
		while (diff > 3.14159265f) diff -= 6.2831853f;
		while (diff < -3.14159265f) diff += 6.2831853f;
		const float maxTurn = SERPENT_TURN_RATE * (s.mode == 1 ? 2.2f : 1.0f) * dt;
		s.heading += (std::max)(-maxTurn, (std::min)(maxTurn, diff));
		// Lekkie wężowe wahanie kursu.
		const float wobble = sinf(ztimer->totalTimeFloat * 0.0008f) * 0.12f;

		// Ruch naprzód; na płyciźnie zawraca zamiast wypłynąć na brzeg.
		float speed = SERPENT_SPEED * (s.diving ? 1.2f : 1.0f) * (s.leaving ? 1.3f : 1.0f);
		if (s.mode == 1)
		{
			// Poluje: szybciej, ale zwalnia, gdy pysk jest już przy bohaterze (nie przepływa przez niego).
			const float ex = heroPos[0] - s.x, ez = heroPos[2] - s.z;
			const float toHero = sqrtf(ex * ex + ez * ez) - s.headOffset;
			speed = SERPENT_SPEED * SERPENT_HUNT_SPEED * (std::max)(0.0f, (std::min)(1.0f, toHero / 400.0f));
		}
		else if (s.mode == 2)
			speed *= 1.4f;
		const float hx = cosf(s.heading + wobble), hz = sinf(s.heading + wobble);
		const float nx = s.x + hx * speed * dt, nz = s.z + hz * speed * dt;
		float water;
		const float ground = Tsunami_SerpentWaterY(nx, nz) - Tsunami_SerpentDepthAt(world, nx, nz, &water);
		if (water - ground >= SERPENT_MIN_DEPTH * 0.5f)
		{
			s.x = nx;
			s.z = nz;
		}
		else
		{
			s.heading += 3.14159265f * 0.5f * dt; // obraca się w miejscu
			s.hasTarget = false;
		}

		// Wynurzenie / nurkowanie na zmianę; odpływając - tylko w dół.
		s.phaseLeft -= dt;
		if (s.phaseLeft <= 0.0f && !s.leaving && s.mode == 0)
		{
			s.diving = !s.diving;
			s.phaseLeft = s.diving ? 9.0f + Tsunami_SerpentRand01() * 7.0f : 12.0f + Tsunami_SerpentRand01() * 8.0f;
		}
		const float bodyH = s.halfHeight * 2.0f;
		float targetBottom = s.diving || s.leaving
			? water - bodyH - 900.0f      // pod wodą, cień w głębinie
			: water - bodyH * 0.62f;       // grzbiet ponad wodą
		targetBottom = (std::max)(targetBottom, ground + 40.0f); // nie wbija się w dno
		const float targetY = targetBottom + s.bottomOffset;
		const float dy = targetY - s.y;
		const float vy = (std::max)(-180.0f, (std::min)(140.0f, dy * 0.8f));
		s.y += vy * dt;
		// Kołysanie na fali.
		const float bob = sinf(ztimer->totalTimeFloat * 0.0011f) * 25.0f;

		// Nos w górę przy wynurzaniu, w dół przy nurkowaniu.
		const float wantPitch = atan2f(vy, speed) * 1.5f;
		s.pitch += (wantPitch - s.pitch) * (std::min)(1.0f, dt * 1.5f);

		const float cp = cosf(s.pitch);
		s.vob->SetHeadingAtWorld(zVEC3(hx * cp, sinf(s.pitch), hz * cp));
		s.vob->SetPositionWorld(zVEC3(s.x, s.y + bob, s.z));

		if (s.leaving)
		{
			s.leaveTimer -= dt;
			if (s.leaveTimer <= 0.0f)
			{
				Tsunami_SerpentRemove(true);
				s.spawnCooldown = 30.0f; // nie wraca od razu
			}
		}
	}

	static const char* Tsunami_SerpentState()
	{
		const TsunamiSerpent& s = Tsunami_Serpent;
		if (!s.vob)
			return s.manual ? "szuka glebokiej wody" : "brak";
		if (s.leaving)
			return "odplywa";
		static char buf[96];
		if (s.mode == 1)
		{
			snprintf(buf, sizeof(buf), "POLUJE (ugryzien %d/%d, ostatnio -%d HP)", s.bites, SERPENT_BITES, s.lastDamage);
			return buf;
		}
		if (s.mode == 2)
			return "najadl sie, odplywa";
		snprintf(buf, sizeof(buf), "%s, atak za %.0f s", s.diving ? "nurkuje" : "wynurzony", (std::max)(0.0f, s.attackCooldown));
		return buf;
	}
