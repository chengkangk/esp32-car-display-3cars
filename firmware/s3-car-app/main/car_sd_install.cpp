// Bounded local USB installer. Only fixed car-material paths are writable.
#include "car_sd_install.hpp"
#include "CarPack.hpp"
#include "CarDisplay.hpp"
#include "bsp/esp-bsp.h"
#include <charconv>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"

namespace {
constexpr size_t CHUNK = 8192, LINE = 11200;
constexpr uint32_t LIMIT = 64 * 1024 * 1024;
size_t selected = 0;
std::string part_path, final_path, previous_path;
const char *PART = "/sdcard/cars/frames.part";
const char *FINAL = "/sdcard/cars/frames.carpack";
const char *PREVIOUS = "/sdcard/cars/frames.previous";
FILE *output = nullptr;
storage_service_lease_t lease = {};
uint32_t expected = 0, received = 0, expected_crc = 0, rolling_crc = 0;
uint32_t last_offset = UINT32_MAX, last_crc = 0, last_size = 0;
TickType_t last_activity = 0;

void reply(const char *status, const char *operation, uint32_t value = 0)
{
    printf("\nCARUSB %s %s %lu\n", status, operation, static_cast<unsigned long>(value));
    fflush(stdout);
}
void abort_upload()
{
    if (output) { fclose(output); output = nullptr; }
    // An interrupted staging file is never displayed. The validated old pack
    // remains untouched until END has completed all checks.
    storage_service_release(&lease);
    expected = received = 0;
    CarPack::installing.store(false);
}
bool exists(const char *path) { struct stat info; return stat(path, &info) == 0; }

void handle(char *line, uint8_t *bytes)
{
    if (strncmp(line, "CARUSB ", 7)) return;
    char *context = nullptr;
    char *command = strtok_r(line + 7, " ", &context);
    if (!command) return;
    if (!strcmp(command, "SELECT")) {
        const char *slot_text = strtok_r(nullptr, " \t", &context);
        if (output || !slot_text || strtok_r(nullptr, " \t", &context)) {
            reply("ERROR", "SELECT"); return;
        }
        const char *slot_end = slot_text + strlen(slot_text);
        uint32_t slot = 0;
        const auto parsed = std::from_chars(slot_text, slot_end, slot);
        if (parsed.ec != std::errc{} || parsed.ptr != slot_end || slot < 1 || slot > car_apps::COUNT) {
            reply("ERROR", "SELECT"); return;
        }
        selected = slot - 1;
        const std::string directory = car_apps::DIRECTORIES[selected];
        part_path = directory + "/frames.part";
        final_path = directory + "/frames.carpack";
        previous_path = directory + "/frames.previous";
        PART = part_path.c_str(); FINAL = final_path.c_str(); PREVIOUS = previous_path.c_str();
        reply("OK", "SELECT", slot); return;
    }
    if (!strcmp(command, "PING")) { reply("OK", "PING", 1); return; }
    if (!strcmp(command, "HOME")) {
        if (output || !bsp_display_lock(1000)) { reply("ERROR", "HOME"); return; }
        const bool requested = esp_brookesia::apps::CarDisplay::requestHomeForAll();
        bsp_display_unlock();
        if (!requested) { reply("ERROR", "HOME"); return; }
        const TickType_t started = xTaskGetTickCount();
        while (xTaskGetTickCount() - started < pdMS_TO_TICKS(10000)) {
            if (bsp_display_lock(1000)) {
                const bool closed = esp_brookesia::apps::CarDisplay::allClosed();
                bsp_display_unlock();
                if (closed) { reply("OK", "HOME"); return; }
            }
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        reply("ERROR", "HOME_TIMEOUT"); return;
    }
    if (!strcmp(command, "TRACE")) {
        if (output) { reply("ERROR", "TRACE"); return; }
        esp_brookesia::apps::CarDisplay::requestInstance(selected)->endTouchTrace();
        car_motion_trace_dump(); reply("OK", "TRACE"); return;
    }
    if (!strcmp(command, "TOUCHTRACE")) {
        if (output || !bsp_display_lock(1000)) { reply("ERROR", "TOUCHTRACE"); return; }
        const bool ok = esp_brookesia::apps::CarDisplay::requestInstance(selected)->beginTouchTrace();
        bsp_display_unlock(); reply(ok ? "OK" : "ERROR", "TOUCHTRACE"); return;
    }
    if (!strcmp(command, "CODEC") || !strcmp(command,"QOIPREP") || !strcmp(command,"QOICHECK")) {
        if (output || !bsp_display_lock(1000)) { reply("ERROR", "CODEC"); return; }
        bool prepare=!strcmp(command,"QOIPREP");
        bool verify=!strcmp(command,"QOICHECK");
        using esp_brookesia::apps::CarDisplay;
        auto *app = CarDisplay::requestInstance(selected);
        // Installation returns to Home and stops the decode worker. Start the
        // selected app through its normal lifecycle before queuing conversion.
        bool ok = app && (!prepare || app->materialInUse() ||
                         (CarDisplay::allClosed() && app->requestStart()));
        if (ok) ok = app->codecBenchmark(prepare, verify);
        bsp_display_unlock(); reply(ok?"OK":"ERROR",verify?"QOICHECK":prepare?"QOIPREP":"CODEC"); return;
    }
    if (!strcmp(command, "BENCH")) {
        unsigned mode = 0;
        if (output || sscanf(context, "%u", &mode) != 1 || mode > 9 || mode==5) { reply("ERROR", "BENCH"); return; }
        if (!bsp_display_lock(1000)) { reply("ERROR", "GUI_BUSY"); return; }
        const bool ok = esp_brookesia::apps::CarDisplay::requestInstance(selected)->benchmark(mode);
        bsp_display_unlock();
        reply(ok ? "OK" : "ERROR", "BENCH", mode); return;
    }
    if (!strcmp(command, "ABORT")) { abort_upload(); reply("OK", "ABORT"); return; }
    if (!strcmp(command, "BEGIN")) {
        unsigned long total = 0, crc = 0;
        if (output || sscanf(context, "%lu %lx", &total, &crc) != 2 || total < 64 || total > LIMIT) {
            reply("ERROR", "BEGIN"); return;
        }
        if (!bsp_display_lock(1000)) { reply("ERROR", "GUI_BUSY"); return; }
        // Serialize the install reservation with CarDisplay::run(). Release
        // the display lock before starting any SD operations.
        const bool busy = CarPack::installing.load();
        const bool in_use = esp_brookesia::apps::CarDisplay::anyMaterialInUse();
        if (!busy && !in_use) CarPack::installing.store(true);
        bsp_display_unlock();
        if (busy) { reply("ERROR", "BUSY"); return; }
        if (in_use) { reply("ERROR", "CLOSE_CAR_APP"); return; }
        esp_err_t result = storage_service_acquire(&lease);
        storage_service_info_t info = {};
        if (result == ESP_OK) result = storage_service_get_info(&info);
        if (result != ESP_OK || info.free_bytes < total + 65536) {
            abort_upload(); reply("ERROR", "SD_SPACE", result); return;
        }
        if (mkdir("/sdcard/cars", 0775) != 0 && !exists("/sdcard/cars")) {
            abort_upload(); reply("ERROR", "DIRECTORY"); return;
        }
        const char *directory = car_apps::DIRECTORIES[selected];
        if (mkdir(directory, 0775) != 0 && !exists(directory)) {
            abort_upload(); reply("ERROR", "DIRECTORY"); return;
        }
        // Recover the previous pack after an interrupted commit, before any
        // subsequent operation could replace its backup.
        if (!exists(FINAL) && exists(PREVIOUS) && rename(PREVIOUS, FINAL) != 0) {
            abort_upload(); reply("ERROR", "RECOVER"); return;
        }
        output = fopen(PART, "wb");
        if (!output) { abort_upload(); reply("ERROR", "OPEN"); return; }
        expected = total; expected_crc = crc; received = rolling_crc = 0;
        last_offset = UINT32_MAX; last_activity = xTaskGetTickCount();
        reply("OK", "BEGIN"); return;
    }
    if (!output) { reply("ERROR", "NO_TRANSFER"); return; }
    last_activity = xTaskGetTickCount();
    if (!strcmp(command, "DATA")) {
        char *offset_text = strtok_r(nullptr, " ", &context);
        char *crc_text = strtok_r(nullptr, " ", &context);
        char *encoded = strtok_r(nullptr, " ", &context);
        unsigned long offset = 0, crc = 0;
        size_t size = 0;
        if (!offset_text || !crc_text || !encoded || sscanf(offset_text, "%lu", &offset) != 1 ||
            sscanf(crc_text, "%lx", &crc) != 1 ||
            mbedtls_base64_decode(bytes, CHUNK, &size, reinterpret_cast<uint8_t *>(encoded), strlen(encoded)) ||
            !size || esp_rom_crc32_le(0, bytes, size) != crc) {
            reply("ERROR", "DATA", received); return;
        }
        if (offset == last_offset && crc == last_crc && size == last_size) {
            reply("OK", "DATA", received); return;
        }
        if (offset != received || received > expected || size > expected - received) {
            reply("ERROR", "OFFSET", received); return;
        }
        if (fwrite(bytes, 1, size, output) != size) {
            abort_upload(); reply("ERROR", "WRITE"); return;
        }
        rolling_crc = esp_rom_crc32_le(rolling_crc, bytes, size);
        last_offset = offset; last_crc = crc; last_size = size; received += size;
        reply("OK", "DATA", received); return;
    }
    if (!strcmp(command, "END")) {
        if (received != expected || rolling_crc != expected_crc) { reply("ERROR", "INCOMPLETE", received); return; }
        bool sync_ok = fflush(output) == 0 && fsync(fileno(output)) == 0;
        if (fclose(output) != 0) sync_ok = false;
        output = nullptr;
        if (!sync_ok) { abort_upload(); reply("ERROR", "SYNC"); return; }
        reply("OK", "VERIFY", received);
        FILE *check = fopen(PART, "rb");
        uint32_t read_crc = 0, read_bytes = 0;
        if (check) {
            size_t size;
            while ((size = fread(bytes, 1, CHUNK, check)) > 0) {
                read_crc = esp_rom_crc32_le(read_crc, bytes, size); read_bytes += size;
                vTaskDelay(1);
            }
            fclose(check);
        }
        std::atomic<bool> cancel{false};
        CarPack pack;
        esp_err_t valid = read_bytes == expected && read_crc == expected_crc
                          ? pack.open(cancel, PART, true) : ESP_ERR_INVALID_CRC;
        pack.close();
        if (valid != ESP_OK) { abort_upload(); reply("ERROR", "VERIFY", valid); return; }
        // All writers/readers of car material are excluded while installing.
        // Keep the previous validated file so a power loss between renames is
        // recoverable. This is a bounded recovery scheme, not a FAT transaction.
        bool had_old = exists(FINAL);
        if (had_old && exists(PREVIOUS) && remove(PREVIOUS) != 0) {
            abort_upload(); reply("ERROR", "BACKUP"); return;
        }
        if (had_old && rename(FINAL, PREVIOUS) != 0) { abort_upload(); reply("ERROR", "BACKUP"); return; }
        if (rename(PART, FINAL) != 0) {
            if (had_old) rename(PREVIOUS, FINAL);
            abort_upload(); reply("ERROR", "COMMIT"); return;
        }
        uint32_t installed = received;
        abort_upload(); reply("OK", "END", installed); return;
    }
    reply("ERROR", "COMMAND");
}

void installer_task(void *)
{
    char *line = static_cast<char *>(heap_caps_malloc(LINE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    uint8_t *bytes = static_cast<uint8_t *>(heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!line || !bytes) {
        heap_caps_free(line); heap_caps_free(bytes); reply("ERROR", "MEMORY"); vTaskDelete(nullptr); return;
    }
    size_t length = 0;
    bool overflow = false;
    uint8_t incoming[128];
    while (true) {
        int count = usb_serial_jtag_read_bytes(incoming, sizeof(incoming), pdMS_TO_TICKS(100));
        for (int i = 0; i < count; ++i) {
            char ch = incoming[i];
            if (ch == '\n') {
                if (!overflow) { line[length] = 0; handle(line, bytes); }
                else reply("ERROR", "LINE_TOO_LONG");
                length = 0; overflow = false;
            } else if (ch != '\r') {
                if (length + 1 < LINE && !overflow) line[length++] = ch;
                else overflow = true;
            }
        }
        if (output && xTaskGetTickCount() - last_activity > pdMS_TO_TICKS(45000)) {
            abort_upload(); reply("ERROR", "TIMEOUT");
        }
    }
}
}

esp_err_t car_sd_install_start()
{
    usb_serial_jtag_driver_config_t config = { .tx_buffer_size = 2048, .rx_buffer_size = 4096 };
    esp_err_t result = usb_serial_jtag_driver_install(&config);
    if (result != ESP_OK) return result;
    usb_serial_jtag_vfs_use_driver();
    return xTaskCreate(installer_task, "car_sd_install", 8192, nullptr, 2, nullptr) == pdPASS
           ? ESP_OK : ESP_ERR_NO_MEM;
}
