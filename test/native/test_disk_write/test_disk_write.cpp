#include <unity.h>
#include <random>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include "media/disk/d64.h"
#include "media/disk/d71.h"
#include "media/disk/d80.h"
#include "media/disk/d81.h"
#include "media/disk/d82.h"
#include "media/hd/d90.h"
#include "file_container_stream.h"
#include "c1541_oracle.h"
#include "image_invariants.h"
#include "format_fixtures.h"

void setUp(void) {}

// Removes every image the suite can leave behind, whatever happened to the test
// that created it.
//
// Individual tests do call remove() on their own artifacts, but that is not
// enough on its own for two reasons:
//
//   1. Unity's TEST_ASSERT_*/TEST_FAIL macros longjmp out of the test function.
//      A longjmp does not run C++ destructors and does not reach any remove()
//      further down the function, so a single failing assertion strands the
//      image it was working on.
//   2. On Windows an open FILE handle blocks remove(), so a remove() issued
//      while the FileContainerStream is still alive silently does nothing.
//
// Unity runs tearDown() under its own TEST_PROTECT(), so this executes after a
// failed assertion as well as a passing one - and by then every stream from the
// test body has been destroyed, so the handles are closed and remove() bites.
// Names are enumerated rather than glob-matched to keep this portable (the
// suite builds on Windows, where <windows.h> cannot be included here: it
// defines an ERROR macro that collides with cbm_defines.h).
void tearDown(void)
{
    // Per-format artifacts: "<prefix><format name>.<format ext>"
    static const char* kFormatPrefixes[] = {
        "build_geom_", "build_t0_", "build_t0g_", "build_t1_",
        "build_t2a_", "build_t2b_", "build_t2c_", "build_t2d_",
        "build_t2e_", "build_t2f_", "build_t2g_", "build_t2h_", "build_t2i_", "build_t2j_", "build_t2k_", "build_t2l_",
        "build_t3_",
    };
    for (const char* prefix : kFormatPrefixes)
        for (const FormatFixture& f : all_formats())
        {
            std::string path = std::string(prefix) + f.name + "." + f.ext;
            remove(path.c_str());
            remove((path + ".out").c_str());   // c1541 read-back scratch file
        }

    // Fixed-name artifacts
    static const char* kFixedNames[] = {
        "build_dnp_grow.dnp", "build_dnp_nogrow.dnp",
        "build_test_fcs.bin", "build_test_fmt.d64", "build_test_geom.d64",
        "build_test_inv.d64", "build_test_inv_c1541.d64",
        "build_test_inv_c1541_a.bin", "build_test_inv_c1541_b.bin",
        "build_test_oracle.d64", "build_test_oracle_corrupt.d64",
        "build_test_oracle_corrupt_probe.tmp",
        "build_test_oracle_corrupt_src.bin",
        "build_test_oracle_errchan.d80", "build_test_oracle_ref.d64",
        "build_test_oracle_trunc.d64", "build_test_oracle_trunc.prg",
        "build_test_sizes.bin",
        "build_d90_9090.d90", "build_d90_9060.d90",
        "build_d90_new.d90", "build_d90_new.d60", "build_d90_new.d96",
        "build_d90_9090.d90.ours", "build_d90_9060.d90.ours",
    };
    for (const char* name : kFixedNames)
    {
        remove(name);
        remove((std::string(name) + ".out").c_str());
    }
}

void test_file_container_stream_roundtrip(void)
{
    const char* path = "build_test_fcs.bin";
    remove(path);
    {
        FileContainerStream s(path, 1024);
        TEST_ASSERT_TRUE(s.isOpen());
        TEST_ASSERT_EQUAL_UINT32(1024, s.size());

        const uint8_t out[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
        TEST_ASSERT_TRUE(s.seek(256));
        TEST_ASSERT_EQUAL_UINT32(4, s.write(out, 4));

        uint8_t in[4] = { 0, 0, 0, 0 };
        TEST_ASSERT_TRUE(s.seek(256));
        TEST_ASSERT_EQUAL_UINT32(4, s.read(in, 4));
        TEST_ASSERT_EQUAL_UINT8_ARRAY(out, in, 4);
    }
    // Reopening must see the persisted bytes and the original size.
    {
        FileContainerStream s(path);
        TEST_ASSERT_EQUAL_UINT32(1024, s.size());
        uint8_t in[4] = { 0, 0, 0, 0 };
        TEST_ASSERT_TRUE(s.seek(256));
        TEST_ASSERT_EQUAL_UINT32(4, s.read(in, 4));
        TEST_ASSERT_EQUAL_UINT8(0xDE, in[0]);
        TEST_ASSERT_EQUAL_UINT8(0xEF, in[3]);
    }
    remove(path);
}

// Proves the write engine compiles, links, and constructs natively, by reading
// values that only exist if its geometry tables were built.
//
// speedZone(track) = (track<18) + (track<25) + (track<31), indexing
// sectorsPerTrack = {17, 18, 19, 21}. That maps: tracks 1-17 -> 21 sectors,
// tracks 18-24 -> 19, tracks 25-30 -> 18, tracks 31-35 -> 17 (verified against
// d64.h; the brief's placeholder values for tracks 25 and 31 didn't match the
// code and are corrected here per the brief's own instruction to do so).
void test_engine_constructs_with_expected_geometry(void)
{
    const char* path = "build_test_geom.d64";
    remove(path);
    auto src = std::make_shared<FileContainerStream>(path, 174848);
    D64MStream image(src);

    TEST_ASSERT_EQUAL_UINT16(21, image.getSectorCount(1));   // zone 1 (tracks 1-17)
    TEST_ASSERT_EQUAL_UINT16(18, image.getSectorCount(25));  // zone 3 (tracks 25-30)
    TEST_ASSERT_EQUAL_UINT16(17, image.getSectorCount(31));  // zone 4 (tracks 31-35)
    TEST_ASSERT_EQUAL_UINT16(17, image.getSectorCount(35));  // zone 4 (tracks 31-35)
    TEST_ASSERT_EQUAL_UINT8(18, image.partitions[image.partition].directory_track);

    // Close the underlying file before removing it - on Windows an open
    // handle (still held via src's shared_ptr) blocks remove().
    src->close();
    remove(path);
}

// Sectors count from 0, so one numbered as high as the track's sector count is
// not on it. It used to pass and reach the first sector of the next track.
void test_sector_past_the_end_of_a_track_is_refused(void)
{
    const char* path = "build_sector_range.d64";
    const FormatFixture& f = all_formats()[0]; // d64
    remove(path);
    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);

        TEST_ASSERT_EQUAL_INT(20 * 256, image->sectorByteOffset(1, 20));
        TEST_ASSERT_EQUAL_INT(-1, image->sectorByteOffset(1, 21));
        TEST_ASSERT_TRUE(image->seekSector((uint8_t)18, (uint8_t)18));
        TEST_ASSERT_FALSE(image->seekSector((uint8_t)18, (uint8_t)19));
    }
    remove(path);
}

void test_default_image_sizes(void)
{
    const char* path = "build_test_sizes.bin";
    remove(path);
    auto src = std::make_shared<FileContainerStream>(path, 256);

    TEST_ASSERT_EQUAL_UINT32(174848,  D64MStream(src).defaultImageSize());
    TEST_ASSERT_EQUAL_UINT32(349696,  D71MStream(src).defaultImageSize());
    TEST_ASSERT_EQUAL_UINT32(533248,  D80MStream(src).defaultImageSize());
    TEST_ASSERT_EQUAL_UINT32(819200,  D81MStream(src).defaultImageSize());
    TEST_ASSERT_EQUAL_UINT32(1066496, D82MStream(src).defaultImageSize());

    remove(path);
}

void test_format_image_creates_sized_image(void)
{
    const char* path = "build_test_fmt.d64";
    remove(path);
    {
        auto src = std::make_shared<FileContainerStream>(path, 174848);
        D64MStream image(src);
        TEST_ASSERT_TRUE(image.formatImage("testdisk", "01"));
    }
    FILE* fp = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(fp);
    fseek(fp, 0, SEEK_END);
    TEST_ASSERT_EQUAL_UINT32(174848, (uint32_t)ftell(fp));
    fclose(fp);
    remove(path);
}

// FIX ROUND 1 (see task-5-report.md): the original c1541_validate() judged
// success/failure by scanning `-validate`'s text output for "error"/"wrong".
// But `-validate` REPAIRS BAM-vs-chain mismatches silently - no diagnostic
// text, exit code 0 - so that check could never detect the exact corruption
// class this suite exists to catch. c1541_validate() now byte-diffs the
// image before/after; any difference means validate had to fix something.
//
// Running that corrected check against our own formatImage() output (write
// a real file, then validate) surfaced a REAL, previously unknown defect
// (finding #2, confirmed independently by the reviewer):
// D64MStream::initializeBlockAllocationMap() (lib/meatloaf/media/disk/d64.h)
// marks every sector of the header/directory track (track 18) as BAM-free,
// including the two sectors formatImage() itself just used - 18/0 (header/
// BAM sector) and 18/1 (first directory sector). c1541's first validate
// pass reserves them (free count 19->17, bitmap byte 0xFF->0xFC for
// track 18's own BAM record), which the byte-diff correctly reports as an
// inconsistent image. This is a genuine finding, not a false positive from
// the new detector: on real hardware those two sectors would eventually be
// handed out to a file by getNextFreeBlock(), corrupting the header/
// directory. Per this task's constraints, the engine is NOT fixed here.
//
// FIX ROUND 2: an inverted TEST_ASSERT_FALSE previously stood in for this
// (encoding the current broken behavior as "pass"), but that makes green
// CI indistinguishable from "actually fixed" without reading this comment.
// This plan's convention for a test blocked on a known finding is
// TEST_IGNORE_MESSAGE naming it - used below instead. The setup (format +
// real write + the validate call) is left in place and its result computed
// so the test is immediately live the moment the ignore line is removed.
void test_c1541_validates_our_formatted_image(void)
{
    if (!c1541_available())
        TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");

    const char* path = "build_test_oracle.d64";
    remove(path);
    {
        auto src = std::make_shared<FileContainerStream>(path, 174848);
        D64MStream image(src);
        TEST_ASSERT_TRUE(image.formatImage("testdisk", "01"));

        // A file write is needed to reproduce the finding above: an empty
        // freshly-formatted image never calls getNextFreeBlock(), so the
        // header/directory track's BAM entries are read but never compared
        // against anything until a real allocation walks near them.
        image.mode = std::ios_base::out;
        TEST_ASSERT_TRUE(image.seekPath("REGRESS"));
        std::vector<uint8_t> payload(600, 0x41);
        TEST_ASSERT_EQUAL_UINT32(600, image.writeFile(payload.data(), (uint32_t)payload.size()));
        image.close();
    }

    bool valid = c1541_validate(path);
    remove(path);


    TEST_ASSERT_TRUE_MESSAGE(valid, "c1541 validate rejected our formatted image");
}

// Positive-path proof for c1541_validate(): a c1541-formatted image (not
// ours) must validate clean, so the wrapper is shown to return TRUE for a
// genuinely consistent image and not just FALSE for everything.
void test_c1541_validates_a_c1541_formatted_image(void)
{
    if (!c1541_available())
        TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");

    const char* path = "build_test_oracle_ref.d64";
    remove(path);
    c1541_run("-format " + c1541_quote("refdisk,01") + " d64 " + c1541_quote(path));

    TEST_ASSERT_TRUE_MESSAGE(c1541_validate(path),
                             "c1541 validate rejected an image c1541 itself just formatted");
    remove(path);
}

