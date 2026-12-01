// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// .HDD - IDE64 Filesystem 0.11 revision 5 © 2001-2003 by Soci/Singular (Commodore File System)
//
// https://singularcrew.hu/idedos/cfs.html
// https://singularcrew.hu/idedos/IDE64_users_guide.pdf
// https://singularcrew.hu/ide64warez/site/other-OS/Windows/fusecfs-2.0.4-win.zip
// https://www.ide64.org/vice_ide64_howto_rev2.txt
//

//  CFS Format Support
//
//   The implementation supports:
//   - ✓ Boot sector reading with signature validation
//   - ✓ Partition directory (16 partitions, listed as directories at image root)
//   - ✓ Partition selection by name (default partition for bare paths)
//   - ✓ Multi-sector directory chaining (sliced NEXTS pointer)
//   - ✓ Subdirectory navigation
//   - ✓ Balanced data tree traversal (all depths, SLICE-assembled next-tree pointers)
//   - ✓ Holes in files (read as $00)
//   - ✓ File entry parsing with attributes, 3-char filetypes, timestamps
//   - ✓ Usage bitmaps (blocks free, allocation)
//   - ✓ Writing: create, overwrite, scratch, rename, MD, RD (procedures from fusecfs 2.0.4)
//   - ✗ REL file side data / Link file resolution (LNK listed, not followed)

#ifndef MEATLOAF_MEDIA_HDD
#define MEATLOAF_MEDIA_HDD

#include "meatloaf.h"
#include "meat_media.h"

#include <ctime>
#include <functional>
#include <map>
#include <vector>


/********************************************************
 * Streams
 ********************************************************/

class HDDMStream : public MMediaStream {

public:
    HDDMStream(std::shared_ptr<MStream> is) : MMediaStream(is)
    {
        // CFS uses 512-byte sectors
        block_size = 512;
        has_subdirs = true;

        // if (!readHeader())
        // {
        //     Debug_printv("Failed to read HDD/CFS header");
        //     return;
        // }

        // // Start at the image root (partition list)
        // seekDirectory("");
    };

    // 4-byte CFS pointer: byte0 = flags + LBA bits 27-24, bytes 1-3 = LBA
    // high/mid/low (big-endian). CHS format (LBA bit clear) is not supported.
    struct Pointer {
        uint8_t b[4];

        bool isLBA() const { return (b[0] & 0x40) != 0; }
        bool isHidden() const { return (b[0] & 0x80) != 0; }   // file pointers ($14)
        bool isValid() const { return (b[0] & 0x80) != 0; }    // partition start pointer
        uint8_t slice() const { return (b[0] >> 4) & 0x03; }   // NEXTS / SLICE bits

        uint32_t getLBA() const {
            return ((uint32_t)(b[0] & 0x0F) << 24) |
                   ((uint32_t)b[1] << 16) |
                   ((uint32_t)b[2] << 8) |
                   b[3];
        }

        // Hole / end-of-chain marker: all zero except the SLICE bits
        bool isZero() const {
            return (b[0] & 0xCF) == 0 && b[1] == 0 && b[2] == 0 && b[3] == 0;
        }
    } __attribute__((packed));

    // Boot sector (sector 0). Offsets per the CFS 0.11 spec, whose table is
    // colspan-encoded: "Unused" spans $00-$02, DP is $03, and @Last disk
    // sector spans $04-$07. Confirmed against every image in .data/media/hdd/,
    // where @Last disk sector is @Partition directory backup + 1.
    struct BootSector {
        uint8_t reserved0[3];       // $00-$02: unused
        uint8_t default_partition;  // $03: DP (0-15)
        Pointer last_sector;        // $04-$07
        char id[16];                // $08-$17: "C64 CFS V 0.11B "
        Pointer part_dir;           // $18-$1B: Partition directory pointer
        Pointer part_dir_backup;    // $1C-$1F: Backup location
        char disk_label[16];        // $20-$2F: Global disk label ($20 padded)
    } __attribute__((packed));

    // Partition entry (32 bytes)
    struct PartitionEntry {
        char name[16];          // $00-$0F: Partition name ($00 padded)
        Pointer start;          // $10-$13: Start sector (VALID/HIDDEN/WRITEABLE flags)
        Pointer end;            // $14-$17: End sector (TYPE in flags)
        Pointer deleted_dir;    // $18-$1B: CFS: deleted directory sector
        Pointer root_dir;       // $1C-$1F: CFS: root directory sector

