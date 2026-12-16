// Native tests for the IEC host disk-image model: geometry, drive
// classification from ROM bytes, dump/write format choice and error bytes.
// The model has no device includes, so it is compiled straight in, the way
// test_device_identity builds iec_device_identity.

#include <unity.h>
#include <cstring>

#include "../../../lib/bus/iec/iec_disk_image.cpp"

void setUp(void) {}
void tearDown(void) {}

static const uint8_t Z[2] = {0, 0};

void test_d64_geometry(void)
{
    IECGeometry g = iecGeometry(IEC_IMG_D64);
    TEST_ASSERT_EQUAL_UINT16(35, g.tracks);
    TEST_ASSERT_EQUAL_UINT32(683, g.blocks);
    TEST_ASSERT_EQUAL_UINT32(174848, iecImageSize(g, false));
    TEST_ASSERT_EQUAL_UINT32(175531, iecImageSize(g, true));
    TEST_ASSERT_EQUAL_UINT16(21, iecSectorsPerTrack(IEC_IMG_D64, 17));
    TEST_ASSERT_EQUAL_UINT16(19, iecSectorsPerTrack(IEC_IMG_D64, 18));
    TEST_ASSERT_EQUAL_UINT16(18, iecSectorsPerTrack(IEC_IMG_D64, 25));
    TEST_ASSERT_EQUAL_UINT16(17, iecSectorsPerTrack(IEC_IMG_D64, 31));
    TEST_ASSERT_EQUAL_UINT16(0, iecSectorsPerTrack(IEC_IMG_D64, 36));
    TEST_ASSERT_EQUAL_UINT16(0, iecSectorsPerTrack(IEC_IMG_D64, 0));
}

void test_d71_geometry(void)
{
    IECGeometry g = iecGeometry(IEC_IMG_D71);
    TEST_ASSERT_EQUAL_UINT16(70, g.tracks);
    TEST_ASSERT_EQUAL_UINT32(1366, g.blocks);
    TEST_ASSERT_EQUAL_UINT32(349696, iecImageSize(g, false));
    TEST_ASSERT_EQUAL_UINT32(351062, iecImageSize(g, true));
    TEST_ASSERT_EQUAL_UINT16(21, iecSectorsPerTrack(IEC_IMG_D71, 36));
    TEST_ASSERT_EQUAL_UINT16(19, iecSectorsPerTrack(IEC_IMG_D71, 53));
    TEST_ASSERT_EQUAL_UINT16(17, iecSectorsPerTrack(IEC_IMG_D71, 70));
    TEST_ASSERT_EQUAL_UINT16(0, iecSectorsPerTrack(IEC_IMG_D71, 71));
}

void test_d81_geometry(void)
{
    IECGeometry g = iecGeometry(IEC_IMG_D81);
    TEST_ASSERT_EQUAL_UINT16(80, g.tracks);
    TEST_ASSERT_EQUAL_UINT32(3200, g.blocks);
    TEST_ASSERT_EQUAL_UINT32(819200, iecImageSize(g, false));
    TEST_ASSERT_EQUAL_UINT32(822400, iecImageSize(g, true));
    TEST_ASSERT_EQUAL_UINT16(40, iecSectorsPerTrack(IEC_IMG_D81, 80));
    TEST_ASSERT_EQUAL_UINT16(0, iecSectorsPerTrack(IEC_IMG_D81, 81));
}

void test_dnp_geometry(void)
{
    IECGeometry g = iecGeometry(IEC_IMG_DNP, 4);
    TEST_ASSERT_EQUAL_UINT16(4, g.tracks);
    TEST_ASSERT_EQUAL_UINT32(1024, g.blocks);
    TEST_ASSERT_EQUAL_UINT32(262144, iecImageSize(g, false));
    TEST_ASSERT_EQUAL_UINT16(256, iecSectorsPerTrack(IEC_IMG_DNP, 1));
}

void test_format_from_name(void)
{
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D64, iecFormatFromName("/sd/game.D64"));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D71, iecFormatFromName("x.d71"));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D81, iecFormatFromName("x.d81"));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_DNP, iecFormatFromName("x.dnp"));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_DHD, iecFormatFromName("x.dhd"));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_UNKNOWN, iecFormatFromName("x.prg"));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_UNKNOWN, iecFormatFromName("noext"));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_UNKNOWN, iecFormatFromName("dir.d64/file"));
}

void test_format_from_partition_type(void)
{
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_DNP, iecFormatFromPartitionType(1));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D64, iecFormatFromPartitionType(2));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D71, iecFormatFromPartitionType(3));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D81, iecFormatFromPartitionType(4));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_UNKNOWN, iecFormatFromPartitionType(0));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_UNKNOWN, iecFormatFromPartitionType(0xFF));
}

