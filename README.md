<div align="center">

# 🌊 Gniew Adanosa

**Tsunami i powódź w Khorinis: prawdziwa woda, pływający NPC i panika na ulicach.**

Plugin [Union](https://gitlab.com/union-framework) dla *Gothic II: Noc Kruka*

![Gothic II NotR](https://img.shields.io/badge/Gothic_II-Noc_Kruka_2.6-8b5a2b?style=for-the-badge)
![Union](https://img.shields.io/badge/Union-1.0m-2f6f9f?style=for-the-badge)
![C++](https://img.shields.io/badge/C%2B%2B-MSVC_x86-00599c?style=for-the-badge&logo=cplusplus&logoColor=white)
![Wersja](https://img.shields.io/badge/wersja-0.1.0-3c9a5f?style=for-the-badge)
![Licencja](https://img.shields.io/badge/licencja-MIT-blue?style=for-the-badge)

<img src="docs/screenshots/khorinis-pod-woda.jpg" alt="Całe Khorinis pod wodą, widok ze wzgórza" width="100%">

<sub><i>Szczyt powodzi. Nad wodę wystają już tylko sztandary i dachy, a w oddali maszty statku paladynów.</i></sub>

</div>

---

## O modzie

Adanos raz już zatopił Jharkendar razem z całą cywilizacją Budowniczych. **Gniew Adanosa** pokazuje, co by było, gdyby zrobił to drugi raz, tym razem z Khorinis.

Od strony morza nadciąga fala tsunami. Przetacza się przez port, a za nią poziom wody rośnie, aż zatopi całe miasto. Potem woda stoi, w końcu opada do morza i zostawia po sobie chaos.

To nie jest atrapa ani przesuwana tekstura. Plugin podmienia poziom wody w silniku ZenGin, więc:

- **fizyka jest prawdziwa**: bohater i NPC brodzą, pływają i nurkują tam, gdzie sięga woda;
- **widać wodę**: po świecie płynie siatka fali, a za nią tafla przypływu;
- **NPC reagują**: widzą nadchodzącą falę, krzyczą, uciekają na wyżej położone miejsca, modlą się albo stoją jak wryci.

Pomysł zrodził się z modów CLEO do *GTA San Andreas*, w których poziom morza podnosi się nad całym światem.

## Galeria

<img src="docs/screenshots/fala-nadchodzi.jpg" alt="Czoło fali tsunami 11 metrów od nabrzeża, mieszczanie uciekają" width="100%">

<p align="center"><sub><i>Czoło fali 11 m od nabrzeża. Woda zalewa już skrzynie przy molo, a mieszczanie uciekają w głąb miasta.</i></sub></p>

<table>
  <tr>
    <td><img src="docs/screenshots/port-przed-fala.jpg" alt="Port przed falą"></td>
    <td><img src="docs/screenshots/fala-na-horyzoncie.jpg" alt="Fala na horyzoncie nad wyjściem z portu"></td>
  </tr>
  <tr>
    <td align="center"><sub>Cisza przed burzą: molo w porcie, skąd nadejdzie fala</sub></td>
    <td align="center"><sub>Nad wyjściem z portu wyrasta ściana wody, mieszczanie już ją widzą</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/zalane-uliczki.jpg" alt="Zalane uliczki dzielnicy portowej"></td>
    <td><img src="docs/screenshots/mieszczanie-plywaja.jpg" alt="Mieszczanie płyną z bohaterem"></td>
  </tr>
  <tr>
    <td align="center"><sub>Woda wdziera się w uliczki dzielnicy portowej</sub></td>
    <td align="center"><sub>Mieszczanie płyną na najbliższy suchy ląd</sub></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/miasto-z-dachu.jpg" alt="Zalane miasto widziane z dachu"></td>
    <td><img src="docs/screenshots/po-fali.jpg" alt="Miasto po przejściu fali"></td>
  </tr>
  <tr>
    <td align="center"><sub>Jedyne bezpieczne miejsce: dachy</sub></td>
    <td align="center"><sub>Po fali: na wodzie dryfują dachy i przedmioty</sub></td>
  </tr>
</table>

## Co robi mod

### 🌊 Fala tsunami
- Fala zawsze nadchodzi **od strony morza**. Plugin sam wyszukuje powierzchnię oceanu w promieniu 1,5 km, a kierunek kamery nie ma znaczenia.
- Profil fali składa się ze stopnia wody (8 m) i grzbietu (7 m). Fala porusza się z prędkością fali na płytkiej wodzie, zmniejszoną o połowę (około 8 m/s, czyli ~29 km/h).
- Czoło fali startuje 400 m od bohatera. Gdy Cię minie, woda za nim od razu zaczyna rosnąć, bez żadnego przeskoku w obrazie.

### 🏙️ Przypływ
- Woda podnosi się stopniowo aż do poziomu **5000** (ok. 57 m nad morzem), stoi 20 s, a potem opada do naturalnego poziomu morza.
- Tempo przypływu ustawiasz klawiszami: stoi, 1 m / 60 s, 1 m / 30 s, **1 m / 10 s** (domyślne) albo 1 m / 5 s.
- Są dwa tryby: **Tsunami** (fala, potem przypływ) i **Przypływ** (sam przypływ, bez fali).

### 😱 Panika
Każdy NPC widzi falę z innej odległości, losowo od 100 do 250 m, i reaguje po swojemu:

| Reakcja | Szansa | Co robi |
|---|---|---|
| 🏃 Ucieczka | 50% | biegnie na najbliższe wyżej położone miejsce, krzyczy *„Cholera! Trzeba uciekać!”* |
| 😵 Ślepa panika | 25% | biega bez celu, wzywa pomoc i straż |
| 🙏 Modlitwa | 15% | klęka i modli się do Innosa |
| 🫵 Osłupienie | 10% | stoi jak wryty, patrzy na falę i pokazuje ją palcem |

Strażnicy i paladyni w większości **podnoszą alarm**, zanim sami uciekną. Używane są wyłącznie oryginalne głosy i animacje z gry.

Podczas przypływu NPC dalej uciekają coraz wyżej i rozkładają się na różne miejsca, zamiast tłoczyć się w jednym punkcie. Kowal i cieśla porzucają robotę. Ktoś, kto akurat z Tobą rozmawia, najpierw kończy rozmowę.

## Sterowanie

| Klawisz | Działanie |
|---|---|
| <kbd>T</kbd> | start / stop wydarzenia (fali albo przypływu) |
| <kbd>F11</kbd> | zmiana trybu: Tsunami ↔ Przypływ (gdy nic się nie dzieje) |
| <kbd>Num +</kbd> / <kbd>Num −</kbd> | tempo przypływu |
| <kbd>F10</kbd> | ręczna powódź 3 m nad stopami bohatera / wyłączenie |
| <kbd>PgUp</kbd> / <kbd>PgDn</kbd> | ręczna powódź: poziom ±50 cm |
| <kbd>F9</kbd> | pokaż / ukryj podgląd diagnostyczny |

## Instalacja

**Wymagania:**
- *Gothic II: Noc Kruka* w wersji 2.6;
- [Union](https://gitlab.com/union-framework) 1.0m;
- zalecany jest renderer [GD3D11](https://github.com/Kirides/GD3D11), bo na nim mod był testowany.

**Kroki:**
1. Pobierz `Tsunami.vdf` z [najnowszego wydania](https://github.com/arielkuzminski/G2-Gniew-Adanosa/releases/latest) albo zbuduj go sam (patrz niżej).
2. Wrzuć plik do folderu `Data` w katalogu gry.
3. Uruchom grę przez `System\Gothic2.exe`, wczytaj zapis w Khorinis i naciśnij <kbd>T</kbd>.

> [!WARNING]
> **Union nie znosi znaków spoza ASCII w ścieżce do gry.** Na przykład myślnik „—” w nazwie folderu kończy się błędem *Union Fatal*. Jeśli Twoja ścieżka ma takie znaki, zmień nazwę folderu albo uruchamiaj grę przez dowiązanie (`mklink /J C:\G2 "D:\Gry\Gothic 2 — kopia"`).

## Budowanie ze źródeł

Potrzebne są Visual Studio 2022 z pakietem **Desktop development with C++** oraz CMake Tools.

```bash
git clone --recursive https://github.com/arielkuzminski/G2-Gniew-Adanosa.git
cd G2-Gniew-Adanosa
cmake --preset G2A-Release
cmake --build out/build/G2A-Release
# wynik: out/build/G2A-Release/vdf/Tsunami.vdf
```

Na Windowsie możesz też użyć `build.bat`. Najpierw popraw w nim ścieżkę do folderu `Data` swojej gry.

## Jak to działa

Dla ciekawskich i dla tych, którzy chcą robić podobne mody.

| Element | Rozwiązanie |
|---|---|
| Fizyka wody | hook `zCCollObjectCharacter::FindFloorWaterCeiling` podmienia `m_fWaterY` na poziom fali lub powodzi w danym punkcie, a jako `m_poWaterPoly` podaje prawdziwy wielokąt morza z mapy |
| Efekt pod wodą | hook `zCAICamera::CheckUnderWaterFX` włącza filtr, gdy kamera jest pod poziomem wody |
| Wygląd fali | siatka `zCProgMeshProto` zbudowana raz z profilu `R·½(1 − tanh(u/L)) + A·sech²(u/L)` i tylko przesuwana co klatkę |
| Tafla przypływu | siatka 16 × 16 pól po 60 m, która podąża za bohaterem. GD3D11 nie rysuje obiektu dodanego w trakcie gry, jeśli jego punkt zaczepienia jest dalej niż 300 m od kamery, dlatego cała widoczna woda trzyma się blisko bohatera |
| Poziom morza | najczęstsza wysokość wielokątów z materiałem morza; w Khorinis to −725 |
| Ucieczka NPC | stan AI `ZS_FLEETOWP` do suchego waypointu powyżej przewidywanego poziomu wody, z karą za tłok, żeby NPC nie stłoczyli się w jednym miejscu |
| Panika | wiadomości `oCMsgConversation` (SVM `$ALARM`, `$RUNAWAY`, `$HELP`…), animacje `T_ALARM`, `T_POINT`, stan `ZS_PRAY_INNOS` |
| Tryb chodu | gdy woda opadnie spod stóp, plugin przywraca zwykły chód zamiast brodzenia |

Całość jest w jednym pliku: [`src/Plugin.ipp`](src/Plugin.ipp).

## Plany

- [ ] Utonięcia i obrażenia od uderzenia fali
- [ ] Cofnięcie się morza tuż przed nadejściem fali
- [ ] Menu ustawień w grze
- [ ] Symulacja płytkiej wody zamiast sztywnego profilu fali

Pełna lista pomysłów jest w [**ROADMAP.md**](ROADMAP.md).

## Licencja

Kod moda jest na licencji [MIT](LICENSE): możesz go używać, zmieniać i rozpowszechniać, także we własnych modach, pod warunkiem zachowania informacji o autorze. Biblioteki w `dependencies/` mają własne licencje. Gothic II jest własnością THQ Nordic, a mod nie zawiera żadnych plików z gry.

## Podziękowania

- [Union Framework](https://gitlab.com/union-framework): `union-api` i `gothic-api`;
- [Patrix9999/union-plugin-template](https://github.com/Patrix9999/union-plugin-template): szablon projektu (oryginalne README jest w [`docs/UNION_PLUGIN_TEMPLATE.md`](docs/UNION_PLUGIN_TEMPLATE.md));
- Piranha Bytes za Gothica, a Adanosowi za cierpliwość, która właśnie się skończyła.

---

<details>
<summary><b>🇬🇧 English summary</b></summary>

**Wrath of Adanos** is a Union plugin for *Gothic II: Night of the Raven* (2.6). It sends a tsunami into Khorinis and then floods the whole city.

- **Real water.** The plugin overrides the engine's water height, so the hero and NPCs actually wade, swim and dive. Nothing is faked with a texture.
- **The wave.** It always comes from the sea side. It is an 8 m bore with a 7 m crest moving at about 8 m/s. After it passes, the water keeps rising (default 1 m per 10 s) up to level 5000, holds there, and then recedes to sea level.
- **NPC panic.** Each NPC spots the wave at a random 100–250 m and reacts in one of four ways: 50% flee to high ground, 25% panic blindly, 15% kneel and pray to Innos, 10% freeze and point at it. Guards raise the alarm. Only original voices and animations are used.
- **Keys:** <kbd>T</kbd> start/stop, <kbd>F11</kbd> Tsunami/Tide mode, <kbd>Num ±</kbd> rise rate, <kbd>F10</kbd> manual flood, <kbd>PgUp</kbd>/<kbd>PgDn</kbd> adjust its level, <kbd>F9</kbd> debug overlay.
- **Install:** download `Tsunami.vdf` from Releases and put it into the game's `Data` folder. Union 1.0m is required. Avoid non-ASCII characters in the game path.

</details>
