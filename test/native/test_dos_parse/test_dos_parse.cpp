#include <cerrno>
#include <unity.h>
#include <string>
#include <cstring>

#include "../../../lib/device/iec/drive/dos/open_spec.cpp"

void setUp(void) {}
void tearDown(void) {}

using std::ios_base;
static OpenRequest P(uint8_t ch, const char *s) { return parseOpenSpec(ch, s); }

void test_mode_channel1_is_out(void) { TEST_ASSERT_TRUE(P(1, "FOO").mode == ios_base::out); }
void test_mode_default_in(void) { TEST_ASSERT_TRUE(P(2, "FOO").mode == ios_base::in); }
void test_mode_w(void) { TEST_ASSERT_TRUE(P(2, "FOO,S,W").mode == ios_base::out); }
void test_mode_r_on_channel1(void) { TEST_ASSERT_TRUE(P(1, "FOO,S,R").mode == ios_base::in); }
void test_mode_r(void) { TEST_ASSERT_TRUE(P(2, "FOO,S,R").mode == ios_base::in); }
void test_url_modes(void)
{
    TEST_ASSERT_TRUE(P(2, "http://x/y").mode == (ios_base::in | ios_base::out));
    TEST_ASSERT_TRUE(P(0, "http://x/y").mode == ios_base::in);
}
void test_overwrite_prefixes(void)
{
    const char *v[] = {"@0:FOO", ":FOO", "@:FOO"};
    for (const char *s : v) {
        OpenRequest r = P(1, s);
        TEST_ASSERT_TRUE(r.overwrite);
        TEST_ASSERT_EQUAL_STRING("FOO", r.name.c_str());
    }
    OpenRequest r = P(2, "0:FOO");
    TEST_ASSERT_FALSE(r.overwrite);
    TEST_ASSERT_EQUAL_STRING("FOO", r.name.c_str());

    // On a read a leading '@' or ':' is part of the file name.
    r = P(2, "@");
    TEST_ASSERT_FALSE(r.overwrite);
    TEST_ASSERT_EQUAL_STRING("@", r.name.c_str());
}
void test_leading_slash(void)
{
    TEST_ASSERT_EQUAL_STRING("D/:F", P(2, "/D/:F").name.c_str());
    TEST_ASSERT_EQUAL_STRING("/sd/x.d64", P(2, "/sd/x.d64").name.c_str());
}
void test_cd_prefix(void)
{
    TEST_ASSERT_EQUAL_STRING(":X", P(2, "CD:X").name.c_str());
    TEST_ASSERT_EQUAL_STRING("CDROM", P(2, "CDROM").name.c_str());
}
void test_shifted_space(void) { TEST_ASSERT_EQUAL_STRING("AB", P(2, "AB\xa0" "CD").name.c_str()); }
void test_direct_access(void)
{
    TEST_ASSERT_TRUE(P(2, "#").direct_access);
    TEST_ASSERT_TRUE(P(2, "#3").direct_access);
    TEST_ASSERT_FALSE(P(2, "#A").direct_access);
    TEST_ASSERT_EQUAL_STRING("#3", P(2, "#3").name.c_str());
}
void test_rel_length(void)
{
    OpenRequest r = P(2, "DATA,L,\x0a");
    TEST_ASSERT_TRUE(r.type == DosFileType::Rel);
    TEST_ASSERT_EQUAL_UINT8(10, r.record_length);
    TEST_ASSERT_EQUAL_STRING("DATA", r.name.c_str());
}
void test_rel_length_special_bytes(void)
{
    TEST_ASSERT_EQUAL_UINT8(44, P(2, "DATA,L,\x2c").record_length);
    TEST_ASSERT_EQUAL_UINT8(13, P(2, "DATA,L,\x0d").record_length);
}
void test_rel_no_length(void)
{
    OpenRequest r = P(2, "DATA,L");
    TEST_ASSERT_TRUE(r.type == DosFileType::Rel);
    TEST_ASSERT_EQUAL_UINT8(0, r.record_length);
}
void test_rel_length_is_not_mode(void)
{
    // 0x52 == 'R', 0x57 == 'W': must not switch mode
    TEST_ASSERT_TRUE(P(1, "DATA,L,\x52").mode == ios_base::in);
    TEST_ASSERT_TRUE(P(2, "DATA,L,\x57").mode == ios_base::in);
}
void test_rel_on_channel1_is_not_a_write_open(void)
{
    // ,L goes down the REL path on any channel; channel 1's implied write
    // mode would create a plain file for a missing name before answering 64.
    TEST_ASSERT_TRUE(P(1, "DATA,L,\x14").mode == ios_base::in);
    TEST_ASSERT_TRUE(P(1, "DATA,L").mode == ios_base::in);
    TEST_ASSERT_TRUE(P(1, "DATA,S").mode == ios_base::out);
}
void test_types(void)
{
    TEST_ASSERT_TRUE(P(2, "A,P").type == DosFileType::Prg);
    TEST_ASSERT_TRUE(P(2, "A,S").type == DosFileType::Seq);
    TEST_ASSERT_TRUE(P(2, "A,U").type == DosFileType::Usr);
    TEST_ASSERT_TRUE(P(2, "A,D").type == DosFileType::Del);
    TEST_ASSERT_TRUE(P(2, "A,X").type == DosFileType::Default);
    TEST_ASSERT_TRUE(P(2, "A").type == DosFileType::Default);
}
void test_empty(void) { TEST_ASSERT_EQUAL_STRING("", P(2, "").name.c_str()); }
void test_raw_filename(void)
{
    // Krill sends raw directory names, so a comma is not a field separator.
    OpenRequest r = parseOpenSpec(0, ",+", true);
    TEST_ASSERT_EQUAL_STRING(",+", r.name.c_str());
    TEST_ASSERT_TRUE(r.mode == ios_base::in);
    TEST_ASSERT_EQUAL_STRING("A,B", parseOpenSpec(0, "A,B", true).name.c_str());
    TEST_ASSERT_EQUAL_STRING("@0:FOO", parseOpenSpec(0, "@0:FOO", true).name.c_str());
    TEST_ASSERT_EQUAL_STRING("T:", parseOpenSpec(0, "T:", true).name.c_str());
    TEST_ASSERT_EQUAL_STRING(": .*", parseOpenSpec(0, ": .*", true).name.c_str());
    TEST_ASSERT_TRUE(parseOpenSpec(1, ",+", true).mode == ios_base::out);
}