// Regression test for the fix-round-1 defect: c1541_validate() must detect
// a BAM-vs-chain inconsistency even when c1541 prints nothing about it.
//
// FIX ROUND 2: this originally built its image with our own formatImage(),
// but that output is ALREADY BAM-inconsistent before any deliberate
// corruption (finding #2, see test_c1541_validates_our_formatted_image) -
// validate would repair the pre-existing track-18 defect in the same pass
// as the deliberate bit flip below, so `before != after` held regardless of
// whether the deliberate corruption logic worked at all. The test would
// have kept passing even with the corruption code deleted outright.
//
// Made engine-independent instead: the image is built and populated with
// c1541 itself (-format, then -write for a real file, so a genuine T/S
// chain + BAM allocation exists), and the baseline is asserted TRUE before
// any corruption is applied - the step that makes the rest meaningful. Only
// then is one BAM bitmap bit for an allocated block flipped back to "free"
// while its directory/chain still references that block (the reviewer's
// exact repro), with a final assertion that c1541_validate() now catches it.
void test_c1541_validate_detects_bam_chain_corruption(void)
{
    if (!c1541_available())
        TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");

    const char* path = "build_test_oracle_corrupt.d64";
    const char* srcPath = "build_test_oracle_corrupt_src.bin";
    remove(path);
    remove(srcPath);

    // Header/directory track (18) sector 0 byte offset: pure per-track
    // geometry (no I/O), so a throwaway D64MStream/FileContainerStream over
    // a not-yet-existing path is fine just to call getSectorCount().
    uint32_t bamOffset = 0;
    {
        auto probeSrc = std::make_shared<FileContainerStream>("build_test_oracle_corrupt_probe.tmp", 256);
        D64MStream probe(probeSrc);
        for (uint8_t t = 1; t < 18; t++)
            bamOffset += (uint32_t)probe.getSectorCount(t) * 256;
        probeSrc->close();
        remove("build_test_oracle_corrupt_probe.tmp");
    }

    c1541_run("-format " + c1541_quote("regress,01") + " d64 " + c1541_quote(path));

    uint8_t bamBefore[256] = {0};
    {
        FILE* fp = fopen(path, "rb");
        TEST_ASSERT_NOT_NULL(fp);
        fseek(fp, (long)bamOffset, SEEK_SET);
        TEST_ASSERT_EQUAL_UINT32(256, (uint32_t)fread(bamBefore, 1, 256, fp));
        fclose(fp);
    }

    // Write a real multi-block file via c1541 itself so a genuine T/S chain
    // + BAM allocation exists to corrupt.
    {
        FILE* fp = fopen(srcPath, "wb");
        TEST_ASSERT_NOT_NULL(fp);
        std::vector<uint8_t> payload(600, 0x41);
        TEST_ASSERT_EQUAL_UINT32(600, (uint32_t)fwrite(payload.data(), 1, payload.size(), fp));
        fclose(fp);
    }
    c1541_run("-attach " + c1541_quote(path) + " -write " + c1541_quote(srcPath) + " " + c1541_quote("REGRESS"));

    // The baseline must itself validate clean before corrupting it - this
    // is the step that makes the assertion below meaningful. Without it, a
    // broken bit-flip below would leave `before == after` and the test
    // would fail here instead of silently passing for the wrong reason.
    TEST_ASSERT_TRUE_MESSAGE(c1541_validate(path),
                             "baseline (c1541-formatted + c1541-written file) did not "
                             "validate clean - cannot draw any conclusion from corrupting it");

    uint8_t bamAfter[256] = {0};
    {
        FILE* fp = fopen(path, "rb");
        TEST_ASSERT_NOT_NULL(fp);
        fseek(fp, (long)bamOffset, SEEK_SET);
        TEST_ASSERT_EQUAL_UINT32(256, (uint32_t)fread(bamAfter, 1, 256, fp));
        fclose(fp);
    }

    // Find one BAM bitmap bit (not a per-track free-count byte, which sits
    // at offset 4 + (track-1)*4) that flipped from free(1) to allocated(0) -
    // i.e. a real block the file write actually claimed.
    int flipByte = -1;
    uint8_t flipBit = 0;
    for (int i = 4; i < 144 && flipByte < 0; i++)
    {
        if (((i - 4) % 4) == 0) continue; // skip the per-track free-count byte
        uint8_t clearedBits = (uint8_t)(bamBefore[i] & (uint8_t)~bamAfter[i]);
        if (clearedBits != 0)
        {
            flipByte = i;
            for (uint8_t b = 0; b < 8; b++)
            {
                if (clearedBits & (1 << b)) { flipBit = (uint8_t)(1 << b); break; }
            }
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(flipByte >= 0, "writing a file did not allocate any BAM bitmap bit");

    // Corrupt the image: mark that allocated, chain-referenced block "free"
    // in the BAM - a textbook BAM-vs-chain inconsistency.
    {
        FILE* fp = fopen(path, "r+b");
        TEST_ASSERT_NOT_NULL(fp);
        fseek(fp, (long)(bamOffset + (uint32_t)flipByte), SEEK_SET);
        uint8_t corrupted = (uint8_t)(bamAfter[flipByte] | flipBit);
        TEST_ASSERT_EQUAL_UINT32(1, (uint32_t)fwrite(&corrupted, 1, 1, fp));
        fclose(fp);
    }

    TEST_ASSERT_FALSE_MESSAGE(c1541_validate(path),
                              "c1541 validate did not flag a BAM bit that falsely marks an "
                              "allocated, chain-referenced block as free");
    remove(path);
    remove(srcPath);
}

// Regression test for the fix-round-1 c1541_read() defect: a mid-chain
// error (bad T/S link) made c1541 write a truncated output file and print
// an error, but the old c1541_read() only checked "did fopen() succeed" and
// reported success anyway.
void test_c1541_read_detects_truncated_read(void)
{
    if (!c1541_available())
        TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");

    const char* path = "build_test_oracle_trunc.d64";
    const char* outPath = "build_test_oracle_trunc.prg";
    remove(path);
    remove(outPath);

    {
        auto src = std::make_shared<FileContainerStream>(path, 174848);
        D64MStream image(src);
        TEST_ASSERT_TRUE(image.formatImage("regress", "01"));

        image.mode = std::ios_base::out;
        TEST_ASSERT_TRUE(image.seekPath("REGRESS"));
        std::vector<uint8_t> payload(600, 0x41); // 3 blocks - a real chain to break
        TEST_ASSERT_EQUAL_UINT32(600, image.writeFile(payload.data(), (uint32_t)payload.size()));
        image.close(); // finalizes the write and closes the container
    }

    // Fresh probe over the finished image. getSectorCount() is pure
    // per-track geometry (no I/O against the file), reused here to convert
    // track/sector to a byte offset without touching any protected
    // partition internals.
    auto probeSrc = std::make_shared<FileContainerStream>(path);
    D64MStream probe(probeSrc);
    auto sectorOffset = [&](uint8_t trk, uint8_t sec) -> uint32_t {
        uint32_t off = 0;
        for (uint8_t t = 1; t < trk; t++)
            off += (uint32_t)probe.getSectorCount(t) * 256;
        return off + (uint32_t)sec * 256;
    };

    // File lands in directory slot 0 on a freshly formatted disk;
    // start_track/start_sector are entry bytes 3/4 of the first directory
    // sector (18/1).
    uint8_t entry[5] = {0};
    TEST_ASSERT_TRUE(probeSrc->seek(sectorOffset(18, 1)));
    TEST_ASSERT_EQUAL_UINT32(5, probeSrc->read(entry, 5));
    uint8_t startTrack = entry[3];
    uint8_t startSector = entry[4];
    TEST_ASSERT_NOT_EQUAL(0, startTrack);

    uint32_t firstBlockOffset = sectorOffset(startTrack, startSector);
    probeSrc->close();

    // Corrupt the first block's T/S link to an out-of-bounds track/sector,
    // breaking the chain after the first block's payload is delivered.
    {
        FILE* fp = fopen(path, "r+b");
        TEST_ASSERT_NOT_NULL(fp);
        fseek(fp, (long)firstBlockOffset, SEEK_SET);
        uint8_t badLink[2] = {99, 99};
        TEST_ASSERT_EQUAL_UINT32(2, (uint32_t)fwrite(badLink, 1, 2, fp));
        fclose(fp);
    }

    size_t bytesRead = 0;
    TEST_ASSERT_FALSE_MESSAGE(c1541_read(path, "REGRESS", outPath, &bytesRead),
                              "c1541_read() reported success for a chain that broke mid-read");
    TEST_ASSERT_TRUE_MESSAGE(bytesRead < 600,
                             "expected a truncated (partial) output file, got the full size");

    remove(path);
    remove(outPath);
}

// Fix round 1 regression test (see task-7-report.md): c1541_validate()'s two
// detection paths (text scan for "error"/"Error"/"wrong", byte-diff
// before/after) both missed c1541's CBM error-channel report format
// ("ERR = 65, NO BLOCK, 00, 38"), which is what c1541 prints - with no bytes
// changed - when -validate hits a genuinely invalid track/sector reference
// it can't repair. That made c1541_validate() silently report an image as
// VALID when c1541 itself had just rejected it (discovered on D80/D82 Tier
// 0 output). Fixed by additionally matching the literal "ERR =" (see
// c1541_oracle.h for why not a case-insensitive "err" search).
//
// Fixture: our own D80 formatImage() output reproduces "ERR = 65, NO BLOCK"
// on c1541 -validate today, courtesy of finding #2
// (initializeBlockAllocationMap() never reserving the header/directory
// sectors - see the findings file). That makes this test depend on a known-
// broken engine path: it will stop reproducing the moment finding #2 is
// fixed, at which point it needs a replacement fixture (ideally a hand-
// corrupted c1541-built image that induces the same c1541 error report
// without relying on our engine being broken).
void test_c1541_validate_detects_cbm_error_channel_report(void)
{
    if (!c1541_available())
        TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");

    // Build a clean D80 with c1541 itself, then deliberately corrupt it, so this
    // test stays engine-independent. It originally used our own formatImage()
    // output as a ready-made fixture, which stopped reproducing the moment the
    // D80 format bugs were fixed - the fixture has to create the fault itself.
    const char* path = "build_test_oracle_errchan.d80";
    remove(path);
    c1541_run("-format " + c1541_quote("errchan,01") + " d80 " + c1541_quote(path));

    // An 8050 BAM block carries its track range at bytes 4 (lowest) and 5
    // (highest + 1). 38/0 sits at (37 tracks * 29 sectors) * 256. Pushing the
    // upper bound past the last real track (77) makes -validate walk blocks that
    // do not exist and emit "ERR = 65, NO BLOCK, ...".
    const long bam_hi_byte = (37L * 29L) * 256L + 5L;
    {
        FILE* f = fopen(path, "r+b");
        TEST_ASSERT_NOT_NULL_MESSAGE(f, "could not open the c1541-built D80 fixture");
        TEST_ASSERT_EQUAL_INT(0, fseek(f, bam_hi_byte, SEEK_SET));
        uint8_t bogus = 96; // well past track 77
        fwrite(&bogus, 1, 1, f);
        fclose(f);
    }

    bool valid = c1541_validate(path);
    remove(path);

    TEST_ASSERT_FALSE_MESSAGE(valid,
        "c1541_validate() did not detect c1541's \"ERR =\" error-channel report "
        "during -validate on a D80 image with an invalid track/sector reference");
}

// FIX ROUND 1: our own independent structural walk of a freshly formatted
// image trips immediately - directory: block 18/1 is in a chain but marked
// free in BAM. That is finding #2 again (initializeBlockAllocationMap()
// never reserves the header/BAM sector (18/0) or the first directory sector
// (18/1) that formatImage() itself just wrote into), this time caught by an
// engine-independent checker instead of by diffing c1541's repair pass. The
// checker only remembers the FIRST invariant it hits (see
// ImageInvariantChecker::fail()), so this single message doesn't rule out
// invariants 2 ("every allocated block is reachable") and 6 (blocksFree()
// vs BAM bitmap) also failing further down the same run - they never get a
// chance to report because the walk fails on the very first directory
// block. Per this task's constraints, the engine is NOT fixed here; the
// project convention (TEST_IGNORE_MESSAGE, body left intact) is used so
// this test goes live the moment finding #2 is fixed.
void test_invariants_pass_on_blank_image(void)
{
    const char* path = "build_test_inv.d64";
    remove(path);
    auto src = std::make_shared<FileContainerStream>(path, 174848);
    D64MStream image(src);
    TEST_ASSERT_TRUE(image.formatImage("testdisk", "01"));

    InvariantResult r = check_invariants(image);

    // Cleanup before the longjmp'ing calls below (TEST_IGNORE_MESSAGE and
    // TEST_ASSERT_TRUE_MESSAGE both longjmp past anything after them).
    src->close();
    remove(path);


    TEST_ASSERT_TRUE_MESSAGE(r.ok, r.message.c_str());
}

// Regression test for the FIX ROUND 1 defect described above
// (image_invariants.h): check_invariants() must not fabricate violations on
// a genuinely clean image. Built entirely with c1541 itself - format plus
// TWO real file writes - so it sidesteps findings #1/#2 in our own engine
// and isolates the checker's own logic. TWO files matter: the bug only
// showed up on directory entries read AFTER the first file's chain had
// already been walked, so a single-file image can't exercise it.
void test_invariants_pass_on_clean_c1541_image_with_two_files(void)
{
    if (!c1541_available())
        TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");

    const char* path = "build_test_inv_c1541.d64";
    const char* srcPath1 = "build_test_inv_c1541_a.bin";
    const char* srcPath2 = "build_test_inv_c1541_b.bin";
    remove(path);
    remove(srcPath1);
    remove(srcPath2);

    c1541_run("-format " + c1541_quote("regress,01") + " d64 " + c1541_quote(path));

    {
        FILE* fp = fopen(srcPath1, "wb");
        TEST_ASSERT_NOT_NULL(fp);
        std::vector<uint8_t> payload(600, 0x41); // 'A' - this is the exact
                                                  // byte pattern the reviewer's
                                                  // repro found misread as a
                                                  // directory entry (65/65).
        TEST_ASSERT_EQUAL_UINT32(600, (uint32_t)fwrite(payload.data(), 1, payload.size(), fp));
        fclose(fp);
    }
    {
        FILE* fp = fopen(srcPath2, "wb");
        TEST_ASSERT_NOT_NULL(fp);
        std::vector<uint8_t> payload(600, 0x42);
        TEST_ASSERT_EQUAL_UINT32(600, (uint32_t)fwrite(payload.data(), 1, payload.size(), fp));
        fclose(fp);
    }
    c1541_run("-attach " + c1541_quote(path) + " -write " + c1541_quote(srcPath1) + " " + c1541_quote("FILEA"));
    c1541_run("-attach " + c1541_quote(path) + " -write " + c1541_quote(srcPath2) + " " + c1541_quote("FILEB"));

    // The baseline must itself validate clean before we trust conclusions
    // drawn from running our own checker on it.
    bool valid = c1541_validate(path);

    InvariantResult r;
    {
        auto src = std::make_shared<FileContainerStream>(path);
        D64MStream image(src);
        r = check_invariants(image);
        src->close();
    }

    remove(path);
    remove(srcPath1);
    remove(srcPath2);

    TEST_ASSERT_TRUE_MESSAGE(valid,
        "baseline (c1541-formatted + c1541-written two files) did not validate clean - "
        "cannot draw any conclusion from checking it");
    TEST_ASSERT_TRUE_MESSAGE(r.ok, r.message.c_str());
}

// Tier 0: format() must produce a structurally valid blank image for all
// five in-scope formats (D64/D71/D80/D81/D82). Per the design spec, engine
// bugs found here are recorded in the findings file and NOT fixed - a
// failing format gets a TEST_IGNORE_MESSAGE naming its finding so the suite
// stays runnable, with the test body left intact so it goes live the moment
// that finding is fixed.
// ---------------------------------------------------------------------------
// Per-format test driving
// ---------------------------------------------------------------------------
//
// Each tier test runs against ONE format, selected by g_format_index, and
// process() runs the set once per format. The obvious alternative - looping
// over all_formats() inside each test - silently hides formats: Unity's assert
// macros longjmp out of the whole test function, so the first format to fail
// stops the rest from ever being exercised. A regression in d82 would sit
// behind a d64 failure and look as though it had been covered. Failure
// messages all lead with the format name, so the repeated Unity test name is
// not ambiguous.
static size_t g_format_index = 0;
static const FormatFixture& current_format() { return all_formats()[g_format_index]; }

void test_tier0_format_all_media(void)
{
    // finding #2 (shared D64MStream base - see the findings file) makes d64,
    // the first format in the table, fail check_invariants() before this
    // loop ever reaches d71/d80/d81/d82: TEST_FAIL_MESSAGE longjmps out of
    // the whole function on the first failing iteration, so it cannot report
    // per-format results on its own. All five formats' actual per-format
    // results (confirmed independently, outside this test, via a throwaway
    // diagnostic that isolates each format so a longjmp in one can't hide
    // the others) are recorded in
    // docs/superpowers/findings/2026-08-05-disk-write-findings.md: all five
    // fail check_invariants() the same way (header/directory-track sectors
    // in a chain but marked free in BAM); d64/d71/d81 additionally fail
    // c1541 validate, while d80/d82's c1541 check reports OK only because
    // c1541 prints "ERR = 65, NO BLOCK" for those formats' inconsistency
    // (verified with a direct c1541 -validate run) and c1541_validate()'s
    // text scan only recognizes "error"/"Error"/"wrong" - a gap in the
    // oracle helper, not evidence the d80/d82 images are actually fine.
    // The loop below is left intact, unmodified from the brief, so it goes
    // live the moment finding #2 is fixed.

    {
        const FormatFixture& f = current_format();
        std::string path = std::string("build_t0_") + f.name + "." + f.ext;
        remove(path.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            char msg[128];
            snprintf(msg, sizeof(msg), "%s: formatImage failed", f.name);
            TEST_ASSERT_TRUE_MESSAGE(image->formatImage("testdisk", "01"), msg);

            InvariantResult r = check_invariants(*image);
            if (!r.ok)
            {
                std::string m = std::string(f.name) + ": " + r.message;
                TEST_FAIL_MESSAGE(m.c_str());
            }
        }
        if (f.has_c1541_oracle && c1541_available())
        {
            std::string m = std::string(f.name) + ": c1541 validate rejected the blank image";
            TEST_ASSERT_TRUE_MESSAGE(c1541_validate(path), m.c_str());
        }
        remove(path.c_str());
    }
}

// The declared default size must agree with what the geometry tables imply.
// A mismatch means one of the two is wrong; without this check a bad table
// would silently validate against itself.
void test_tier0_declared_size_matches_geometry(void)
{
    // finding #3 (D71-specific, see the findings file): D71MStream::speedZone()
    // (lib/meatloaf/media/disk/d71.h) tests `track < 35` instead of
    // `track <= 35`, so track 35 falls through to the side-2 branch and gets
    // 21 sectors (sectorsPerTrack[3]) instead of the correct 17
    // (sectorsPerTrack[0]) - exactly 4 extra blocks, matching the observed
    // mismatch (350720 vs declared 349696 = 1370 vs 1366 blocks). d64 passes
    // this check, but d71 (the next format in the table) fails and
    // TEST_ASSERT_EQUAL_UINT32_MESSAGE longjmps out of the whole function
    // before d80/d81/d82 are ever reached. Confirmed independently (outside
    // this test, via a throwaway per-format diagnostic) that d64/d80/d81/d82
    // all match their declared size - only d71 is affected. The loop below

    {
        const FormatFixture& f = current_format();
        std::string path = std::string("build_t0g_") + f.name + "." + f.ext;
        remove(path.c_str());
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);

        uint8_t last = image->partitions[image->partition]
                            .block_allocation_map.back().end_track;
        uint32_t blocks = 0;
        for (uint8_t t = 1; t <= last; t++)
            blocks += image->getSectorCount(t);

        char msg[192];
        snprintf(msg, sizeof(msg),
                 "%s: declared %u bytes but geometry implies %u (%u blocks)",
                 f.name, image->defaultImageSize(), blocks * 256, blocks);
        // Close before removing: on Windows the still-open handle (held via
        // src, and via image which owns src) blocks remove(), which is why
        // build_t0g_*.* survived every run. tearDown() is the backstop if the
        // assertion below longjmps past this.
        src->close();
        remove(path.c_str());

        TEST_ASSERT_EQUAL_UINT32_MESSAGE(image->defaultImageSize(), blocks * 256, msg);
    }
}

// ---------------------------------------------------------------------------
// Tier 1 - single-file write
// ---------------------------------------------------------------------------

// Drives the real SAVE path rather than the protected write primitives:
// getSourceStream() sets `mode` to out, seekPath() creates the entry and claims
// the first block, write() streams the data, and close() commits the directory
// entry via finalizeFileWrite(). Returns false if any step fails.
// CBM DOS status codes, from include/cbm_defines.h. Declared locally so this
// file does not have to pull in that header (it defines an ERROR macro that
// collides with <windows.h> on this host).
static const uint8_t CBM_ERR_WRITE_VERIFY = 25;  // ST_WRITE_VERIFY
static const uint8_t CBM_ERR_DIR_ERROR    = 71;  // ST_DIR_ERROR
static const uint8_t CBM_ERR_DISK_FULL    = 72;  // ST_DISK_FULL

// Returns 0 on success, otherwise the CBM error code the write failed with.
//
// Note where failures surface: close() runs finalizeFileWrite(), which is what
// commits the directory entry, so "no room left in the directory" is only
// discovered THERE - not at seekPath() or write(). This mirrors the drive,
// where iecChannelHandlerFile's destructor maps m_stream->error() to the drive
// status after the channel closes.
static uint8_t save_file_status(D64MStream& image,
                                const std::string& cbm_name,
                                const std::vector<uint8_t>& data)
{
    image.mode = std::ios_base::out;
    if (!image.seekPath(cbm_name))
        return image.error() ? (uint8_t)image.error() : CBM_ERR_WRITE_VERIFY;
    if (image.write(data.data(), (uint32_t)data.size()) != (uint32_t)data.size())
        return image.error() ? (uint8_t)image.error() : CBM_ERR_WRITE_VERIFY;
    image.close();
    return (uint8_t)image.error();
}

static bool save_file(D64MStream& image,
                      const std::string& cbm_name,
                      const std::vector<uint8_t>& data)
{
    return save_file_status(image, cbm_name, data) == 0;
}

void test_tier1_single_file_write(void)
{
    // A payload that spans more than one block (254 usable bytes each), so the
    // T/S chain is actually exercised rather than a single-block special case.
    std::vector<uint8_t> payload;
    for (int i = 0; i < 500; i++)
        payload.push_back((uint8_t)(i & 0xFF));

    {
        const FormatFixture& f = current_format();
        std::string path = std::string("build_t1_") + f.name + "." + f.ext;
        remove(path.c_str());

        uint16_t free_before = 0, free_after = 0;
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            char msg[128];
            snprintf(msg, sizeof(msg), "%s: formatImage failed", f.name);
            TEST_ASSERT_TRUE_MESSAGE(image->formatImage("testdisk", "01"), msg);
            free_before = image->blocksFree();

            snprintf(msg, sizeof(msg), "%s: save_file failed", f.name);
            TEST_ASSERT_TRUE_MESSAGE(save_file(*image, "hello", payload), msg);
        }

        // Reopen so the checks run against what actually landed on disk, not
        // against in-memory state left over from the write.
        {
            auto src = std::make_shared<FileContainerStream>(path);
            auto image = f.make(src);
            free_after = image->blocksFree();

            InvariantResult r = check_invariants(*image);
            if (!r.ok)
            {
                std::string m = std::string(f.name) + " after write: " + r.message;
                remove(path.c_str());
                TEST_FAIL_MESSAGE(m.c_str());
            }

            // 500 bytes needs 2 blocks (254 + 246).
            char msg[160];
            snprintf(msg, sizeof(msg), "%s: expected 2 blocks consumed, got %d",
                     f.name, (int)(free_before - free_after));
            if (free_before - free_after != 2)
            {
                remove(path.c_str());
                TEST_FAIL_MESSAGE(msg);
            }
        }

        if (f.has_c1541_oracle && c1541_available())
        {
            char msg[160];
            snprintf(msg, sizeof(msg), "%s: c1541 validate rejected the image after write", f.name);
            bool ok = c1541_validate(path);
            if (!ok) { remove(path.c_str()); TEST_FAIL_MESSAGE(msg); }

            // c1541 renders CBM (PETSCII) filenames in lower case, so compare
            // case-insensitively rather than assuming the shifted form.
            std::string listing = c1541_dir(path);
            std::string lower;
            for (char c : listing) lower += (char)tolower((unsigned char)c);
            if (lower.find("\"hello\"") == std::string::npos)
            {
                std::string tail = listing.size() > 120
                                 ? listing.substr(listing.size() - 120) : listing;
                snprintf(msg, sizeof(msg), "%s: hello missing; listing tail >>>%s<<<",
                         f.name, tail.c_str());
                remove(path.c_str());
                TEST_FAIL_MESSAGE(msg);
            }

            std::string out = path + ".out";
            size_t got_bytes = 0;
            bool read_ok = c1541_read(path, "hello", out, &got_bytes);
            if (!read_ok)
            {
                snprintf(msg, sizeof(msg), "%s: c1541 could not read HELLO back", f.name);
                remove(path.c_str()); remove(out.c_str());
                TEST_FAIL_MESSAGE(msg);
            }

            std::vector<uint8_t> got(payload.size(), 0);
            FILE* fp = fopen(out.c_str(), "rb");
            size_t n = fp ? fread(got.data(), 1, got.size(), fp) : 0;
            if (fp) fclose(fp);
            remove(out.c_str());

            if (n != payload.size() || got != payload)
            {
                snprintf(msg, sizeof(msg),
                         "%s: read-back mismatch (%u of %u bytes matched size)",
                         f.name, (unsigned)n, (unsigned)payload.size());
                remove(path.c_str());
                TEST_FAIL_MESSAGE(msg);
            }
        }

        remove(path.c_str());
    }
}

