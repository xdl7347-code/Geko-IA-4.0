#pragma once
// ===================== GEKO IA - CARA DE ROBOT ANIMADA =====================
// Port del "Pack de animaciones" (visor azul, ojos blancos, 21 expresiones).
// Dibuja con un rasterizador propio en un buffer RGB565 de 240x240 que se muestra en un canvas LVGL.
#include <lvgl.h>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_timer.h>

namespace geko_gfx {

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
inline uint16_t dim565(uint16_t c, int n, int d) {
    int r = ((c >> 11) & 31) * n / d, g = ((c >> 5) & 63) * n / d, b = (c & 31) * n / d;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

struct Raster {
    uint16_t* b = nullptr;
    int W = 240, H = 240;

    void span(int y, int x0, int x1, uint16_t c) {
        if (y < 0 || y >= H) return;
        if (x0 < 0) x0 = 0;
        if (x1 >= W) x1 = W - 1;
        uint16_t* p = b + y * W;
        for (int x = x0; x <= x1; x++) p[x] = c;
    }
    void clear(uint16_t c) {
        for (int i = 0; i < W * H; i++) b[i] = c;
    }
    void rect(int x, int y, int w, int h, uint16_t c) {
        for (int j = 0; j < h; j++) span(y + j, x, x + w - 1, c);
    }
    void ellipse(float cx, float cy, float rx, float ry, uint16_t c) {
        if (rx < 0.5f) rx = 0.5f;
        if (ry < 0.5f) ry = 0.5f;
        int y0 = (int)floorf(cy - ry), y1 = (int)ceilf(cy + ry);
        for (int y = y0; y <= y1; y++) {
            float dy = (y + 0.5f - cy) / ry;
            float q = 1.0f - dy * dy;
            if (q < 0) continue;
            float xs = rx * sqrtf(q);
            span(y, (int)ceilf(cx - xs - 0.5f), (int)floorf(cx + xs - 0.5f), c);
        }
    }
    void circle(float cx, float cy, float r, uint16_t c) { ellipse(cx, cy, r, r, c); }
    void roundRect(int x, int y, int w, int h, int r, uint16_t c) {
        if (r > w / 2) r = w / 2;
        if (r > h / 2) r = h / 2;
        for (int j = 0; j < h; j++) {
            float inset = 0;
            if (j < r) {
                float d = r - j - 0.5f;
                inset = r - sqrtf(fmaxf(0.0f, (float)r * r - d * d));
            } else if (j >= h - r) {
                float d = j - (h - r) + 0.5f;
                inset = r - sqrtf(fmaxf(0.0f, (float)r * r - d * d));
            }
            span(y + j, x + (int)ceilf(inset), x + w - 1 - (int)ceilf(inset), c);
        }
    }
    void triangle(float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c) {
        float xs[3] = {x0, x1, x2}, ys[3] = {y0, y1, y2};
        int ymin = (int)floorf(fminf(y0, fminf(y1, y2)));
        int ymax = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
        for (int y = ymin; y <= ymax; y++) {
            float yc = y + 0.5f, lo = 1e9f, hi = -1e9f;
            for (int e = 0; e < 3; e++) {
                int a = e, d = (e + 1) % 3;
                float ya = ys[a], yb = ys[d];
                if (ya == yb) continue;
                if ((yc >= ya && yc < yb) || (yc >= yb && yc < ya)) {
                    float t = (yc - ya) / (yb - ya);
                    float x = xs[a] + t * (xs[d] - xs[a]);
                    if (x < lo) lo = x;
                    if (x > hi) hi = x;
                }
            }
            if (lo <= hi) span(y, (int)ceilf(lo - 0.5f), (int)floorf(hi - 0.5f), c);
        }
    }
    // Anillo entre r0 y r1, de a0 a a1 grados (0 = derecha, sentido horario, y hacia abajo)
    void arc(float cx, float cy, float r0, float r1, float a0, float a1, uint16_t c) {
        float ri = fminf(r0, r1), ro = fmaxf(r0, r1);
        float s = fmodf(a0, 360.0f);
        if (s < 0) s += 360.0f;
        float spanA = a1 - a0;
        if (spanA >= 360.0f) spanA = 360.0f;
        int y0 = (int)floorf(cy - ro), y1 = (int)ceilf(cy + ro);
        int x0 = (int)floorf(cx - ro), x1 = (int)ceilf(cx + ro);
        for (int y = y0; y <= y1; y++) {
            if (y < 0 || y >= H) continue;
            for (int x = x0; x <= x1; x++) {
                if (x < 0 || x >= W) continue;
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float d2 = dx * dx + dy * dy;
                if (d2 > ro * ro || d2 < ri * ri) continue;
                float a = atan2f(dy, dx) * 57.29578f;
                float rel = fmodf(a - s, 360.0f);
                if (rel < 0) rel += 360.0f;
                if (rel <= spanA) b[y * W + x] = c;
            }
        }
    }
    // Linea con puntas redondas, de radio r
    void line(float x0, float y0, float x1, float y1, float r, uint16_t c) {
        int xa = (int)floorf(fminf(x0, x1) - r), xb = (int)ceilf(fmaxf(x0, x1) + r);
        int ya = (int)floorf(fminf(y0, y1) - r), yb = (int)ceilf(fmaxf(y0, y1) + r);
        float vx = x1 - x0, vy = y1 - y0, l2 = vx * vx + vy * vy;
        for (int y = ya; y <= yb; y++) {
            if (y < 0 || y >= H) continue;
            for (int x = xa; x <= xb; x++) {
                if (x < 0 || x >= W) continue;
                float px = x + 0.5f - x0, py = y + 0.5f - y0;
                float t = l2 > 0 ? (px * vx + py * vy) / l2 : 0;
                t = t < 0 ? 0 : (t > 1 ? 1 : t);
                float dx = px - t * vx, dy = py - t * vy;
                if (dx * dx + dy * dy <= r * r) b[y * W + x] = c;
            }
        }
    }
};

}  // namespace geko_gfx

class GekoFace {
public:
    // Estado del dispositivo: 0 reposo, 1 escuchando, 2 hablando
    typedef int (*StateFn)();