// Field splitting matches util_tokenize() (getline on ','): an empty middle
// field still counts, and nothing follows a trailing comma.
void test_tokenizer_parity(void)
{
    OpenRequest r = P(2, "A,,W");
    TEST_ASSERT_TRUE(r.mode == ios_base::out);
    TEST_ASSERT_EQUAL_STRING("A", r.name.c_str());
    TEST_ASSERT_TRUE(P(2, "A,S,").mode == ios_base::in);
    TEST_ASSERT_EQUAL_STRING("", P(2, ",X").name.c_str());
}
void test_nul_and_prefix_order(void)
{
    OpenRequest nul = parseOpenSpec(2, std::string("FOO\0BAR,S,W", 11));
    TEST_ASSERT_TRUE(nul.mode == ios_base::in);
    TEST_ASSERT_EQUAL_STRING("FOO", nul.name.c_str());

    OpenRequest atColon = P(2, "@:FOO");
    TEST_ASSERT_FALSE(atColon.overwrite);
    TEST_ASSERT_EQUAL_STRING("@:FOO", atColon.name.c_str());

    OpenRequest atZero = P(2, "@0:FOO");
    TEST_ASSERT_FALSE(atZero.overwrite);
    TEST_ASSERT_EQUAL_STRING("@0:FOO", atZero.name.c_str());

    OpenRequest colon = P(2, ":FOO");
    TEST_ASSERT_FALSE(colon.overwrite);
    TEST_ASSERT_EQUAL_STRING(":FOO", colon.name.c_str());

    OpenRequest zeroColon = P(2, "0:FOO");
    TEST_ASSERT_FALSE(zeroColon.overwrite);
    TEST_ASSERT_EQUAL_STRING("FOO", zeroColon.name.c_str());

    TEST_ASSERT_EQUAL_STRING("/X", P(2, "CD/X").name.c_str());
    TEST_ASSERT_EQUAL_STRING("_X", P(2, "CD_X").name.c_str());
    TEST_ASSERT_EQUAL_STRING("^X", P(2, "CD^X").name.c_str());
    TEST_ASSERT_EQUAL_STRING("DIR/:FILE", P(2, "/DIR/:FILE").name.c_str());

    TEST_ASSERT_TRUE(P(1, "DATA,L,\x14").mode == ios_base::in);
    TEST_ASSERT_TRUE(P(1, "DATA,S").mode == ios_base::out);
}