// ---------------------------------------------------------------------------
// Tier 2 - structural stress
// ---------------------------------------------------------------------------

// Opens a fresh stream over an existing image and runs both validators.
// Reopening matters: it checks what is on disk, not leftover in-memory state.
static void assert_image_sound(const FormatFixture& f,
                               const std::string& path,
                               const char* stage)
{
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        InvariantResult r = check_invariants(*image);
        if (!r.ok)
        {
            std::string m = std::string(f.name) + " " + stage + ": " + r.message;
            remove(path.c_str());
            TEST_FAIL_MESSAGE(m.c_str());
        }
    }
    if (f.has_c1541_oracle && c1541_available() && !c1541_validate(path))
    {
        std::string m = std::string(f.name) + " " + stage + ": c1541 validate rejected the image";
        remove(path.c_str());
        TEST_FAIL_MESSAGE(m.c_str());
    }
}

// Reads blocksFree() from a freshly opened stream. Reading it from a stream
// that has just been close()d returns 0 - close() drops state blocksFree()
// needs, and the next seekPath() rebuilds it - so every free-block reading in
// these tests comes from a reopen.
static uint16_t blocks_free_of(const FormatFixture& f, const std::string& path)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = f.make(src);
    return image->blocksFree();
}

// Opens an existing image, saves one file into it, and closes.
static bool open_and_save(const FormatFixture& f,
                          const std::string& path,
                          const std::string& name,
                          const std::vector<uint8_t>& data,
                          bool allow_grow = false)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = f.make(src);
    // Growing the medium is opt-in and off by default, matching the engine.
    image->allow_grow = allow_grow;
    return save_file(*image, name, data);
}

static std::string file_bytes(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// Opens an existing image and deletes one file from it, the same way
// D64MFile::remove() does: resolvePath() to position on the directory entry,
// then scratchEntry() to free the chain and blank the slot.
static bool open_and_remove(const FormatFixture& f,
                            const std::string& path,
                            const std::string& name)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = f.make(src);
    image->mode = std::ios_base::in | std::ios_base::out;
    return image->removeFile(name);
}

// True if the image still has a directory entry for 'name'.
static bool file_present(const FormatFixture& f,
                         const std::string& path,
                         const std::string& name)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = f.make(src);
    // mode MUST be set: MMediaStream::mode is uninitialised on a directly
    // constructed stream (only MFile::getSourceStream() sets it), and if the
    // garbage happens to have the out bit set, seekPath() takes the WRITE
    // branch and CREATES the entry it was asked to look for - reporting every
    // deleted file as still present, intermittently.
    image->mode = std::ios_base::in;
    return image->seekPath(name);
}

// Saves files of a fixed size until one fails. Returns how many succeeded and,
// via out_status, the CBM error the failing save reported.
//
// Every save gets a FRESH stream, and that is not incidental: after close() the
// stream's BAM state is gone (blocksFree() reads 0) and the very next write on
// the same stream fails with DISK FULL. This mirrors the drive, where each SAVE
// opens its own channel. Looping saves on one stream instead makes every save
// after the first fail at finalizeFileWrite() - silently, if the caller only
// looks at a bool that ignores close().
static int fill_until_full(const FormatFixture& f,
                           const std::string& path,
                           size_t payload_size,
                           int limit,
                           uint8_t* out_status = nullptr)
{
    std::vector<uint8_t> payload(payload_size, 0xAA);
    int n = 0;
    uint8_t st = 0;
    while (n < limit)
    {
        char name[24];
        snprintf(name, sizeof(name), "file%d", n);

        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        st = save_file_status(*image, name, payload);
        if (st != 0) break;
        n++;
    }
    if (out_status) *out_status = st;
    return n;
}

void test_tier2_multiblock_crossing_tracks(void)
{
    // 30 blocks cannot fit on one track of any of these formats, so the chain
    // is forced across a track boundary and through the interleave logic.
    std::vector<uint8_t> payload(254 * 30, 0x5A);

    {
        const FormatFixture& f = current_format();
        std::string path = std::string("build_t2a_") + f.name + "." + f.ext;
        remove(path.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            TEST_ASSERT_TRUE(image->formatImage("testdisk", "01"));
            char msg[128];
            snprintf(msg, sizeof(msg), "%s: multi-track save failed", f.name);
            TEST_ASSERT_TRUE_MESSAGE(save_file(*image, "big", payload), msg);
        }
        assert_image_sound(f, path, "after multi-track write");
        remove(path.c_str());
    }
}

// writeEntry() is protected, and no drive command uses it yet.
struct EntryAccess : public D64MStream
{
    static bool read(D64MStream& image, uint16_t index)
    {
        return (image.*(&EntryAccess::readEntry))(index);
    }
    static bool write(D64MStream& image, uint16_t index)
    {
        return (image.*(&EntryAccess::writeEntry))(index);
    }
};

void test_tier2_write_entry_changes_only_that_entry(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2l_") + f.name + "." + f.ext;
    remove(path.c_str());
    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);
        TEST_ASSERT_TRUE(image->formatImage("testdisk", "01"));
    }
    // Nine files, so that the last entry is in a second directory sector
    std::vector<uint8_t> payload(100, 0x5A);
    for (int n = 1; n <= 9; n++)
    {
        auto image = f.make(std::make_shared<FileContainerStream>(path));
        TEST_ASSERT_TRUE(save_file(*image, "slot" + std::to_string(n), payload));
    }

    std::string expected = file_bytes(path);
    for (int index : {1, 2, 8, 9, 0, 17})
    {
        char msg[64];
        snprintf(msg, sizeof(msg), "%s: entry %d", f.name, index);
        const bool exists = index >= 1 && index <= 9;
        {
            auto image = f.make(std::make_shared<FileContainerStream>(path));
            image->mode = std::ios_base::in | std::ios_base::out;
            TEST_ASSERT_TRUE_MESSAGE(EntryAccess::read(*image, exists ? index : 1), msg);
            image->entry.filename[0] = 'X';
            TEST_ASSERT_EQUAL_MESSAGE(exists, EntryAccess::write(*image, index), msg);
        }
        if (exists)
        {
            size_t at = expected.find("SLOT" + std::to_string(index) + "\xA0");
            TEST_ASSERT_TRUE_MESSAGE(at != std::string::npos, msg);
            expected[at] = 'X';
        }
        TEST_ASSERT_TRUE_MESSAGE(file_bytes(path) == expected, msg);
    }
    remove(path.c_str());
}

void test_tier2_disk_full_rolls_back(void)
{
    {
        const FormatFixture& f = current_format();
        // DNP never reaches DISK FULL by design - a native partition grows a
        // track at a time instead. Its ceiling is 255 tracks (~65280 blocks),
        // far too many to fill in a test. Growth is covered separately by
        // test_dnp_grows_beyond_its_initial_track.
        if (std::string(f.name) == "dnp")
            TEST_IGNORE_MESSAGE("dnp: scenario not applicable - see comment above");

        std::string path = std::string("build_t2b_") + f.name + "." + f.ext;
        remove(path.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            TEST_ASSERT_TRUE(image->formatImage("testdisk", "01"));
        }

        uint8_t status = 0;
        int saved = fill_until_full(f, path, 254 * 10, 5000, &status);
        char msg[160];
        snprintf(msg, sizeof(msg), "%s: nothing saved before the disk filled", f.name);
        TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, saved, msg);
        snprintf(msg, sizeof(msg), "%s: expected DISK FULL (%u) after %d files, got %u",
                 f.name, (unsigned)CBM_ERR_DISK_FULL, saved, (unsigned)status);
        if (status != CBM_ERR_DISK_FULL) { remove(path.c_str()); TEST_FAIL_MESSAGE(msg); }
        // The save that failed must leave NO half-allocated blocks behind.
        // Invariant 2 (allocated but unreachable) is what catches a broken
        // rollback, which is why this stage runs the full checker.
        assert_image_sound(f, path, "after disk full");
        remove(path.c_str());
    }
}

void test_tier2_directory_extension(void)
{
    {
        const FormatFixture& f = current_format();
        std::string path = std::string("build_t2c_") + f.name + "." + f.ext;
        remove(path.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            TEST_ASSERT_TRUE(image->formatImage("testdisk", "01"));
        }

        // 8 entries fit per directory sector, so 40 tiny files force the
        // directory to extend onto several sectors.
        int saved = fill_until_full(f, path, 16, 40);
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: only %d files saved, directory never extended",
                 f.name, saved);
        TEST_ASSERT_GREATER_THAN_INT_MESSAGE(8, saved, msg);
        assert_image_sound(f, path, "after directory extension");
        remove(path.c_str());
    }
}

void test_tier2_overwrite_reuses_slot(void)
{
    std::vector<uint8_t> first(254 * 4, 0x11);
    std::vector<uint8_t> second(254 * 2, 0x22);

    {
        const FormatFixture& f = current_format();
        std::string path = std::string("build_t2d_") + f.name + "." + f.ext;
        remove(path.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            TEST_ASSERT_TRUE(image->formatImage("testdisk", "01"));
        }

        char msg[192];
        snprintf(msg, sizeof(msg), "%s: first save failed", f.name);
        TEST_ASSERT_TRUE_MESSAGE(open_and_save(f, path, "doc", first), msg);
        uint16_t free_after_first = blocks_free_of(f, path);

        // Save over the same name. Note the CBM "@:" save-and-replace prefix is
        // stripped by the DRIVE layer (drive.cpp sets an overwrite flag and
        // passes the bare name down) - the engine never sees it. seekPath()
        // decides on its own: a name that resolves to an existing file is
        // scratched and its slot reused. Passing a literal "@:doc" here would
        // just create a second file called "@:doc".
        // The old 4-block chain must be returned, not leaked.
        snprintf(msg, sizeof(msg), "%s: overwrite save failed", f.name);
        TEST_ASSERT_TRUE_MESSAGE(open_and_save(f, path, "doc", second), msg);
        uint16_t free_after_overwrite = blocks_free_of(f, path);

        // Structural soundness first: if the old chain was dropped without being
        // deallocated, its blocks are allocated-but-unreachable and invariant 2
        // reports them as orphans. That distinguishes real corruption from a
        // mere free-count discrepancy.
        assert_image_sound(f, path, "after @: overwrite");

        snprintf(msg, sizeof(msg),
                 "%s: overwrite did not release the old chain (free %u -> %u, expected +2)",
                 f.name, (unsigned)free_after_first, (unsigned)free_after_overwrite);
        if (free_after_overwrite != free_after_first + 2)
        {
            remove(path.c_str());
            TEST_FAIL_MESSAGE(msg);
        }
        remove(path.c_str());
    }
}

void test_tier2_directory_full_reports_disk_full(void)
{
    // One block per file, so the DIRECTORY runs out long before the disk does.
    // A D64's directory track holds 18 sectors x 8 entries = 144 files against
    // 664 free blocks; every other format has a similar margin. That isolates
    // "directory full" from "disk full" - CBM DOS reports both as 72, so the
    // free-block assertion below is what proves which one we actually hit.
    {
        const FormatFixture& f = current_format();
        // DNP cannot reach this state. Its directory lives on track 1 and can
        // extend across ~220 sectors = ~1760 entries, but every entry also
        // consumes a data block and the whole partition only has 1024 - so the
        // DISK fills first, no matter the size. Sizing it up to change that
        // makes the exhaustive per-operation checks prohibitively slow.
        if (std::string(f.name) == "dnp")
            TEST_IGNORE_MESSAGE("dnp: scenario not applicable - see comment above");

        std::string path = std::string("build_t2f_") + f.name + "." + f.ext;
        remove(path.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            TEST_ASSERT_TRUE(image->formatImage("testdisk", "01"));
        }

        uint8_t status = 0;
        int saved = fill_until_full(f, path, 16, 4000, &status);
        uint16_t free_at_failure = blocks_free_of(f, path);

        char msg[224];

        // It has to actually run out, not just stop early.
        snprintf(msg, sizeof(msg),
                 "%s: saved %d files without ever failing - directory never filled",
                 f.name, saved);
        if (status == 0) { remove(path.c_str()); TEST_FAIL_MESSAGE(msg); }

        // More than one directory sector's worth, so the directory genuinely
        // extended before it ran out.
        snprintf(msg, sizeof(msg),
                 "%s: only %d files fit, directory never extended past its first sector",
                 f.name, saved);
        if (saved <= 8) { remove(path.c_str()); TEST_FAIL_MESSAGE(msg); }

        snprintf(msg, sizeof(msg),
                 "%s: expected error %u (DISK FULL) after %d files, got %u",
                 f.name, (unsigned)CBM_ERR_DISK_FULL, saved, (unsigned)status);
        if (status != CBM_ERR_DISK_FULL) { remove(path.c_str()); TEST_FAIL_MESSAGE(msg); }

        // Blocks still free => the directory ran out, not the disk. Without
        // this the test would pass just as happily on a genuinely full disk.
        snprintf(msg, sizeof(msg),
                 "%s: no blocks left at failure (%u), so this was disk-full not directory-full",
                 f.name, (unsigned)free_at_failure);
        if (free_at_failure == 0) { remove(path.c_str()); TEST_FAIL_MESSAGE(msg); }

        // The rejected save must have rolled back cleanly - no half-written
        // entry, no blocks allocated to a file that does not exist.
        assert_image_sound(f, path, "after directory full");
        remove(path.c_str());
    }
}

