# Create a compressed ZIP file of meatloaf firmware
# for use with the meatloaf web flaser

import sys, os, configparser, json, shutil, re, subprocess, pprint
from os.path import join
from datetime import datetime
from zipfile import ZipFile

Import("env")
# print(pprint.pformat(env.Dictionary()))
# exit(0)

#platform = env.PioPlatform()

print("Build firmware ZIP enabled")

environment_name = env['PIOENV']

print(f"Creating firmware ZIP for environment: {environment_name}")

def image_info(filename):
    """
    https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/app_image_format.html
    """
    global flash_size
    with open(filename, "rb") as f:
        try:
            common_header = f.read(8)
            print(f"Common: [{' '.join(format(x, '02X') for x in common_header)}]")
            magic = common_header[0]
            spi_size = common_header[3]

            extended_header = f.read(16)
            print(f"Extended: [{' '.join(format(x, '02X') for x in extended_header)}]")
            chip_id = int.from_bytes(extended_header[4:5], "little")

            print(f"magic 0x{magic:02X}, spi_size 0x{spi_size:02X}, chip_id 0x{chip_id:02X}")
        except IndexError:
            print("File is empty")

        if magic not in [0xE9, 0xEA]:
            print(f"This is not a valid image (invalid magic number: {magic:#x})")
            exit(0)

        if chip_id == 0x00:
            chip_name = "esp32"
        elif chip_id == 0x09:
            chip_name = "esp32s3"

        if spi_size >= 0x50:
            chip_flash_size = "32m"
        elif spi_size >= 0x40:
            chip_flash_size = "16m"
        elif spi_size >= 0x30:
            chip_flash_size = "8m"
        elif spi_size >= 0x20:
            chip_flash_size = "4m"

        print(f"Chip name: {chip_name}, Flash size: {chip_flash_size}")

        return chip_name, chip_flash_size

