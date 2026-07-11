#include "HttpRequestManager.h"

// NOTE: this class intentionally does NOT lock NetworkMutex() itself - callers that also parse
// the response (all of them) must hold NetworkLock across their whole fetch-then-parse sequence
// themselves (see NetworkLock.h), since parsing happens inside Get()/Post() below too.

String HttpRequestManager::BuildQueryString(const std::vector<std::pair<String, String>>& params) const
{
    if (params.empty())
        return "";

    String queryStream = "?";

    bool first = true;
    for (const auto& [key, value] : params)
    {
        if (!first)
            queryStream += "&";

        queryStream += key + "=" + value;

        first = false;
    }

    return queryStream;
}

DeserializationError HttpRequestManager::ParseJsonResponse(JsonDocument& outDoc)
{
    if (http.getSize() >= 0)
        return deserializeJson(outDoc, http.getStream());

    return deserializeJson(outDoc, http.getString());
}

HttpResult HttpRequestManager::Get(const String& url, JsonDocument& outDoc, const std::vector<std::pair<String, String>>& params, const std::vector<std::pair<String, String>>& headers) {
    HttpResult result{ false, 0, "" };

    const String queryParams = BuildQueryString(params);
    const String fullUrl = url + queryParams;

    // TEMP DIAGNOSTIC: TLS handshakes need a large contiguous heap block (~35-45KB on this core's
    // fixed 16KB mbedTLS record buffers). Logging free vs. largest-contiguous-block here tells us
    // whether "X509 Allocation of memory failed" is genuine exhaustion or just fragmentation.
    Serial.printf("[HTTP] GET %s | free heap: %u, largest block: %u\n", fullUrl.c_str(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());

    http.begin(fullUrl);

    // add headers to request
    for (const auto& header : headers) {
        http.addHeader(header.first, header.second);
    }

    // send request and handle response
    int responseCode = http.GET();
    result.statusCode = responseCode;

    if (responseCode > 0) {
        result.success = true;
        result.jsonError = ParseJsonResponse(outDoc);
    }
    else {
        result.success = false;
        result.errorMessage = http.errorToString(responseCode);
        Serial.print("[GET] HTTP Error (");
        Serial.print(responseCode);
        Serial.print("): ");
        Serial.println(result.errorMessage);
    }

    http.end();
    return result;
}

HttpResult HttpRequestManager::Post(const String& url, JsonDocument& outDoc, const String& body, const std::vector<std::pair<String, String>>& headers)
{
    HttpResult result{ false, 0, "" };

    // TEMP DIAGNOSTIC: see the matching comment in Get() above
    Serial.printf("[HTTP] POST %s | free heap: %u, largest block: %u\n", url.c_str(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());

    http.begin(url);

    // add headers to request
    for (const auto& header : headers) {
        http.addHeader(header.first, header.second);
    }

    // send request and handle response
    int responseCode = http.POST(body);
    result.statusCode = responseCode;

    if (responseCode > 0) {
        result.success = true;
        result.jsonError = ParseJsonResponse(outDoc);
    }
    else {
        result.success = false;
        result.errorMessage = http.errorToString(responseCode);
        Serial.print("[POST] HTTP Error (");
        Serial.print(responseCode);
        Serial.print("): ");
        Serial.println(result.errorMessage);
    }

    http.end();
    return result;
}