void test_tier2_bam_record_boundary(void)
{
    // d64 and d81 have a single BAM record; the others span more than one and
    // are where record-boundary arithmetic can go wrong. d71's side-2 record is
    // bitmap-only (no leading free count), d80/d82 carry several counted
    // records, so filling most of the disk walks across those boundaries.
    {
        const FormatFixture& f = current_format();
        // d64/d81 have a single BAM record, and so does DNP - there is no
        // record boundary to cross on any of them.
        if (std::string(f.name) == "d64" || std::string(f.name) == "d81" ||
            std::string(f.name) == "dnp")
            TEST_IGNORE_MESSAGE("single BAM record - no boundary to cross");

        std::string path = std::string("build_t2e_") + f.name + "." + f.ext;
        remove(path.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            TEST_ASSERT_TRUE(image->formatImage("testdisk", "01"));
        }
        fill_until_full(f, path, 254 * 20, 5000);
        assert_image_sound(f, path, "after crossing BAM records");
        remove(path.c_str());
    }
}

// ---------------------------------------------------------------------------
// Tier 3 - seeded randomized stress
// ---------------------------------------------------------------------------

// Issues a deterministic pseudo-random sequence of saves over a small pool of
// reused names, checking structure after EVERY operation so a failure names the
// exact op that broke the image rather than handing back an end state to
// bisect. Reusing names means many operations are overwrites, which exercises
// scratch-and-reallocate interleaved with fresh allocation - the sequences
// hand-written scenarios do not reach.
static void run_random_session(const FormatFixture& f, unsigned seed)
{
    std::string path = std::string("build_t3_") + f.name + "_" +
                       std::to_string(seed) + "." + f.ext;
    remove(path.c_str());
    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);
        char msg[128];
        snprintf(msg, sizeof(msg), "%s seed=%u: formatImage failed", f.name, seed);
        TEST_ASSERT_TRUE_MESSAGE(image->formatImage("stress", "01"), msg);
    }

    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> size_dist(1, 254 * 6);
    std::uniform_int_distribution<int> name_dist(0, 7);

    for (int op = 0; op < 25; op++)
    {
        char name[24];
        snprintf(name, sizeof(name), "f%d", name_dist(rng));
        std::vector<uint8_t> payload((size_t)size_dist(rng), (uint8_t)(op & 0xFF));

        // A failed save is legitimate here - the disk fills up. What must hold
        // either way is that the image is still structurally sound afterwards,
        // i.e. a failure rolled back cleanly.
        open_and_save(f, path, name, payload);

        {
            auto src = std::make_shared<FileContainerStream>(path);
            auto image = f.make(src);
            InvariantResult r = check_invariants(*image);
            if (!r.ok)
            {
                char m[256];
                snprintf(m, sizeof(m), "%s seed=%u op=%d (%s, %u bytes): %s",
                         f.name, seed, op, name, (unsigned)payload.size(), r.message.c_str());
                remove(path.c_str());
                TEST_FAIL_MESSAGE(m);
            }
        }
    }

    if (f.has_c1541_oracle && c1541_available() && !c1541_validate(path))
    {
        char m[160];
        snprintf(m, sizeof(m), "%s seed=%u: c1541 validate rejected the image after the session",
                 f.name, seed);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(m);
    }
    remove(path.c_str());
}

// Growing is a MEATLOAF EXTENSION, opt-in via allow_grow. With it set, a
// partition created as a single 64 KB track must extend rather than fail when
// more than a track of data is written - and stay structurally sound.
// test_dnp_does_not_grow_by_default covers the other half: that the default is
// still fixed-size CMD behaviour.
void test_dnp_grows_beyond_its_initial_track(void)
{
    const FormatFixture* dnp = nullptr;
    for (const auto& f : all_formats())
        if (std::string(f.name) == "dnp") { dnp = &f; break; }
    TEST_ASSERT_NOT_NULL_MESSAGE(dnp, "dnp fixture missing from all_formats()");

    const char* path = "build_dnp_grow.dnp";
    remove(path);
    {
        auto src = std::make_shared<FileContainerStream>(path, dnp->size);
        auto image = dnp->make(src);
        TEST_ASSERT_TRUE_MESSAGE(image->formatImage("grow", "01"), "dnp: formatImage failed");
    }

    // One track is 256 blocks of 254 usable bytes. Write appreciably more than
    // that across several files, so growth is forced more than once.
    std::vector<uint8_t> chunk(254 * 100, 0x5A);
    for (int i = 0; i < 5; i++)
    {
        char name[24];
        snprintf(name, sizeof(name), "grow%d", i);
        char msg[128];
        snprintf(msg, sizeof(msg), "dnp: save %d failed - partition did not grow", i);
        if (!open_and_save(*dnp, path, name, chunk, /*allow_grow=*/true))
        {
            remove(path);
            TEST_FAIL_MESSAGE(msg);
        }
    }

    // The container must actually be bigger than the single track it started as.
    FILE* fp = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(fp);
    fseek(fp, 0, SEEK_END);
    long grown = ftell(fp);
    fclose(fp);

    char msg[160];
    snprintf(msg, sizeof(msg),
             "dnp: expected the image to grow past %u bytes, it is %ld",
             (unsigned)dnp->size, grown);
    if (grown <= (long)dnp->size) { remove(path); TEST_FAIL_MESSAGE(msg); }

    // Growth must be a whole number of 64 KB tracks.
    snprintf(msg, sizeof(msg), "dnp: grown size %ld is not a whole number of 64 KB tracks", grown);
    if (grown % 65536 != 0) { remove(path); TEST_FAIL_MESSAGE(msg); }

    assert_image_sound(*dnp, path, "after growing");
    remove(path);
}

// The default must remain fixed-size, matching real CMD behaviour. This also
// guards the case that actually matters for corruption: a DNP embedded in a DHD
// occupies a fixed window, and a partition that grew there would write straight
// over its neighbour.
void test_dnp_does_not_grow_by_default(void)
{
    const FormatFixture* dnp = nullptr;
    for (const auto& f : all_formats())
        if (std::string(f.name) == "dnp") { dnp = &f; break; }
    TEST_ASSERT_NOT_NULL_MESSAGE(dnp, "dnp fixture missing from all_formats()");

    const char* path = "build_dnp_nogrow.dnp";
    remove(path);
    {
        auto src = std::make_shared<FileContainerStream>(path, dnp->size);
        auto image = dnp->make(src);
        TEST_ASSERT_TRUE_MESSAGE(image->formatImage("nogrow", "01"), "dnp: formatImage failed");
    }

    // A single track holds 221 free blocks after the system area. Writing well
    // past that must fail rather than extend the container.
    std::vector<uint8_t> chunk(254 * 100, 0x5A);
    uint8_t status = 0;
    int saved = 0;
    for (; saved < 5; saved++)
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = dnp->make(src);          // allow_grow stays false
        status = save_file_status(*image, "f" + std::to_string(saved), chunk);
        if (status != 0) break;
    }

    char msg[192];
    snprintf(msg, sizeof(msg),
             "dnp: wrote %d x 100 blocks into a 1-track partition without failing - it grew", saved);
    if (status == 0) { remove(path); TEST_FAIL_MESSAGE(msg); }

    snprintf(msg, sizeof(msg), "dnp: expected DISK FULL (%u), got %u",
             (unsigned)CBM_ERR_DISK_FULL, (unsigned)status);
    if (status != CBM_ERR_DISK_FULL) { remove(path); TEST_FAIL_MESSAGE(msg); }

    // The container must be exactly the size it was created with.
    FILE* fp = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(fp);
    fseek(fp, 0, SEEK_END);
    long size_now = ftell(fp);
    fclose(fp);

    snprintf(msg, sizeof(msg), "dnp: container grew from %u to %ld bytes with allow_grow off",
             (unsigned)dnp->size, size_now);
    if (size_now != (long)dnp->size) { remove(path); TEST_FAIL_MESSAGE(msg); }

    assert_image_sound(*dnp, path, "after filling without growth");
    remove(path);
}

// ---- CMD native subdirectory headers ----------------------------------------
// A CMD native DIR has a header block of its own, laid out like the partition
// header (name at $04, id + DOS type at $16). VICE lists a subdirectory with
// THAT header (vdrive-command.c moves Header_Track/Sector on CD); Meatloaf
// used to switch only the directory chain and kept showing the root's.
static void dnp_put(FILE* fp, int t, int s, int off, const std::vector<uint8_t>& b)
{
    fseek(fp, ((long)(t - 1) * 256 + s) * 256 + off, SEEK_SET);
    fwrite(b.data(), 1, b.size(), fp);
}
static std::vector<uint8_t> a0name(const char* n, size_t len)
{
    std::vector<uint8_t> v(len, 0xA0);
    for (size_t i = 0; n[i] && i < len; i++) v[i] = (uint8_t)n[i];
    return v;
}
// Writes a DIR entry into slot `slot` of directory block t/s, pointing at a
// header block hdr_t/hdr_s that links to directory block dir_t/dir_s.
static void dnp_make_dir(FILE* fp, int t, int s, int slot, const char* name,
                         int hdr_t, int hdr_s, int dir_t, int dir_s, bool header_links)
{
    std::vector<uint8_t> e(30, 0);
    e[0] = 0x86; e[1] = (uint8_t)hdr_t; e[2] = (uint8_t)hdr_s;
    auto n = a0name(name, 16);
    std::copy(n.begin(), n.end(), e.begin() + 3);
    e[28] = 2;                                   // blocks lo
    dnp_put(fp, t, s, slot * 32 + 2, e);

    std::vector<uint8_t> h(256, 0);
    h[0] = header_links ? (uint8_t)dir_t : 0; h[1] = header_links ? (uint8_t)dir_s : 0;
    h[2] = 0x48;
    auto hn = a0name(name, 16);
    std::copy(hn.begin(), hn.end(), h.begin() + 4);
    h[0x14] = 0xA0; h[0x15] = 0xA0;
    h[0x16] = 0x48; h[0x17] = 0xA0; h[0x18] = 0xA0; h[0x19] = 0xA0; h[0x1A] = 0xA0;
    dnp_put(fp, hdr_t, hdr_s, 0, h);

    std::vector<uint8_t> d(256, 0);
    d[0] = 0; d[1] = 0xFF;
    dnp_put(fp, dir_t, dir_s, 0, d);
}
// Root (1/34) -> OS (header 1/100, dir 1/101) -> SETTINGS (header 1/102,
// dir 1/103); and a broken DIR "BAD" whose header has no directory link.
static std::string make_dnp_with_subdirs(const char* path)
{
    const FormatFixture* dnp = nullptr;
    for (const auto& f : all_formats())
        if (std::string(f.name) == "dnp") { dnp = &f; break; }
    TEST_ASSERT_NOT_NULL(dnp);
    remove(path);
    {
        auto src = std::make_shared<FileContainerStream>(path, dnp->size);
        auto image = dnp->make(src);
        TEST_ASSERT_TRUE(image->formatImage("c64 os", "cm"));
    }
    FILE* fp = fopen(path, "r+b");
    TEST_ASSERT_NOT_NULL(fp);
    dnp_make_dir(fp, 1, 34, 0, "OS", 1, 100, 1, 101, true);
    dnp_make_dir(fp, 1, 101, 0, "SETTINGS", 1, 102, 1, 103, true);
    dnp_make_dir(fp, 1, 34, 1, "BAD", 1, 104, 1, 105, false);
    fclose(fp);
    return path;
}
static std::shared_ptr<D64MStream> open_dnp(const std::string& path)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = make_dnp(src);
    image->mode = std::ios_base::in;
    return image;
}

void test_dnp_subdirectory_has_its_own_header(void)
{
    auto path = make_dnp_with_subdirs("build_dnp_subhdr1.dnp");
    {
        auto image = open_dnp(path);
        TEST_ASSERT_TRUE(image->seekDirectory("os"));
        TEST_ASSERT_EQUAL_MEMORY("OS\xA0\xA0", image->header.name, 4);
        TEST_ASSERT_EQUAL_HEX8(0x48, (uint8_t)image->header.id_dos[0]);
    }
    remove(path.c_str());
}

void test_dnp_nested_subdirectory_has_its_own_header(void)
{
    auto path = make_dnp_with_subdirs("build_dnp_subhdr2.dnp");
    {
        auto image = open_dnp(path);
        TEST_ASSERT_TRUE(image->seekDirectory("os/settings"));
        TEST_ASSERT_EQUAL_MEMORY("SETTINGS\xA0", image->header.name, 9);
    }
    remove(path.c_str());
}

void test_dnp_root_header_after_leaving_subdirectory(void)
{
    auto path = make_dnp_with_subdirs("build_dnp_subhdr3.dnp");
    {
        auto image = open_dnp(path);
        TEST_ASSERT_TRUE(image->seekDirectory(""));
        auto root = image->header;
        TEST_ASSERT_EQUAL_MEMORY("C64 OS", root.name, 6);
        TEST_ASSERT_TRUE(image->seekDirectory("os/settings"));
        TEST_ASSERT_TRUE(image->seekDirectory(""));
        TEST_ASSERT_EQUAL_MEMORY(root.name, image->header.name, sizeof(root.name));
        TEST_ASSERT_EQUAL_MEMORY(root.id_dos, image->header.id_dos, sizeof(root.id_dos));
    }
    remove(path.c_str());
}

void test_dnp_unreadable_subdirectory_header_keeps_listing(void)
{
    auto path = make_dnp_with_subdirs("build_dnp_subhdr4.dnp");
    {
        auto image = open_dnp(path);
        TEST_ASSERT_TRUE(image->seekDirectory(""));
        auto root = image->header;
        TEST_ASSERT_FALSE(image->seekDirectory("bad"));
        TEST_ASSERT_TRUE(image->seekDirectory(""));
        TEST_ASSERT_EQUAL_MEMORY(root.name, image->header.name, sizeof(root.name));
        TEST_ASSERT_TRUE(image->seekDirectory("os"));
    }
    remove(path.c_str());
}

// ---- MD inside a CMD native partition ----------------------------------------
// Layout as VICE's vdrive_command_mkdir() writes it: a header block (link to the
// directory block, $02='H', name at $04, the partition id at $16, "1H" at $19,
// own t/s at $20, parent header t/s at $22, parent entry t/s/offset at $24) and
// an empty directory block (00 FF), entered as a closed 2-block DIR ($86).
static const FormatFixture* dnp_fixture()
{
    for (const auto& f : all_formats())
        if (std::string(f.name) == "dnp") return &f;
    return nullptr;
}
static std::string make_blank_dnp(const char* path)
{
    const FormatFixture* dnp = dnp_fixture();
    TEST_ASSERT_NOT_NULL(dnp);
    remove(path);
    auto src = std::make_shared<FileContainerStream>(path, dnp->size);
    auto image = dnp->make(src);
    TEST_ASSERT_TRUE(image->formatImage("c64 os", "cm"));
    return path;
}
static uint8_t md(const std::string& path, const std::string& dir)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = dnp_fixture()->make(src);
    image->mode = std::ios_base::in | std::ios_base::out;
    return image->makeDirectory(dir);
}
static std::string dnp_block(const std::string& raw, int t, int s)
{
    return raw.substr(((size_t)(t - 1) * 256 + s) * 256, 256);
}
static std::string read_all(const std::string& path)
{
    FILE* fp = fopen(path.c_str(), "rb");
    std::string out;
    char buf[4096]; size_t n;
    while (fp && (n = fread(buf, 1, sizeof(buf), fp)) > 0) out.append(buf, n);
    if (fp) fclose(fp);
    return out;
}