static bool PC(const char *s, size_t n, PositionCommand &o) { return parsePositionCommand((const uint8_t *)s, (uint8_t)n, o); }
void test_p_full(void)
{
    PositionCommand c;
    TEST_ASSERT_TRUE(PC("P\x62\x05\x00\x03", 5, c));
    TEST_ASSERT_EQUAL_UINT8(2, c.channel);
    TEST_ASSERT_EQUAL_UINT16(5, c.record);
    TEST_ASSERT_EQUAL_UINT8(3, c.position);
}
void test_p_defaults(void)
{
    PositionCommand c;
    TEST_ASSERT_TRUE(PC("P\x62\x05", 3, c));
    TEST_ASSERT_EQUAL_UINT8(1, c.position);
    TEST_ASSERT_EQUAL_UINT16(5, c.record);
    TEST_ASSERT_TRUE(PC("P\x62\x05\x01", 4, c));
    TEST_ASSERT_EQUAL_UINT16(0x105, c.record);
    TEST_ASSERT_TRUE(PC("P\x62", 2, c));
    TEST_ASSERT_EQUAL_UINT16(0, c.record);
}
void test_p_cr(void)
{
    PositionCommand c;
    TEST_ASSERT_TRUE(PC("P\x62\x0d\x00\x01\x0d", 6, c));
    TEST_ASSERT_EQUAL_UINT16(13, c.record);
    TEST_ASSERT_EQUAL_UINT8(1, c.position);
    // BASIC's PRINT#15,"P"CHR$(98)CHR$(1)CHR$(0): the CR PRINT# appends is
    // dropped, not read as position 13 (VICE vdrive-command.c).
    TEST_ASSERT_TRUE(PC("P\x62\x01\x00\x0d", 5, c));
    TEST_ASSERT_EQUAL_UINT16(1, c.record);
    TEST_ASSERT_EQUAL_UINT8(1, c.position);
    // Only ONE trailing CR is dropped: a record-lo of 13 followed by CR stays 13.
    TEST_ASSERT_TRUE(PC("P\x62\x0d\x0d", 4, c));
    TEST_ASSERT_EQUAL_UINT16(13, c.record);
    TEST_ASSERT_EQUAL_UINT8(1, c.position);
    // "P" + CR alone has no channel.
    TEST_ASSERT_FALSE(PC("P\x0d", 2, c));
}
void test_p_bad(void)
{
    PositionCommand c;
    TEST_ASSERT_FALSE(PC("P", 1, c));
}


static int BP(const char *s, int out[4]) { out[0]=out[1]=out[2]=out[3]=-7; return parseBlockParams(std::string(s), out); }
void test_bp_spaces(void)
{
    int v[4]; TEST_ASSERT_EQUAL(4, BP("U1 2 0 18 1", v));
    TEST_ASSERT_EQUAL(2, v[0]); TEST_ASSERT_EQUAL(0, v[1]); TEST_ASSERT_EQUAL(18, v[2]); TEST_ASSERT_EQUAL(1, v[3]);
}
void test_bp_colon_commas(void)
{
    int v[4]; TEST_ASSERT_EQUAL(4, BP("U1:2,0,18,1", v));
    TEST_ASSERT_EQUAL(18, v[2]); TEST_ASSERT_EQUAL(1, v[3]);
    TEST_ASSERT_EQUAL(4, BP("B-R:2, 0, 17, 09", v));
    TEST_ASSERT_EQUAL(17, v[2]); TEST_ASSERT_EQUAL(9, v[3]);
}
void test_bp_basic_str(void)
{
    // PRINT#15,"U1";2;0;T;S -> numbers carry a leading space and a trailing one
    int v[4]; TEST_ASSERT_EQUAL(4, BP("U1 2  0  18  1 ", v));
    TEST_ASSERT_EQUAL(1, v[3]);
}
void test_bp_long_word(void)
{
    int v[4]; TEST_ASSERT_EQUAL(4, BP("BLOCK-READ 2 0 18 1", v));
    TEST_ASSERT_EQUAL(18, v[2]);
}
void test_bp_fewer(void)
{
    int v[4]; TEST_ASSERT_EQUAL(2, BP("B-P 2 5", v));
    TEST_ASSERT_EQUAL(2, v[0]); TEST_ASSERT_EQUAL(5, v[1]);
    TEST_ASSERT_EQUAL(0, BP("U1", v));
}
void test_bp_bad(void)
{
    int v[4];
    TEST_ASSERT_EQUAL(-1, BP("U1:2 0 50 E0", v));
    TEST_ASSERT_EQUAL(-1, BP("U1:2 0 18 1X", v));
    TEST_ASSERT_EQUAL(4, BP("U1:2 0 18 1 7", v));   // VICE ignores a separated fifth
    TEST_ASSERT_EQUAL(-1, BP("B-P 2 X", v));
}
void test_bp_hash_and_paren(void)
{
    int v[4]; TEST_ASSERT_EQUAL(4, BP("B-A:#0)18,1,", v) + 1); // 3 params + 1
    TEST_ASSERT_EQUAL(0, v[0]); TEST_ASSERT_EQUAL(18, v[1]); TEST_ASSERT_EQUAL(1, v[2]);
}