        bool isValid() const { return start.isValid(); }
        bool isHidden() const { return (start.b[0] & 0x20) != 0; }
        // TYPE is the high nibble of the end pointer with the LBA bit cleared
        uint8_t getType() const { return (end.b[0] >> 4) & 0x0B; }
        bool isCFS() const { return getType() == 0x01; }
        bool isGEOS() const { return getType() == 0x02; }
    } __attribute__((packed));

    // Directory entry (32 bytes)
    struct DirectoryEntry {
        char filename[16];      // $00-$0F: Filename ($00 padded)
        uint8_t info[4];        // $10-$13: filesize (normal, LE) / @this dir (label) / $00 (subdir)
        Pointer pointer;        // $14-$17: @data tree / @subdirectory / @parent dir; carries NEXTS
        uint8_t attributes;     // $18: CLOSED/DELETEABLE/READABLE/WRITEABLE/EXECUTEABLE/FILETYPE
        char type_str[3];       // $19-$1B: filetype string ("PRG", "DIR", "DEL", ...)
        uint8_t timestamp[4];   // $1C-$1F: packed creation/modification time

        bool isClosed() const { return (attributes & 0x80) != 0; }
        bool isDeleteable() const { return (attributes & 0x40) != 0; }
        bool isReadable() const { return (attributes & 0x20) != 0; }
        bool isWriteable() const { return (attributes & 0x10) != 0; }
        bool isExecutable() const { return (attributes & 0x08) != 0; }
        uint8_t getFileType() const { return attributes & 0x07; }

        bool isFree() const { return getFileType() == 0 && !isClosed(); }
        bool isSeparator() const { return getFileType() == 0 && isClosed(); }
        bool isNormalFile() const { return getFileType() == 1; }
        bool isRELFile() const { return getFileType() == 2; }
        bool isDirType() const { return getFileType() == 3; }
        bool isLabel() const { return isDirType() && !isClosed(); }
        bool isDirectory() const { return isDirType() && isClosed(); }
        bool isLink() const { return getFileType() == 4; }

        uint32_t getFilesize() const {
            return (uint32_t)info[0] | ((uint32_t)info[1] << 8) |
                   ((uint32_t)info[2] << 16) | ((uint32_t)info[3] << 24);
        }

        time_t getTimestamp() const;
    } __attribute__((packed));

    // Directory sector (512 bytes): 16 entries, the @Next directory sector
    // pointer is sliced into the NEXTS bits of the 16 entry pointers
    struct DirectorySector {
        DirectoryEntry entries[16];
    } __attribute__((packed));

    enum PathResult { PATH_NOT_FOUND, PATH_FILE, PATH_DIR };

    // The partition NUMBER (1-based over valid entries) this stream treats as
    // its root. 0 means "no selection - use the boot sector's default", which
    // is unambiguous precisely because partitions are numbered from 1. A
    // directly constructed stream (tests, ImageBroker rebuilds) gets 0;
    // HDDMFile overwrites it with whatever the registry or the path resolved.
    //
    // The stream deliberately does NOT consult HDDImageRegistry itself: that
    // would need MFSOwner::File(), which the native test stubs abort on.
    uint8_t selected_partition = 0;

    // Path navigation: [PARTITION/]DIR/.../FILE
    bool seekDirectory(std::string path);
    // follow_last: a LNK in the last component resolves to its target
    // (delete/rename pass false to act on the link itself).
    PathResult resolvePath(std::string path, bool follow_last = true);
    // LINK: / ln - a LNK entry at path pointing at target (0/26/30/62/63/72).
    uint8_t makeLink(std::string path, std::string target);

    // Free data sectors in the SELECTED partition, from its usage bitmaps.
    // Cached; every allocation change below invalidates it.
    uint32_t countFreeBlocks();

    // --- writing (hdd.cpp "Writing"), procedures ported from fusecfs 2.0.4 ----
    // Paths are relative to the selected partition, as for reading.
    bool removeFile(std::string path);                          // S:
    bool renameFile(std::string path, std::string new_name);    // R: (new_name UTF-8)
    // MD: 0 OK, 30 bad name, 62 no parent, 63 exists, 72 full, 26 read-only.
    uint8_t makeDirectory(std::string path);
    // RD: 1 removed, 0 not empty, -1 no such directory or not allowed.
    int removeDirectory(std::string path);
    void setWriteFileType(uint8_t cbm_type) override { create_type = cbm_type & 0x07; }
    void close() override;