void test_dnp_md_creates_native_directory(void)
{
    auto path = make_blank_dnp("build_dnp_md1.dnp");
    uint16_t free_before = blocks_free_of(*dnp_fixture(), path);
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub"));

    std::string raw = read_all(path);
    std::string root = dnp_block(raw, 1, 34);
    TEST_ASSERT_EQUAL_HEX8(0x86, (uint8_t)root[2]);                 // closed DIR
    TEST_ASSERT_EQUAL_MEMORY("SUB\xA0", &root[5], 4);
    TEST_ASSERT_EQUAL_UINT8(2, (uint8_t)root[30]);                  // 2 blocks
    int ht = (uint8_t)root[3], hs = (uint8_t)root[4];
    std::string hb = dnp_block(raw, ht, hs);
    TEST_ASSERT_EQUAL_HEX8(0x48, (uint8_t)hb[2]);
    TEST_ASSERT_EQUAL_MEMORY("SUB\xA0", &hb[4], 4);
    TEST_ASSERT_EQUAL_MEMORY("CM", &hb[0x16], 2);                   // the partition id
    TEST_ASSERT_EQUAL_MEMORY("1H", &hb[0x19], 2);
    TEST_ASSERT_EQUAL_UINT8(ht, (uint8_t)hb[0x20]);
    TEST_ASSERT_EQUAL_UINT8(hs, (uint8_t)hb[0x21]);
    TEST_ASSERT_EQUAL_UINT8(1, (uint8_t)hb[0x22]);                  // parent header = 1/1
    TEST_ASSERT_EQUAL_UINT8(1, (uint8_t)hb[0x23]);
    TEST_ASSERT_EQUAL_UINT8(1, (uint8_t)hb[0x24]);                  // parent entry at 1/34 slot 0
    TEST_ASSERT_EQUAL_UINT8(34, (uint8_t)hb[0x25]);
    TEST_ASSERT_EQUAL_UINT8(2, (uint8_t)hb[0x26]);
    std::string db = dnp_block(raw, (uint8_t)hb[0], (uint8_t)hb[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00, (uint8_t)db[0]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, (uint8_t)db[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00, (uint8_t)db[2]);                   // no entries

    TEST_ASSERT_EQUAL_UINT16(free_before - 2, blocks_free_of(*dnp_fixture(), path));
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = dnp_fixture()->make(src);
        image->mode = std::ios_base::in;
        TEST_ASSERT_TRUE(image->seekDirectory("sub"));
        TEST_ASSERT_EQUAL_MEMORY("SUB\xA0", image->header.name, 4);
    }
    remove(path.c_str());
}

void test_dnp_md_nested_and_save_inside(void)
{
    auto path = make_blank_dnp("build_dnp_md2.dnp");
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub"));
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub/inner"));

    std::string raw = read_all(path);
    std::string root = dnp_block(raw, 1, 34);
    int sht = (uint8_t)root[3], shs = (uint8_t)root[4];
    std::string shb = dnp_block(raw, sht, shs);
    std::string sdb = dnp_block(raw, (uint8_t)shb[0], (uint8_t)shb[1]);
    TEST_ASSERT_EQUAL_HEX8(0x86, (uint8_t)sdb[2]);
    TEST_ASSERT_EQUAL_MEMORY("INNER\xA0", &sdb[5], 6);
    std::string ihb = dnp_block(raw, (uint8_t)sdb[3], (uint8_t)sdb[4]);
    TEST_ASSERT_EQUAL_UINT8(sht, (uint8_t)ihb[0x22]);               // parent header = SUB's
    TEST_ASSERT_EQUAL_UINT8(shs, (uint8_t)ihb[0x23]);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)shb[0], (uint8_t)ihb[0x24]);   // entry in SUB's dir block
    TEST_ASSERT_EQUAL_UINT8((uint8_t)shb[1], (uint8_t)ihb[0x25]);

    std::vector<uint8_t> data(600, 0x5A);
    TEST_ASSERT_TRUE(open_and_save(*dnp_fixture(), path, "sub/inner/hello", data));
    TEST_ASSERT_TRUE(file_present(*dnp_fixture(), path, "sub/inner/hello"));
    TEST_ASSERT_FALSE(file_present(*dnp_fixture(), path, "hello"));
    remove(path.c_str());
}

void test_dnp_md_existing_name_is_63(void)
{
    auto path = make_blank_dnp("build_dnp_md3.dnp");
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub"));
    uint16_t free_before = blocks_free_of(*dnp_fixture(), path);
    TEST_ASSERT_EQUAL_UINT8(63, md(path, "sub"));
    TEST_ASSERT_EQUAL_UINT16(free_before, blocks_free_of(*dnp_fixture(), path));
    std::vector<uint8_t> data(10, 1);
    TEST_ASSERT_TRUE(open_and_save(*dnp_fixture(), path, "file", data));
    TEST_ASSERT_EQUAL_UINT8(63, md(path, "file"));
    remove(path.c_str());
}

static int rd(const std::string& path, const std::string& dir)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = dnp_fixture()->make(src);
    image->mode = std::ios_base::in | std::ios_base::out;
    return image->removeDirectory(dir);
}

void test_dnp_rd_removes_empty_directory(void)
{
    auto path = make_blank_dnp("build_dnp_rd1.dnp");
    uint16_t free_before = blocks_free_of(*dnp_fixture(), path);
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub"));
    TEST_ASSERT_EQUAL_INT(1, rd(path, "sub"));                      // files scratched: 1
    TEST_ASSERT_EQUAL_UINT16(free_before, blocks_free_of(*dnp_fixture(), path));
    std::string root = dnp_block(read_all(path), 1, 34);
    TEST_ASSERT_EQUAL_HEX8(0x00, (uint8_t)root[2]);                 // entry scratched
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub"));                    // and can be made again
    remove(path.c_str());
}

void test_dnp_rd_refuses_non_empty_and_missing(void)
{
    auto path = make_blank_dnp("build_dnp_rd2.dnp");
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub"));
    std::vector<uint8_t> data(10, 1);
    TEST_ASSERT_TRUE(open_and_save(*dnp_fixture(), path, "sub/file", data));
    uint16_t free_before = blocks_free_of(*dnp_fixture(), path);
    TEST_ASSERT_EQUAL_INT(0, rd(path, "sub"));                      // not empty: nothing scratched
    TEST_ASSERT_EQUAL_UINT16(free_before, blocks_free_of(*dnp_fixture(), path));
    TEST_ASSERT_TRUE(file_present(*dnp_fixture(), path, "sub/file"));
    TEST_ASSERT_EQUAL_INT(-1, rd(path, "nope"));                    // not found
    TEST_ASSERT_TRUE(open_and_save(*dnp_fixture(), path, "plain", data));
    TEST_ASSERT_EQUAL_INT(-1, rd(path, "plain"));                   // not a directory
    remove(path.c_str());
}

void test_dnp_rename_directory(void)
{
    // C64 OS setup's fresh install renames the existing system dir: R:OS.BAK=OS
    auto path = make_blank_dnp("build_dnp_rn.dnp");
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "os"));
    std::vector<uint8_t> data(10, 1);
    TEST_ASSERT_TRUE(open_and_save(*dnp_fixture(), path, "os/file", data));
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = dnp_fixture()->make(src);
        image->mode = std::ios_base::in | std::ios_base::out;
        TEST_ASSERT_TRUE(image->renameFile("os", "os.bak"));
    }
    TEST_ASSERT_TRUE(file_present(*dnp_fixture(), path, "os.bak/file"));
    TEST_ASSERT_FALSE(file_present(*dnp_fixture(), path, "os/file"));
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "os"));                     // the name is free again
    remove(path.c_str());
}

void test_dnp_md_failed_write_leaves_no_entry(void)
{
    // Whichever single write fails, MD either succeeds completely or leaves
    // no DIR entry behind - never one pointing at an unwritten header block.
    bool saw_failure = false;
    for (int k = 0; k < 40; k++)
    {
        auto path = make_blank_dnp("build_dnp_mdfail.dnp");
        uint8_t st;
        {
            auto src = std::make_shared<FileContainerStream>(path);
            auto image = dnp_fixture()->make(src);
            image->mode = std::ios_base::in | std::ios_base::out;
            src->fail_write_at = k;
            st = image->makeDirectory("sub");
        }
        std::string root = dnp_block(read_all(path), 1, 34);
        char msg[64];
        snprintf(msg, sizeof(msg), "failing write #%d, status %d", k, st);
        if (st == 0)
        {
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x86, (uint8_t)root[2], msg);
            std::string hb = dnp_block(read_all(path), (uint8_t)root[3], (uint8_t)root[4]);
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x48, (uint8_t)hb[2], msg);
            TEST_ASSERT_EQUAL_UINT8_MESSAGE(34, (uint8_t)hb[0x25], msg);
        }
        else
        {
            saw_failure = true;
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, (uint8_t)root[2], msg);
        }
        remove(path.c_str());
    }
    TEST_ASSERT_TRUE(saw_failure);
}

void test_dnp_format_is_native_dos_type(void)
{
    // A CMD native partition's header carries 'H' at $02 and DOS type "1H" at
    // $19 - partition:create,...,nat used to write the 1541's "2A".
    auto path = make_blank_dnp("build_dnp_dostype.dnp");
    std::string hb = dnp_block(read_all(path), 1, 1);
    TEST_ASSERT_EQUAL_HEX8(0x48, (uint8_t)hb[2]);
    TEST_ASSERT_EQUAL_MEMORY("1H", &hb[0x19], 2);
    TEST_ASSERT_EQUAL_MEMORY("CM", &hb[0x16], 2);
    remove(path.c_str());
}

void test_dnp_rename_directory_renames_its_header(void)
{
    auto path = make_blank_dnp("build_dnp_rnh.dnp");
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub"));
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = dnp_fixture()->make(src);
        image->mode = std::ios_base::in | std::ios_base::out;
        TEST_ASSERT_TRUE(image->renameFile("sub", "new"));
    }
    std::string root = dnp_block(read_all(path), 1, 34);
    std::string hb = dnp_block(read_all(path), (uint8_t)root[3], (uint8_t)root[4]);
    TEST_ASSERT_EQUAL_MEMORY("NEW\xA0", &hb[4], 4);
    remove(path.c_str());
}

void test_dnp_directory_block_count_grows_with_its_chain(void)
{
    // VICE (vdrive-dir.c, newnpsec) adds one to a sub-directory's entry block
    // count for every directory block the sub-directory gains.
    auto path = make_blank_dnp("build_dnp_grow_dir.dnp");
    TEST_ASSERT_EQUAL_UINT8(0, md(path, "sub"));
    std::vector<uint8_t> data(10, 1);
    for (int i = 0; i < 9; i++)                 // 8 entries fill the first block
    {
        char n[16]; snprintf(n, sizeof(n), "sub/f%d", i);
        TEST_ASSERT_TRUE(open_and_save(*dnp_fixture(), path, n, data));
    }
    std::string root = dnp_block(read_all(path), 1, 34);
    TEST_ASSERT_EQUAL_UINT8(3, (uint8_t)root[30]);
    TEST_ASSERT_TRUE(file_present(*dnp_fixture(), path, "sub/f8"));
    remove(path.c_str());
}

void test_dnp_root_header_follows_a_header_rename(void)
{
    // seekDirectory() no longer re-reads the root header on every call; a
    // change to that header must still show.
    auto path = make_blank_dnp("build_dnp_rh.dnp");
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = dnp_fixture()->make(src);
        image->mode = std::ios_base::in | std::ios_base::out;
        TEST_ASSERT_TRUE(image->seekDirectory(""));
        TEST_ASSERT_TRUE(image->renameHeader("renamed"));
        TEST_ASSERT_TRUE(image->seekDirectory(""));
        TEST_ASSERT_EQUAL_MEMORY("RENAMED", image->header.name, 7);
    }
    remove(path.c_str());
}

void test_format_writes_the_dos_type_c1541_writes(void)
{
    // The DOS type in a header ("2A" 1541/1571, "3D" 1581, "2C" 8050/8250) is
    // what a listing shows after the id. writeHeader() used to write "2A" for
    // every format. c1541 is the oracle: format with it and with the engine,
    // read both headers back the same way, and compare.
    if (!c1541_available())
        TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");
    for (const auto& f : all_formats())
    {
        if (!f.has_c1541_oracle) continue;
        std::string ours = std::string("build_dostype_ours.") + f.ext;
        std::string ref  = std::string("build_dostype_ref.") + f.ext;
        remove(ours.c_str()); remove(ref.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(ours, f.size);
            auto image = f.make(src);
            TEST_ASSERT_TRUE_MESSAGE(image->formatImage("test", "01"), f.name);
        }
        c1541_run("-format " + c1541_quote("test,01") + " " + f.ext + " " + c1541_quote(ref));

        std::string got[2];
        const std::string* paths[2] = { &ours, &ref };
        for (int i = 0; i < 2; i++)
        {
            auto src = std::make_shared<FileContainerStream>(*paths[i]);
            auto image = f.make(src);
            image->mode = std::ios_base::in;
            TEST_ASSERT_TRUE_MESSAGE(image->seekDirectory(""), f.name);
            got[i] = std::string(&image->header.id_dos[3], 2);
        }
        char msg[64];
        snprintf(msg, sizeof(msg), "%s: ours [%s] c1541 [%s]", f.name, got[0].c_str(), got[1].c_str());
        TEST_ASSERT_TRUE_MESSAGE(got[0] == got[1], msg);
        remove(ours.c_str()); remove(ref.c_str());
    }
}

void test_md_refused_without_subdirectories(void)
{
    for (const auto& f : all_formats())
    {
        if (std::string(f.name) == "dnp") continue;
        std::string path = std::string("build_md_") + f.name + "." + f.ext;
        remove(path.c_str());
        {
            auto src = std::make_shared<FileContainerStream>(path, f.size);
            auto image = f.make(src);
            TEST_ASSERT_TRUE(image->formatImage("x", "01"));
        }
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        image->mode = std::ios_base::in | std::ios_base::out;
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(31, image->makeDirectory("sub"), f.name);
        remove(path.c_str());
    }
}

// track_count selects the geometry at format time; 0 means the media default.
// error_info appends one status byte per sector after the data area. The
// expected sizes below are the canonical ones the D64MStream constructor
// already recognises in its size switch, so this test and the reader agree.
struct GeometryCase
{
    const char* name;
    std::shared_ptr<D64MStream> (*make)(std::shared_ptr<MStream>);
    size_t      tracks;       // 0 = media default
    bool        error_info;
    uint32_t    expected_size;
    const char* why;
};

void test_format_honours_track_count_and_error_info(void)
{
    const GeometryCase cases[] = {
        { "d64", make_d64,  0, false, 174848, "default = 35 tracks" },
        { "d64", make_d64, 35, false, 174848, "35 tracks explicitly" },
        { "d64", make_d64, 40, false, 196608, "40-track D64" },
        { "d64", make_d64, 42, false, 205312, "42-track D64" },
        { "d64", make_d64, 35, true,  175531, "35 tracks + 683 error bytes" },
        { "d64", make_d64, 40, true,  197376, "40 tracks + 768 error bytes" },
        { "d64", make_d64, 42, true,  206114, "42 tracks + 802 error bytes" },
        { "d71", make_d71,  0, false, 349696, "default = 70 tracks" },
        { "d81", make_d81,  0, false, 819200, "default = 80 tracks" },
        { "d81", make_d81, 81, false, 829440, "81-track D81" },
        { "dnp", make_dnp,  0, false,  65536, "default = 1 track" },
        { "dnp", make_dnp,  4, false, 262144, "DNP created with 4 tracks" },
        { "dnp", make_dnp, 16, false,1048576, "DNP created with 16 tracks" },
    };

    for (const auto& c : cases)
    {
        std::string path = std::string("build_geom_") + c.name + "_" +
                           std::to_string(c.tracks) + (c.error_info ? "e" : "") + ".img";
        remove(path.c_str());
        {
            // Start from an EMPTY container so formatImage() must size it
            // itself rather than inherit a size the test chose. Note
            // FileContainerStream(path, 0) opens an EXISTING file, so the file
            // has to be created first - it just has no bytes in it.
            { FILE* mk = fopen(path.c_str(), "wb"); if (mk) fclose(mk); }
            auto src = std::make_shared<FileContainerStream>(path, 0);
            auto image = c.make(src);
            char msg[160];
            snprintf(msg, sizeof(msg), "%s (%s): formatImage failed", c.name, c.why);
            TEST_ASSERT_TRUE_MESSAGE(image->formatImage("geom", "01", c.tracks, c.error_info), msg);
        }

        FILE* fp = fopen(path.c_str(), "rb");
        TEST_ASSERT_NOT_NULL(fp);
        fseek(fp, 0, SEEK_END);
        long got = ftell(fp);
        fclose(fp);

        char msg[192];
        snprintf(msg, sizeof(msg), "%s (%s): expected %u bytes, got %ld",
                 c.name, c.why, (unsigned)c.expected_size, got);
        if (got != (long)c.expected_size) { remove(path.c_str()); TEST_FAIL_MESSAGE(msg); }
        remove(path.c_str());
    }
}

// Tracks 36-40 of an extended D64 live in the DolphinDOS slot at 18/0 $AC,
// where VICE (vdrive-bam.c, BAM_EXT_BIT_MAP_1541) keeps them. One record
// running on from offset 4 reached the disk name at $90, so the name and id
// bytes were counted as free sectors: a fresh 40-track image reported 1388
// blocks free instead of 749. Checked both on the formatting instance and on a
// fresh open, since the reader settles its geometry from the image size.
void test_extended_d64_bam_lives_at_dolphin_offset(void)
{
    struct Case { size_t tracks; uint16_t free_blocks; };
    const Case cases[] = {
        { 40, 664 + 5 * 17 },   // 749
        { 42, 664 + 7 * 17 },   // 783
    };

    for (const auto& c : cases)
    {
        std::string path = "build_ext_d64_" + std::to_string(c.tracks) + ".d64";
        remove(path.c_str());
        { FILE* mk = fopen(path.c_str(), "wb"); if (mk) fclose(mk); }
        char msg[160];
        {
            auto src = std::make_shared<FileContainerStream>(path, 0);
            auto image = make_d64(src);
            TEST_ASSERT_TRUE(image->formatImage("extended", "01", c.tracks, false));
            snprintf(msg, sizeof(msg), "%u tracks: free after format", (unsigned)c.tracks);
            TEST_ASSERT_EQUAL_UINT16_MESSAGE(c.free_blocks, image->blocksFree(), msg);
        }
        {
            auto src = std::make_shared<FileContainerStream>(path, 0);
            auto image = make_d64(src);
            snprintf(msg, sizeof(msg), "%u tracks: free after reopen", (unsigned)c.tracks);
            TEST_ASSERT_EQUAL_UINT16_MESSAGE(c.free_blocks, image->blocksFree(), msg);
        }

        uint8_t bam[256];
        FILE* fp = fopen(path.c_str(), "rb");
        TEST_ASSERT_NOT_NULL(fp);
        fseek(fp, 357 * 256, SEEK_SET);   // track 18 sector 0
        TEST_ASSERT_EQUAL(256, fread(bam, 1, 256, fp));
        fclose(fp);
        remove(path.c_str());

        // The name survives the BAM write and track 36 starts at $AC.
        TEST_ASSERT_EQUAL_MEMORY("EXTENDED", bam + 0x90, 8);
        const uint8_t track36[4] = { 17, 0xFF, 0xFF, 0x01 };
        TEST_ASSERT_EQUAL_MEMORY(track36, bam + 0xAC, 4);
    }
}