    bool built() const { return canvas_ != nullptr; }

    // Llamar con el bloqueo de pantalla tomado.
    void Build(lv_obj_t* parent, lv_obj_t* above, StateFn state_fn) {
        if (canvas_ != nullptr) return;
        state_fn_ = state_fn;
        buf_ = (uint16_t*)heap_caps_malloc(240 * 240 * 2, MALLOC_CAP_SPIRAM);
        if (buf_ == nullptr) buf_ = (uint16_t*)heap_caps_malloc(240 * 240 * 2, MALLOC_CAP_8BIT);
        if (buf_ == nullptr) return;
        g_.b = buf_;
        g_.clear(BG);
        canvas_ = lv_canvas_create(parent);
        lv_canvas_set_buffer(canvas_, buf_, 240, 240, LV_COLOR_FORMAT_RGB565);
        lv_obj_remove_flag(canvas_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(canvas_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(canvas_, LV_ALIGN_CENTER, 0, 0);
        if (above != nullptr) lv_obj_move_to_index(canvas_, lv_obj_get_index(above) + 1);
        load(POSES[E_NEUTRAL], p_);
        timer_ = lv_timer_create(TickCb, 40, this);
        Render();
    }

    // Llamar con el bloqueo de pantalla tomado. Acepta nombres de Xiaozhi.
    void Set(const char* name) {
        if (canvas_ == nullptr) return;
        req_ = Map(name);
        if (!listening_) FaceSet(req_);
    }

private:
    using Raster = geko_gfx::Raster;

    static constexpr uint16_t BG = geko_gfx::rgb(4, 7, 22), VISOR = geko_gfx::rgb(7, 14, 48), EYE = geko_gfx::rgb(255, 255, 255),
                              CYAN = geko_gfx::rgb(100, 225, 255), GLOW1 = geko_gfx::rgb(35, 90, 255),
                              PINK = geko_gfx::rgb(255, 110, 155), RED = geko_gfx::rgb(255, 66, 66),
                              TEAR = geko_gfx::rgb(70, 150, 255), YEL = geko_gfx::rgb(255, 215, 70);

    enum Expr : uint8_t {
        E_NEUTRAL, E_HAPPY, E_LAUGH, E_LAUGH2, E_SMUG, E_CONFIDENT, E_OOPS, E_SHY, E_SHYLAUGH,
        E_SURPRISE, E_SHOCK, E_ANGRY, E_SAD, E_CRY, E_LOVE, E_THINK, E_CONFUSED, E_SLEEP,
        E_WINK, E_LISTEN, E_ALARM, E_COUNT
    };

    // ew eh tilt lidT lidB dy gx gy mw mh mc glyph(0 normal,1 arco ^,2 > <,3 corazon,4 guino)
    struct Pose {
        float ew, eh, tilt, lidT, lidB, dy, gx, gy, mw, mh, mc;
        uint8_t g;
    };
    static constexpr Pose POSES[E_COUNT] = {
        {44, 56, 0, 0, 0, 0, 0, 0, 0, 0, 0.3f, 0},
        {46, 54, 0, 0, 0.28f, 0, 0, 0, 0, 0, 1, 0},
        {50, 50, 0, 0, 0, 0, 0, 0, 54, 22, 1, 1},
        {56, 50, 0, 0, 0, 0, 0, 0, 60, 26, 1, 2},
        {48, 50, 0, 0.42f, 0, 2, 0.3f, 0, 0, 0, 0.8f, 0},
        {48, 54, 0, 0.2f, 0.12f, 0, 0, 0, 0, 0, 1, 0},
        {40, 44, 0, 0.12f, 0, 6, 0, 0.3f, 0, 0, -0.6f, 0},
        {38, 42, 0, 0, 0.1f, 8, -0.4f, 0.5f, 0, 0, 0.5f, 0},
        {50, 50, 0, 0, 0, 6, 0, 0, 0, 10, 1, 1},
        {56, 72, 0, 0, 0, -4, 0, 0, 18, 22, 0, 0},
        {62, 84, 0, 0, 0, -6, 0, 0, 16, 10, 0, 0},
        {50, 52, 17, 0, 0, 2, 0, 0, 0, 0, -0.8f, 0},
        {44, 54, -15, 0.08f, 0, 6, 0, 0.4f, 0, 0, -0.9f, 0},
        {42, 50, -14, 0.1f, 0.1f, 6, 0, 0.4f, 0, 12, -0.9f, 0},
        {50, 50, 0, 0, 0, 0, 0, 0, 0, 8, 1, 3},
        {40, 52, 0, 0.1f, 0, 0, 0.6f, -0.8f, 0, 0, 0, 0},
        {44, 54, 8, 0, 0, 0, 0.2f, -0.3f, 0, 0, -0.4f, 0},
        {46, 8, 0, 0, 0, 10, 0, 0, 0, 0, 0.4f, 0},
        {46, 54, 0, 0, 0.1f, 0, 0, 0, 0, 0, 1, 4},
        {52, 66, 0, 0, 0, -2, 0, 0, 0, 0, 0.2f, 0},
        {54, 66, 0, 0, 0, 0, 0, 0, 0, 0, -0.3f, 0},
    };

    struct NameMap {
        const char* name;
        Expr e;
    };
    static Expr Map(const char* n) {
        static const NameMap table[] = {
            {"neutral", E_NEUTRAL},   {"happy", E_HAPPY},       {"laughing", E_LAUGH},
            {"funny", E_LAUGH2},      {"sad", E_SAD},           {"angry", E_ANGRY},
            {"crying", E_CRY},        {"loving", E_LOVE},       {"embarrassed", E_SHY},
            {"surprised", E_SURPRISE}, {"shocked", E_SHOCK},    {"thinking", E_THINK},
            {"winking", E_WINK},      {"cool", E_CONFIDENT},    {"relaxed", E_SMUG},
            {"delicious", E_LAUGH2},  {"kissy", E_LOVE},        {"confident", E_CONFIDENT},
            {"sleepy", E_SLEEP},      {"silly", E_SHYLAUGH},    {"confused", E_CONFUSED},
            {"alarm", E_ALARM},       {"listen", E_LISTEN},     {"oops", E_OOPS},
            {"smug", E_SMUG},         {"shy", E_SHY},
        };
        if (n != nullptr) {
            for (const auto& m : table) {
                if (strcmp(m.name, n) == 0) return m.e;
            }
        }
        return E_NEUTRAL;
    }

    lv_obj_t* canvas_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    uint16_t* buf_ = nullptr;
    Raster g_;
    StateFn state_fn_ = nullptr;

    Expr cur_ = E_NEUTRAL, pend_ = E_NEUTRAL, req_ = E_NEUTRAL;
    bool swap_pending_ = false, blinking_ = false, listening_ = false;
    float p_[11];
    float gx_ = 0, gy_ = 0, gtx_ = 0, gty_ = 0, closed_ = 0;
    uint32_t next_gaze_ = 0, next_blink_ = 2000, blink_start_ = 0;

    static uint32_t Millis() { return (uint32_t)(esp_timer_get_time() / 1000); }
    static float Rnd(int a, int b) { return (float)(a + rand() % (b - a + 1)); }

    static void load(const Pose& P, float* o) {
        float t[11] = {P.ew, P.eh, P.tilt, P.lidT, P.lidB, P.dy, P.gx, P.gy, P.mw, P.mh, P.mc};
        for (int i = 0; i < 11; i++) o[i] = t[i];
    }

    void StartBlink() {
        if (!blinking_) {
            blinking_ = true;
            blink_start_ = Millis();
        }
    }

    void FaceSet(Expr e) {
        if (e == cur_ && !swap_pending_) return;
        if (swap_pending_ && e == pend_) return;
        pend_ = e;
        swap_pending_ = true;
        StartBlink();
    }

    void FaceTick() {
        uint32_t now = Millis();
        closed_ = 0;
        if (blinking_) {
            float t = (now - blink_start_) / 240.0f;
            if (t >= 1) {
                blinking_ = false;
                t = 1;
            }
            if (swap_pending_ && t >= 0.5f) {
                cur_ = pend_;
                swap_pending_ = false;
            }
            closed_ = sinf(t * 3.14159265f);
        } else if (now > next_blink_) {
            StartBlink();
            next_blink_ = now + (uint32_t)Rnd(2200, 6000);
        }
        if (now > next_gaze_) {
            gtx_ = Rnd(-100, 100) / 100.0f * 0.7f;
            gty_ = Rnd(-100, 100) / 100.0f * 0.4f;
            next_gaze_ = now + (uint32_t)Rnd(1200, 4200);
        }
        float t[11];
        load(POSES[cur_], t);
        for (int i = 0; i < 11; i++) p_[i] += (t[i] - p_[i]) * 0.3f;
        gx_ += (gtx_ - gx_) * 0.15f;
        gy_ += (gty_ - gy_) * 0.15f;
    }

    static void TickCb(lv_timer_t* t) {
        auto* f = static_cast<GekoFace*>(lv_timer_get_user_data(t));
        f->Frame();
    }

    void Frame() {
        int st = state_fn_ ? state_fn_() : 0;
        bool want_listen = (st == 1);
        if (want_listen && !listening_) {
            listening_ = true;
            FaceSet(E_LISTEN);
        } else if (!want_listen && listening_) {
            listening_ = false;
            FaceSet(req_);
        }
        FaceTick();
        Render(st == 2);
        lv_obj_invalidate(canvas_);
    }

    // ---- primitivas ----
    void heart(int x, int y, int s, uint16_t c) {
        g_.circle(x - s / 2, y - s / 4, s / 2 + 1, c);
        g_.circle(x + s / 2, y - s / 4, s / 2 + 1, c);
        g_.triangle(x - s - 1, y - s / 6, x + s + 1, y - s / 6, x, y + s, c);
    }
    void spark(int x, int y, int s, uint16_t c) {
        g_.triangle(x, y - s, x - s / 4.0f, y, x + s / 4.0f, y, c);
        g_.triangle(x, y + s, x - s / 4.0f, y, x + s / 4.0f, y, c);
        g_.triangle(x - s, y, x, y - s / 4.0f, x, y + s / 4.0f, c);
        g_.triangle(x + s, y, x, y - s / 4.0f, x, y + s / 4.0f, c);
    }
    void drop(int x, int y, int r, uint16_t c) {
        g_.circle(x, y + r / 2.0f, r, c);
        g_.triangle(x - r, y + r / 2.0f, x + r, y + r / 2.0f, x, y - r * 2, c);
    }
    void eyeNormal(int x, int y, float w, float h, float lidT, float lidB, float tilt, int side) {
        int rw = (int)(w / 2), rh = (int)(h / 2);
        if (rh < 2) rh = 2;
        g_.ellipse(x, y, rw, rh, EYE);
        int top = y - rh - 1;
        if (lidT > 0.01f) g_.rect(x - rw - 3, top - 2, (int)w + 6, (int)(h * lidT) + 3, VISOR);
        if (lidB > 0.01f)
            g_.rect(x - rw - 3, y + rh - (int)(h * lidB), (int)w + 6, (int)(h * lidB) + 4, VISOR);
        if (fabsf(tilt) > 0.5f) {
            int outer = x + side * (rw + 3), inner = x - side * (rw + 3), tt = (int)fabsf(tilt);
            if (tilt > 0)
                g_.triangle(outer, top - 2, inner, top - 2, inner, top + tt, VISOR);
            else
                g_.triangle(outer, top - 2, inner, top - 2, outer, top + tt, VISOR);
        }
    }
    void mouth(int x, int y, float w, float h, float c) {
        if (h > 2.5f) {
            g_.ellipse(x, y, w / 2, h / 2, EYE);
            if (c > 0.3f)
                g_.rect(x - (int)(w / 2) - 1, y - (int)(h / 2) - 1, (int)w + 2, (int)(h / 2) + 1, VISOR);
            else
                g_.ellipse(x, y + h / 6, w / 3, h / 4, geko_gfx::rgb(255, 120, 150));
        } else if (fabsf(c) < 0.15f) {
            g_.roundRect(x - (int)(w / 2), y - 2, (int)w, 4, 2, EYE);
        } else {
            float R = w * 0.62f;
            int ang = 22 + (int)(38 * fminf(1, fabsf(c)));
            if (c > 0)
                g_.arc(x, y - R * 0.55f, R - 4, R, 90 - ang, 90 + ang, EYE);
            else
                g_.arc(x, y + R * 0.55f, R - 4, R, 270 - ang, 270 + ang, EYE);
        }
    }
    void questionMark(int x, int y, uint16_t c) {
        g_.arc(x, y - 9, 7, 13, 160, 450, c);
        g_.line(x, y + 4, x, y + 8, 3, c);
        g_.circle(x, y + 19, 3.5f, c);
    }
    void zed(int x, int y, int s, uint16_t c) {
        g_.line(x - s, y - s, x + s, y - s, 1.8f, c);
        g_.line(x + s, y - s, x - s, y + s, 1.8f, c);
        g_.line(x - s, y + s, x + s, y + s, 1.8f, c);
    }

    void Render(bool speaking = false) {
        const uint32_t now = Millis();
        const float t = now / 1000.0f;
        const Expr e = cur_;
        const Pose& P = POSES[e];
        const int oy = 0;
        float mouthLvl = speaking ? (0.5f + 0.5f * sinf(t * 12.0f)) * (0.6f + 0.4f * sinf(t * 5.3f)) : 0;
        float micLvl = 0.5f + 0.5f * sinf(t * 3.0f);

        uint16_t rim = GLOW1;
        if (e == E_LISTEN) rim = CYAN;
        else if (e == E_ALARM) rim = ((now / 250) & 1) ? RED : geko_gfx::dim565(RED, 1, 3);
        else if (e == E_LOVE) rim = PINK;
        else if (e == E_ANGRY) rim = geko_gfx::rgb(255, 90, 60);
        else if (e == E_THINK) rim = geko_gfx::dim565(CYAN, 6 + (int)(4 * sinf(t * 4)), 10);

        g_.clear(BG);
        g_.roundRect(14, 26, 212, 208, 52, geko_gfx::dim565(rim, 1, 4));
        g_.roundRect(17, 29, 206, 202, 49, geko_gfx::dim565(rim, 1, 2));
        g_.roundRect(20, 32, 200, 196, 46, rim);
        g_.roundRect(23, 35, 194, 190, 43, VISOR);
        for (int i = 0; i < 2; i++) {
            g_.roundRect(4 + i * 5, 100 + oy, 2, 56, 1, GLOW1);
            g_.roundRect(234 - i * 5, 100 + oy, 2, 56, 1, GLOW1);
        }
        const int cx = 120, cy = 128 + oy;
        float w = p_[0], h = p_[1] * (1 - 0.94f * closed_);
        bool wander = (P.g == 0 && e != E_SLEEP);
        float gx = p_[6] + (wander ? gx_ * 0.7f : 0), gy = p_[7] + (wander ? gy_ * 0.7f : 0);
        int ox = (int)(gx * 11), oyg = (int)(gy * 9);
        int shake = (e == E_SHOCK) ? (int)(sinf(t * 55) * 2.5f) : 0;
        int ey = cy - 16 + (int)p_[5] + oyg;
        for (int s = -1; s <= 1; s += 2) {
            int x = cx + s * 47 + ox + shake;
            uint8_t g = P.g;
            if (g == 4) g = (s > 0) ? 1 : 0;
            if (g == 1) {
                g_.arc(x, ey + 12, w * 0.5f - 9, w * 0.5f, 180, 360, EYE);
            } else if (g == 2) {
                int hw = (int)(w / 2), hh = 15;
                g_.line(x - s * hw, ey - hh, x + s * hw, ey, 3, EYE);
                g_.line(x - s * hw, ey + hh, x + s * hw, ey, 3, EYE);
            } else if (g == 3) {
                heart(x, ey, 16 + (int)(3 * sinf(t * 8)), PINK);
            } else {
                eyeNormal(x, ey, w, h, p_[3], p_[4], p_[2], s);
            }
        }
        float mh = p_[9], mw = p_[8], mc = p_[10];
        if (speaking) {
            mh = fmaxf(mh, 4 + mouthLvl * 24);
            mw = fmaxf(mw, 26 + mouthLvl * 10);
            if (mc < 0.35f) mc = 0.2f;
        }
        if (speaking || mw > 3) mouth(cx + ox / 2, cy + 50, mw, mh, mc);

        switch (e) {
            case E_SHY:
            case E_SHYLAUGH:
                for (int s = -1; s <= 1; s += 2) {
                    g_.ellipse(cx + s * 70, cy + 24, 16, 7, geko_gfx::dim565(PINK, 3, 4));
                    for (int k = 0; k < 3; k++)
                        g_.line(cx + s * 70 - 8 + k * 7, cy + 27, cx + s * 70 - 4 + k * 7, cy + 19, 1.5f, EYE);
                }
                if (e == E_SHYLAUGH) drop(cx + 92, cy - 50 + (int)(2 * sinf(t * 3)), 5, TEAR);
                break;
            case E_OOPS:
                drop(cx + 88, cy - 48, 5, TEAR);
                spark(cx - 84, cy - 66, 9 + (int)(2 * sinf(t * 6)), YEL);
                break;
            case E_SURPRISE:
                spark(cx + 84, cy - 70, 10 + (int)(3 * sinf(t * 6)), YEL);
                break;
            case E_SHOCK:
                g_.roundRect(cx - 14, cy - 100, 4, 14, 2, YEL);
                g_.roundRect(cx + 10, cy - 100, 4, 14, 2, YEL);
                g_.arc(cx - 100, cy, 4, 8, 120, 240, YEL);
                g_.arc(cx + 100, cy, 4, 8, 300, 420, YEL);
                break;
            case E_ANGRY: {
                int a = 9 + (int)(3 * sinf(t * 9));
                spark(cx + 78, cy - 66, a, RED);
                break;
            }
            case E_SAD:
            case E_CRY: {
                int n = (e == E_CRY) ? 3 : 1;
                for (int s = -1; s <= 1; s += 2) {
                    int x = cx + s * 47 + ox;
                    if (e == E_CRY) g_.ellipse(x, ey + h / 2, w * 0.35f, 4, TEAR);
                    for (int i = 0; i < n; i++) {
                        float ph = fmodf(t * (e == E_CRY ? 0.9f : 0.35f) + i * 0.33f + (s > 0 ? 0.15f : 0), 1.0f);
                        drop(x + s * 4, (int)(ey + h / 2 + 6 + ph * 50), (int)(5 - ph * 2), TEAR);
                    }
                }
                break;
            }
            case E_THINK:
                for (int i = 0; i < 3; i++)
                    g_.circle(cx + 56 + i * 16, cy - 80 - i * 4,
                              4 + 2.5f * (0.5f + 0.5f * sinf(t * 5 - i)), CYAN);
                break;
            case E_CONFUSED:
                questionMark(cx + 76, cy - 66 + (int)(4 * sinf(t * 4)), YEL);
                break;
            case E_SLEEP:
                for (int i = 0; i < 3; i++) {
                    float ph = fmodf(t * 0.45f + i * 0.33f, 1.0f);
                    uint16_t col = geko_gfx::dim565(CYAN, 10 - (int)(ph * 8), 10);
                    zed((int)(cx + 44 + ph * 36), (int)(cy - 44 - ph * 52), i == 0 ? 4 : 7, col);
                }
                break;
            case E_ALARM:
                g_.roundRect(cx - 5, cy - 96, 10, 30, 4, RED);
                g_.circle(cx, cy - 56, 6, RED);
                break;
            case E_LOVE:
                heart(cx + 84, cy - 66 - (int)fmodf(t * 20, 20), 6, geko_gfx::dim565(PINK, 3, 4));
                break;
            default:
                break;
        }
        if (e == E_LISTEN) {
            for (int i = 0; i < 7; i++) {
                int bh = 4 + (int)(micLvl * 34 * (0.5f + 0.5f * sinf(t * 9 + i * 1.3f)));
                g_.roundRect(cx - 42 + i * 13, cy + 86 - bh / 2, 8, bh, 3, CYAN);
            }
        }
    }
};
