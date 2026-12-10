#pragma once
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include <cJSON.h>
#include <esp_timer.h>

#include "geko_logic.h"

class Display;

// Funciones propias de Geko: hora, alarmas, recordatorios, compañía y volumen
class GekoCore {
public:
    static GekoCore& Get() { static GekoCore core; return core; }

    void Init(Display* display);
    void OnConnected();
    void OnConfigMode();

    void ChangeVolume(int delta);
    void SetVolume(int volume);
    bool StopRinging();                       // true si había algo sonando
    void AddChat(const char* role, const char* text);

    // Ejecuta una orden ({"cmd":"..."}). La usan la página web y la IA.
    std::string Command(const cJSON* json, bool& ok);
    std::string StateJson();
    const std::string& pin() const { return pin_; }

private:
    GekoCore() = default;
    void Load();
    void SaveLocked();
    void Tick();
    void Companion(time_t now, const struct tm& local);
    void Ring(const std::string& text);
    void ShowVolumeBar(int volume);
    void RegisterTools();
    std::string AddItemLocked(geko::Item item, bool& ok);

    std::mutex mutex_;
    Display* display_ = nullptr;
    std::vector<geko::Item> items_;
    std::deque<std::pair<std::string, std::string>> chat_;
    std::deque<std::string> pending_;         // avisos esperando a que Geko esté libre
    std::vector<std::pair<int, std::string>> events_;
    int next_id_ = 1;
    int event_seq_ = 0;
    std::string country_ = "CO";
    std::string pin_;
    std::string ringing_text_;
    int ring_seconds_ = 0;
    int water_minutes_ = 0;
    int64_t next_water_ = 0;
    int pomodoro_phase_ = 0;                  // 0 apagado, 1 trabajo, 2 descanso
    int64_t pomodoro_end_ = 0;
    int idle_seconds_ = 0;
    bool night_dim_ = true;
    bool dimmed_ = false;
    bool connected_once_ = false;
    esp_timer_handle_t tick_timer_ = nullptr;
    esp_timer_handle_t bar_timer_ = nullptr;
    void* bar_ = nullptr;                     // lv_obj_t*
};

void GekoWebStart();
void GekoWebStop();
