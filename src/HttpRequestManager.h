#pragma once

#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <vector>

struct HttpResult {
    bool success;                                          // Whether the request succeeded
    int statusCode;                                         // HTTP status code (0 if network error)
    String errorMessage;                                    // Error description if success == false
    DeserializationError jsonError = DeserializationError::Ok; // only meaningful when success is true
};

class HttpRequestManager
{
private:
    HTTPClient http;

    String BuildQueryString(const std::vector<std::pair<String, String>>& params) const;

    // Parses the just-received response body straight into outDoc. Streams directly from the
    // socket when Content-Length is known (avoids ever holding the whole body as a separate
    // String, which - stacked with the JsonDocument's own allocation - is what was fragmenting
    // the heap enough to break TLS handshakes against RSA-cert hosts). Falls back to buffering
    // via getString() when the length is unknown, since getStream() doesn't decode chunked
    // transfer-encoding on its own.
    DeserializationError ParseJsonResponse(JsonDocument& outDoc);

public:
    // Connection reuse (keep-alive) must stay off: with it on, end() keeps the TLS session - and
    // its ~40KB of mbedTLS buffers - alive between fetches, permanently pinning the largest free
    // heap block at ~40KB, which is too small for a fresh RSA-cert handshake to any *other* host
    // (Open-Meteo/OpenWeatherMap fail with "X509/BIGNUM - Allocation of memory failed").
    // Cost: a full handshake per request, which is fine at our fetch rates (>=10s apart) and runs
    // off the render loop anyway.
    HttpRequestManager() { http.setReuse(false); }
    ~HttpRequestManager() = default;

    [[nodiscard]] HttpResult Get(const String& url, JsonDocument& outDoc, const std::vector<std::pair<String, String>>& params = {}, const std::vector<std::pair<String, String>>& headers = {});
    [[nodiscard]] HttpResult Post(const String& url, JsonDocument& outDoc, const String& body = "", const std::vector<std::pair<String, String>>& headers = {});
};