// A CMD native partition's BAM is MSB-first: bit 7 of each byte is the lowest
// sector (D2M-DNP.TXT; VICE vdrive-bam.c flips with `sector ^= 7` for NP only).
// DNP has no c1541 oracle, so these bytes are checked against the CMD layout,
// not against our own reading of them - an engine that is wrong on both sides
// agrees with itself.
// A CMD native partition has 256 sectors per track and up to 255 tracks: the
// format's fill loop counted both in a uint8_t, so it never filled a block
// (256 sectors wrapped to 0) and with 255 tracks never ended (t <= 255) - an
// "N0:name,id,255" hung the drive.
void test_dnp_format_fills_256_sector_tracks_and_ends_at_255_tracks(void)
{
    const FormatFixture* dnp = nullptr;
    for (const auto& f : all_formats())
        if (std::string(f.name) == "dnp") { dnp = &f; break; }
    TEST_ASSERT_NOT_NULL(dnp);
    const char* path = "build_dnp_fill.dnp";
    for (int tracks : {2, 255})
    {
        remove(path);
        { FILE* mk = fopen(path, "wb"); if (mk) fclose(mk); }
        {
            auto src = std::make_shared<FileContainerStream>(path, 0);
            auto image = dnp->make(src);
            TEST_ASSERT_TRUE(image->formatImage("fill", "01", tracks, false));
        }
        FILE* fp = fopen(path, "rb");
        TEST_ASSERT_NOT_NULL(fp);
        fseek(fp, 0, SEEK_END);
        long size = ftell(fp);
        uint8_t b[2] = {0, 0};
        fseek(fp, ((long)(tracks - 1) * 256 + 255) * 256, SEEK_SET);   // last track, sector 255
        fread(b, 1, 2, fp);
        fclose(fp);
        TEST_ASSERT_EQUAL((long)tracks * 256 * 256, size);
        TEST_ASSERT_EQUAL_HEX8(0x4B, b[0]);
        TEST_ASSERT_EQUAL_HEX8(0x01, b[1]);
    }
    remove(path);
}

void test_dnp_bam_is_msb_first(void)
{
    const FormatFixture* dnp = nullptr;
    for (const auto& f : all_formats())
        if (std::string(f.name) == "dnp") { dnp = &f; break; }
    TEST_ASSERT_NOT_NULL_MESSAGE(dnp, "dnp fixture missing from all_formats()");

    const char* path = "build_dnp_msb.dnp";
    const long track1_bam = 2 * 256 + 0x20;          // 1/2 offset $20
    const long track2_bam = track1_bam + 32;
    remove(path);
    { FILE* mk = fopen(path, "wb"); if (mk) fclose(mk); }
    {
        auto src = std::make_shared<FileContainerStream>(path, 0);
        auto image = dnp->make(src);
        TEST_ASSERT_TRUE(image->formatImage("msb", "01", 2, false));
    }

    // 1. Format: sectors 0-34 of track 1 are allocated (system area + 1/34).
    uint8_t t1[8];
    FILE* fp = fopen(path, "r+b");
    TEST_ASSERT_NOT_NULL(fp);
    fseek(fp, track1_bam, SEEK_SET);
    TEST_ASSERT_EQUAL(8, fread(t1, 1, 8, fp));
    const uint8_t want_t1[8] = { 0x00, 0x00, 0x00, 0x00, 0x1F, 0xFF, 0xFF, 0xFF };
    if (memcmp(want_t1, t1, 8) != 0) { fclose(fp); remove(path); }
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want_t1, t1, 8, "track 1 BAM after format");

    // 2. A CMD-written byte: $0F on track 2 byte 0 = sectors 0-3 allocated,
    //    4-7 free. Mark those four sectors and make sure a write spilling onto
    //    track 2 leaves them alone.
    uint8_t mark[256];
    memset(mark, 0xA5, sizeof(mark));
    for (int s = 0; s < 4; s++)
    {
        fseek(fp, 65536L + s * 256, SEEK_SET);
        fwrite(mark, 1, 256, fp);
    }
    uint8_t cmd = 0x0F;
    fseek(fp, track2_bam, SEEK_SET);
    fwrite(&cmd, 1, 1, fp);
    fclose(fp);

    std::vector<uint8_t> big(254 * 240, 0x5A);   // track 1 has 221 free
    if (!open_and_save(*dnp, path, "spill", big)) { remove(path); TEST_FAIL_MESSAGE("save failed"); }

    fp = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(fp);
    for (int s = 0; s < 4; s++)
    {
        uint8_t got[256];
        fseek(fp, 65536L + s * 256, SEEK_SET);
        TEST_ASSERT_EQUAL(256, fread(got, 1, 256, fp));
        char msg[64];
        snprintf(msg, sizeof(msg), "allocated sector 2/%d was overwritten", s);
        if (memcmp(mark, got, 256) != 0) { fclose(fp); remove(path); TEST_FAIL_MESSAGE(msg); }
    }
    uint8_t t2;
    fseek(fp, track2_bam, SEEK_SET);
    TEST_ASSERT_EQUAL(1, fread(&t2, 1, 1, fp));
    fclose(fp);
    remove(path);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, t2 & 0xF0, "sectors 2/0-2/3 no longer allocated");
}

// The N0: argument is parsed from a string the C64 sends, so it has to cope
// with anything. Bad trailing fields must fall back to the defaults rather
// than produce a nonsense image - and must not throw, since ESP-IDF builds
// with -fno-exceptions.
void test_parse_format_spec(void)
{
    struct Case {
        const char* in;
        const char* name;
        const char* id;
        size_t      tracks;
        bool        err;
        const char* why;
    };

    const Case cases[] = {
        { "disk,01",        "disk", "01",  0, false, "plain CBM name,id" },
        { "disk",           "disk", "",    0, false, "no id at all" },
        { "",               "",     "",    0, false, "empty string" },
        { "disk,01,40",     "disk", "01", 40, false, "explicit track count" },
        { "disk,01,40,1",   "disk", "01", 40, true,  "track count + error info" },
        { "disk,01,,1",     "disk", "01",  0, true,  "default geometry + error info" },
        { "disk,01,0",      "disk", "01",  0, false, "zero tracks means default" },
        { "disk,01,256",    "disk", "01",  0, false, "out of range - falls back" },
        { "disk,01,-5",     "disk", "01",  0, false, "negative - falls back" },
        { "disk,01,abc",    "disk", "01",  0, false, "not a number - falls back" },
        { "disk,01,40x",    "disk", "01",  0, false, "trailing junk - falls back" },
        { "disk,01,40,0",   "disk", "01", 40, false, "explicit error_info off" },
        { "disk,01,40,yes", "disk", "01", 40, false, "non-numeric flag - falls back" },
        { "disk,01,40,1,9", "disk", "01", 40, true,  "extra field ignored" },
    };

    for (const auto& c : cases)
    {
        D64FormatSpec got = parseD64FormatSpec(c.in);
        char msg[192];

        snprintf(msg, sizeof(msg), "\"%s\" (%s): name expected \"%s\", got \"%s\"",
                 c.in, c.why, c.name, got.name.c_str());
        TEST_ASSERT_EQUAL_STRING_MESSAGE(c.name, got.name.c_str(), msg);

        snprintf(msg, sizeof(msg), "\"%s\" (%s): id expected \"%s\", got \"%s\"",
                 c.in, c.why, c.id, got.id.c_str());
        TEST_ASSERT_EQUAL_STRING_MESSAGE(c.id, got.id.c_str(), msg);

        snprintf(msg, sizeof(msg), "\"%s\" (%s): tracks expected %u, got %u",
                 c.in, c.why, (unsigned)c.tracks, (unsigned)got.track_count);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)c.tracks, (uint32_t)got.track_count, msg);

        snprintf(msg, sizeof(msg), "\"%s\" (%s): error_info expected %d, got %d",
                 c.in, c.why, (int)c.err, (int)got.error_info);
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)c.err, (int)got.error_info, msg);
    }
}

// ---------------------------------------------------------------------------
// Tier 2 - delete
// ---------------------------------------------------------------------------