    // REL (spec): FILETYPE %010, type "REL", size in 3 bytes at $10, record
    // length at $13, records in the ordinary block tree; a hole reads $FF at a
    // record start and $00 elsewhere. relStorage() serves the REL entry the
    // last seekPath() found.
    std::unique_ptr<RELStorage> createRel(std::string path, uint8_t record_length);
    std::unique_ptr<RELStorage> relStorage() override;
    uint8_t relRecordLength() override { return rel_len; }

protected:
    struct Header {
        std::string disk_label;
        std::string id;
        uint8_t partition_count;
    };

    struct Entry {
        std::string filename;
        uint32_t size;
        std::string type;
        uint8_t attributes;
        time_t timestamp;
        Pointer pointer;
        bool is_directory;
        bool is_hidden;
    };

    BootSector boot_sector;
    PartitionEntry partition_entries[16];
    bool header_read = false;       // boot sector + partition directory parsed

    bool partition_list = false;    // at image root: list partitions
    uint32_t dir_start_lba = 0;     // first sector of the current directory
    std::string dir_label;

    // Extent of the selected partition, for the usage-bitmap walk
    uint32_t part_start_lba = 0;
    uint32_t part_end_lba = 0;
    uint8_t part_bam = 0;           // active bitmap: sector 0 or 1 of each group (root ptr BITMAP bit)
    bool part_writeable = false;    // partition start pointer WRITEABLE bit

    // Where seekEntry(index) found the current entry: its directory sector,
    // slot, and the sector before it in the chain (0 = first sector).
    uint32_t entry_dir_lba = 0;
    uint8_t entry_slot = 0;
    uint32_t entry_prev_lba = 0;
    uint32_t walk_prev_lba = 0;

    // link following (seekDirectory/resolvePath)
    uint8_t link_depth = 0;
    std::string link_base;          // a leading partition-name component, if the path had one
    bool linkTarget(std::string *target);
    static std::string linkPath(const std::string &base, const std::string &dir, const std::string &target);

    // REL entry found by seekPath()
    uint8_t rel_len = 0;
    uint32_t rel_dir_lba = 0;
    uint8_t rel_slot = 0;
    uint32_t rel_tree = 0;

    // File being written (seekPath in out mode)
    bool creating = false;
    uint8_t create_type = 2;        // CBM type: 1 SEQ, 2 PRG, 3 USR
    uint32_t wr_dir_lba = 0;
    uint8_t wr_slot = 0;
    uint32_t wr_tree = 0;           // tree root sector
    uint32_t wr_size = 0;
    uint32_t wr_last_block = 0;     // allocation hints, as fusecfs
    uint32_t wr_last_tree = 0;
    uint32_t blocks_free = 0;
    bool blocks_free_valid = false;

    // Directory walk state (sequential entry iteration)
    DirectorySector dir_buf;
    uint32_t walk_lba = 0;          // sector currently in dir_buf (0 = none)
    uint8_t walk_pos = 0;           // next entry slot to examine (0-15)
    uint16_t walk_count = 0;        // listable entries delivered so far

    // File read state
    Pointer file_tree;              // data tree pointer of the selected file
    uint8_t tree_depth = 1;

    // Tree/data sector cache
    uint8_t tree_buf[512];
    uint32_t tree_cache_lba = 0xFFFFFFFF;

    // The last data sector read, still interleaved as stored (see
    // loadDataSector()). Cached because a sector must be read whole even
    // when the caller wants a few bytes of it.
    uint8_t data_buf[512];
    uint32_t data_cache_lba = 0xFFFFFFFF;

    Header header;
    Entry entry;

    bool readHeader() override;
    bool readSector(uint32_t lba, uint8_t *buf);

    void setPartitionExtent(uint32_t start, uint32_t end, uint8_t bam = 0, bool writeable = false);
    bool selectPartitionByName(std::string name);   // "" = default partition
    bool selectPartitionByNumber(uint8_t number);   // 1-based, valid entries only
    bool selectCurrentPartition();
    bool seekPartitionEntry(uint16_t index);
    bool enterDirectory(std::string name);