def makezip(source, target, env):
    global environment_name

    # Create the 'firmware' output dir if it doesn't exist
    firmware_dir = 'firmware'
    if not os.path.exists(firmware_dir):
        os.makedirs(firmware_dir)

    # Make sure all the files are built and ready to zip
    zipit = True
    builtit = False
    if not os.path.exists(env.subst("$BUILD_DIR/bootloader.bin")):
        print("\033[1;31mBOOTLOADER not available to pack in firmware zip\033[1;37m")
        zipit = False
    if not os.path.exists(env.subst("$BUILD_DIR/partitions.bin")):
        print("\033[1;31mPARTITIONS not available to pack in firmware zip\033[1;37m")
        zipit = False
    if not os.path.exists(env.subst("$BUILD_DIR/firmware.bin")):
        print("\033[1;31mFIRMWARE not available to pack in firmware zip\033[1;37m")
        zipit = False
    if not os.path.exists(env.subst("$BUILD_DIR/littlefs.bin")):
        print("\033[1;31mLittleFS not available to archive in firmware zip, building...\033[1;37m")
        os.system("pio run -t buildfs -e " + environment_name)
        zipit = False
        builtit = True

    if zipit == True:
        # # Get the build_board variable
        # config = configparser.ConfigParser()
        # config.read(ini_file)
        # environment = "env:"+config['meatloaf']['environment'].split()[0]
        # print(f"Creating firmware zip for Meatloaf ESP32 Board: {config[environment]['board']}")

        #board = env.BoardConfig().get('name')
        print(f"Creating firmware zip for Meatloaf ESP32 Board: {environment_name}")

        # Get version information
        with open("include/version.h", "r") as file:
            version_content = file.read()
        defines = re.findall(r'#define\s+(\w+)\s+"?([^"\n]+)"?\n', version_content)

        version = {}
        for define in defines:
            name = define[0]
            value = define[1]
            version[name] = value

        # Prefer the environment's user-facing board description when set.
        version_desc = env.GetProjectOption("custom_firmware_description", "").strip()
        if not version_desc:
            version_desc = subprocess.getoutput(
                "git log -1 --pretty=%B"
            ).replace("\n", " ").strip()
        if not version_desc:
            version_desc = version['FN_VERSION_FULL']

        try:
            version_build = subprocess.check_output(["git", "rev-parse", "--short", "HEAD"], universal_newlines=True).strip()
        except subprocess.CalledProcessError as e:
            version_build = "NOGIT"

        version['FN_VERSION_DESC'] = version_desc
        version['FN_VERSION_BUILD'] = version_build
        version['BUILD_DATE'] = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

        # Filename variables
        # environment_name = config['meatloaf']['environment'].split()[0]
        firmware_date = datetime.now().strftime("%Y%m%d.%H")
        releasefile = firmware_dir+"/release.json"
        firmwarezip = firmware_dir+"/meatloaf."+environment_name+"."+firmware_date+".zip"

        chip_name, flash_size = image_info(env.subst("$BUILD_DIR/firmware.bin"))

        # Copy filesystem image to firmware folder
        try:
            shutil.copy(env.subst("$BUILD_DIR/littlefs.bin"), firmware_dir+"/filesystem.bin")
        except: pass

        # Clean the firmware output dir
        try:
            if os.path.isfile(releasefile):
                os.unlink(releasefile)
        except Exception as e:
            print('Failed to delete %s. Reason: %s' % (releasefile, e))
        try:
            if os.path.isfile(firmwarezip):
                os.unlink(firmwarezip)
        except Exception as e:
            print('Failed to delete %s. Reason: %s' % (firmwarezip, e))

        # Create release JSON
        json_contents = {
            "version": version['FN_VERSION_FULL'],
            "version_date": version['FN_VERSION_DATE'],
            "build_date": version['BUILD_DATE'],
            "description": version['FN_VERSION_DESC'],
            "git_commit": version['FN_VERSION_BUILD'],
            "files": []
        }

        # Read the release template file
        release_template = join(firmware_dir, "bin", f"release.{flash_size}.json") 
        with open(release_template, 'r') as file:
            json_contents['files'] += json.load(file)

        # Set the bootloader offset
        if chip_name == "esp32s3":
            json_contents['files'][0]["offset"] = "0x0000"
        else:
            json_contents['files'][0]["offset"] = "0x1000"

        # Save Release JSON
        with open('firmware/release.json', 'w') as f:
            #f.write(json_contents)
            f.write(json.dumps(json_contents, indent=4))

        # Create the ZIP File
        try:
            with ZipFile(firmwarezip, 'w') as zip_object:
                zip_object.write(f"{firmware_dir}/release.json", "release.json")
                zip_object.write(f"{firmware_dir}/bin/bootloader.{chip_name}.{flash_size}.bin", "bootloader.bin")
                zip_object.write(env.subst("$BUILD_DIR/partitions.bin"), "partitions.bin")

                # New archive files
                #zip_object.write(f"{firmware_dir}/bin/nvs.bin", "nvs.bin")
                zip_object.write(env.subst("$BUILD_DIR/firmware.bin"), "main.bin")
                zip_object.write(f"{firmware_dir}/bin/update.{chip_name}.{flash_size}.bin", "update.bin")
                zip_object.write(f"{firmware_dir}/filesystem.bin", "storage.bin")

                # Old archive files
                #zip_object.write(env.subst("$BUILD_DIR/firmware.bin"), "firmware.bin")
                #zip_object.write(f"{firmware_dir}/filesystem.bin", "filesystem.bin")
        finally:
            print("\033[1;32m")
            print("*" * 80)
            print("*")
            print("*   FIRMWARE ZIP CREATED AT: " + firmwarezip)
            print("*")
            print("*" * 80)
            print("\033[1;37m")

    else:
        if builtit == False:
            print("\033[1;31m*** Skipping making firmware ZIP due to error\033[1;37m")

env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", makezip)
env.AddPostAction("buildfs", makezip)
