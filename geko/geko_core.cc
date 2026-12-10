#include "geko_core.h"

#include <cstdlib>
#include <cstring>
#include <sys/time.h>

#include <esp_log.h>
#include <esp_netif.h>
#include <esp_netif_sntp.h>
#include <esp_random.h>
#include <lvgl.h>

#include "application.h"
#include "assets/lang_config.h"
#include "audio_codec.h"
#include "backlight.h"
#include "board.h"
#include "display/display.h"
#include "mcp_server.h"
#include "settings.h"

#define TAG "Geko"

using geko::Item;

namespace {

constexpr size_t kMaxItems = 20;
constexpr size_t kMaxText = 80;
constexpr size_t kMaxChat = 30;

void ApplyCountry(const std::string& code) {
    const auto* c = geko::FindCountry(code);
    setenv("TZ", c ? c->tz : "<-05>5", 1);
    tzset();
}

bool TimeIsValid(const struct tm& t) { return t.tm_year >= 2025 - 1900; }

std::string LocalNow(const char* format) {
    time_t now = time(nullptr);
    struct tm local;
    localtime_r(&now, &local);
    char buf[40];
    strftime(buf, sizeof(buf), format, &local);
    return buf;
}

std::string IpAddress() {
    esp_netif_t* netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t info;
    if (netif == nullptr || esp_netif_get_ip_info(netif, &info) != ESP_OK) return "";
    char buf[16];
    snprintf(buf, sizeof(buf), IPSTR, IP2STR(&info.ip));
    return buf;
}

std::string GetStr(const cJSON* json, const char* key) {
    const cJSON* item = cJSON_GetObjectItem(json, key);
    return cJSON_IsString(item) ? item->valuestring : "";
}

int GetInt(const cJSON* json, const char* key, int fallback) {
    const cJSON* item = cJSON_GetObjectItem(json, key);
    return cJSON_IsNumber(item) ? item->valueint : fallback;
}

cJSON* ItemToJson(const Item& i) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", i.id);
    cJSON_AddNumberToObject(o, "type", i.type);
    cJSON_AddNumberToObject(o, "hour", i.hour);
    cJSON_AddNumberToObject(o, "minute", i.minute);
    cJSON_AddNumberToObject(o, "days", i.days);
    cJSON_AddNumberToObject(o, "at", static_cast<double>(i.at));
    cJSON_AddBoolToObject(o, "enabled", i.enabled);
    cJSON_AddStringToObject(o, "text", i.text.c_str());
    return o;
}

std::string Dump(cJSON* root) {
    char* raw = cJSON_PrintUnformatted(root);
    std::string out = raw ? raw : "{}";
    cJSON_free(raw);
    cJSON_Delete(root);
    return out;
}

}  // namespace

void GekoCore::Init(Display* display) {
    display_ = display;
    Load();
    ApplyCountry(country_);
    RegisterTools();

    esp_timer_create_args_t tick = {};
    tick.callback = [](void*) {
        Application::GetInstance().Schedule([]() { GekoCore::Get().Tick(); });
    };
    tick.name = "geko_tick";
    ESP_ERROR_CHECK(esp_timer_create(&tick, &tick_timer_));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer_, 1000000));
}

void GekoCore::OnConnected() {
    Application::GetInstance().Schedule([this]() {
        if (!connected_once_) {
            connected_once_ = true;
            esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            esp_netif_sntp_init(&config);
        }
        GekoWebStart();
        std::string info = "Geko: http://" + IpAddress() + "  PIN " + pin_;
        ESP_LOGI(TAG, "%s", info.c_str());
        pending_.push_back(info);
    });
}

void GekoCore::OnConfigMode() { GekoWebStop(); }