// Deleting must give the blocks back AND blank the directory slot. Checking
// only one of those hides the common half-failure: an entry that disappears
// from the listing while its chain stays allocated leaks the disk away a file
// at a time, and c1541 would still call the image valid.
void test_tier2_remove_frees_blocks_and_slot(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2g_") + f.name + "." + f.ext;
    remove(path.c_str());

    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);
        char m[128];
        snprintf(m, sizeof(m), "%s: formatImage failed", f.name);
        TEST_ASSERT_TRUE_MESSAGE(image->formatImage("testdisk", "01"), m);
    }

    uint16_t free_blank = blocks_free_of(f, path);

    // Multi-block on purpose: a single-block file would not prove the whole
    // chain is walked and freed.
    std::vector<uint8_t> payload;
    for (int i = 0; i < 1500; i++)
        payload.push_back((uint8_t)(i & 0xFF));

    char msg[192];
    if (!open_and_save(f, path, "doomed", payload))
    {
        snprintf(msg, sizeof(msg), "%s: save failed", f.name);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    uint16_t free_after_save = blocks_free_of(f, path);
    if (free_after_save >= free_blank)
    {
        snprintf(msg, sizeof(msg), "%s: save consumed no blocks (%u -> %u)",
                 f.name, free_blank, free_after_save);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    if (!open_and_remove(f, path, "doomed"))
    {
        snprintf(msg, sizeof(msg), "%s: removeFile returned false", f.name);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    // 1. every block came back
    uint16_t free_after_remove = blocks_free_of(f, path);
    if (free_after_remove != free_blank)
    {
        snprintf(msg, sizeof(msg), "%s: BAM not fully freed - blank %u, after delete %u",
                 f.name, free_blank, free_after_remove);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    // 2. the directory entry is gone
    if (file_present(f, path, "doomed"))
    {
        snprintf(msg, sizeof(msg), "%s: entry still found after delete", f.name);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    // 3. the image is still structurally sound
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        InvariantResult r = check_invariants(*image);
        if (!r.ok)
        {
            std::string m = std::string(f.name) + " after delete: " + r.message;
            remove(path.c_str());
            TEST_FAIL_MESSAGE(m.c_str());
        }
    }

    // 4. and an independent implementation agrees
    if (f.has_c1541_oracle && c1541_available())
    {
        if (!c1541_validate(path))
        {
            snprintf(msg, sizeof(msg), "%s: c1541 validate rejected the image after delete", f.name);
            remove(path.c_str());
            TEST_FAIL_MESSAGE(msg);
        }
        std::string listing = c1541_dir(path);
        std::string lower;
        for (char c : listing) lower += (char)tolower((unsigned char)c);
        if (lower.find("doomed") != std::string::npos)
        {
            snprintf(msg, sizeof(msg), "%s: c1541 still lists the deleted file", f.name);
            remove(path.c_str());
            TEST_FAIL_MESSAGE(msg);
        }
    }

    remove(path.c_str());
}

// Deleting one file must not disturb its neighbours. Freeing a block that
// belongs to another file is the failure this catches, and it stays invisible
// until that file is read back.
void test_tier2_remove_leaves_neighbours_intact(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2h_") + f.name + "." + f.ext;
    remove(path.c_str());

    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);
        char m[128];
        snprintf(m, sizeof(m), "%s: formatImage failed", f.name);
        TEST_ASSERT_TRUE_MESSAGE(image->formatImage("testdisk", "01"), m);
    }

    std::vector<uint8_t> keep, doomed;
    for (int i = 0; i < 800; i++)  keep.push_back((uint8_t)(0xA0 + (i & 0x0F)));
    for (int i = 0; i < 1200; i++) doomed.push_back((uint8_t)(i & 0xFF));

    char msg[192];
    if (!open_and_save(f, path, "keeper", keep) ||
        !open_and_save(f, path, "doomed", doomed))
    {
        snprintf(msg, sizeof(msg), "%s: setup saves failed", f.name);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    uint16_t free_both = blocks_free_of(f, path);

    if (!open_and_remove(f, path, "doomed"))
    {
        snprintf(msg, sizeof(msg), "%s: removeFile returned false", f.name);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    // The survivor is still there, and still reads back byte for byte.
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        image->mode = std::ios_base::in;   // see file_present()
        if (!image->seekPath("keeper"))
        {
            snprintf(msg, sizeof(msg), "%s: neighbour lost after delete", f.name);
            remove(path.c_str());
            TEST_FAIL_MESSAGE(msg);
        }
        // read() returns at most one block, so loop until it dries up. A
        // single call returned 254 bytes and looked like corruption.
        std::vector<uint8_t> got(keep.size(), 0);
        size_t n = 0;
        while (n < got.size())
        {
            uint32_t got_now = image->read(got.data() + n, (uint32_t)(got.size() - n));
            if (got_now == 0) break;
            n += got_now;
        }
        if (n != keep.size() || got != keep)
        {
            snprintf(msg, sizeof(msg), "%s: neighbour corrupted (%u of %u bytes)",
                     f.name, (unsigned)n, (unsigned)keep.size());
            remove(path.c_str());
            TEST_FAIL_MESSAGE(msg);
        }
    }

    // Only the deleted file's blocks came back, not the survivor's.
    uint16_t free_after = blocks_free_of(f, path);
    if (free_after <= free_both)
    {
        snprintf(msg, sizeof(msg), "%s: delete freed nothing (%u -> %u)",
                 f.name, free_both, free_after);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        InvariantResult r = check_invariants(*image);
        if (!r.ok)
        {
            std::string m = std::string(f.name) + " after delete: " + r.message;
            remove(path.c_str());
            TEST_FAIL_MESSAGE(m.c_str());
        }
    }

    remove(path.c_str());
}

// Deleting something that is not there must fail and change nothing. A
// removeFile() that returned true here would let rm report success for a typo;
// one that scratched whatever the last seek happened to land on would silently
// destroy an unrelated file.
void test_tier2_remove_missing_file_is_a_noop(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2i_") + f.name + "." + f.ext;
    remove(path.c_str());

    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);
        char m[128];
        snprintf(m, sizeof(m), "%s: formatImage failed", f.name);
        TEST_ASSERT_TRUE_MESSAGE(image->formatImage("testdisk", "01"), m);
    }

    std::vector<uint8_t> payload;
    for (int i = 0; i < 600; i++)
        payload.push_back((uint8_t)(i & 0xFF));

    char msg[192];
    if (!open_and_save(f, path, "keeper", payload))
    {
        snprintf(msg, sizeof(msg), "%s: setup save failed", f.name);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    uint16_t before = blocks_free_of(f, path);

    if (open_and_remove(f, path, "nosuchfile"))
    {
        snprintf(msg, sizeof(msg), "%s: removeFile claimed to delete a missing file", f.name);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    uint16_t after = blocks_free_of(f, path);
    if (after != before)
    {
        snprintf(msg, sizeof(msg), "%s: failed delete changed the BAM (%u -> %u)",
                 f.name, before, after);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    if (!file_present(f, path, "keeper"))
    {
        snprintf(msg, sizeof(msg), "%s: failed delete removed the wrong file", f.name);
        remove(path.c_str());
        TEST_FAIL_MESSAGE(msg);
    }

    remove(path.c_str());
}

// Opens an existing image and recovers a scratched file.
static bool open_and_unremove(const FormatFixture& f,
                              const std::string& path,
                              const std::string& name)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = f.make(src);
    image->mode = std::ios_base::in | std::ios_base::out;
    return image->unremoveFile(name);
}

// Reads a file back in full. read() returns at most one block, so it loops.
// mode must be set: on a directly constructed stream it is uninitialised, and
// an out bit would send seekPath() down the write path (see file_present).
static bool read_file_equals(const FormatFixture& f,
                             const std::string& path,
                             const std::string& name,
                             const std::vector<uint8_t>& expect)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = f.make(src);
    image->mode = std::ios_base::in;
    if (!image->seekPath(name))
        return false;

    std::vector<uint8_t> got(expect.size(), 0);
    size_t n = 0;
    while (n < got.size())
    {
        uint32_t got_now = image->read(got.data() + n, (uint32_t)(got.size() - n));
        if (got_now == 0) break;
        n += got_now;
    }
    return n == expect.size() && got == expect;
}

// A scratch leaves everything but the type byte, so an untouched disk can give
// the file back intact - contents included, not just a directory entry.
void test_tier2_unremove_recovers_a_scratched_file(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2j_") + f.name + "." + f.ext;
    remove(path.c_str());

    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);
        char m[128];
        snprintf(m, sizeof(m), "%s: formatImage failed", f.name);
        TEST_ASSERT_TRUE_MESSAGE(image->formatImage("testdisk", "01"), m);
    }

    std::vector<uint8_t> payload;
    for (int i = 0; i < 1500; i++)
        payload.push_back((uint8_t)((i * 7) & 0xFF));

    char msg[192];
    if (!open_and_save(f, path, "phoenix", payload))
    {
        snprintf(msg, sizeof(msg), "%s: save failed", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    uint16_t free_with_file = blocks_free_of(f, path);

    if (!open_and_remove(f, path, "phoenix"))
    {
        snprintf(msg, sizeof(msg), "%s: removeFile returned false", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    if (!open_and_unremove(f, path, "phoenix"))
    {
        snprintf(msg, sizeof(msg), "%s: unremoveFile returned false", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    // The blocks are allocated again...
    uint16_t free_after = blocks_free_of(f, path);
    if (free_after != free_with_file)
    {
        snprintf(msg, sizeof(msg), "%s: BAM not restored - had %u, recovered %u",
                 f.name, free_with_file, free_after);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    // ...and the file reads back byte for byte, which is the whole point: a
    // recovered directory entry pointing at a broken chain would be worse
    // than leaving it deleted.
    if (!read_file_equals(f, path, "phoenix", payload))
    {
        snprintf(msg, sizeof(msg), "%s: recovered file does not match", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        InvariantResult r = check_invariants(*image);
        if (!r.ok)
        {
            std::string m = std::string(f.name) + " after unremove: " + r.message;
            remove(path.c_str()); TEST_FAIL_MESSAGE(m.c_str());
        }
    }

    if (f.has_c1541_oracle && c1541_available())
    {
        if (!c1541_validate(path))
        {
            snprintf(msg, sizeof(msg), "%s: c1541 rejected the image after unremove", f.name);
            remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
        }
    }

    remove(path.c_str());
}

// Once the blocks have been handed to another file the data is gone, and
// saying so is the only safe answer. Recovering anyway would cross-link two
// files onto the same blocks - silent corruption that outlives the mistake.
void test_tier2_unremove_refuses_when_blocks_reused(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2k_") + f.name + "." + f.ext;
    remove(path.c_str());

    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);
        char m[128];
        snprintf(m, sizeof(m), "%s: formatImage failed", f.name);
        TEST_ASSERT_TRUE_MESSAGE(image->formatImage("testdisk", "01"), m);
    }

    std::vector<uint8_t> first, second;
    for (int i = 0; i < 1500; i++) first.push_back((uint8_t)(i & 0xFF));
    for (int i = 0; i < 1500; i++) second.push_back((uint8_t)(0x5A));

    char msg[192];
    if (!open_and_save(f, path, "doomed", first))
    {
        snprintf(msg, sizeof(msg), "%s: setup save failed", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }
    if (!open_and_remove(f, path, "doomed"))
    {
        snprintf(msg, sizeof(msg), "%s: removeFile returned false", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    // A new file of the same size lands on the blocks just freed.
    if (!open_and_save(f, path, "usurper", second))
    {
        snprintf(msg, sizeof(msg), "%s: second save failed", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    uint16_t before = blocks_free_of(f, path);

    if (open_and_unremove(f, path, "doomed"))
    {
        snprintf(msg, sizeof(msg), "%s: unremoveFile recovered over a live file", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    // The refusal must be total: no blocks taken, and the new file untouched.
    uint16_t after = blocks_free_of(f, path);
    if (after != before)
    {
        snprintf(msg, sizeof(msg), "%s: refused unremove still changed the BAM (%u -> %u)",
                 f.name, before, after);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    if (!read_file_equals(f, path, "usurper", second))
    {
        snprintf(msg, sizeof(msg), "%s: refused unremove damaged the newer file", f.name);
        remove(path.c_str()); TEST_FAIL_MESSAGE(msg);
    }

    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        InvariantResult r = check_invariants(*image);
        if (!r.ok)
        {
            std::string m = std::string(f.name) + " after refused unremove: " + r.message;
            remove(path.c_str()); TEST_FAIL_MESSAGE(m.c_str());
        }
    }

    remove(path.c_str());
}

/********************************************************
 * D9090 / D9060 (VICE c1541 as the oracle)
 ********************************************************/

// The D90 BAM is a chain of blocks, one 5-byte entry per 32-sector group, so
// it is NOT in all_formats(): our engine cannot format one (formatImage()
// refuses), and these tests start from an image c1541 formatted.
struct D90Case { const char* name; const char* path; uint32_t size; };
static const D90Case kD90Cases[] = {
    { "d9090", "build_d90_9090.d90", 7520256 },   // 153 tracks x 6 heads x 32
    { "d9060", "build_d90_9060.d90", 5013504 },   // 153 tracks x 4 heads x 32
};

// c1541 formats a D90 by attaching an image of the right size, which picks
// the head count; "-format ... d90" alone always makes a D9090.
static void d90_fresh(const D90Case& c)
{
    remove(c.path);
    FILE* fp = fopen(c.path, "wb");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(0, fseek(fp, (long)c.size - 1, SEEK_SET));
    fputc(0, fp);
    fclose(fp);
    int rc = 0;
    std::string out = c1541_run("-attach " + c1541_quote(c.path) + " -format " + c1541_quote("t,01"), &rc);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, out.c_str());
}

static std::shared_ptr<D90MStream> d90_open(const D90Case& c)
{
    return std::make_shared<D90MStream>(std::make_shared<FileContainerStream>(c.path));
}

// "29161 blocks free." in c1541's listing.
static long d90_c1541_free(const D90Case& c)
{
    std::string dir = c1541_dir(c.path);
    size_t at = dir.find("blocks free");
    if (at == std::string::npos) return -1;
    size_t start = dir.rfind('\n', at);
    return strtol(dir.c_str() + (start == std::string::npos ? 0 : start + 1), nullptr, 10);
}

void test_d90_blocks_free_matches_c1541(void)
{
    if (!c1541_available()) TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");
    for (const D90Case& c : kD90Cases)
    {
        d90_fresh(c);
        long expect = d90_c1541_free(c);
        TEST_ASSERT_TRUE_MESSAGE(expect > 0, c.name);
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)expect, (int)d90_open(c)->blocksFree(), c.name);
    }
}

// A file long enough to cross BAM groups and tracks: c1541 lists it, reads it
// back byte for byte, agrees on the free count, and its validate - which
// rebuilds the BAM from the chains - leaves the image byte-identical, i.e. our
// BAM is exactly the one c1541 would have written.
void test_d90_save_is_valid_for_c1541(void)
{
    if (!c1541_available()) TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");
    for (const D90Case& c : kD90Cases)
    {
        d90_fresh(c);
        long before = d90_c1541_free(c);
        std::vector<uint8_t> data(300 * 254);
        for (size_t i = 0; i < data.size(); i++) data[i] = (uint8_t)(i * 7 + i / 254);
        {
            auto img = d90_open(c);
            TEST_ASSERT_TRUE_MESSAGE(save_file(*img, "big", data), c.name);
        }
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)(before - 300), (int)d90_c1541_free(c), c.name);
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)(before - 300), (int)d90_open(c)->blocksFree(), c.name);
        std::string out = std::string(c.path) + ".out";
        size_t n = 0;
        TEST_ASSERT_TRUE_MESSAGE(c1541_read(c.path, "big", out, &n), c.name);
        std::string got;
        TEST_ASSERT_TRUE(c1541_read_raw_file(out, got));
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(data.size(), got.size(), c.name);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(data.data(), got.data(), data.size(), c.name);
        TEST_ASSERT_TRUE_MESSAGE(c1541_validate(c.path), c.name);
    }
}

void test_d90_remove_returns_every_block(void)
{
    if (!c1541_available()) TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");
    for (const D90Case& c : kD90Cases)
    {
        d90_fresh(c);
        long before = d90_c1541_free(c);
        std::vector<uint8_t> data(40 * 254, 0x5A);
        {
            auto img = d90_open(c);
            TEST_ASSERT_TRUE_MESSAGE(save_file(*img, "tmp", data), c.name);
        }
        {
            auto img = d90_open(c);
            img->mode = std::ios_base::in | std::ios_base::out;
            TEST_ASSERT_TRUE_MESSAGE(img->removeFile("tmp"), c.name);
        }
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)before, (int)d90_c1541_free(c), c.name);
        TEST_ASSERT_TRUE_MESSAGE(c1541_validate(c.path), c.name);
    }
}

// A new image has no size, so the extension picks the drive: .d60 a D9060,
// .d90/.d96 a D9090. Our format of an empty file must be byte-identical to
// c1541's format of a pre-sized one with the same name and id.
static void d90_format_ours(const char* path)
{
    remove(path);
    FILE* fp = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(fp);
    fclose(fp);
    auto img = std::make_shared<D90MStream>(std::make_shared<FileContainerStream>(path));
    img->mode = std::ios_base::in | std::ios_base::out;
    TEST_ASSERT_TRUE_MESSAGE(img->formatImage("t", "01"), path);
}

static void d90_assert_same(const char* ours, const char* theirs)
{
    std::string a, b;
    TEST_ASSERT_TRUE(c1541_read_raw_file(ours, a));
    TEST_ASSERT_TRUE(c1541_read_raw_file(theirs, b));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(b.size(), a.size(), ours);
    size_t i = 0;
    while (i < a.size() && a[i] == b[i]) i++;
    char msg[96];
    snprintf(msg, sizeof(msg), "%s first differs at 0x%zx (block %zu byte %zu)", ours, i, i / 256, i % 256);
    TEST_ASSERT_TRUE_MESSAGE(i == a.size(), msg);
}

void test_d90_format_new_matches_c1541(void)
{
    if (!c1541_available()) TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");
    const char* ours[] = { "build_d90_new.d90", "build_d90_new.d60", "build_d90_new.d96" };
    const D90Case* theirs[] = { &kD90Cases[0], &kD90Cases[1], &kD90Cases[0] };
    for (int i = 0; i < 3; i++)
    {
        d90_format_ours(ours[i]);
        d90_fresh(*theirs[i]);
        d90_assert_same(ours[i], theirs[i]->path);
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)d90_c1541_free(*theirs[i]),
            (int)std::make_shared<D90MStream>(std::make_shared<FileContainerStream>(ours[i]))->blocksFree(), ours[i]);
        TEST_ASSERT_TRUE_MESSAGE(c1541_validate(ours[i]), ours[i]);
        remove(ours[i]);
    }
}

// Reformatting an existing image keeps its drive: a D9060 stays a D9060 even
// under a .d90 name (both cases are named .d90), and whatever was on it is gone.
void test_d90_reformat_keeps_geometry_and_clears(void)
{
    if (!c1541_available()) TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");
    for (const D90Case& c : kD90Cases)
    {
        d90_fresh(c);
        std::vector<uint8_t> data(50 * 254, 0x5A);
        {
            auto img = d90_open(c);
            TEST_ASSERT_TRUE_MESSAGE(save_file(*img, "old", data), c.name);
        }
        // As D64MFile::format() does: the image is opened truncated, and the
        // size it had is handed over separately.
        FILE* fp = fopen(c.path, "wb");
        TEST_ASSERT_NOT_NULL(fp);
        fclose(fp);
        {
            auto img = d90_open(c);
            img->mode = std::ios_base::in | std::ios_base::out;
            img->prior_size = c.size;
            TEST_ASSERT_TRUE_MESSAGE(img->formatImage("t", "01"), c.name);
        }
        std::string ours = std::string(c.path) + ".ours";
        rename(c.path, ours.c_str());
        d90_fresh(c);
        d90_assert_same(ours.c_str(), c.path);
        remove(ours.c_str());
    }
}

void test_tier3_randomized_stress(void)
{
    // Fixed seeds keep failures reproducible. When a seed finds a bug, keep it
    // in this list permanently - it becomes a regression case for free.
    const unsigned seeds[] = { 1, 42, 1337 };
    const FormatFixture& f = current_format();
    for (unsigned s : seeds)
        run_random_session(f, s);
}


// ---------------------------------------------------------------------------
// V (validate): D64MStream::validate() rebuilds the BAM from the directory
// ---------------------------------------------------------------------------

static bool write_raw_file(const std::string& path, const std::string& data)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    return ok;
}

static uint8_t open_and_validate(const FormatFixture& f, const std::string& path)
{
    auto src = std::make_shared<FileContainerStream>(path);
    auto image = f.make(src);
    image->mode = std::ios_base::in | std::ios_base::out;
    return image->validate();
}

// Offset of a directory entry's type byte, found by its name in the raw image
// (the name sits 3 bytes after the type, $A0-padded). -1 if not there.
static long dir_entry_type_offset(const std::string& raw, const std::string& petscii_name)
{
    std::string needle = petscii_name + std::string(16 - petscii_name.size(), '\xA0');
    size_t at = raw.find(needle);
    return at == std::string::npos || at < 3 ? -1 : (long) at - 3;
}

// A formatted image holding a 1500-byte "alpha" and a 300-byte "beta".
static bool make_two_file_image(const FormatFixture& f, const std::string& path)
{
    remove(path.c_str());
    {
        auto src = std::make_shared<FileContainerStream>(path, f.size);
        auto image = f.make(src);
        if (!image->formatImage("testdisk", "01")) return false;
    }
    std::vector<uint8_t> a, b;
    for (int i = 0; i < 1500; i++) a.push_back((uint8_t) (i * 7));
    for (int i = 0; i < 300; i++) b.push_back((uint8_t) (i * 3));
    return open_and_save(f, path, "alpha", a) && open_and_save(f, path, "beta", b);
}

// A damaged file whose last block links back to its first must still end,
// whatever block count its directory entry gives.
void test_looped_block_chain_ends(void)
{
    const char* path = "build_looped_chain.d64";
    const FormatFixture& f = all_formats()[0]; // d64
    TEST_ASSERT_TRUE(make_two_file_image(f, path));

    std::string raw;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, raw));
    long at = dir_entry_type_offset(raw, "BETA"); // 2 blocks
    TEST_ASSERT_TRUE(at >= 0);

    uint8_t first_t = raw[at + 1], first_s = raw[at + 2];
    auto off = [](uint8_t t, uint8_t s) { return ((t - 1) * 21 + s) * 256; }; // tracks 1 to 17
    TEST_ASSERT_TRUE(first_t <= 17);
    int first = off(first_t, first_s);
    int last = off(raw[first], raw[first + 1]);
    raw[last] = (char) first_t;
    raw[last + 1] = (char) first_s;

    for (int blocks : { 0, 1, 2, 9 })
    {
        raw[at + 28] = (char) blocks;
        TEST_ASSERT_TRUE(write_raw_file(path, raw));

        auto image = f.make(std::make_shared<FileContainerStream>(path));
        image->mode = std::ios_base::in;
        TEST_ASSERT_TRUE(image->seekPath("beta"));

        uint8_t buf[256];
        int reads = 0;
        while (reads < 1000 && image->read(buf, sizeof(buf)) > 0)
            reads++;
        TEST_ASSERT_TRUE_MESSAGE(reads < 1000, "a looped chain never ended");
    }
    remove(path);
}

// A file whose last block is full must end there, not go on with the sector
// that happens to follow it on the disk.
void test_file_with_a_full_last_block_ends(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_full_block_") + f.name + "." + f.ext;
    TEST_ASSERT_TRUE_MESSAGE(make_two_file_image(f, path), f.name);
    std::vector<uint8_t> data(2 * 254, 0x55);
    TEST_ASSERT_TRUE_MESSAGE(open_and_save(f, path, "full", data), f.name);

    auto image = f.make(std::make_shared<FileContainerStream>(path));
    image->mode = std::ios_base::in;
    TEST_ASSERT_TRUE_MESSAGE(image->seekPath("full"), f.name);

    uint8_t buf[256];
    uint32_t got = 0, n;
    while (got < 10000 && (n = image->read(buf, sizeof(buf))) > 0)
        got += n;
    remove(path.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(data.size(), got, f.name);
}

// On a consistent image validate changes nothing at all - every byte the same.
// The rebuild clears the BAM and reallocates what the directory reaches, so a
// single block it forgets, or one it reserves that format did not, shows here.
void test_tier2_validate_leaves_a_clean_image_unchanged(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2v1_") + f.name + "." + f.ext;
    char msg[192];
    snprintf(msg, sizeof(msg), "%s: could not build the image", f.name);
    TEST_ASSERT_TRUE_MESSAGE(make_two_file_image(f, path), msg);

    std::string before, after;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, before));
    uint8_t st = open_and_validate(f, path);
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, after));
    remove(path.c_str());

    snprintf(msg, sizeof(msg), "%s: validate answered %u", f.name, st);
    TEST_ASSERT_EQUAL_MESSAGE(0, st, msg);
    snprintf(msg, sizeof(msg), "%s: validate changed a consistent image", f.name);
    TEST_ASSERT_TRUE_MESSAGE(before == after, msg);
}

