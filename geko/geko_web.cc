// Página de control de Geko, servida por la propia ESP32 en la red local
#include <cstring>
#include <string>

#include <cJSON.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "geko_core.h"
#include "geko_page.h"

#define TAG "GekoWeb"

namespace {

httpd_handle_t server = nullptr;

bool Authorized(httpd_req_t* req) {
    char pin[16] = {};
    if (httpd_req_get_hdr_value_str(req, "X-Pin", pin, sizeof(pin)) == ESP_OK &&
        GekoCore::Get().pin() == pin) {
        return true;
    }
    vTaskDelay(pdMS_TO_TICKS(500));  // frena los intentos de adivinar el PIN
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_sendstr(req, "{\"ok\":false,\"message\":\"PIN incorrecto\"}");
    return false;
}

esp_err_t Index(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, kGekoPage, HTTPD_RESP_USE_STRLEN);
}

esp_err_t State(httpd_req_t* req) {
    httpd_resp_set_type(req, "application/json");
    if (!Authorized(req)) return ESP_OK;
    std::string body = GekoCore::Get().StateJson();
    return httpd_resp_send(req, body.c_str(), body.size());
}

esp_err_t Command(httpd_req_t* req) {
    httpd_resp_set_type(req, "application/json");
    if (!Authorized(req)) return ESP_OK;
    if (req->content_len == 0 || req->content_len > 1024) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "tamano no valido");
    }
    std::string body(req->content_len, '\0');
    size_t got = 0;
    while (got < body.size()) {
        int n = httpd_req_recv(req, body.data() + got, body.size() - got);
        if (n <= 0) return ESP_FAIL;
        got += n;
    }
    cJSON* json = cJSON_Parse(body.c_str());
    if (json == nullptr) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "JSON no valido");
    bool ok = false;
    std::string message = GekoCore::Get().Command(json, ok);
    cJSON_Delete(json);

    cJSON* out = cJSON_CreateObject();
    cJSON_AddBoolToObject(out, "ok", ok);
    cJSON_AddStringToObject(out, "message", message.c_str());
    char* raw = cJSON_PrintUnformatted(out);
    esp_err_t err = httpd_resp_sendstr(req, raw ? raw : "{}");
    cJSON_free(raw);
    cJSON_Delete(out);
    return err;
}

void Register(const char* uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t*)) {
    httpd_uri_t route = {};
    route.uri = uri;
    route.method = method;
    route.handler = handler;
    httpd_register_uri_handler(server, &route);
}

}  // namespace

void GekoWebStart() {
    if (server != nullptr) return;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.max_open_sockets = 3;
    config.lru_purge_enable = true;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo iniciar la página web");
        server = nullptr;
        return;
    }
    Register("/", HTTP_GET, Index);
    Register("/api/state", HTTP_GET, State);
    Register("/api/cmd", HTTP_POST, Command);
}

void GekoWebStop() {
    if (server != nullptr) {
        httpd_stop(server);
        server = nullptr;
    }
}
