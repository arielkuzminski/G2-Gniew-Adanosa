// Gniew Adanosa (Tsunami Mod) - eksport siatki wody dla innych modułów.
// Osobny plik .cpp (a nie .ipp), bo .ipp jest kompilowany raz na każdą
// wersję silnika - eksport musi istnieć dokładnie raz.

#include "TsunamiHeightfield.h"

TsunamiHeightfield Tsunami_HeightfieldData = { sizeof(TsunamiHeightfield), TSUNAMI_HEIGHTFIELD_VERSION };

extern "C" __declspec(dllexport) const TsunamiHeightfield* __cdecl Tsunami_GetHeightfield()
{
	return &Tsunami_HeightfieldData;
}
