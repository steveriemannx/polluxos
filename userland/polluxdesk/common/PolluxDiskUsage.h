#pragma once

// One definition of "how full is this volume", shared by every PolluxOS window
// that answers the question: the disk manager and the activity monitor.
//
// The two windows used to do their own arithmetic on the same struct statfs and
// disagreed about the same volume on the same machine:
//
//   activity monitor   used / total            76 % for /
//   disk manager       used / (used + avail)   82 % for /   (= df -h)
//
// df(1)'s answer is the useful one.  The difference between the filesystem's
// size and the space an ordinary user can fill is the reserve UFS keeps for
// root (8 % by default); counting that reserve as capacity makes a disk that is
// genuinely out of room for its user look several percent emptier.  So both
// windows now compute the number here, filter the mount table with the same
// predicate, and format sizes with the same formatter -- the same volume is one
// row with one set of numbers whichever window is open.
//
// The arithmetic, in statfs' own units:
//
//   total    = f_blocks  * f_bsize    the filesystem, reserve included
//   avail    = f_bavail  * f_bsize    what an ordinary user may still write
//   used     = total - f_bfree        everything else, reserve included
//   reserved = f_bfree - f_bavail     the root-only reserve
//   capacity = used / (used + avail)  df's "Capacity"
//
// used + avail is the capacity a person can actually fill, and `total` is
// larger than it by exactly `reserved`.  That is why a window that shows all
// three numbers must explain the reserve somewhere, and why the windows show
// used / avail / percentage on the line and put the total in a tooltip.

#include <sys/param.h>
#include <sys/mount.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace pollux
{

/** Filesystems whose "size" is borrowed from memory or from another mount, or
 *  means nothing at all.  Both windows skip exactly these, so they can never
 *  disagree about which volumes exist.  tmpfs is in the list on purpose: it is
 *  a RAM disk, not room on a disk, and a /tmp row next to a volume row invites
 *  adding two numbers that do not belong together. */
inline bool IsPseudoFilesystem(const std::string& type)
{
    return type == "devfs" || type == "procfs" || type == "linprocfs" ||
           type == "linsysfs" || type == "fdescfs" || type == "autofs" ||
           type == "tmpfs" || type == "nullfs" || type == "unionfs";
}

/** A filesystem's space, in the terms df(1) prints. */
struct DiskSpace
{
    uint64_t total = 0;     // f_blocks * f_bsize
    uint64_t used = 0;      // total - free, reserve included
    uint64_t avail = 0;     // f_bavail * f_bsize
    uint64_t reserved = 0;  // free - avail, writable by root only
    double   capacity = 0.0;    // used / (used + avail), 0..1
};

inline DiskSpace DiskSpaceOf(const struct statfs& fs)
{
    DiskSpace space;
    const uint64_t block = static_cast<uint64_t>(fs.f_bsize);
    const uint64_t total = static_cast<uint64_t>(fs.f_blocks) * block;
    const uint64_t freeBlocks = static_cast<uint64_t>(fs.f_bfree) * block;
    const uint64_t avail = static_cast<uint64_t>(fs.f_bavail) * block;

    space.total = total;
    space.avail = avail;
    space.used = total > freeBlocks ? total - freeBlocks : 0;
    space.reserved = freeBlocks > avail ? freeBlocks - avail : 0;

    const uint64_t fillable = space.used + space.avail;
    space.capacity = fillable > 0
                         ? static_cast<double>(space.used) /
                               static_cast<double>(fillable)
                         : 0.0;
    if (space.capacity > 1.0) {
        space.capacity = 1.0;
    }
    return space;
}

/** The desktop's one size string (binary units, as df -h and the Finder use).
 *  Two windows showing the same bytes must print the same text. */
inline std::string FormatSize(uint64_t bytes)
{
    char buffer[64];
    const double kb = 1024.0;
    const double mb = kb * 1024.0;
    const double gb = mb * 1024.0;
    const double tb = gb * 1024.0;
    const double value = static_cast<double>(bytes);
    if (value >= tb) {
        std::snprintf(buffer, sizeof(buffer), "%.2f TB", value / tb);
    } else if (value >= gb) {
        // A 500 GB disk reads "466 GB": one decimal is noise above 10.
        if (value / gb < 10.0) {
            std::snprintf(buffer, sizeof(buffer), "%.1f GB", value / gb);
        } else {
            std::snprintf(buffer, sizeof(buffer), "%.0f GB", value / gb);
        }
    } else if (value >= mb) {
        if (value / mb < 10.0) {
            std::snprintf(buffer, sizeof(buffer), "%.1f MB", value / mb);
        } else {
            std::snprintf(buffer, sizeof(buffer), "%.0f MB", value / mb);
        }
    } else if (value >= kb) {
        std::snprintf(buffer, sizeof(buffer), "%.0f KB", value / kb);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%llu B",
                      static_cast<unsigned long long>(bytes));
    }
    return buffer;
}

}  // namespace pollux
