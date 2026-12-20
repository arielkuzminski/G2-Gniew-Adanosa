# 🗺️ Roadmapa i pomysły: Gniew Adanosa

Lista rzeczy, które chcemy kiedyś zrobić. Kolejność to luźny priorytet, a nie obietnica.

Legenda: ✅ zrobione · 🔜 następne w kolejce · 💡 pomysł do przemyślenia · 🧪 trzeba najpierw sprawdzić, czy silnik na to pozwoli

---

## ✅ v0.1.0: pierwsza fala (20.12.2026)

- [x] Prawdziwa woda: hook na `FindFloorWaterCeiling`, bohater i NPC brodzą, pływają i nurkują
- [x] Widoczna tafla powodzi i siatka fali
- [x] Fala tsunami zawsze od strony morza (stopień 8 m i grzbiet 7 m, ok. 8 m/s)
- [x] Przypływ do poziomu 5000, przetrzymanie i odpływ do morza
- [x] Dwa tryby: Tsunami i Przypływ; tempo przypływu ustawiane klawiszami
- [x] Panika NPC przed falą: 50% ucieka, 25% panikuje, 15% się modli, 10% stoi jak wryty; strażnicy podnoszą alarm
- [x] NPC uciekają coraz wyżej podczas przypływu i nie tłoczą się w jednym miejscu
- [x] Poprawki: rozmowy się nie wieszają, NPC przerywają pracę przy obiektach, nikt nie brodzi na suchym lądzie

---

## 🔜 Następne

### 💀 Ofiary fali
- [ ] **Utonięcia.** NPC i bohater, którzy za długo są pod wodą, toną. Silnik ma już animację `t_dive_2_drowned` i licznik powietrza dla bohatera.
- [ ] **Obrażenia od uderzenia fali.** Kto stoi przy czole fali, dostaje obrażenia zależne od wysokości grzbietu i zostaje przewrócony albo porwany.
- [ ] **Martwi zostają martwi.** Po opadnięciu wody na ulicach leżą ciała, a miasto ma wyglądać jak po katastrofie.

### 🌊 Cofnięcie się morza przed falą
- [ ] Na około minutę przed falą morze cofa się i odsłania dno portu, tak jak przed prawdziwym tsunami.
- 🧪 Fizyka jest prosta: wystarczy obniżyć poziom wody. Gorzej z wyglądem, bo GD3D11 trzyma statyczną siatkę świata w pamięci, a woda z mapy jest jej częścią. Trzeba sprawdzić, czy da się ją ukryć albo przesunąć.

### ⚙️ Menu ustawień w grze
- [ ] Menu w stylu modów do GTA San Andreas: wybór trybu, tempa przypływu i maksymalnego poziomu wody, wysokości i prędkości fali oraz odległości, z której NPC zauważają falę.
- [ ] Zapamiętywanie ustawień w pliku `.ini`.

---

## 💡 Pomysły na później

### Lepsza woda
- [ ] **Symulacja płytkiej wody** zamiast stałego profilu fali. Fala rozlewałaby się po terenie, wpływała w uliczki, odbijała od murów i zatrzymywała na wzgórzach. Możliwe podejścia: *virtual pipes* (popularne w grach) albo równania płytkiej wody (np. TUM SWE).
- [ ] Piana i rozbryzgi na czole fali.
- [ ] Prądy, czyli woda znosząca pływającego bohatera i NPC.
- [ ] Przedmioty i ciała niesione przez wodę.

### Klimat
- [ ] **Dźwięk:** narastający huk nadchodzącej fali, szum wody i dzwony alarmowe w mieście.
- [ ] Trzęsienie kamery, gdy fala uderza w nabrzeże.
- [ ] Ciemniejące niebo i wiatr przed falą.
- [ ] Vatras i magowie wody komentują gniew Adanosa.

### Inne światy
- [ ] Test i dostrojenie w Jharkendarze, czyli tam, gdzie Adanos już raz wszystko zatopił.
- [ ] Górnicza Dolina i inne mapy: wykrywanie morza i poziomu wody na każdej mapie.

### Rozgrywka
- [ ] Losowe tsunami bez naciskania klawisza, zapowiadane przez znaki (cofnięcie się morza, uciekające zwierzęta).
- [ ] Mini-zadanie: uratuj mieszczan i doprowadź ich na wzgórze.
- [ ] Zapis i wczytanie gry w trakcie powodzi.

---

Masz pomysł? Otwórz [issue](https://github.com/arielkuzminski/G2-Gniew-Adanosa/issues).