void GekoCore::Load() {
    Settings s("geko", true);
    country_ = s.GetString("country", "CO");
    pin_ = s.GetString("pin", "");
    if (pin_.size() != 6) {
        pin_ = std::to_string(100000 + esp_random() % 900000);
        s.SetString("pin", pin_);
    }
    water_minutes_ = s.GetInt("water", 0);
    night_dim_ = s.GetBool("night", true);

    cJSON* array = cJSON_Parse(s.GetString("items", "[]").c_str());
    const cJSON* o = nullptr;
    cJSON_ArrayForEach(o, array) {
        Item i;
        i.id = GetInt(o, "id", 0);
        i.type = GetInt(o, "type", 0);
        i.hour = GetInt(o, "hour", 0);
        i.minute = GetInt(o, "minute", 0);
        i.days = GetInt(o, "days", 127);
        const cJSON* at = cJSON_GetObjectItem(o, "at");
        i.at = cJSON_IsNumber(at) ? static_cast<int64_t>(at->valuedouble) : 0;
        i.enabled = cJSON_IsTrue(cJSON_GetObjectItem(o, "enabled"));
        i.text = GetStr(o, "text");
        if (i.id >= next_id_) next_id_ = i.id + 1;
        items_.push_back(i);
    }
    cJSON_Delete(array);
}

void GekoCore::SaveLocked() {
    // Los recordatorios ya cumplidos se borran
    std::erase_if(items_, [](const Item& i) { return i.type == geko::kReminder && !i.enabled; });
    cJSON* array = cJSON_CreateArray();
    for (const auto& i : items_) cJSON_AddItemToArray(array, ItemToJson(i));
    Settings s("geko", true);
    s.SetString("items", Dump(array));
}

std::string GekoCore::AddItemLocked(Item item, bool& ok) {
    if (items_.size() >= kMaxItems) {
        ok = false;
        return "No caben más de 20 alarmas y recordatorios. Borra alguno.";
    }
    if (item.text.size() > kMaxText) {
        size_t cut = kMaxText;
        while (cut > 0 && (item.text[cut] & 0xC0) == 0x80) cut--;  // no partir tildes
        item.text.resize(cut);
    }
    item.id = next_id_++;
    items_.push_back(item);
    SaveLocked();
    ok = true;
    return "Guardado con el número " + std::to_string(item.id);
}

