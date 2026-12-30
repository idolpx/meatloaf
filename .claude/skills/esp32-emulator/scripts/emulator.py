#!/usr/bin/env python3
# Meatloaf - A Commodore 64/128 multi-device emulator
# https://github.com/idolpx/meatloaf
# Copyright(C) 2026 James Johnston
#
# Meatloaf is free software : you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Meatloaf is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.
"""Build the Meatloaf firmware and run it in Espressif's QEMU, without a board.

Usage: emulator.py setup | build | start | stop | status | send "COMMAND"

Everything is kept in <repo>/.emulator/ (gitignored). The firmware is built from
a copy of the working tree, uncommitted changes included. The edits the emulator
needs are made in that copy only. Stdlib only.
"""
import argparse
import hashlib
import os
import platform
import re
import shutil
import signal
import struct
import subprocess
import sys
import tarfile
import time
import urllib.request
from pathlib import Path

REPO = Path(__file__).resolve().parents[4]
WORK = REPO / ".emulator"
TREE = WORK / "tree"
QEMU = WORK / ("qemu/bin/qemu-system-xtensa" + (".exe" if os.name == "nt" else ""))
FLASH = WORK / "flash.bin"
CARD = WORK / "sd.img"
LOG = WORK / "serial.log"
KEYS = WORK / "serial.in"
PID = WORK / "qemu.pid"
BUILT = WORK / "board"

# Board: chip, flash size in MB, address of the bootloader
BOARDS = {
    "fujiloaf-rev0": ("esp32", 16, 0x1000),
    "lolin-d32-pro": ("esp32", 16, 0x1000),
    "esp32-s3-devkitc-1": ("esp32s3", 8, 0x0),
}
PSRAM = {
    "esp32": ["-m", "4M"],
    "esp32s3": ["-m", "8M", "-global", "driver=ssi_psram,property=is_octal,value=true"],
}

WEB_PORT = 18080
CONSOLE_PORT = 18230

QEMU_RELEASE = "https://github.com/espressif/qemu/releases/download/esp-develop-9.2.2-20260417/"
QEMU_NAME = "qemu-xtensa-softmmu-esp_develop_9.2.2_20260417-{}.tar.xz"
# Checksums from ESP-IDF's tools/tools.json
QEMU_BUILDS = {
    "Linux x86_64": ("x86_64-linux-gnu",
                     "0eecb2a34a5586c0e59110f77b9343b7b336e82fdb0e1a30e1dc1bab8a547e35"),
    "Linux aarch64": ("aarch64-linux-gnu",
                      "00de5985094c14e47d1b38464a006b8ed64fd0fa7a289c56da24f3a329f65339"),
    "Darwin x86_64": ("x86_64-apple-darwin",
                      "ae8170fe46bcdfa54a7c0d7afcdb7a066711991be680f72ff7bbc6c4ae3ad88f"),
    "Darwin arm64": ("aarch64-apple-darwin",
                     "bb8c15810565d3df1665dc34962430885e11bc95575b228fb44698146be1e9d6"),
    "Windows AMD64": ("x86_64-w64-mingw32",
                      "3c483d77f5350a568df1faf4d8dbc82c95d6bc2b826d0d4be910485e0a68ca2a"),
}

# QEMU has no Wi-Fi. This starts its wired network chip instead and reports the
# address as a Wi-Fi one, so everything that waits for Wi-Fi starts as usual.
NETWORK = """#include <esp_eth.h>
#include <esp_eth_mac_openeth.h>
#include <esp_heap_caps.h>

static void emulator_got_ip(void *, esp_event_base_t, int32_t, void *event_data)
{
    esp_event_post(IP_EVENT, IP_EVENT_STA_GOT_IP, event_data, sizeof(ip_event_got_ip_t),
                   portMAX_DELAY);
}

int WiFiManager::start()
{
    if (_wifi_sta != nullptr)
        return 0;

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
    _wifi_sta = esp_netif_new(&netif_config);

    // The driver's interrupt handler also runs while flash is read, when PSRAM is out of reach
    heap_caps_malloc_extmem_enable(SIZE_MAX);
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.autonego_timeout_ms = 100;
    esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(esp_eth_mac_new_openeth(&mac_config),
                                                     esp_eth_phy_new_dp83848(&phy_config));
    esp_eth_handle_t eth_handle = nullptr;
    ESP_ERROR_CHECK(esp_eth_driver_install(&eth_config, &eth_handle));
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    ESP_ERROR_CHECK(esp_netif_attach(_wifi_sta, esp_eth_new_netif_glue(eth_handle)));

    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, emulator_got_ip,
                                               nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, _wifi_event_handler,
                                               this));
    ESP_ERROR_CHECK(esp_eth_start(eth_handle));
    return 0;
}

int wifi_start_unused(WiFiManager *)
{
#if 0"""