    bool readDirSector(uint32_t lba);
    uint32_t nextDirSector();                       // assemble NEXTS pointer
    void restartDirWalk();

    bool seekEntry(std::string filename) override;
    bool seekEntry(uint16_t index) override;

    uint32_t readFile(uint8_t* buf, uint32_t size) override;
    uint32_t writeFile(uint8_t* buf, uint32_t size) override;
    bool seekPath(std::string path) override;

    // Data tree traversal
    bool loadDataSector(uint32_t lba);
    bool loadTreeSector(uint32_t lba);
    Pointer assembleNextTree(uint8_t k);            // from cached tree sector
    bool dataSectorForPos(uint32_t pos, uint32_t *lba, bool *hole);
    static uint64_t treeCoverage(uint8_t depth);
    // Tree path of a file position, as fusecfs read_tree_search(): the 64 KB
    // block number m = pos/65536 is written in bijective base 8, one 3-bit
    // digit per level, and each digit is BIT-REVERSED. Returns the level
    // count and the digits (lowest 3 bits = the root's child).
    static uint8_t treePath(uint32_t pos, uint32_t *digits);
    static std::vector<std::string> splitPath(const std::string &path);
    static uint32_t getTreeLink(const uint8_t *group64);
    static void setTreeLink(uint8_t *group64, uint32_t lba);
    static void setPointer(uint8_t *p, uint32_t lba);   // keeps HIDDEN and SLICE bits
    static void setDirNext(uint8_t *sector, uint32_t lba);
    static uint32_t getDirNext(const uint8_t *sector);
    static void fillTime(uint8_t *t, time_t when);

    bool writeSector(uint32_t lba, const uint8_t *buf);
    uint32_t allocSector(uint32_t near, bool data);      // 0 when full
    void freeSector(uint32_t lba);
    void freeTree(uint32_t tree, int level);
    bool findFreeSlot(uint32_t *dir_lba, uint8_t *slot); // in dir_start_lba's chain, extends it
    bool createEntry(std::string name, uint8_t attributes, const char *type3, uint8_t rel_len,
                     uint32_t *dir_lba, uint8_t *slot, uint32_t *tree);
    // rel_len != 0: a newly allocated data sector starts as the REL hole
    // pattern ($FF at each record start), so records sharing it still read empty.
    uint32_t writeDataAt(uint32_t tree, uint32_t start, const uint8_t *buf, uint32_t size, int *err,
                         uint8_t rel_len = 0);
    // Reads through the tree rooted at `tree`; holes read $00, or for a REL
    // (rel_len != 0) $FF at each record start.
    uint32_t readDataAt(uint32_t tree, uint32_t start, uint8_t *buf, uint32_t size, uint8_t rel_len);
    bool beginFileWrite(std::string name);
    bool finalizeFileWrite();
    bool deleteEntry(uint32_t dir_lba, uint8_t slot, uint32_t prev_lba);

private:
    friend class HDDMFile;
    friend class HDDRelStorage;
};

// REL record bytes of a CFS REL entry (see HDDMStream::createRel()). Holds
// the stream, which must be read-write for writes.
class HDDRelStorage : public RELStorage {
public:
    HDDRelStorage(std::shared_ptr<HDDMStream> s, uint32_t dir_lba, uint8_t slot, uint32_t tree, uint8_t len)
        : s_(std::move(s)), dir_lba_(dir_lba), slot_(slot), tree_(tree), len_(len) {}
    uint32_t size() override;
    uint32_t readAt(uint32_t off, uint8_t* buf, uint32_t n) override;
    uint32_t writeAt(uint32_t off, const uint8_t* buf, uint32_t n) override;
    uint8_t  grow(uint32_t new_size) override;
    bool     writable() override;
    // Records past the old end are holes, which read $FF,0... - nothing to write.
    bool     fillsNewRecords() const override { return true; }
private:
    std::shared_ptr<HDDMStream> s_;
    uint32_t dir_lba_;
    uint8_t slot_;
    uint32_t tree_;
    uint8_t len_;
};


/********************************************************
 * Partition registry
 ********************************************************/