std::string GekoCore::Command(const cJSON* json, bool& ok) {
    ok = true;
    const std::string cmd = GetStr(json, "cmd");
    const std::string text = GetStr(json, "text");
    const time_t now = time(nullptr);

    if (cmd == "stop") {
        Application::GetInstance().Schedule([this]() { StopRinging(); });
        return "Listo";
    }
    if (cmd == "volume") {
        int v = GetInt(json, "value", -1);
        if (v < 0 || v > 100) { ok = false; return "Volumen entre 0 y 100"; }
        Application::GetInstance().Schedule([this, v]() { SetVolume(v); });
        return "Volumen " + std::to_string(v);
    }
    if (cmd == "brightness") {
        int v = GetInt(json, "value", -1);
        if (v < 5 || v > 100) { ok = false; return "Brillo entre 5 y 100"; }
        Application::GetInstance().Schedule([v]() {
            if (auto* light = Board::GetInstance().GetBacklight()) light->SetBrightness(v, true);
        });
        return "Brillo " + std::to_string(v);
    }
    if (cmd == "say") {
        if (text.empty()) { ok = false; return "Falta el texto"; }
        std::lock_guard<std::mutex> lock(mutex_);
        if (pending_.size() < 5) pending_.push_back(text.substr(0, 200));
        return "Mensaje enviado a la pantalla";
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (cmd == "add_alarm") {
        Item i;
        i.type = geko::kAlarm;
        i.hour = GetInt(json, "hour", -1);
        i.minute = GetInt(json, "minute", -1);
        i.days = GetInt(json, "days", 127);
        i.text = text.empty() ? "Alarma" : text;
        if (i.hour < 0 || i.hour > 23 || i.minute < 0 || i.minute > 59 || i.days < 0 || i.days > 127) {
            ok = false;
            return "Hora no válida";
        }
        return AddItemLocked(i, ok);
    }
    if (cmd == "add_reminder") {
        Item i;
        i.type = geko::kReminder;
        i.text = text.empty() ? "Recordatorio" : text;
        struct tm local;
        localtime_r(&now, &local);
        if (!TimeIsValid(local)) { ok = false; return "Todavía no tengo la hora"; }
        int minutes = GetInt(json, "minutes", 0);
        if (minutes > 0 && minutes <= 525600) i.at = now + minutes * 60LL;
        else i.at = geko::ParseLocalDateTime(GetStr(json, "when"));
        if (i.at <= now) { ok = false; return "La fecha debe ser futura (AAAA-MM-DD HH:MM)"; }
        return AddItemLocked(i, ok);
    }
    if (cmd == "delete") {
        int id = GetInt(json, "id", 0);
        if (std::erase_if(items_, [id](const Item& i) { return i.id == id; }) == 0) {
            ok = false;
            return "No existe ese número";
        }
        SaveLocked();
        return "Borrado";
    }
    if (cmd == "country") {
        std::string code = GetStr(json, "code");
        if (!geko::FindCountry(code)) { ok = false; return "País no disponible"; }
        country_ = code;
        ApplyCountry(country_);
        Settings s("geko", true);
        s.SetString("country", country_);
        return "Hora actual: " + LocalNow("%H:%M");
    }
    if (cmd == "water") {
        int m = GetInt(json, "minutes", 0);
        if (m != 0 && (m < 15 || m > 240)) { ok = false; return "Entre 15 y 240 minutos, o 0"; }
        water_minutes_ = m;
        next_water_ = 0;
        Settings s("geko", true);
        s.SetInt("water", m);
        return m ? "Te recordaré tomar agua" : "Recordatorio de agua apagado";
    }
    if (cmd == "pomodoro") {
        bool on = cJSON_IsTrue(cJSON_GetObjectItem(json, "on"));
        pomodoro_phase_ = on ? 1 : 0;
        pomodoro_end_ = now + 25 * 60;
        return on ? "Pomodoro iniciado: 25 minutos de concentración" : "Pomodoro detenido";
    }
    if (cmd == "options") {
        Settings s("geko", true);
        const cJSON* wake = cJSON_GetObjectItem(json, "only_wake");
        if (cJSON_IsBool(wake)) s.SetBool("only_wake", cJSON_IsTrue(wake));
        const cJSON* night = cJSON_GetObjectItem(json, "night");
        if (cJSON_IsBool(night)) {
            night_dim_ = cJSON_IsTrue(night);
            s.SetBool("night", night_dim_);
        }
        return "Opciones guardadas";
    }
    ok = false;
    return "Orden desconocida";
}

std::string GekoCore::StateJson() {
    auto& board = Board::GetInstance();
    cJSON* root = cJSON_CreateObject();
    std::lock_guard<std::mutex> lock(mutex_);
    cJSON_AddStringToObject(root, "time", LocalNow("%H:%M:%S").c_str());
    cJSON_AddStringToObject(root, "date", LocalNow("%Y-%m-%d").c_str());
    cJSON_AddStringToObject(root, "country", country_.c_str());
    cJSON_AddNumberToObject(root, "volume", board.GetAudioCodec()->output_volume());
    auto* light = board.GetBacklight();
    cJSON_AddNumberToObject(root, "brightness", light ? light->brightness() : 100);
    cJSON_AddNumberToObject(root, "water", water_minutes_);
    cJSON_AddNumberToObject(root, "pomodoro", pomodoro_phase_);
    cJSON_AddBoolToObject(root, "night", night_dim_);
    Settings s("geko");
    cJSON_AddBoolToObject(root, "only_wake", s.GetBool("only_wake", true));

    cJSON* countries = cJSON_AddArrayToObject(root, "countries");
    for (const auto& c : geko::kCountries) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "code", c.code);
        cJSON_AddStringToObject(o, "name", c.name);
        cJSON_AddItemToArray(countries, o);
    }
    cJSON* items = cJSON_AddArrayToObject(root, "items");
    for (const auto& i : items_) cJSON_AddItemToArray(items, ItemToJson(i));
    cJSON* chat = cJSON_AddArrayToObject(root, "chat");
    for (const auto& line : chat_) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "role", line.first.c_str());
        cJSON_AddStringToObject(o, "text", line.second.c_str());
        cJSON_AddItemToArray(chat, o);
    }
    cJSON* events = cJSON_AddArrayToObject(root, "events");
    for (const auto& e : events_) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "seq", e.first);
        cJSON_AddStringToObject(o, "text", e.second.c_str());
        cJSON_AddItemToArray(events, o);
    }
    return Dump(root);
}