// ---- CP / C<shift-P> / G-P (sd2iec semantics on media with no partition table)
static int PC(const char* s, int n = -1) { return parsePartitionCommand((const uint8_t*) s, n < 0 ? (int) strlen(s) : n); }
static bool IPC(const char* s, int n = -1) { return isPartitionCommand((const uint8_t*) s, n < 0 ? (int) strlen(s) : n); }
void test_partition_command_detect(void)
{
    TEST_ASSERT_TRUE(IPC("CP1"));
    TEST_ASSERT_TRUE(IPC("C\xD0\x01", 3));      // binary C<shift-P>: the byte is $D0, not 'p'
    TEST_ASSERT_FALSE(IPC("CD//OS"));
    TEST_ASSERT_FALSE(IPC("C:NEW=OLD"));
    TEST_ASSERT_FALSE(IPC("C"));
}
void test_partition_command_text(void)
{
    TEST_ASSERT_EQUAL(1, PC("CP1"));
    TEST_ASSERT_EQUAL(12, PC("CP12\r"));
    TEST_ASSERT_EQUAL(256, PC("CP256"));        // range is the caller's call (30)
    TEST_ASSERT_EQUAL(-1, PC("CPX5"));
    TEST_ASSERT_EQUAL(-1, PC("CP"));
}
void test_partition_command_binary(void)
{
    TEST_ASSERT_EQUAL(1, PC("C\xD0\x01", 3));
    TEST_ASSERT_EQUAL(13, PC("C\xD0\x0D", 3));  // $0D is a partition number here, not a CR
    TEST_ASSERT_EQUAL(44, PC("C\xD0,", 3));
    TEST_ASSERT_EQUAL(-1, PC("C\xD0", 2));
}
void test_single_partition_info(void)
{
    uint8_t r[31];
    buildSinglePartitionInfo(1, 1, r);
    TEST_ASSERT_EQUAL_HEX8(0x01, r[0]);         // type: native
    TEST_ASSERT_EQUAL_HEX8(0xE2, r[1]);
    TEST_ASSERT_EQUAL_HEX8(0x01, r[2]);         // partition number - C64 OS reads this byte
    for (int i = 3; i < 19; i++) TEST_ASSERT_EQUAL_HEX8(0xA0, r[i]);
    TEST_ASSERT_EQUAL_HEX8(0x0D, r[30]);

    buildSinglePartitionInfo(0, 1, r);          // the system partition, as sd2iec
    TEST_ASSERT_EQUAL_HEX8(0xFF, r[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, r[2]);
    TEST_ASSERT_EQUAL_MEMORY("SYSTEM", &r[3], 6);
    TEST_ASSERT_EQUAL_HEX8(0x0D, r[30]);

    buildSinglePartitionInfo(2, 1, r);          // no such partition: empty answer
    for (int i = 0; i < 30; i++) TEST_ASSERT_EQUAL_HEX8(0x00, r[i]);
    TEST_ASSERT_EQUAL_HEX8(0x0D, r[30]);
}

// ---- $[path:]pattern[=type] directory requests (after iecNormalizeDirectoryDrivePrefix)
static std::string DR(const char* s)
{
    std::string path, pat; char type = 0;
    if (!parseDirectoryRequest(s, path, pat, type)) return "<none>";
    return path + "|" + pat + "|" + (type ? std::string(1, type) : std::string());
}
void test_dir_request(void)
{
    TEST_ASSERT_EQUAL_STRING("|UTILITIES.M|", DR("$:UTILITIES.M").c_str());  // C64 OS's form
    TEST_ASSERT_EQUAL_STRING("|NAME*|", DR("$NAME*").c_str());               // $0:NAME* normalised
    TEST_ASSERT_EQUAL_STRING("|*|", DR("$*").c_str());
    TEST_ASSERT_EQUAL_STRING("|GAME*|P", DR("$:GAME*=P").c_str());
    TEST_ASSERT_EQUAL_STRING("|*|S", DR("$*=S").c_str());
    TEST_ASSERT_EQUAL_STRING("//OS/|*|", DR("$//OS/:*").c_str());             // CMD path + pattern
    TEST_ASSERT_EQUAL_STRING("/DIR/|PAT|U", DR("$/DIR/:PAT=U").c_str());
    TEST_ASSERT_EQUAL_STRING("//OS/|*|", DR("$//OS/:").c_str());              // a path alone lists it all
    // "$0" is DRIVE 0, not a file named 0: a plain listing (sent by wedges and programs)
    TEST_ASSERT_EQUAL_STRING("<none>", DR("$0").c_str());
    TEST_ASSERT_EQUAL_STRING("|*|P", DR("$0=P").c_str());
    TEST_ASSERT_EQUAL_STRING("<none>", DR("$").c_str());                      // plain listing
    TEST_ASSERT_EQUAL_STRING("<none>", DR("$:").c_str());
    TEST_ASSERT_EQUAL_STRING("<none>", DR("$=P").c_str());                    // CMD partition listing
    TEST_ASSERT_EQUAL_STRING("<none>", DR("$=P:NAME*").c_str());
    TEST_ASSERT_EQUAL_STRING("<none>", DR("FILE").c_str());
}

// ---- G-P[<partition>]: one trailing CR is dropped only when it follows the byte
static int GP(const char* s, int n) { return parseGetPartition((const uint8_t*) s, n); }
void test_get_partition_arg(void)
{
    TEST_ASSERT_EQUAL(-1, GP("G-P", 3));                // current partition
    TEST_ASSERT_EQUAL(-1, GP("G-P\r", 4));              // BASIC's trailing CR, no byte
    TEST_ASSERT_EQUAL(5, GP("G-P\x05", 4));
    TEST_ASSERT_EQUAL(5, GP("G-P\x05\r", 5));
    TEST_ASSERT_EQUAL(13, GP("G-P\x0D\r", 5));          // partition 13 is a CR byte
    TEST_ASSERT_EQUAL(-1, GP("G-P\xFF", 4));            // 255 = current
    TEST_ASSERT_EQUAL(-2, GP("G-", 2));                 // not G-P
    TEST_ASSERT_EQUAL(-2, GP("G-P\x05\x06\x07", 6));    // too long
}

// C64 OS 1.08 identifies an IDE64 by M-R $0002 answering "E6": the IDE64 holds
// "IDE64" at $0000. The overlay lands only where the read overlaps it.
void test_memory_identity_overlay(void)
{
    uint8_t d[8];
    memset(d, 0, sizeof d);
    size_t got = overlayMemoryIdentity("IDE64", 0x0000, 0x0002, d, 0, 2);
    TEST_ASSERT_EQUAL(2, got);                       // unmapped read still answers
    TEST_ASSERT_EQUAL_MEMORY("E6", d, 2);

    memset(d, 0xAA, sizeof d);
    got = overlayMemoryIdentity("IDE64", 0x0000, 0x0003, d, 4, 4);   // $0003-$0006
    TEST_ASSERT_EQUAL(4, got);
    TEST_ASSERT_EQUAL_MEMORY("64\xAA\xAA", d, 4);   // past the id: untouched

    memset(d, 0x11, sizeof d);
    got = overlayMemoryIdentity("IDE64", 0x0000, 0xFEA4, d, 2, 2);   // no overlap
    TEST_ASSERT_EQUAL(2, got);
    TEST_ASSERT_EQUAL_HEX8(0x11, d[0]);
}

// G-P record for a partition that is not read raw from a CMD table (IDE64 CFS):
// type 0, number 2, name $A0-padded 3-18, start 19-21 and size 27-29
// big-endian (in 512-byte LBAs), CR at 30 - the CMD layout.
void test_build_partition_info(void)
{
    uint8_t r[31];
    buildPartitionInfo(2, 0x01, "GAMES", 0x012345, 0x000800, r);
    TEST_ASSERT_EQUAL_HEX8(0x01, r[0]);
    TEST_ASSERT_EQUAL_HEX8(0x02, r[2]);
    TEST_ASSERT_EQUAL_MEMORY("GAMES", &r[3], 5);
    for (int i = 8; i < 19; i++) TEST_ASSERT_EQUAL_HEX8(0xA0, r[i]);
    TEST_ASSERT_EQUAL_HEX8(0x01, r[19]); TEST_ASSERT_EQUAL_HEX8(0x23, r[20]); TEST_ASSERT_EQUAL_HEX8(0x45, r[21]);
    TEST_ASSERT_EQUAL_HEX8(0x00, r[27]); TEST_ASSERT_EQUAL_HEX8(0x08, r[28]); TEST_ASSERT_EQUAL_HEX8(0x00, r[29]);
    TEST_ASSERT_EQUAL_HEX8(0x0D, r[30]);
}

// C64 OS 1.08 identifies CMD drives by M-R $FEA4 = "HD"/"FD".
void test_memory_identity_overlay_at_fea4(void)
{
    uint8_t d[4] = {0x11, 0x11, 0x11, 0x11};
    size_t got = overlayMemoryIdentity("HD", 0xFEA4, 0xFEA4, d, 0, 2);
    TEST_ASSERT_EQUAL(2, got);
    TEST_ASSERT_EQUAL_MEMORY("HD", d, 2);
    uint8_t e[3] = {0x22, 0x22, 0x22};
    got = overlayMemoryIdentity("HD", 0xFEA4, 0xFEA3, e, 3, 3);
    TEST_ASSERT_EQUAL(3, got);
    TEST_ASSERT_EQUAL_HEX8(0x22, e[0]);
    TEST_ASSERT_EQUAL_MEMORY("HD", &e[1], 2);
}

// sd2iec XE: XE0-XE4 set the x00 extension mode (3 and 4 also hide
// extensions), XE+/XE- toggle hiding alone; anything else is a syntax error.
void test_extension_mode_parse(void)
{
    int mode = 0; bool hide = false;
    TEST_ASSERT_TRUE(parseExtensionMode("XE2", &mode, &hide));
    TEST_ASSERT_EQUAL(2, mode); TEST_ASSERT_FALSE(hide);
    TEST_ASSERT_TRUE(parseExtensionMode("XE4", &mode, &hide));
    TEST_ASSERT_EQUAL(4, mode); TEST_ASSERT_TRUE(hide);
    TEST_ASSERT_TRUE(parseExtensionMode("XE-", &mode, &hide));
    TEST_ASSERT_EQUAL(4, mode); TEST_ASSERT_FALSE(hide);   // mode kept
    TEST_ASSERT_TRUE(parseExtensionMode("XE+", &mode, &hide));
    TEST_ASSERT_TRUE(hide);
    TEST_ASSERT_FALSE(parseExtensionMode("XE5", &mode, &hide));
    TEST_ASSERT_FALSE(parseExtensionMode("XE", &mode, &hide));
    TEST_ASSERT_FALSE(parseExtensionMode("XEX", &mode, &hide));
    TEST_ASSERT_EQUAL_STRING("E2-", extensionModeStatus(2, false).c_str());
    TEST_ASSERT_EQUAL_STRING("E4+", extensionModeStatus(4, true).c_str());
}

// UTF8 command: case/bit7-insensitive command and argument.
void test_utf8_command_parse(void)
{
    bool enable = false;
    TEST_ASSERT_FALSE(isUtf8Command("CD"));
    TEST_ASSERT_FALSE(isUtf8Command("UTF"));
    TEST_ASSERT_EQUAL(0, parseUtf8Command("CD", &enable));

    TEST_ASSERT_TRUE(isUtf8Command("UTF8"));
    TEST_ASSERT_TRUE(isUtf8Command("utf8"));
    TEST_ASSERT_TRUE(isUtf8Command(std::string("\xD5\xD4\xC6") + "8"));

    TEST_ASSERT_EQUAL(1, parseUtf8Command("UTF8", &enable));
    TEST_ASSERT_EQUAL(1, parseUtf8Command("UTF8?", &enable));
    TEST_ASSERT_EQUAL(1, parseUtf8Command(std::string("\xD5\xD4\xC6") + "8?", &enable));

    TEST_ASSERT_EQUAL(2, parseUtf8Command("UTF8:1", &enable)); TEST_ASSERT_TRUE(enable);
    TEST_ASSERT_EQUAL(2, parseUtf8Command("utf8:on", &enable)); TEST_ASSERT_TRUE(enable);
    TEST_ASSERT_EQUAL(2, parseUtf8Command("UTF8+", &enable)); TEST_ASSERT_TRUE(enable);

    enable = true;
    TEST_ASSERT_EQUAL(2, parseUtf8Command("UTF8:0", &enable)); TEST_ASSERT_FALSE(enable);
    enable = true;
    TEST_ASSERT_EQUAL(2, parseUtf8Command("UTF8:OFF", &enable)); TEST_ASSERT_FALSE(enable);
    enable = true;
    TEST_ASSERT_EQUAL(2, parseUtf8Command(std::string("\xD5\xD4\xC6") + "8-", &enable)); TEST_ASSERT_FALSE(enable);
    enable = false;
    TEST_ASSERT_EQUAL(2, parseUtf8Command(std::string("utf8:\xCF\xCE"), &enable)); TEST_ASSERT_TRUE(enable);

    TEST_ASSERT_EQUAL(-1, parseUtf8Command("UTF8:9", &enable));
    TEST_ASSERT_EQUAL(-1, parseUtf8Command("UTF8X", &enable));
    TEST_ASSERT_EQUAL(-1, parseUtf8Command("UTF8:", &enable));
}

void test_write_error_status(void)
{
    TEST_ASSERT_EQUAL_UINT8(71, writeErrorStatus(71));
    TEST_ASSERT_EQUAL_UINT8(72, writeErrorStatus(72));
    TEST_ASSERT_EQUAL_UINT8(25, writeErrorStatus(25));
    TEST_ASSERT_EQUAL_UINT8(72, writeErrorStatus(ENOSPC));
    TEST_ASSERT_EQUAL_UINT8(25, writeErrorStatus(EIO));
    TEST_ASSERT_EQUAL_UINT8(25, writeErrorStatus(0));
}

// U0> utility commands. The argument is a raw byte, so a CR can be one.
static bool util(const std::string& raw, BurstUtility& out)
{
    return parseBurstUtility((const uint8_t*) raw.data(), (int) raw.size(), out);
}

void test_burst_utility_device_number(void)
{
    BurstUtility u;
    TEST_ASSERT_TRUE(util("U0>\x09", u));
    TEST_ASSERT_EQUAL_CHAR('#', u.action);
    TEST_ASSERT_EQUAL_UINT8(9, u.value);
    // PRINT# adds a CR
    TEST_ASSERT_TRUE(util("U0>\x1e\r", u));
    TEST_ASSERT_EQUAL_UINT8(30, u.value);
    // device 13 is a CR itself, with and without the one PRINT# adds
    TEST_ASSERT_TRUE(util("U0>\r", u));
    TEST_ASSERT_EQUAL_UINT8(13, u.value);
    TEST_ASSERT_TRUE(util("U0>\r\r", u));
    TEST_ASSERT_EQUAL_UINT8(13, u.value);
    // only the low five bits of the command byte count
    TEST_ASSERT_TRUE(util("U0\x1e\x04", u));
    TEST_ASSERT_EQUAL_UINT8(4, u.value);
}

void test_burst_utility_device_number_out_of_range(void)
{
    BurstUtility u;
    TEST_ASSERT_FALSE(util("U0>\x03", u));
    TEST_ASSERT_FALSE(util("U0>\x1f", u));
    TEST_ASSERT_FALSE(util("U0>9", u));          // $39, not 9
    TEST_ASSERT_FALSE(util("U0>\x09x", u));
    TEST_ASSERT_FALSE(util("U0>", u));
}

void test_burst_utility_switches(void)
{
    BurstUtility u;
    for (char c : { 'B', 'H', 'M', 'V' })
    {
        TEST_ASSERT_TRUE(util(std::string("U0>") + c + "0", u));
        TEST_ASSERT_EQUAL_CHAR(c, u.action);
        TEST_ASSERT_EQUAL_UINT8(0, u.value);
        TEST_ASSERT_TRUE(util(std::string("U0>") + c + "1\r", u));
        TEST_ASSERT_EQUAL_UINT8(1, u.value);
        TEST_ASSERT_FALSE(util(std::string("U0>") + c + "2", u));
        TEST_ASSERT_FALSE(util(std::string("U0>") + c, u));
        TEST_ASSERT_FALSE(util(std::string("U0>") + c + "1x", u));
    }
}

void test_burst_utility_byte_values_and_rom_test(void)
{
    BurstUtility u;
    for (char c : { 'I', 'R', 'S' })
    {
        TEST_ASSERT_TRUE(util(std::string("U0>") + c + "\r", u));
        TEST_ASSERT_EQUAL_CHAR(c, u.action);
        TEST_ASSERT_EQUAL_UINT8(13, u.value);
        TEST_ASSERT_TRUE(util(std::string("U0>") + c + "\x05\r", u));
        TEST_ASSERT_EQUAL_UINT8(5, u.value);
        TEST_ASSERT_FALSE(util(std::string("U0>") + c, u));
    }
    TEST_ASSERT_TRUE(util("U0>T", u));
    TEST_ASSERT_EQUAL_CHAR('T', u.action);
    TEST_ASSERT_TRUE(util("U0>T\r", u));
    TEST_ASSERT_FALSE(util("U0>T1", u));
}

// Memory read and write move their data by burst: recognised, not parsed.
void test_burst_utility_memory_and_unknown(void)
{
    BurstUtility u;
    TEST_ASSERT_TRUE(util(std::string("U0>MR\x03\x01", 7), u));
    TEST_ASSERT_EQUAL_CHAR('@', u.action);
    TEST_ASSERT_TRUE(util(std::string("U0>MW\x03\x01", 7), u));
    TEST_ASSERT_EQUAL_CHAR('@', u.action);
    TEST_ASSERT_FALSE(util("U0>X1", u));
}

void test_burst_command_recognised(void)
{
    auto is = [](const std::string& s) { return isBurstCommand((const uint8_t*) s.data(), (int) s.size()); };
    TEST_ASSERT_TRUE(is("U0>\x09"));
    TEST_ASSERT_TRUE(is("U0\x1fNAME"));
    TEST_ASSERT_FALSE(is("U0"));
    TEST_ASSERT_FALSE(is("U0\r"));
    TEST_ASSERT_FALSE(is("U1:2,0,18,1"));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_mode_channel1_is_out); RUN_TEST(test_mode_default_in); RUN_TEST(test_mode_w);
    RUN_TEST(test_mode_r_on_channel1); RUN_TEST(test_mode_r); RUN_TEST(test_url_modes);
    RUN_TEST(test_overwrite_prefixes); RUN_TEST(test_leading_slash); RUN_TEST(test_cd_prefix);
    RUN_TEST(test_shifted_space); RUN_TEST(test_direct_access); RUN_TEST(test_rel_length);
    RUN_TEST(test_rel_length_special_bytes); RUN_TEST(test_rel_no_length);
    RUN_TEST(test_rel_length_is_not_mode); RUN_TEST(test_rel_on_channel1_is_not_a_write_open); RUN_TEST(test_types); RUN_TEST(test_empty);
    RUN_TEST(test_raw_filename);
    RUN_TEST(test_tokenizer_parity);
    RUN_TEST(test_nul_and_prefix_order);
    RUN_TEST(test_p_full); RUN_TEST(test_p_defaults); RUN_TEST(test_p_cr); RUN_TEST(test_p_bad);
    RUN_TEST(test_bp_spaces); RUN_TEST(test_bp_colon_commas); RUN_TEST(test_bp_basic_str); RUN_TEST(test_bp_long_word);
    RUN_TEST(test_bp_fewer); RUN_TEST(test_bp_bad); RUN_TEST(test_bp_hash_and_paren);
    RUN_TEST(test_partition_command_detect); RUN_TEST(test_partition_command_text);
    RUN_TEST(test_partition_command_binary); RUN_TEST(test_single_partition_info);
    RUN_TEST(test_dir_request); RUN_TEST(test_get_partition_arg);
    RUN_TEST(test_memory_identity_overlay);
    RUN_TEST(test_build_partition_info);
    RUN_TEST(test_memory_identity_overlay_at_fea4);
    RUN_TEST(test_extension_mode_parse);
    RUN_TEST(test_utf8_command_parse);
    RUN_TEST(test_write_error_status);
    RUN_TEST(test_burst_utility_device_number);
    RUN_TEST(test_burst_utility_device_number_out_of_range);
    RUN_TEST(test_burst_utility_switches);
    RUN_TEST(test_burst_utility_byte_values_and_rom_test);
    RUN_TEST(test_burst_utility_memory_and_unknown);
    RUN_TEST(test_burst_command_recognised);
    return UNITY_END();
}