// TWO numbering spaces, and they must not be confused:
//   number - 1-based, counting only VALID table entries. What paths, CP<n>,
//            "$=P" and the `partition` command all speak. Never 0: that
//            number means "the currently selected partition", as in DHD.
//   slot   - the raw 0-15 index into the 16-entry partition directory, and
//            what the boot sector's DP byte holds. Converted into `number`
//            once, at parse time; nothing downstream sees a slot.
struct HDDPartition {
    uint8_t     number;      // 1-based over valid entries
    uint8_t     slot;        // raw table index, 0-15
    uint8_t     type;        // 0=unformatted, 1=CFS, 2=GEOS, 3-11 reserved
    std::string name;        // ASCII, $00 padding trimmed
    uint32_t    root_lba;    // @Root directory (entry +$1C)
    uint32_t    size;        // bytes: (end - start + 1) * 512
    bool        hidden;      // @Start bit 5: excluded from a plain listing
    bool        writeable;   // @Start bit 4: 0 = the partition refuses writes
    uint32_t    start_lba = 0; // @Start LBA (G-P)
};

// Per-image partition table and selection state, keyed by container URL.
//
// Deliberately SMALLER than DHDImageRegistry: there is no cached_part, no
// brokerUrl() and no dispose-on-select. DHD needs those because ImageBroker
// caches one DECODED D64/D71/D81/DNP stream per image and cannot tell
// partitions apart. HDDMStream re-derives its whole position from
// seekDirectory(pathInStream) on every operation, so a cached stream holds no
// partition identity that could go stale.
class HDDImageRegistry {
public:
    struct Image {
        bool        valid = false;
        uint8_t     default_part = 0;
        uint8_t     selected = 0;
        std::string disk_label;
        std::vector<HDDPartition> parts;

        const HDDPartition* byNumber(uint8_t number) const;
        const HDDPartition* byName(std::string name) const;
        const HDDPartition* current() const { return byNumber(selected); }

        // Selects a partition if it exists and is CFS. Leaves the selection
        // untouched and returns false otherwise - including for 0, which
        // means "the currently selected partition" and is never a real one.
        bool trySelect(uint8_t number);
    };

    // Parses a boot sector + partition directory from an ALREADY OPEN stream.
    // Split out from parse() so the registry is testable natively, where
    // MFSOwner::File() aborts.
    static bool parseInto(MStream* s, Image& img);

    static Image* obtain(const std::string& containerUrl);
    // Drop the parsed table (after an admin change) so the next obtain() re-reads it.
    static void forget(const std::string& containerUrl);
    static bool isImageName(const std::string& name);              // ".hdd"
    // N0:/MD: of a .hdd name: an empty CFS image (63 if it exists).
    static uint8_t createImage(const std::string& url);
    // Runs a CfsAdmin operation on the image's raw bytes, read-write, then
    // forgets the table and the cached listing streams. pack also truncates.
    static uint8_t admin(const std::string& containerUrl, const std::function<uint8_t(MStream*)>& op);
    static uint8_t pack(const std::string& containerUrl);
    static bool   select(const std::string& containerUrl, uint8_t number);

    // True while the registry reads the raw image bytes, so
    // HDDMFileSystem::handles() declines the path and the underlying
    // filesystem serves them instead of another HDDMFile.
    static bool probing() { return s_probing; }

    // Path of the ".hdd" container within 'path', or "" if none.
    static std::string containerOf(const std::string& path);

private:
    static bool parse(const std::string& containerUrl, Image& img);

    static std::map<std::string, Image> s_images;
    static bool s_probing;
};

// Resolve which partition an in-image path refers to, WITHOUT changing the
// image's selected partition.
//
// Resolution order for the FIRST component: an in-range partition number
// 0-16, then byName(), otherwise it is not a partition and the current
// selection applies. A NAME match is a partition reference only when isEntry
// (if given) says the selected partition's root has no entry of that name: a
// file wins over a same-named partition, which stays reachable by number.
// C64 OS's installer names the partition C64OS and puts C64OS at its root.
//
// As in DHD, a partition number of 0 means "the currently selected
// partition" - it is NOT a table entry, and must never reach byNumber().
//
// hddResolvePartitionIn() is the pure core, taking an already-parsed image so
// it can be tested without MFSOwner. HDDResolvePartition() is the wrapper the
// firmware calls.
const HDDPartition* hddResolvePartitionIn(const HDDImageRegistry::Image& img,
                                          const std::string& in_path,
                                          std::string* out_rest = nullptr,
                                          bool* out_explicit = nullptr,
                                          const std::function<bool(const std::string&)>& isEntry = {});