void GekoCore::AddChat(const char* role, const char* text) {
    if (role == nullptr || text == nullptr || text[0] == '\0' || strcmp(role, "system") == 0) return;
    std::lock_guard<std::mutex> lock(mutex_);
    chat_.emplace_back(role, text);
    while (chat_.size() > kMaxChat) chat_.pop_front();
}

void GekoCore::SetVolume(int volume) {
    auto* codec = Board::GetInstance().GetAudioCodec();
    codec->SetOutputVolume(volume);
    std::string msg = std::string(Lang::Strings::VOLUME) + std::to_string(volume) + "%";
    if (volume == 100) msg += " MAX";
    if (volume == 0) msg += " MIN";
    display_->ShowNotification(msg, 2000);
    ShowVolumeBar(volume);
}

void GekoCore::ChangeVolume(int delta) {
    int current = Board::GetInstance().GetAudioCodec()->output_volume();
    SetVolume(geko::StepVolume(current, delta));
}

void GekoCore::ShowVolumeBar(int volume) {
    if (bar_timer_ == nullptr) {
        esp_timer_create_args_t args = {};
        args.callback = [](void*) {
            Application::GetInstance().Schedule([]() {
                auto& core = GekoCore::Get();
                DisplayLockGuard lock(core.display_);
                if (core.bar_) lv_obj_add_flag(static_cast<lv_obj_t*>(core.bar_), LV_OBJ_FLAG_HIDDEN);
            });
        };
        args.name = "geko_bar";
        ESP_ERROR_CHECK(esp_timer_create(&args, &bar_timer_));
    }
    {
        DisplayLockGuard lock(display_);
        if (bar_ == nullptr) {
            lv_obj_t* bar = lv_bar_create(lv_layer_top());
            lv_obj_set_size(bar, lv_pct(80), 18);
            lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -14);
            lv_bar_set_range(bar, 0, 100);
            lv_obj_set_style_bg_color(bar, lv_color_hex(0x223322), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(bar, lv_color_hex(0xA6FF3D), LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
            bar_ = bar;
        }
        lv_obj_t* bar = static_cast<lv_obj_t*>(bar_);
        lv_bar_set_value(bar, volume, LV_ANIM_OFF);
        lv_obj_remove_flag(bar, LV_OBJ_FLAG_HIDDEN);
    }
    esp_timer_stop(bar_timer_);
    ESP_ERROR_CHECK(esp_timer_start_once(bar_timer_, 2000000));
}

void GekoCore::Ring(const std::string& text) {
    ringing_text_ = text;
    ring_seconds_ = 60;
}

bool GekoCore::StopRinging() {
    if (ring_seconds_ <= 0) return false;
    ring_seconds_ = 0;
    display_->SetChatMessage("system", "");
    display_->SetEmotion("happy");
    return true;
}

// Se ejecuta cada segundo en la tarea principal
void GekoCore::Tick() {
    auto& app = Application::GetInstance();
    const bool idle = app.GetDeviceState() == kDeviceStateIdle;
    const time_t now = time(nullptr);
    struct tm local;
    localtime_r(&now, &local);

    std::string message;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (TimeIsValid(local)) {
            bool changed = false;
            for (auto& i : items_) {
                if (!geko::CheckDue(i, now, local)) continue;
                changed |= !i.enabled;
                pending_.push_back("!" + i.text);
            }
            if (changed) SaveLocked();

            if (pomodoro_phase_ != 0 && now >= pomodoro_end_) {
                pomodoro_phase_ = pomodoro_phase_ == 1 ? 2 : 1;
                pomodoro_end_ = now + (pomodoro_phase_ == 1 ? 25 : 5) * 60;
                pending_.push_back(pomodoro_phase_ == 2 ? "!Pomodoro: descansa 5 minutos"
                                                        : "!Pomodoro: a concentrarse 25 minutos");
            }
            if (water_minutes_ > 0 && local.tm_hour >= 8 && local.tm_hour < 22) {
                if (next_water_ == 0) next_water_ = now + water_minutes_ * 60;
                if (now >= next_water_) {
                    next_water_ = now + water_minutes_ * 60;
                    pending_.push_back("!Hora de tomar agua");
                }
            }
        }
        // Los avisos esperan a que no haya conversación en curso
        if (idle && ring_seconds_ <= 0 && !pending_.empty()) {
            message = pending_.front();
            pending_.pop_front();
            if (message[0] == '!') {
                events_.emplace_back(++event_seq_, message.substr(1));
                if (events_.size() > 10) events_.erase(events_.begin());
            }
        }
    }

    if (!message.empty()) {
        if (message[0] == '!') {
            Ring(message.substr(1));
        } else {
            display_->SetEmotion("happy");
            display_->SetChatMessage("system", message.c_str());
            app.PlaySound(Lang::Sounds::OGG_POPUP);
            idle_seconds_ = 0;
        }
    }

    if (ring_seconds_ > 0) {
        if (!idle) {
            ring_seconds_ = 0;  // al hablarle a Geko se apaga la alarma
        } else {
            if (ring_seconds_ % 3 == 0) {
                display_->SetEmotion("alarm");
                display_->SetChatMessage("system", ringing_text_.c_str());
                app.PlaySound(Lang::Sounds::OGG_VIBRATION);
            }
            if (--ring_seconds_ == 0) {
                display_->SetChatMessage("system", "");
                display_->SetEmotion("neutral");
            }
        }
        return;
    }

    if (idle && TimeIsValid(local)) Companion(now, local);
    else idle_seconds_ = 0;
}

