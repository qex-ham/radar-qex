#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// Only one HTTP(S) fetch-then-parse sequence may run at a time, system-wide - shared by every
// caller that hits the network (AircraftManager's background fetch task, WeatherManager,
// CityMapManager). A TLS handshake (mbedTLS certificate parsing) and a JSON deserialization
// each need a sizeable contiguous heap chunk; the ESP32 doesn't have enough free heap for two
// of those at once, so letting the background task and the main thread overlap fails
// intermittently (sometimes not-so-intermittently) with "X509 Allocation of memory failed".
//
// Callers must hold this for the *entire* fetch-then-parse block, not just the bare HTTP call -
// the JSON parsing afterwards is just as heap-hungry and happens outside HttpRequestManager.
inline SemaphoreHandle_t NetworkMutex()
{
    static SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
    return mutex;
}

struct NetworkLock {
    NetworkLock() { xSemaphoreTake(NetworkMutex(), portMAX_DELAY); }
    ~NetworkLock() { xSemaphoreGive(NetworkMutex()); }
};