// A BAM that leaks one of alpha's blocks and claims a block nothing uses is
// put back exactly as it was - and c1541's own validate of the same broken
// image agrees byte for byte.
void test_tier2_validate_rebuilds_a_damaged_bam(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2v2_") + f.name + "." + f.ext;
    char msg[192];
    snprintf(msg, sizeof(msg), "%s: could not build the image", f.name);
    TEST_ASSERT_TRUE_MESSAGE(make_two_file_image(f, path), msg);

    std::string clean;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, clean));

    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = f.make(src);
        image->mode = std::ios_base::in;
        TEST_ASSERT_TRUE(image->seekPath("alpha"));
        uint8_t t = image->entry.start_track, s = image->entry.start_sector;
        image->mode = std::ios_base::in | std::ios_base::out;
        MStream& bam = *image;                                       // the public interface
        TEST_ASSERT_TRUE(bam.setBlockAllocation(t, s, false));       // leak
        uint8_t ft, fs;
        TEST_ASSERT_TRUE(bam.suggestFreeBlock(0, 0, &ft, &fs));
        if (ft == t && fs == s)                                      // not the one just leaked
            TEST_ASSERT_TRUE(bam.suggestFreeBlock(t, (uint8_t) (s + 1), &ft, &fs));
        TEST_ASSERT_TRUE(bam.setBlockAllocation(ft, fs, true));      // stray claim
    }

    std::string damaged;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, damaged));
    snprintf(msg, sizeof(msg), "%s: the damage did not reach the image", f.name);
    TEST_ASSERT_TRUE_MESSAGE(damaged != clean, msg);

    uint8_t st = open_and_validate(f, path);
    std::string ours;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, ours));

    if (f.has_c1541_oracle && c1541_available())
    {
        // c1541 picks the image type from the EXTENSION: a copy named
        // "x.d81.c1541" attaches as a DHD, fails to read the BAM and changes
        // nothing - which reads as a disagreement about the BAM.
        std::string theirs_path = std::string("build_t2v2c_") + f.name + "." + f.ext;
        TEST_ASSERT_TRUE(write_raw_file(theirs_path, damaged));
        std::string c1541_out = c1541_run("-attach " + c1541_quote(theirs_path) + " -validate");
        snprintf(msg, sizeof(msg), "%s: c1541 could not validate the damaged image", f.name);
        TEST_ASSERT_TRUE_MESSAGE(c1541_out.find("Error") == std::string::npos &&
                                 c1541_out.find("ERR =") == std::string::npos, msg);
        std::string theirs;
        TEST_ASSERT_TRUE(c1541_read_raw_file(theirs_path, theirs));
        remove(theirs_path.c_str());
        if (ours != theirs)
        {
            size_t i = 0;
            while (i < ours.size() && i < theirs.size() && ours[i] == theirs[i]) i++;
            unsigned o = i < ours.size() ? (uint8_t) ours[i] : 0, t = i < theirs.size() ? (uint8_t) theirs[i] : 0;
            unsigned c = i < clean.size() ? (uint8_t) clean[i] : 0;
            snprintf(msg, sizeof(msg), "%s: our validate and c1541's disagree at offset %zu (block %zu +%zu): ours %02X c1541 %02X before %02X",
                     f.name, i, i / 256, i % 256, o, t, c);
            remove(path.c_str());
            TEST_FAIL_MESSAGE(msg);
        }
    }
    remove(path.c_str());

    snprintf(msg, sizeof(msg), "%s: validate answered %u", f.name, st);
    TEST_ASSERT_EQUAL_MESSAGE(0, st, msg);
    snprintf(msg, sizeof(msg), "%s: the BAM was not rebuilt to what it was", f.name);
    TEST_ASSERT_TRUE_MESSAGE(ours == clean, msg);
}

// An unclosed file (type without bit 7) is scratched and its blocks freed.
void test_tier2_validate_scratches_an_unclosed_file(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2v3_") + f.name + "." + f.ext;
    char msg[192];
    snprintf(msg, sizeof(msg), "%s: could not build the image", f.name);
    TEST_ASSERT_TRUE_MESSAGE(make_two_file_image(f, path), msg);

    uint16_t free_with_both = blocks_free_of(f, path);

    std::string raw;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, raw));
    long at = dir_entry_type_offset(raw, "ALPHA");
    TEST_ASSERT_TRUE(at >= 0);
    uint16_t alpha_blocks = (uint8_t) raw[at + 28] | ((uint8_t) raw[at + 29] << 8);
    raw[at] = (char) ((uint8_t) raw[at] & 0x7F);      // "*PRG": never closed
    TEST_ASSERT_TRUE(write_raw_file(path, raw));

    uint8_t st = open_and_validate(f, path);
    bool alpha = file_present(f, path, "alpha");
    bool beta = file_present(f, path, "beta");
    uint16_t free_after = blocks_free_of(f, path);
    remove(path.c_str());

    snprintf(msg, sizeof(msg), "%s: validate answered %u", f.name, st);
    TEST_ASSERT_EQUAL_MESSAGE(0, st, msg);
    snprintf(msg, sizeof(msg), "%s: the unclosed file survived", f.name);
    TEST_ASSERT_FALSE_MESSAGE(alpha, msg);
    snprintf(msg, sizeof(msg), "%s: the closed file was lost", f.name);
    TEST_ASSERT_TRUE_MESSAGE(beta, msg);
    snprintf(msg, sizeof(msg), "%s: free %u, expected %u", f.name, free_after, free_with_both + alpha_blocks);
    TEST_ASSERT_EQUAL_MESSAGE(free_with_both + alpha_blocks, free_after, msg);
}

// Two files sharing a block cannot be validated: 65 NO BLOCK, and the image is
// exactly as it was - the BAM a half-finished rebuild left behind is put back.
void test_tier2_validate_refuses_a_cross_link(void)
{
    const FormatFixture& f = current_format();
    std::string path = std::string("build_t2v4_") + f.name + "." + f.ext;
    char msg[192];
    snprintf(msg, sizeof(msg), "%s: could not build the image", f.name);
    TEST_ASSERT_TRUE_MESSAGE(make_two_file_image(f, path), msg);

    std::string raw;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, raw));
    long a = dir_entry_type_offset(raw, "ALPHA"), b = dir_entry_type_offset(raw, "BETA");
    TEST_ASSERT_TRUE(a >= 0 && b >= 0);
    raw[b + 1] = raw[a + 1];                          // beta starts on alpha's first block
    raw[b + 2] = raw[a + 2];
    TEST_ASSERT_TRUE(write_raw_file(path, raw));

    uint8_t st = open_and_validate(f, path);
    std::string after;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, after));
    remove(path.c_str());

    snprintf(msg, sizeof(msg), "%s: validate answered %u, expected 65", f.name, st);
    TEST_ASSERT_EQUAL_MESSAGE(65, st, msg);
    snprintf(msg, sizeof(msg), "%s: a failed validate changed the image", f.name);
    TEST_ASSERT_TRUE_MESSAGE(after == raw, msg);
}


// ---------------------------------------------------------------------------
// 1581 CBM sub-partitions: a file saved inside one uses the partition's own BAM
// ---------------------------------------------------------------------------

// A D81 holding a 400-block CBM partition on tracks 50-59, laid out as VICE's
// "/0:name,<t><s><lo><hi>,C" plus "N" leaves it: the root entry and the root
// BAM claim the whole range; the partition has a header at 50/0, its own two
// BAM sectors (only tracks 50-59 present, 50/0-50/3 in use) and a directory at
// 50/3. Verified against a VICE-made image on hardware, 2026-11-27.
static void make_d81_with_partition(const std::string& path)
{
    remove(path.c_str());
    {
        auto src = std::make_shared<FileContainerStream>(path, 819200);
        auto image = make_d81(src);
        TEST_ASSERT_TRUE(image->formatImage("parttest", "pt"));
    }
    std::string d;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, d));
    auto off = [](int t, int s) { return ((t - 1) * 40 + s) * 256; };
    auto bamrec = [&](int base_track, int t) {
        return off(base_track, t <= 40 ? 1 : 2) + 0x10 + ((t - 1) % 40) * 6;
    };

    // root: claim tracks 50-59 and add the CBM entry in the first directory slot
    for (int t = 50; t <= 59; t++)
    {
        int r = bamrec(40, t);
        d[r] = 0;
        for (int i = 1; i < 6; i++) d[r + i] = 0;
    }
    int e = off(40, 3);
    d[e + 2] = (char) 0x85;
    d[e + 3] = 50; d[e + 4] = 0;
    std::string name = "PART";
    for (int i = 0; i < 16; i++) d[e + 5 + i] = i < (int) name.size() ? name[i] : (char) 0xA0;
    d[e + 30] = (char) (400 & 0xFF); d[e + 31] = (char) (400 >> 8);

    // partition header: a copy of the root's, linking to its own directory
    int h = off(50, 0);
    for (int i = 0; i < 256; i++) d[h + i] = d[off(40, 0) + i];
    d[h] = 50; d[h + 1] = 3;
    std::string sub = "SUB";
    for (int i = 0; i < 16; i++) d[h + 4 + i] = i < (int) sub.size() ? sub[i] : (char) 0xA0;

    // partition BAM: the root's BAM sectors, re-linked, with only tracks
    // 50-59 present and 50/0-50/3 allocated
    for (int bs = 1; bs <= 2; bs++)
        for (int i = 0; i < 256; i++) d[off(50, bs) + i] = d[off(40, bs) + i];
    d[off(50, 1)] = 50; d[off(50, 1) + 1] = 2;
    d[off(50, 2)] = 0;  d[off(50, 2) + 1] = (char) 0xFF;
    for (int t = 1; t <= 80; t++)
    {
        int r = bamrec(50, t);
        bool in = t >= 50 && t <= 59;
        d[r] = in ? 40 : 0;
        for (int i = 1; i < 6; i++) d[r + i] = in ? (char) 0xFF : 0;
    }
    d[bamrec(50, 50)] = 36;
    d[bamrec(50, 50) + 1] = (char) 0xF0;          // 50/0-50/3

    // partition directory: empty, end of chain
    int pd = off(50, 3);
    for (int i = 0; i < 256; i++) d[pd + i] = 0;
    d[pd + 1] = (char) 0xFF;

    TEST_ASSERT_TRUE(write_raw_file(path, d));
}

void test_d81_partition_save_uses_its_own_bam(void)
{
    std::string path = "build_part.d81";
    make_d81_with_partition(path);
    std::string before;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, before));

    std::vector<uint8_t> payload(600, 0x5A);   // three blocks
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = make_d81(src);
        TEST_ASSERT_EQUAL_MESSAGE(0, save_file_status(*image, "part/insub", payload),
                                  "save into the partition failed");
    }

    std::string after;
    TEST_ASSERT_TRUE(c1541_read_raw_file(path, after));
    auto off = [](int t, int s) { return ((t - 1) * 40 + s) * 256; };

    // the entry is in the partition's directory and its blocks inside the
    // partition's tracks
    int pd = off(50, 3);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x82, (uint8_t) after[pd + 2], "no entry in the partition directory");
    uint8_t t = after[pd + 3], s = after[pd + 4];
    int n = 0;
    while (t != 0 && n < 10)
    {
        char m[96];
        snprintf(m, sizeof(m), "block %d at %u/%u is outside the partition", n, t, s);
        TEST_ASSERT_TRUE_MESSAGE(t >= 51 && t <= 59, m);
        int o = off(t, s);
        t = after[o]; s = after[o + 1];
        n++;
    }
    TEST_ASSERT_EQUAL(3, n);

    // the ROOT's directory and BAM sectors are exactly as they were
    for (int sec = 0; sec <= 3; sec++)
        TEST_ASSERT_TRUE_MESSAGE(before.compare(off(40, sec), 256, after, off(40, sec), 256) == 0,
                                 "a root header/BAM/directory sector changed");

    // and the partition reports its own name and free count
    {
        auto src = std::make_shared<FileContainerStream>(path);
        auto image = make_d81(src);
        image->mode = std::ios_base::in;
        TEST_ASSERT_TRUE(image->seekDirectory("part"));
        TEST_ASSERT_EQUAL_STRING_LEN("SUB", image->header.name, 3);
        TEST_ASSERT_EQUAL(400 - 40 - 3, image->blocksFree());
    }
    remove(path.c_str());
}

void process()
{
    UNITY_BEGIN();
    RUN_TEST(test_file_container_stream_roundtrip);
    RUN_TEST(test_engine_constructs_with_expected_geometry);
    RUN_TEST(test_sector_past_the_end_of_a_track_is_refused);
    RUN_TEST(test_looped_block_chain_ends);
    RUN_TEST(test_default_image_sizes);
    RUN_TEST(test_format_image_creates_sized_image);
    RUN_TEST(test_c1541_validates_our_formatted_image);
    RUN_TEST(test_c1541_validates_a_c1541_formatted_image);
    RUN_TEST(test_c1541_validate_detects_bam_chain_corruption);
    RUN_TEST(test_c1541_read_detects_truncated_read);
    RUN_TEST(test_c1541_validate_detects_cbm_error_channel_report);
    RUN_TEST(test_invariants_pass_on_clean_c1541_image_with_two_files);
    RUN_TEST(test_invariants_pass_on_blank_image);
    RUN_TEST(test_dnp_grows_beyond_its_initial_track);
    RUN_TEST(test_dnp_does_not_grow_by_default);
    RUN_TEST(test_dnp_subdirectory_has_its_own_header);
    RUN_TEST(test_dnp_nested_subdirectory_has_its_own_header);
    RUN_TEST(test_dnp_root_header_after_leaving_subdirectory);
    RUN_TEST(test_dnp_unreadable_subdirectory_header_keeps_listing);
    RUN_TEST(test_dnp_md_creates_native_directory);
    RUN_TEST(test_dnp_md_nested_and_save_inside);
    RUN_TEST(test_dnp_md_existing_name_is_63);
    RUN_TEST(test_dnp_rename_directory);
    RUN_TEST(test_dnp_md_failed_write_leaves_no_entry);
    RUN_TEST(test_dnp_format_is_native_dos_type);
    RUN_TEST(test_dnp_rename_directory_renames_its_header);
    RUN_TEST(test_dnp_directory_block_count_grows_with_its_chain);
    RUN_TEST(test_dnp_root_header_follows_a_header_rename);
    RUN_TEST(test_format_writes_the_dos_type_c1541_writes);
    RUN_TEST(test_md_refused_without_subdirectories);
    RUN_TEST(test_dnp_rd_removes_empty_directory);
    RUN_TEST(test_dnp_rd_refuses_non_empty_and_missing);
    RUN_TEST(test_format_honours_track_count_and_error_info);
    RUN_TEST(test_extended_d64_bam_lives_at_dolphin_offset);
    RUN_TEST(test_dnp_format_fills_256_sector_tracks_and_ends_at_255_tracks);
    RUN_TEST(test_dnp_bam_is_msb_first);
    RUN_TEST(test_parse_format_spec);
    RUN_TEST(test_d90_blocks_free_matches_c1541);
    RUN_TEST(test_d90_save_is_valid_for_c1541);
    RUN_TEST(test_d90_remove_returns_every_block);
    RUN_TEST(test_d90_format_new_matches_c1541);
    RUN_TEST(test_d90_reformat_keeps_geometry_and_clears);
    RUN_TEST(test_d81_partition_save_uses_its_own_bam);
    // Once per format, so no format can be hidden behind another's failure.
    for (g_format_index = 0; g_format_index < all_formats().size(); g_format_index++)
    {
        RUN_TEST(test_tier0_format_all_media);
        RUN_TEST(test_tier0_declared_size_matches_geometry);
        RUN_TEST(test_tier1_single_file_write);
        RUN_TEST(test_tier2_multiblock_crossing_tracks);
        RUN_TEST(test_tier2_write_entry_changes_only_that_entry);
        RUN_TEST(test_tier2_disk_full_rolls_back);
        RUN_TEST(test_tier2_directory_extension);
        RUN_TEST(test_tier2_overwrite_reuses_slot);
        RUN_TEST(test_tier2_directory_full_reports_disk_full);
        RUN_TEST(test_tier2_bam_record_boundary);
        RUN_TEST(test_tier2_remove_frees_blocks_and_slot);
        RUN_TEST(test_tier2_remove_leaves_neighbours_intact);
        RUN_TEST(test_tier2_remove_missing_file_is_a_noop);
        RUN_TEST(test_tier2_unremove_recovers_a_scratched_file);
        RUN_TEST(test_tier2_unremove_refuses_when_blocks_reused);
        RUN_TEST(test_file_with_a_full_last_block_ends);
        RUN_TEST(test_tier2_validate_leaves_a_clean_image_unchanged);
        RUN_TEST(test_tier2_validate_rebuilds_a_damaged_bam);
        RUN_TEST(test_tier2_validate_scratches_an_unclosed_file);
        RUN_TEST(test_tier2_validate_refuses_a_cross_link);
        RUN_TEST(test_tier3_randomized_stress);
    }

    UNITY_END();
}

int main(int argc, char **argv)
{
    process();
    return 0;
}