// Geko "vivo": cambia de expresión mientras te acompaña
void GekoCore::Companion(time_t now, const struct tm& local) {
    const bool night = local.tm_hour >= 22 || local.tm_hour < 6;
    if (auto* light = Board::GetInstance().GetBacklight()) {
        if (night_dim_ && night && !dimmed_) {
            light->SetBrightness(15);
            dimmed_ = true;
        } else if ((!night || !night_dim_) && dimmed_) {
            light->RestoreBrightness();
            dimmed_ = false;
        }
    }
    idle_seconds_++;
    if (night) {
        if (idle_seconds_ % 60 == 30) display_->SetEmotion("sleepy");
        return;
    }
    if (idle_seconds_ % 45 == 0) {
        static const char* const faces[] = {"happy", "winking", "relaxed", "thinking", "cool", "silly"};
        display_->SetEmotion(faces[esp_random() % 6]);
    } else if (idle_seconds_ % 45 == 8) {
        display_->SetEmotion("neutral");
    }
    if (idle_seconds_ % 900 == 0 && strncmp(Lang::CODE, "es", 2) == 0) {
        static const char* const lines[] = {
            "Aquí estoy por si quieres charlar", "Estira la espalda un momento",
            "Lo estás haciendo bien", "Di «Geko» y cuéntame tu día"};
        display_->SetChatMessage("system", lines[esp_random() % 4]);
    }
}

