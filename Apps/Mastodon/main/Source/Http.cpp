// SPDX-License-Identifier: GPL-3.0-or-later
#include "Http.h"
#include "Status.h"
#include "Text.h"

#include <AppLocalisation.h>
#include <tactility/error.h>
#include <tactility/freertos/task.h>

#include <cstring>

namespace mastodon {
namespace {

constexpr size_t MAX_RESPONSE = 512 * 1024;
constexpr size_t MAX_ERROR_RESPONSE = 4 * 1024;
constexpr uint32_t TIMEOUT_MS = 10000;
/** A server can take a while to answer after it received a photo */
constexpr uint32_t UPLOAD_TIMEOUT_MS = 60000;

const char* failureMessage(HttpClientFailure failure) {
    switch (failure) {
        case HTTP_CLIENT_FAILURE_CERTIFICATE: return tr("Server certificate not trusted");
        case HTTP_CLIENT_FAILURE_TIMEOUT: return tr("Server timed out");
        case HTTP_CLIENT_FAILURE_CANCELLED: return tr("Request cancelled");
        case HTTP_CLIENT_FAILURE_MEMORY: return tr("Out of memory");
        case HTTP_CLIENT_FAILURE_URL: return tr("Invalid server address");
        case HTTP_CLIENT_FAILURE_CONNECT: return tr("Can't connect: check Wi-Fi and the server");
        default: return tr("Network or response error");
    }
}

}

Http::Http() : client(http_client_alloc()) {
    if (client != nullptr) {
        http_client_set_timeout(client, TIMEOUT_MS);
    }
}

Http::~Http() {
    http_client_free(client);
}

bool Http::wait(uint32_t milliseconds) {
    for (uint32_t waited = 0; waited < milliseconds && !cancelled.load(); waited += 100) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return !cancelled.load();
}

void Http::cancel() {
    cancelled = true;
    if (client != nullptr) http_client_cancel(client);
}

HttpResult Http::request(const std::string& origin, const std::string& path, const char* method,
                         const std::string& token, const std::string& body, const std::string& idempotencyKey,
                         const std::string& contentType) {
    HttpResult result;
    if (client == nullptr) {
        result.error = tr("Out of memory");
        return result;
    }
    if (path.empty() || path[0] != '/' || path.find('\r') != std::string::npos ||
        path.find('\n') != std::string::npos) {
        result.error = tr("Invalid request");
        return result;
    }
    http_client_remove_header(client, "Authorization");
    http_client_remove_header(client, "Idempotency-Key");
    if (http_client_set_header(client, "Accept", "application/json") != ERROR_NONE ||
        http_client_set_header(client, "Accept-Encoding", "identity") != ERROR_NONE ||
        http_client_set_header(client, "User-Agent", "Tactility Mastodon") != ERROR_NONE ||
        http_client_set_header(client, "Content-Type",
                               contentType.empty() ? "application/x-www-form-urlencoded" : contentType.c_str()) != ERROR_NONE ||
        (!token.empty() && http_client_set_header(client, "Authorization", ("Bearer " + token).c_str()) != ERROR_NONE) ||
        (!idempotencyKey.empty() &&
         http_client_set_header(client, "Idempotency-Key", idempotencyKey.c_str()) != ERROR_NONE)) {
        result.error = tr("Invalid request headers");
        return result;
    }
    http_client_set_timeout(client, contentType.empty() ? TIMEOUT_MS : UPLOAD_TIMEOUT_MS);
    const bool post = std::strcmp(method, "POST") == 0;
    const error_t sent = http_client_send(client, method, (origin + path).c_str(),
                                          post ? body.data() : nullptr, post ? body.size() : 0);
    if (sent != ERROR_NONE) {
        const HttpClientFailure failure = http_client_get_failure(client);
        result.error = failureMessage(failure);
        // These fail before anything is sent. A dropped connection may come after the server received the post.
        result.uncertain = post && sent != ERROR_INVALID_ARGUMENT && failure != HTTP_CLIENT_FAILURE_URL &&
                           failure != HTTP_CLIENT_FAILURE_CERTIFICATE && failure != HTTP_CLIENT_FAILURE_REQUEST;
        http_client_close(client);
        return result;
    }
    result.status = http_client_get_status_code(client);
    const bool success = result.status >= 200 && result.status < 300;
    const char* encoding = http_client_get_header(client, "Content-Encoding");
    const bool compressed = encoding != nullptr && encoding[0] != '\0' && std::strcmp(encoding, "identity") != 0;
    if (success && compressed) {
        result.error = tr("Compressed response is unsupported");
        result.uncertain = post;
        http_client_close(client);
        return result;
    }
    // An error response is only read for its message, so a small part of it is enough
    const size_t limit = success ? MAX_RESPONSE : (compressed ? 0 : MAX_ERROR_RESPONSE);
    std::string response;
    char buffer[1024];
    int count = 0;
    bool tooLarge = false;
    while (limit > 0 && response.size() <= limit && (count = http_client_read(client, buffer, sizeof(buffer))) > 0) {
        response.append(buffer, static_cast<size_t>(count));
        tooLarge = response.size() > limit;
    }
    if (!success) {
        std::string serverMessage;
        if (!tooLarge && count >= 0) jsonObjectString(response, "error", serverMessage);
        result.error = httpStatusMessage(result.status, serverMessage);
        // A server error may come after the post was stored, a client error (4xx) means it was refused
        result.uncertain = post && result.status >= 500;
    } else if (tooLarge) {
        result.error = tr("Server response too large");
        result.uncertain = post;
    } else if (count < 0) {
        result.error = failureMessage(http_client_get_failure(client));
        result.uncertain = post;
    } else {
        result.body = std::move(response);
    }
    http_client_close(client);
    return result;
}

}
