#pragma once

#include <windows.h>

// Zarządza skrótem bieżącego użytkownika. Zwraca HRESULT operacji Windows.
HRESULT setAutostart(bool enabled);
