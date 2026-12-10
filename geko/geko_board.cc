// Placa "Geko IA": ESP32-S3 N16R8 + ST7789 + INMP441 + MAX98357A + 2 botones
#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/lcd_display.h"
#include "application.h"
#include "button.h"
#include "backlight.h"
#include "config.h"
#include "geko_core.h"
#include "geko_face.h"
#include "settings.h"

#include <esp_log.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <driver/spi_common.h>

// Pantalla que además guarda la conversación para verla en la página web
static int FaceState() {
    auto st = Application::GetInstance().GetDeviceState();
    return st == kDeviceStateListening ? 1 : (st == kDeviceStateSpeaking ? 2 : 0);
}

class GekoDisplay : public SpiLcdDisplay {
    GekoFace face_;

public:
    using SpiLcdDisplay::SpiLcdDisplay;

    void SetupUI() override {
        bool first = !IsSetupUICalled();
        SpiLcdDisplay::SetupUI();
        if (!first || emoji_box_ == nullptr) return;
        DisplayLockGuard lock(this);
        if (emoji_label_ != nullptr) lv_label_set_text(emoji_label_, "");
        if (container_ != nullptr) lv_obj_set_style_bg_color(container_, lv_color_black(), 0);
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
        face_.Build(lv_screen_active(), emoji_box_, &FaceState);
    }

    bool SetEmotion(const char* emotion) override {
        if (!face_.built()) return SpiLcdDisplay::SetEmotion(emotion);
        DisplayLockGuard lock(this);
        face_.Set(emotion);
        return true;
    }

    void SetChatMessage(const char* role, const char* content) override {
        GekoCore::Get().AddChat(role, content);
        SpiLcdDisplay::SetChatMessage(role, content);
    }
};

class GekoBoard : public WifiBoard {
private:
    Button boot_button_;
    Button volume_up_button_;
    Button volume_down_button_;
    LcdDisplay* display_ = nullptr;

    void InitializeDisplay() {
        spi_bus_config_t bus = {};
        bus.mosi_io_num = DISPLAY_MOSI_PIN;
        bus.miso_io_num = GPIO_NUM_NC;
        bus.sclk_io_num = DISPLAY_CLK_PIN;
        bus.quadwp_io_num = GPIO_NUM_NC;
        bus.quadhd_io_num = GPIO_NUM_NC;
        bus.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));

        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_io_spi_config_t io = {};
        io.cs_gpio_num = DISPLAY_CS_PIN;
        io.dc_gpio_num = DISPLAY_DC_PIN;
        io.spi_mode = DISPLAY_SPI_MODE;
        io.pclk_hz = 40 * 1000 * 1000;
        io.trans_queue_depth = 10;
        io.lcd_cmd_bits = 8;
        io.lcd_param_bits = 8;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io, &panel_io));

        esp_lcd_panel_handle_t panel = nullptr;
        esp_lcd_panel_dev_config_t dev = {};
        dev.reset_gpio_num = DISPLAY_RST_PIN;
        dev.rgb_ele_order = DISPLAY_RGB_ORDER;
        dev.bits_per_pixel = 16;
        ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(panel_io, &dev, &panel));
        ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
        ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
        ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR));
        ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY));
        ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y));

        display_ = new GekoDisplay(panel_io, panel, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                   DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X,
                                   DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.Schedule([]() {
                if (!GekoCore::Get().StopRinging()) {
                    Application::GetInstance().ToggleChatState();
                }
            });
        });
        // Toque corto: +/-10. Mantener: máximo o mínimo
        auto volume = [](int delta) {
            Application::GetInstance().Schedule([delta]() { GekoCore::Get().ChangeVolume(delta); });
        };
        volume_up_button_.OnClick([volume]() { volume(10); });
        volume_up_button_.OnLongPress([volume]() { volume(100); });
        volume_down_button_.OnClick([volume]() { volume(-10); });
        volume_down_button_.OnLongPress([volume]() { volume(-100); });
    }

public:
    GekoBoard()
        : boot_button_(BOOT_BUTTON_GPIO),
          volume_up_button_(VOLUME_UP_BUTTON_GPIO),
          volume_down_button_(VOLUME_DOWN_BUTTON_GPIO) {
        {
            Settings theme("display", true);
            if (theme.GetString("theme", "").empty()) theme.SetString("theme", "dark");
        }
        InitializeDisplay();
        InitializeButtons();
        GekoCore::Get().Init(display_);
        GetBacklight()->RestoreBrightness();
    }

    void SetNetworkEventCallback(NetworkEventCallback callback) override {
        WifiBoard::SetNetworkEventCallback(
            [callback](NetworkEvent event, const std::string& data) {
                if (event == NetworkEvent::WifiConfigModeEnter) GekoCore::Get().OnConfigMode();
                if (callback) callback(event, data);
                if (event == NetworkEvent::Connected) GekoCore::Get().OnConnected();
            });
    }

    AudioCodec* GetAudioCodec() override {
        static NoAudioCodecSimplex codec(
            AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT, I2S_STD_SLOT_RIGHT,
            AUDIO_I2S_MIC_GPIO_SCK, AUDIO_I2S_MIC_GPIO_WS, AUDIO_I2S_MIC_GPIO_DIN, I2S_STD_SLOT_LEFT);
        return &codec;
    }

    Display* GetDisplay() override { return display_; }

    Backlight* GetBacklight() override {
        static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        return &backlight;
    }
};

DECLARE_BOARD(GekoBoard);