# (file, text to find, replacement). The text must be there exactly once.
EDITS = [
    ("lib/hardware/fnWiFi.cpp", "int WiFiManager::start()\n{", NETWORK),
    ("lib/hardware/fnWiFi.cpp", "\n// Attempts to connect using information in Config (if any)",
     "#endif\nreturn 0;\n}\n\n// Attempts to connect using information in Config (if any)"),
    # QEMU has the chip's SD/MMC controller, not a card on the SPI bus.
    ("lib/FileSystem/fnFsSD.cpp", "#include <driver/sdmmc_host.h>",
     "#include <driver/sdmmc_host.h>\n#define SDMMC_HOST_WIDTH 1"),
    # QEMU does not switch HIMEM banks: every bank reads back the last one written.
    ("lib/meatloaf/meat_session.cpp", "status = esp_himem_alloc(himemSize, &m_handle);",
     "status = ESP_ERR_NO_MEM;"),
    # Its helper comes from the component registry, only to set a version number.
    ("components/openai/idf_component.yml", "  cmake_utilities:\n    version: 0.*\n", ""),
    ("components/openai/CMakeLists.txt", "include(package_manager)\n", ""),
    ("components/openai/CMakeLists.txt",
     "cu_pkg_define_version(${CMAKE_CURRENT_LIST_DIR})\n",
     "target_compile_definitions(${COMPONENT_LIB} PRIVATE OPENAI_VER_MAJOR=1\n"
     "                           OPENAI_VER_MINOR=0 OPENAI_VER_PATCH=0)\n"),
]
for sd_pin in ("clk", "cmd", "d0 ", "d1 ", "d2 ", "d3 ", "wp "):
    EDITS.append(("lib/FileSystem/fnFsSD.cpp",
                  f"    slot_config.{sd_pin} = PIN_SD_HOST_{sd_pin.strip().upper()};\n", ""))


def replace_once(name, text, old, new):
    if text.count(old) != 1:
        sys.exit(f"{name}: expected exactly one place with:\n{old}\n"
                 "The firmware changed; update EDITS in emulator.py.")
    return text.replace(old, new)


def get_qemu():
    key = f"{platform.system()} {platform.machine()}"
    if key not in QEMU_BUILDS:
        sys.exit(f"No QEMU build known for {key}")
    target, checksum = QEMU_BUILDS[key]
    WORK.mkdir(exist_ok=True)
    if not QEMU.exists():
        name = QEMU_NAME.format(target)
        archive = WORK / name
        print(f"Downloading {name}")
        with urllib.request.urlopen(QEMU_RELEASE + name) as reply, open(archive, "wb") as out:
            shutil.copyfileobj(reply, out)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != checksum:
            archive.unlink()
            sys.exit("Checksum of the QEMU download is wrong")
        with tarfile.open(archive) as tar:
            tar.extractall(WORK, filter="data")
        archive.unlink()
    result = subprocess.run([QEMU, "--version"], capture_output=True, text=True)
    if result.returncode:
        sys.exit(f"{result.stderr}QEMU does not start: install the library named above")
    print(result.stdout.splitlines()[0])


def setup(_args):
    get_qemu()
    make_card()
    if not find_pio():
        print("PlatformIO not found: install it, or set PIO to its path")