void GekoCore::RegisterTools() {
    auto& mcp = McpServer::GetInstance();
    auto run = [this](cJSON* json) -> ToolResult {
        bool ok = false;
        std::string result = Command(json, ok);
        cJSON_Delete(json);
        if (!ok) return std::unexpected(result);
        return ReturnValue(result);
    };
    auto make = [](const char* cmd) {
        cJSON* json = cJSON_CreateObject();
        cJSON_AddStringToObject(json, "cmd", cmd);
        return json;
    };

    mcp.AddTool("self.geko.set_alarm",
                "Create an alarm in 24h format. days is a bit mask: Sunday=1, Monday=2, Tuesday=4, "
                "Wednesday=8, Thursday=16, Friday=32, Saturday=64; 127=every day, 62=Monday to "
                "Friday, 0=only once.",
                PropertyList({Property("hour", kPropertyTypeInteger, 0, 23),
                              Property("minute", kPropertyTypeInteger, 0, 59),
                              Property("days", kPropertyTypeInteger, 0, 0, 127),
                              Property("text", kPropertyTypeString, std::string("Alarma"))}),
                [run, make](const PropertyList& p) -> ToolResult {
                    cJSON* j = make("add_alarm");
                    cJSON_AddNumberToObject(j, "hour", p["hour"].value<int>());
                    cJSON_AddNumberToObject(j, "minute", p["minute"].value<int>());
                    cJSON_AddNumberToObject(j, "days", p["days"].value<int>());
                    cJSON_AddStringToObject(j, "text", p["text"].value<std::string>().c_str());
                    return run(j);
                });

    mcp.AddTool("self.geko.set_reminder",
                "Create a reminder or timer. Use minutes (from now), or set minutes=0 and give when "
                "as 'YYYY-MM-DD HH:MM' local time.",
                PropertyList({Property("text", kPropertyTypeString),
                              Property("minutes", kPropertyTypeInteger, 0, 0, 525600),
                              Property("when", kPropertyTypeString, std::string(""))}),
                [run, make](const PropertyList& p) -> ToolResult {
                    cJSON* j = make("add_reminder");
                    cJSON_AddStringToObject(j, "text", p["text"].value<std::string>().c_str());
                    cJSON_AddNumberToObject(j, "minutes", p["minutes"].value<int>());
                    cJSON_AddStringToObject(j, "when", p["when"].value<std::string>().c_str());
                    return run(j);
                });

    mcp.AddTool("self.geko.get_status",
                "Get the user's local date and time, alarms, reminders and settings.",
                PropertyList(), [this](const PropertyList&) -> ToolResult {
                    cJSON* state = cJSON_Parse(StateJson().c_str());
                    cJSON_DeleteItemFromObject(state, "countries");
                    cJSON_DeleteItemFromObject(state, "chat");
                    cJSON_DeleteItemFromObject(state, "events");
                    return ReturnValue(Dump(state));
                });

    mcp.AddTool("self.geko.delete_item", "Delete an alarm or reminder by its id.",
                PropertyList({Property("id", kPropertyTypeInteger)}),
                [run, make](const PropertyList& p) -> ToolResult {
                    cJSON* j = make("delete");
                    cJSON_AddNumberToObject(j, "id", p["id"].value<int>());
                    return run(j);
                });

    mcp.AddTool("self.geko.stop_alarm", "Stop the alarm that is ringing.", PropertyList(),
                [run, make](const PropertyList&) -> ToolResult { return run(make("stop")); });

    mcp.AddTool("self.geko.pomodoro", "Start or stop the 25/5 pomodoro focus timer.",
                PropertyList({Property("on", kPropertyTypeBoolean)}),
                [run, make](const PropertyList& p) -> ToolResult {
                    cJSON* j = make("pomodoro");
                    cJSON_AddBoolToObject(j, "on", p["on"].value<bool>());
                    return run(j);
                });

    mcp.AddTool("self.geko.water_reminder",
                "Remind the user to drink water every N minutes (15-240). 0 turns it off.",
                PropertyList({Property("minutes", kPropertyTypeInteger, 0, 240)}),
                [run, make](const PropertyList& p) -> ToolResult {
                    cJSON* j = make("water");
                    cJSON_AddNumberToObject(j, "minutes", p["minutes"].value<int>());
                    return run(j);
                });

    mcp.AddTool("self.geko.set_country",
                "Change the clock time zone by country code: CO, PE, EC, PA, MX, GT, CR, VE, BO, DO, "
                "CL, AR, UY, PY, BR, US-E, US-P, ES, PT, GB, JP.",
                PropertyList({Property("code", kPropertyTypeString)}),
                [run, make](const PropertyList& p) -> ToolResult {
                    cJSON* j = make("country");
                    cJSON_AddStringToObject(j, "code", p["code"].value<std::string>().c_str());
                    return run(j);
                });
}