void test_classify(void)
{
    const uint8_t hd[2] = {'H', 'D'}, fd[2] = {'F', 'D'}, rl[2] = {'R', 'L'};
    const uint8_t r1581[2] = {'5', '8'}, r1571[2] = {'5', '7'}, r1541[2] = {'5', '4'};
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_CMD_HD, iecClassifyDrive(hd, Z, Z, nullptr));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_CMD_FD, iecClassifyDrive(fd, Z, Z, nullptr));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_CMD_RAMLINK, iecClassifyDrive(rl, Z, Z, nullptr));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_1581, iecClassifyDrive(Z, r1581, Z, nullptr));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_1571, iecClassifyDrive(Z, Z, r1571, nullptr));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_1541, iecClassifyDrive(Z, Z, r1541, nullptr));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_1541, iecClassifyDrive(Z, Z, Z, "73,CBM DOS V2.6 1541,00,00"));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_1571, iecClassifyDrive(Z, Z, Z, "73,CBM DOS V3.0 1571,00,00"));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_UNKNOWN, iecClassifyDrive(Z, Z, Z, "73,SD2IEC V1.0,00,00"));
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_UNKNOWN, iecClassifyDrive(Z, Z, Z, nullptr));
    // A JiffyDOS 1541 answers UI with its own banner; the ROM bytes still say 54.
    TEST_ASSERT_EQUAL_UINT8(IEC_DRV_1541, iecClassifyDrive(Z, Z, r1541, "73,JIFFYDOS 5.0 1541,00,00"));
    TEST_ASSERT_EQUAL_STRING("1541", iecDriveName(IEC_DRV_1541));
    TEST_ASSERT_EQUAL_STRING("CMD HD", iecDriveName(IEC_DRV_CMD_HD));
}

void test_choose_native(void)
{
    const char* why = nullptr;
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D64, iecChooseDumpFormat(IEC_DRV_1541, IEC_IMG_UNKNOWN, &why));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D71, iecChooseDumpFormat(IEC_DRV_1571, IEC_IMG_UNKNOWN, &why));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D64, iecChooseDumpFormat(IEC_DRV_1571, IEC_IMG_D64, &why));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D81, iecChooseDumpFormat(IEC_DRV_1581, IEC_IMG_UNKNOWN, &why));
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_DHD, iecChooseDumpFormat(IEC_DRV_CMD_HD, IEC_IMG_UNKNOWN, &why));
}

void test_choose_refuses(void)
{
    const char* why = nullptr;
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_UNKNOWN, iecChooseDumpFormat(IEC_DRV_1541, IEC_IMG_D71, &why));
    TEST_ASSERT_NOT_NULL(why);
    why = nullptr;
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_UNKNOWN, iecChooseDumpFormat(IEC_DRV_1541, IEC_IMG_D81, &why));
    TEST_ASSERT_NOT_NULL(why);
}

void test_choose_unknown_drive(void)
{
    const char* why = nullptr;
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_UNKNOWN, iecChooseDumpFormat(IEC_DRV_UNKNOWN, IEC_IMG_UNKNOWN, &why));
    TEST_ASSERT_NOT_NULL(why);
    TEST_ASSERT_EQUAL_UINT8(IEC_IMG_D64, iecChooseDumpFormat(IEC_DRV_UNKNOWN, IEC_IMG_D64, &why));
}

void test_write_refuses_mismatch(void)
{
    const char* why = nullptr;
    TEST_ASSERT_FALSE(iecCanWrite(IEC_DRV_1541, IEC_IMG_UNKNOWN, IEC_IMG_D81, &why));
    TEST_ASSERT_NOT_NULL(why);
    TEST_ASSERT_FALSE(iecCanWrite(IEC_DRV_1541, IEC_IMG_UNKNOWN, IEC_IMG_D71, &why));
    TEST_ASSERT_TRUE(iecCanWrite(IEC_DRV_1541, IEC_IMG_UNKNOWN, IEC_IMG_D64, &why));
    TEST_ASSERT_TRUE(iecCanWrite(IEC_DRV_1571, IEC_IMG_UNKNOWN, IEC_IMG_D64, &why));
    TEST_ASSERT_TRUE(iecCanWrite(IEC_DRV_1571, IEC_IMG_UNKNOWN, IEC_IMG_D71, &why));
    TEST_ASSERT_TRUE(iecCanWrite(IEC_DRV_1581, IEC_IMG_UNKNOWN, IEC_IMG_D81, &why));
    TEST_ASSERT_FALSE(iecCanWrite(IEC_DRV_CMD_HD, IEC_IMG_D81, IEC_IMG_D64, &why));
    TEST_ASSERT_TRUE(iecCanWrite(IEC_DRV_CMD_HD, IEC_IMG_D81, IEC_IMG_D81, &why));
    // A whole-drive or unknown target is never written blind.
    TEST_ASSERT_FALSE(iecCanWrite(IEC_DRV_UNKNOWN, IEC_IMG_UNKNOWN, IEC_IMG_D64, &why));
    TEST_ASSERT_FALSE(iecCanWrite(IEC_DRV_CMD_HD, IEC_IMG_UNKNOWN, IEC_IMG_DHD, &why));
}

