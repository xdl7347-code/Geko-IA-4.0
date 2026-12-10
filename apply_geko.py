"""Integra la placa Geko dentro del código oficial xiaozhi-esp32.
Uso: python apply_geko.py <carpeta xiaozhi-esp32>"""
import shutil
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
root = Path(sys.argv[1]).resolve()


def patch(name, old, new):
    path = root / name
    text = path.read_text(encoding="utf-8")
    if new in text:
        return
    if text.count(old) != 1:
        sys.exit(f"ERROR: no pude parchear {name}: {old!r} aparece {text.count(old)} veces")
    path.write_text(text.replace(old, new), encoding="utf-8")
    print("OK", name)


shutil.copytree(here / "geko", root / "main/boards/geko", dirs_exist_ok=True)

# 1. Registrar la placa
patch("main/Kconfig.projbuild", "    config BOARD_TYPE_WK_ESP32S3_DEV\n",
      '    config BOARD_TYPE_GEKO\n        bool "Geko IA"\n        depends on IDF_TARGET_ESP32S3\n'
      "    config BOARD_TYPE_WK_ESP32S3_DEV\n")
patch("main/Kconfig.projbuild",
      "BOARD_TYPE_BREAD_COMPACT_WIFI_LCD || BOARD_TYPE_BREAD_COMPACT_ESP32_LCD || ",
      "BOARD_TYPE_GEKO || BOARD_TYPE_BREAD_COMPACT_WIFI_LCD || BOARD_TYPE_BREAD_COMPACT_ESP32_LCD || ")
patch("main/CMakeLists.txt", "elseif(CONFIG_BOARD_TYPE_WK_ESP32S3_DEV)\n",
      'elseif(CONFIG_BOARD_TYPE_GEKO)\n    set(BOARD_DIR "geko")\n'
      "    set(BUILTIN_TEXT_FONT font_noto_sans_basic_20_4)\n"
      "    set(BUILTIN_ICON_FONT font_material_symbols_20_4)\n"
      "    set(DEFAULT_EMOJI_COLLECTION noto-color-emoji_64)\n"
      "elseif(CONFIG_BOARD_TYPE_WK_ESP32S3_DEV)\n")
patch("main/CMakeLists.txt", "                        esp_pm\n                        esp_psram\n",
      "                        esp_pm\n                        esp_http_server\n                        esp_psram\n")

# 2. El reloj del sistema queda en UTC; el país se elige en la página de Geko
patch("main/ota.cc", "ts += (timezone_offset->valueint * 60 * 1000);",
      "/* Geko: la zona horaria la aplica la variable TZ */")

# 3. Después de responder vuelve a esperar la palabra "Geko"
patch("main/application.cc", "if (listening_mode_ == kListeningModeManualStop) {",
      'if (listening_mode_ == kListeningModeManualStop ||\n'
      '                            Settings("geko").GetBool("only_wake", true)) {')
