"""On an ESP32-S3 the start-up code locks memory protection, with or without the region."""

import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
IEC = REPO / "lib" / "bus" / "iec"

STUBS = {
    "sdkconfig.h": "#define CONFIG_IDF_TARGET_ESP32S3 1\n"
                   "#define CONFIG_ESP32S3_INSTRUCTION_CACHE_SIZE 0x4000\n",
    "esp_attr.h": "#define IRAM_ATTR\n",
    "esp_timer.h": "#include <stdint.h>\ninline int64_t esp_timer_get_time() { return 0; }\n",
    "freertos/FreeRTOS.h": "#define portNUM_PROCESSORS 2\n",
    "esp_private/esp_memprot_internal.h": "",
    "esp_memprot.h": """
#pragma once
#include <stdint.h>
#include <stdio.h>
#define ESP_OK 0
#define DEFAULT_CPU_NUM -1
#define MEMPROT_OP_READ 1u
#define MEMPROT_OP_WRITE 2u
#define MEMPROT_OP_EXEC 4u
enum esp_mprot_mem_t { MEMPROT_TYPE_IRAM0_SRAM, MEMPROT_TYPE_DRAM0_SRAM, MEMPROT_TYPE_IRAM0_RTCFAST };
enum { MEMPROT_PMS_AREA_ICACHE_1 };
inline uint32_t area = 5;
inline int esp_mprot_set_pms_area(int, uint32_t ops, int) { puts("open"); area = ops; return 0; }
inline int esp_mprot_get_pms_area(int, uint32_t *ops, int) { *ops = area; return 0; }
inline int esp_mprot_set_split_addr_lock(esp_mprot_mem_t, int) { puts("lock"); return 0; }
inline int esp_mprot_set_pms_lock(esp_mprot_mem_t, int) { puts("lock"); return 0; }
inline int esp_mprot_set_monitor_lock(esp_mprot_mem_t, int) { puts("lock"); return 0; }
""",
}

START_UP = "int main() { static IECRegion region; region.begin(); region.begin(); }"
OPEN_ONLY = "int main() { puts(iecRegionUnlock() ? \"ok\" : \"failed\"); }"
LOCKS = 12


@unittest.skipUnless(sys.platform == "linux" and shutil.which("g++"), "needs g++ on Linux")
class MemoryProtection(unittest.TestCase):
    def run_code(self, main, *link, store=""):
        with tempfile.TemporaryDirectory() as folder:
            work = pathlib.Path(folder)
            for name, text in STUBS.items():
                (work / name).parent.mkdir(parents=True, exist_ok=True)
                (work / name).write_text(text)
            (work / "main.cpp").write_text(
                f'#include <stdio.h>\n#include "iec_region.h"\n'
                f"extern \"C\" const uint32_t iec_image_store[IEC_IMAGE_COUNT] = {{{store}}};\n{main}\n")
            source = (IEC / "iec_region.cpp").read_text().replace('__asm__ __volatile__("memw\\nisync");', "")
            (work / "iec_region.cpp").write_text(source)
            # The addresses are 32 bits wide on the chip, so -fpermissive here
            subprocess.run(["g++", "-std=c++17", "-w", "-fpermissive", "-no-pie", "-fno-pie",
                            "-I", str(work), "-I", str(IEC), str(work / "main.cpp"),
                            str(work / "iec_region.cpp"), str(IEC / "iec_region_s3.cpp"),
                            *link, "-o", str(work / "program")], check=True)
            return subprocess.run([work / "program"], capture_output=True, text=True,
                                  check=True).stdout.splitlines()

    def test_locked_when_the_region_is_not_in_the_build(self):
        output = self.run_code(START_UP)
        self.assertEqual(output.count("lock"), LOCKS)
        self.assertNotIn("open", output)
        self.assertIn("IEC region: not in this build, all protocols stay loaded", output)

    def test_region_is_opened_and_then_locked(self):
        output = self.run_code(OPEN_ONLY, "-Wl,--defsym=_iec_region_start=0x40374410", store="1024, 1024")
        self.assertEqual(output, ["open"] + ["lock"] * LOCKS + ["ok"])

    def test_every_image_must_end_in_the_part_that_opens(self):
        output = self.run_code(OPEN_ONLY, "-Wl,--defsym=_iec_region_start=0x40377410", store="8, 1024")
        self.assertEqual(output, ["lock"] * LOCKS + ["failed"])


if __name__ == "__main__":
    unittest.main()
