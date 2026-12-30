"""Exercise the production startup guard without a device or saved credentials."""
from pathlib import Path
import os
import subprocess
import tempfile

app = Path(__file__).resolve().parents[1]
source = (app / "main/app_main.c").read_text()
start = source.index("    esp_err_t err = nvs_flash_init();", source.index("void app_main(void)"))
stop = source.index("    ESP_ERROR_CHECK(esp_netif_init());", start)
guard = source[start:stop]

before = r"""
#include <assert.h>
typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_NVS_NO_FREE_PAGES, ESP_ERR_NVS_NEW_VERSION_FOUND,
       ESP_ERR_NVS_PART_NOT_FOUND, OTHER_ERROR };
static int result, started, erases, logs, calls;
#define nvs_flash_init() (++calls, result)
#define nvs_flash_erase() (++erases, ESP_OK)
#define ESP_ERROR_CHECK(x) assert((x) == ESP_OK)
#define ESP_LOGE(tag, format, name) (++logs)
static void boot(void) {
"""
after = r"""
    ++started;
}
int main(void) {
    for (result=ESP_OK; result<=OTHER_ERROR; result++) {
        started=erases=logs=calls=0;
        boot();
        assert(erases == 0 && calls == 1);
        assert(started == (result == ESP_OK));
        assert(logs == (result != ESP_OK));
    }
}
"""
with tempfile.TemporaryDirectory(prefix="buoy-nvs-") as folder:
    binary = Path(folder) / "boot"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                    "-Werror", "-x", "c", "-", "-o", str(binary)], check=True,
                   input=before + guard + after, text=True)
    subprocess.run([binary], check=True)
print("PASS: startup never erases NVS; only readable NVS continues to flash-backed Wi-Fi")