const HDDPartition* HDDResolvePartition(const std::string& containerUrl,
                                        const std::string& in_path,
                                        std::string* out_rest = nullptr,
                                        bool* out_explicit = nullptr,
                                        const std::function<bool(const std::string&)>& isEntry = {});


/********************************************************
 * File implementations
 ********************************************************/

class HDDMFile: public MFile {
public:

    HDDMFile(std::string path, bool is_dir = true): MFile(path) {
        isDir = is_dir;
        media_image = name;
        isCBM = true;  // CFS uses ASCII but filenames are PETSCII
    };

    ~HDDMFile() {
        // don't close the stream here!
    }

    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> is) override
    {
        normalizePath();
        Debug_printv("[%s]", url.c_str());
        auto stream = std::make_shared<HDDMStream>(is);
        applyPartition(stream);
        return stream;
    }

    bool rewindDirectory() override;
    MFile* getNextFileInDir() override;

    bool isDirectory() override;
    bool exists() override;

    // Writes inside the image (hdd.cpp "Writing"); the container itself is an
    // ordinary file on its backend.
    bool remove() override;
    bool rename(std::string dest) override;
    bool mkDir() override;
    bool rmDir() override;
    std::shared_ptr<MStream> createRelStream(uint8_t record_length) override;
    uint8_t makeLink(std::string name, std::string target) override;

    bool isDir = true;
    bool dirIsOpen = false;

protected:
    // Handle the partition part of pathInStream once per MFile. "$=P"
    // switches to partition-list mode; a leading component naming a partition
    // binds THIS path to it and is stripped, so the rest resolves inside it.
    // It deliberately does NOT call select(): naming a partition in a path
    // must not change what the image has selected.
    void normalizePath();

    // The partition this MFile operates on, or nullptr when the image has no
    // usable partition table.
    const HDDPartition* effectivePartition();

    // Writes the resolved partition into the stream, which is how the stream
    // learns which directory is its root. Safe to call with a null stream.
    void applyPartition(const std::shared_ptr<HDDMStream>& image);

    // A private in|out stream on the CONTAINER, partition applied (never the
    // ImageBroker's read-only one); listings are re-read afterwards.
    std::shared_ptr<HDDMStream> openForUpdate();

    bool normalized = false;
    bool listing_partitions = false;
    uint16_t part_index = 0;

    // The partition NUMBER this MFile's path names. 0 = the path named none,
    // so the image's current selection applies - the same convention and the
    // same sentinel value DHDPartitionMFile::m_part uses.
    uint8_t m_part = 0;
};


/********************************************************
 * FS
 ********************************************************/

class HDDMFileSystem: public MFileSystem
{
public:
    HDDMFileSystem(): MFileSystem("hdd") {};

    bool handles(std::string fileName) override {
        // Decline while the registry reads the raw image bytes
        if (HDDImageRegistry::probing())
            return false;
        return byExtension(".hdd", fileName);
    }

    MFile* getFile(std::string path) override {
        return new HDDMFile(path);
    }
};


// Partition administration on a raw .hdd byte stream opened read-write
// (Meatloaf commands; on a real IDE64 CFSfdisk does this). Returns CBM status
// codes. Layout follows real images and fusecfs: boot sector 0, partition
// directory 1, its backup in the last sector, @Last disk sector = sector
// count, a partition's @End EXCLUSIVE. Partitions are numbered 1-n over valid
// entries, as everywhere else.
struct CfsAdmin {
    static uint8_t createImage(MStream* s, const std::string& label);
    // sectors 0 = the largest free gap. First fit in a gap, else the image
    // grows (the backup directory moves to the new last sector). A GEOS
    // partition is reserved space only (type 2, contents untouched).
    static uint8_t createPartition(MStream* s, const std::string& name, bool geos,
                                   uint32_t sectors, uint8_t* slot_out);
    static uint8_t deletePartitions(MStream* s, const std::vector<uint8_t>& numbers);
    static uint8_t setDefault(MStream* s, uint8_t number);
    // Closes the gaps: moves partitions down (rewriting every absolute pointer
    // inside each moved CFS partition), then reports the new image size in
    // sectors through new_sectors for the caller to truncate to.
    static uint8_t pack(MStream* s, uint32_t* new_sectors);
};

#endif /* MEATLOAF_MEDIA_HDD */