def make_card():
    """Make an empty FAT32 card of 256 MB, unless there is one."""
    if CARD.exists():
        return
    sectors = 256 * 1024 * 1024 // 512
    reserved = 32
    # One sector per cluster: a card this small with larger ones is not FAT32
    fat_size = -(-(sectors - reserved + 2) // 130)
    free = sectors - reserved - 2 * fat_size - 1
    label = b"MEATLOAF   "
    boot = (b"\xeb\x58\x90MEATLOAF"
            + struct.pack("<HBHBHHBHHHIIIHHIHH12xBBBI", 512, 1, reserved, 2, 0, 0, 0xF8, 0, 63, 255,
                          0, sectors, fat_size, 0, 0, 2, 1, 6, 0x80, 0, 0x29, 0x4D4C4F41)
            + label + b"FAT32   ").ljust(510, b"\0") + b"\x55\xaa"
    info = (b"RRaA".ljust(484, b"\0") + b"rrAa" + struct.pack("<II", free, 3)).ljust(510, b"\0")
    info += b"\x55\xaa"
    root = reserved + 2 * fat_size
    with open(CARD, "wb") as card:
        card.truncate(sectors * 512)
        for sector, data in ((0, boot + info), (6, boot + info),
                             (reserved, struct.pack("<III", 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF)),
                             (reserved + fat_size,
                              struct.pack("<III", 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF)),
                             (root, label + b"\x08")):
            card.seek(sector * 512)
            card.write(data)


def find_pio():
    return (os.environ.get("PIO") or shutil.which("pio")
            or shutil.which("pio", path=str(Path.home() / ".platformio/penv"
                                            / ("Scripts" if os.name == "nt" else "bin"))))


def sync_tree(env):
    """Copy the working tree with the emulator edits; touch only changed files."""
    listed = subprocess.run(["git", "-C", REPO, "ls-files", "-coz", "--exclude-standard"],
                            check=True, capture_output=True, encoding="utf-8").stdout.split("\0")
    names = {name for name in listed if name and (REPO / name).is_file()
             and not name.startswith(".claude/")}
    edited = {}
    for name, old, new in EDITS:
        text = edited.get(name) or (REPO / name).read_text(encoding="utf-8")
        edited[name] = replace_once(name, text, old, new)

    config = (REPO / "platformio.ini.sample").read_text(encoding="utf-8")
    config = re.sub(r"^;?(environment|flash_size) *=.*\n", "", config, flags=re.M)
    edited["platformio.ini"] = replace_once(
        "platformio.ini.sample", config, "[meatloaf]\n",
        f"[meatloaf]\nenvironment = {env}\nflash_size = {BOARDS[env][1]}m\n")
    board = f"sdkconfig.{env}"
    edited[board] = replace_once(board, (REPO / board).read_text(encoding="utf-8"),
                                 "# CONFIG_ETH_USE_OPENETH is not set",
                                 "CONFIG_ETH_USE_OPENETH=y\n"
                                 "CONFIG_ETH_OPENETH_DMA_RX_BUFFER_NUM=4\n"
                                 "CONFIG_ETH_OPENETH_DMA_TX_BUFFER_NUM=1")
    # QEMU's flash chip returns wrong data in QIO mode
    edited[board] = edited[board].replace("CONFIG_ESPTOOLPY_FLASHMODE_QIO=y",
                                          "CONFIG_ESPTOOLPY_FLASHMODE_DIO=y")
    # The S3's console is its USB port, which only a USB host can read
    if "CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y" in edited[board]:
        edited[board] = edited[board].replace("CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y\n", "")
        edited[board] = re.sub(r"# (CONFIG_(ESP_)?CONSOLE_UART)_CUSTOM is not set",
                               r"\1_CUSTOM=y\n\1_BAUDRATE=2000000", edited[board])

    names |= set(edited)
    manifest = WORK / "files.txt"
    before = set(manifest.read_text(encoding="utf-8").split("\n")) if manifest.exists() else set()
    for name in before - names:
        (TREE / name).unlink(missing_ok=True)
    changed = before ^ names
    for name in names:
        source = REPO / name
        data = edited[name].encode("utf-8") if name in edited else source.read_bytes()
        target = TREE / name
        # The build rewrites the sdkconfig, so compare with what was put there last
        given = WORK / "given" / name if name == board else target
        if given.is_file() and given.read_bytes() == data and target.is_file():
            continue
        for path in {given, target}:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        if name.endswith("CMakeLists.txt"):
            changed.add(name)
    if any(name.endswith((".c", ".cpp", ".S", "CMakeLists.txt")) for name in changed):
        # The list of sources and the component settings are cached here
        (TREE / ".pio/build" / env / "CMakeCache.txt").unlink(missing_ok=True)
    manifest.write_text("\n".join(names), encoding="utf-8")


def build(env):
    pio = find_pio()
    if not pio:
        sys.exit("PlatformIO not found: install it, or set PIO to its path")
    WORK.mkdir(exist_ok=True)
    sync_tree(env)
    log = WORK / "build.log"
    print(f"Building {env}, log in {log}", flush=True)
    with open(log, "w") as out:
        for target in ([], ["-t", "buildfs"]):
            command = [pio, "run", "-d", TREE, "-e", env, *target]
            if subprocess.run(command, stdout=out, stderr=subprocess.STDOUT,
                              env={**os.environ, "PYTHONIOENCODING": "utf-8"}).returncode:
                output = log.read_text(encoding="utf-8", errors="replace")
                errors = [line for line in output.splitlines()
                          if re.search(r"error:|CMake Error|overflowed|undefined ref", line)]
                sys.exit("Build failed\n" + "\n".join(errors[:20]))

    _chip, flash_size, bootloader = BOARDS[env]
    output = TREE / ".pio/build" / env
    storage = re.search(r"^storage,[^,]*,[^,]*, *(\w+)",
                        (TREE / f"boards/partitions.{flash_size}m.csv").read_text(), re.M)
    image = bytearray(b"\xff" * (flash_size * 1024 * 1024))
    for offset, name in ((bootloader, "bootloader.bin"), (0x8000, "partitions.bin"),
                         (0x10000, "firmware.bin"), (int(storage[1], 0), "littlefs.bin")):
        data = (output / name).read_bytes()
        image[offset:offset + len(data)] = data
    FLASH.write_bytes(image)
    BUILT.write_text(env)
    print(f"Wrote {FLASH}")


def running():
    try:
        pid = int(PID.read_text())
        os.kill(pid, 0)
        return pid
    except (OSError, ValueError):
        return None


def qemu_command():
    """Return the command that boots the last build, with the network and the SD card."""
    for path in (QEMU, FLASH, BUILT, CARD):
        if not path.exists():
            sys.exit(f"{path} is missing: run setup and build first")
    chip = BOARDS[BUILT.read_text()][0]
    return [QEMU, "-display", "none", "-no-reboot", "-machine", chip, *PSRAM[chip],
            "-drive", f"file={FLASH},if=mtd,format=raw",
            "-drive", f"file={CARD},if=sd,format=raw",
            "-nic", (f"user,model=open_eth,hostfwd=tcp:127.0.0.1:{WEB_PORT}-:80,"
                     f"hostfwd=tcp:127.0.0.1:{CONSOLE_PORT}-:23"),
            "-global", f"driver=timer.{chip}.timg,property=wdt_disable,value=true"]


def start(args):
    if running():
        sys.exit("Already running: use stop first")
    command = qemu_command()
    if not KEYS.exists():
        os.mkfifo(KEYS)
    # QEMU inherits this, so the pipe always has a writer and never reads as closed
    keys = os.open(KEYS, os.O_RDWR)
    subprocess.run([*command, "-daemonize", "-pidfile", PID,
                    "-chardev", f"file,id=uart,path={LOG},input-path={KEYS}",
                    "-serial", "chardev:uart"], check=True, pass_fds=(keys,))
    os.close(keys)
    deadline = time.time() + args.wait
    while time.time() < deadline:
        text = LOG.read_text(errors="replace") if LOG.exists() else ""
        if "READY." in text and "TCP Console Started!" in text:
            break
        if not running():
            sys.exit(f"The board crashed or rebooted, see the end of {LOG}")
        time.sleep(0.5)
    else:
        sys.exit(f"No READY. after {args.wait} s, see {LOG}")
    type_line("")  # The console sleeps until its first key, and drops that key
    print(f"Running. Web and WebDAV: http://127.0.0.1:{WEB_PORT}/  "
          f"TCP console: port {CONSOLE_PORT}  Log: {LOG}")


def stop(_args):
    pid = running()
    if pid:
        os.kill(pid, signal.SIGTERM)
        while running():
            time.sleep(0.1)
    PID.unlink(missing_ok=True)
    print("Stopped" if pid else "Not running")


def status(_args):
    pid = running()
    print(f"Running, pid {pid}" if pid else "Not running")
    sys.exit(0 if pid else 1)


def type_line(text):
    with open(KEYS, "wb") as keys:
        keys.write(text.encode() + b"\r")


def send(args):
    """Type a command on the serial console and print what comes back."""
    if not running():
        sys.exit("Not running")
    with open(LOG, "rb") as log:
        log.seek(0, os.SEEK_END)
        type_line(args.command)
        quiet_since = time.time()
        give_up = quiet_since + 60
        at_prompt = False
        while time.time() - quiet_since < (0.3 if at_prompt else args.wait):
            if time.time() > give_up:
                sys.exit("\nStill printing after 60 s")
            data = log.read()
            if data:
                sys.stdout.write(data.decode(errors="replace"))
                quiet_since = time.time()
                at_prompt = data.endswith(b"]# ")
            time.sleep(0.05)
    print()
    if not running():
        sys.exit(f"The board crashed or rebooted, see the end of {LOG}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    commands = parser.add_subparsers(dest="name", required=True)
    commands.add_parser("setup", help="download QEMU, make the SD card").set_defaults(run=setup)
    build_parser = commands.add_parser("build", help="build the working tree for the emulator")
    build_parser.add_argument("--env", default="fujiloaf-rev0",
                              choices=BOARDS)
    build_parser.set_defaults(run=lambda args: build(args.env))
    start_parser = commands.add_parser("start", help="boot and wait for READY.")
    start_parser.add_argument("--wait", type=int, default=180, help="seconds")
    start_parser.set_defaults(run=start)
    commands.add_parser("stop").set_defaults(run=stop)
    commands.add_parser("status").set_defaults(run=status)
    send_parser = commands.add_parser("send", help="run a console command")
    send_parser.add_argument("command")
    send_parser.add_argument("--wait", type=float, default=2,
                             help="stop after this many quiet seconds")
    send_parser.set_defaults(run=send)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
