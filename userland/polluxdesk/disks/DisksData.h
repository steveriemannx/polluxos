#ifndef EXAMPLES_POLLUXDESK_DISKS_DISKS_DATA_H_
#define EXAMPLES_POLLUXDESK_DISKS_DISKS_DATA_H_

// PolluxOS disk inventory: disks, their partition tables, the filesystems on
// them and whether those filesystems are mounted.
//
// The kernel is the source of truth, not the text tools:
//
//   kern.disks            which disks exist
//   geom disk list        model, size, sector size, interface hints
//   gpart list            scheme, partitions, labels, offsets, flags
//   getfsstat             mounted filesystems and their free space
//   fstyp                 the filesystem inside an unmounted partition
//
// Only the last two data calls (gpart/fstyp) are external programs; everything
// else is a syscall or an ioctl-driven tool whose output is stable enough to
// parse.  The header has no dui types, so the whole data path also builds on
// its own, which is how the readings were checked before the window existed.
//
// Mount and unmount are deliberately the only write operations offered.  There
// is no formatting and no partition editing: a disk manager that can destroy a
// volume from a stray click is not worth the pixels.

#include <cstdint>
#include <string>
#include <vector>

namespace disks {

// ---------------------------------------------------------------------------
// One partition (or one free-space gap, or a whole disk with no table)
// ---------------------------------------------------------------------------
struct Partition {
    int         index = 0;      // gpart index; 0 for a synthetic row
    std::string name;           // "da0p4"
    std::string device;         // "/dev/da0p4"
    std::string label;          // gpart label, may be empty
    std::string type;           // gpart type, e.g. "freebsd-ufs"
    std::string fsType;         // fstyp result, e.g. "ufs" (empty if unknown)
    uint64_t    offset = 0;     // bytes from the start of the disk
    uint64_t    size = 0;       // bytes
    bool        freeSpace = false;
    bool        bootable = false;

    // Filled in from getfsstat when this partition is mounted.
    bool        mounted = false;
    std::string mountPoint;
    std::string mountFs;
    uint64_t    used = 0;       // bytes used inside the filesystem
    uint64_t    avail = 0;      // bytes available to the user
    uint64_t    reserved = 0;   // root-only reserve (f_bfree - f_bavail)
    bool        readOnly = false;

    /** 0..1, df's capacity: used / (used + avail).  The reserve is left out of
     *  the denominator because an ordinary user cannot fill it. */
    double UsedFraction() const;
};

// ---------------------------------------------------------------------------
// One disk
// ---------------------------------------------------------------------------
struct Disk {
    std::string name;           // "da0"
    std::string model;          // geom's descr, may be empty
    std::string ident;          // serial / lun id, may be empty
    std::string scheme;         // "GPT", "MBR", ... empty when unpartitioned
    uint64_t    size = 0;       // bytes
    int         sectorSize = 0;
    bool        solidState = false;
    bool        rotationKnown = false;
    bool        hasTable = false;
    std::vector<Partition> partitions;   // includes free-space gaps

    int PartitionCount() const;    // real partitions only
    int MountedCount() const;
    uint64_t MountedCapacity() const;
};

// ---------------------------------------------------------------------------
// A whole inventory
// ---------------------------------------------------------------------------
struct Snapshot {
    std::vector<Disk> disks;
    std::string error;          // human-readable reason when nothing was read
};

/** Read the inventory.  Never throws; on failure @p out.error says why and the
 *  disk list is left empty. */
bool Load(Snapshot& out);

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------
/** The filesystem type mount(8) needs for this partition, or an empty string
 *  when the partition cannot be mounted by this app (swap, ZFS, unknown). */
std::string MountType(const Partition& part);

/** Why MountType() returned empty, in words fit for the status bar. */
std::string MountHint(const Partition& part);

/** Mount at /media/<label-or-device>, creating the directory first.  The whole
 *  operation runs through sudo/doas with -n when the app is not root; a
 *  password prompt would need a terminal this process does not have. */
bool Mount(const Partition& part, std::string& mountPoint, std::string& error);

bool Unmount(const Partition& part, std::string& error);

// ---------------------------------------------------------------------------
// Presentation helpers (pure text, kept here so both the table and the status
// bar format the same number the same way)
// ---------------------------------------------------------------------------
std::string SizeText(uint64_t bytes);
std::string TypeText(const Partition& part);   // friendly name, e.g. "FreeBSD UFS"
std::string StatusText(const Partition& part); // "已装载 · /", "未装载", ...
std::string SchemeText(const Disk& disk);      // "GPT", "MBR", "无分区表"

}  // namespace disks

#endif  // EXAMPLES_POLLUXDESK_DISKS_DISKS_DATA_H_