void test_error_byte(void)
{
    TEST_ASSERT_EQUAL_HEX8(0x01, iecErrorByte(0));
    TEST_ASSERT_EQUAL_HEX8(0x01, iecErrorByte(1));
    TEST_ASSERT_EQUAL_HEX8(0x02, iecErrorByte(20));
    TEST_ASSERT_EQUAL_HEX8(0x05, iecErrorByte(23));
    TEST_ASSERT_EQUAL_HEX8(0x0B, iecErrorByte(29));
    TEST_ASSERT_EQUAL_HEX8(0x00, iecErrorByte(66));
}


void test_dump_error_summary()
{
    uint8_t bytes[683];
    IECDumpTally tally = { 683, 0, bytes };
    tally.reset();
    TEST_ASSERT_FALSE(tally.any());
    tally.record(5, 23);
    TEST_ASSERT_TRUE(tally.any());
    TEST_ASSERT_EQUAL_UINT32(1, tally.errors);
    TEST_ASSERT_EQUAL_HEX8(0x05, bytes[5]);
    for (uint32_t i = 0; i < 683; i++)
        if (i != 5) TEST_ASSERT_EQUAL_HEX8(0x01, bytes[i]);
    tally.record(6, 0);                       // OK leaves the tally clean
    TEST_ASSERT_EQUAL_UINT32(1, tally.errors);
    TEST_ASSERT_EQUAL_HEX8(0x01, bytes[6]);
}

void test_dump_should_abort()
{
    TEST_ASSERT_FALSE(iecDumpShouldAbort(0));
    TEST_ASSERT_TRUE(iecDumpShouldAbort(1));
}

void test_format_command_keeps_the_image_id()
{
    char cmd[16];
    iecFormatCommand(cmd, sizeof(cmd), 'X', 'X');
    TEST_ASSERT_EQUAL_STRING("N0:D71,XX", cmd);
    iecFormatCommand(cmd, sizeof(cmd), '2', 'A');
    TEST_ASSERT_EQUAL_STRING("N0:D71,2A", cmd);
}

void test_format_command_replaces_an_unsafe_id()
{
    char cmd[16];
    iecFormatCommand(cmd, sizeof(cmd), ',', 'A');   // splits the command
    TEST_ASSERT_EQUAL_STRING("N0:D71,71", cmd);
    iecFormatCommand(cmd, sizeof(cmd), 0xA0, 0xA0); // shifted space, unset id
    TEST_ASSERT_EQUAL_STRING("N0:D71,71", cmd);
    iecFormatCommand(cmd, sizeof(cmd), '*', '1');
    TEST_ASSERT_EQUAL_STRING("N0:D71,71", cmd);
}

// A U2 cut short by a late byte runs with the prefix the drive received:
// "U2 2 0 46 17" can become "U2 2 0 46 1", a write to the wrong sector. A cut
// in the track, or before the sector, leaves a parameter missing and is refused.
void test_u2_stray_target_is_the_first_sector_digit()
{
    uint16_t t = 0; uint8_t s = 0;
    TEST_ASSERT_TRUE(iecU2StrayTarget(46, 17, &t, &s));
    TEST_ASSERT_EQUAL_UINT16(46, t);
    TEST_ASSERT_EQUAL_UINT8(1, s);
    TEST_ASSERT_TRUE(iecU2StrayTarget(35, 20, &t, &s));
    TEST_ASSERT_EQUAL_UINT16(35, t);
    TEST_ASSERT_EQUAL_UINT8(2, s);
}

void test_u2_with_a_one_digit_sector_has_no_stray_target()
{
    uint16_t t = 0; uint8_t s = 0;
    TEST_ASSERT_FALSE(iecU2StrayTarget(18, 9, &t, &s));
    TEST_ASSERT_FALSE(iecU2StrayTarget(1, 0, &t, &s));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_d64_geometry);
    RUN_TEST(test_d71_geometry);
    RUN_TEST(test_d81_geometry);
    RUN_TEST(test_dnp_geometry);
    RUN_TEST(test_format_from_name);
    RUN_TEST(test_format_from_partition_type);
    RUN_TEST(test_classify);
    RUN_TEST(test_choose_native);
    RUN_TEST(test_choose_refuses);
    RUN_TEST(test_choose_unknown_drive);
    RUN_TEST(test_write_refuses_mismatch);
    RUN_TEST(test_error_byte);
    RUN_TEST(test_dump_error_summary);
    RUN_TEST(test_dump_should_abort);
    RUN_TEST(test_format_command_keeps_the_image_id);
    RUN_TEST(test_format_command_replaces_an_unsafe_id);
    RUN_TEST(test_u2_stray_target_is_the_first_sector_digit);
    RUN_TEST(test_u2_with_a_one_digit_sector_has_no_stray_target);
    return UNITY_END();
}
