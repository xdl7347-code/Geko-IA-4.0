// Lógica pura de Geko (sin dependencias del ESP32, se puede probar en el PC)
#pragma once
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>

namespace geko {

enum ItemType { kAlarm = 0, kReminder = 1 };

struct Item {
    int id = 0;
    int type = kAlarm;
    int hour = 0;
    int minute = 0;
    int days = 127;          // bit0 = domingo ... bit6 = sábado. 0 = una sola vez
    int64_t at = 0;          // recordatorio: instante UTC
    bool enabled = true;
    int64_t last_minute = 0; // evita que una alarma suene dos veces en el mismo minuto
    std::string text;
};

// Devuelve true si debe sonar ahora. Modifica el elemento (lo marca o desactiva).
inline bool CheckDue(Item& item, time_t now, const struct tm& local) {
    if (!item.enabled) return false;
    if (item.type == kReminder) {
        if (now < item.at) return false;
        item.enabled = false;
        return true;
    }
    if (local.tm_hour != item.hour || local.tm_min != item.minute) return false;
    if (item.days != 0 && !(item.days & (1 << local.tm_wday))) return false;
    int64_t minute = now / 60;
    if (item.last_minute == minute) return false;
    item.last_minute = minute;
    if (item.days == 0) item.enabled = false;
    return true;
}

// "2026-12-24 18:30" (hora local según TZ) -> instante UTC. 0 si no es válido.
inline int64_t ParseLocalDateTime(const std::string& s) {
    int y, mo, d, h, mi;
    char sep;
    if (sscanf(s.c_str(), "%d-%d-%d%c%d:%d", &y, &mo, &d, &sep, &h, &mi) != 6) return 0;
    if (y < 2025 || y > 2099 || mo < 1 || mo > 12 || d < 1 || d > 31 ||
        h < 0 || h > 23 || mi < 0 || mi > 59) return 0;
    struct tm t = {};
    t.tm_year = y - 1900;
    t.tm_mon = mo - 1;
    t.tm_mday = d;
    t.tm_hour = h;
    t.tm_min = mi;
    t.tm_isdst = -1;
    time_t r = mktime(&t);
    if (r == (time_t)-1 || t.tm_mday != d) return 0;  // p. ej. 31 de febrero
    return r;
}

inline int StepVolume(int current, int delta) {
    int v = current + delta;
    return v < 0 ? 0 : (v > 100 ? 100 : v);
}

struct Country { const char* code; const char* name; const char* tz; };

inline const Country kCountries[] = {
    {"CO", "Colombia", "<-05>5"},
    {"PE", "Perú", "<-05>5"},
    {"EC", "Ecuador", "<-05>5"},
    {"PA", "Panamá", "<-05>5"},
    {"MX", "México (centro)", "CST6"},
    {"GT", "Guatemala", "CST6"},
    {"CR", "Costa Rica", "CST6"},
    {"VE", "Venezuela", "<-04>4"},
    {"BO", "Bolivia", "<-04>4"},
    {"DO", "Rep. Dominicana", "<-04>4"},
    {"CL", "Chile (continental)", "<-04>4<-03>,M9.1.6/24,M4.1.6/24"},
    {"AR", "Argentina", "<-03>3"},
    {"UY", "Uruguay", "<-03>3"},
    {"PY", "Paraguay", "<-03>3"},
    {"BR", "Brasil (Brasilia)", "<-03>3"},
    {"US-E", "EE. UU. (Este)", "EST5EDT,M3.2.0,M11.1.0"},
    {"US-P", "EE. UU. (Pacífico)", "PST8PDT,M3.2.0,M11.1.0"},
    {"ES", "España (península)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"PT", "Portugal", "WET0WEST,M3.5.0/1,M10.5.0"},
    {"GB", "Reino Unido", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"JP", "Japón", "JST-9"},
};

inline const Country* FindCountry(const std::string& code) {
    for (const auto& c : kCountries)
        if (code == c.code) return &c;
    return nullptr;
}

}  // namespace geko
