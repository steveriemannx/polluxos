#include "DisksData.h"

#include <sys/param.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace disks {
namespace {

// ---------------------------------------------------------------------------
// Small process runner
// ---------------------------------------------------------------------------
struct CmdResult {
    int         status = -1;
    std::string output;

    bool Ok() const { return status == 0; }
};

std::string Tool(const char* name)
{
    static const char* kDirs[] = { "/sbin/", "/usr/sbin/", "/bin/", "/usr/bin/",
                                   "/usr/local/bin/", "/usr/local/sbin/" };
    for (const char* dir : kDirs) {
        const std::string path = std::string(dir) + name;
        if (access(path.c_str(), X_OK) == 0) {
            return path;
        }
    }
    // Let execvp() resolve it through PATH, so a tool installed somewhere
    // unusual still runs.
    return std::string(name);
}

CmdResult Run(const std::vector<std::string>& args)
{
    CmdResult result;
    if (args.empty()) {
        return result;
    }

    int pipefd[2] = { -1, -1 };
    if (pipe(pipefd) != 0) {
        result.output = std::strerror(errno);
        return result;
    }

    const pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        result.output = std::strerror(errno);
        return result;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const std::string& arg : args) {
            argv.push_back(const_cast<char*>(arg.c_str()));
        }
        argv.push_back(nullptr);
        // execvp, not execv: Tool() falls back to a bare name so a tool
        // installed somewhere unusual is still found through PATH.
        execvp(argv[0], argv.data());
        _exit(127);
    }

    close(pipefd[1]);
    char buffer[4096];
    for (;;) {
        const ssize_t n = read(pipefd[0], buffer, sizeof(buffer));
        if (n > 0) {
            result.output.append(buffer, static_cast<size_t>(n));
        } else if (n == 0) {
            break;
        } else if (errno != EINTR) {
            break;
        }
    }
    close(pipefd[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return result;
        }
    }
    if (WIFEXITED(status)) {
        result.status = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.status = 128 + WTERMSIG(status);
    }
    return result;
}

// sudo/doas with -n: this process has no terminal, so a password prompt would
// hang the window forever.  The two are tried in turn because a machine can
// have both and only one of them configured passwordless.
CmdResult RunPrivileged(const std::vector<std::string>& args)
{
    if (geteuid() == 0) {
        return Run(args);
    }

    static const char* kEscalators[] = { "sudo", "doas" };
    CmdResult last;
    last.status = -1;
    bool tried = false;
    for (const char* name : kEscalators) {
        const std::string tool = Tool(name);
        if (tool.find('/') == std::string::npos ||
            access(tool.c_str(), X_OK) != 0) {
            continue;
        }
        tried = true;
        std::vector<std::string> command;
        command.reserve(args.size() + 2);
        command.push_back(tool);
        command.push_back("-n");
        command.insert(command.end(), args.begin(), args.end());
        CmdResult attempt = Run(command);
        if (attempt.Ok()) {
            return attempt;
        }
        last = std::move(attempt);
    }
    if (!tried) {
        last.output = "未找到 sudo 或 doas";
        last.status = 127;
        return last;
    }
    return last;
}

// ---------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------
std::string Trim(const std::string& text)
{
    size_t begin = 0;
    while (begin < text.size() &&
           std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    size_t end = text.size();
    while (end > begin &&
           std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::vector<std::string> SplitLines(const std::string& text)
{
    std::vector<std::string> lines;
    std::string current;
    for (char ch : text) {
        if (ch == '\n') {
            lines.push_back(current);
            current.clear();
        } else if (ch != '\r') {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        lines.push_back(current);
    }
    return lines;
}

std::string Lower(std::string text)
{
    for (char& ch : text) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return text;
}

bool Contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

uint64_t ParseU64(const std::string& text)
{
    return std::strtoull(text.c_str(), nullptr, 10);
}

// "1. Name: da0p1" -> "Name: da0p1"
std::string StripItemNumber(const std::string& line)
{
    size_t pos = 0;
    while (pos < line.size() &&
           std::isdigit(static_cast<unsigned char>(line[pos])) != 0) {
        ++pos;
    }
    if (pos > 0 && pos < line.size() && line[pos] == '.') {
        ++pos;
        while (pos < line.size() &&
               std::isspace(static_cast<unsigned char>(line[pos])) != 0) {
            ++pos;
        }
        return line.substr(pos);
    }
    return line;
}

bool SplitKeyValue(const std::string& line, std::string& key,
                   std::string& value)
{
    const size_t colon = line.find(':');
    if (colon == std::string::npos) {
        return false;
    }
    key = Trim(line.substr(0, colon));
    value = Trim(line.substr(colon + 1));
    return true;
}

std::string FirstLine(const std::string& text, size_t limit = 160)
{
    const std::string trimmed = Trim(text);
    std::string line = trimmed.substr(0, trimmed.find('\n'));
    if (line.size() > limit) {
        line.resize(limit);
        line += "…";
    }
    return line;
}

// ---------------------------------------------------------------------------
// Mount table
// ---------------------------------------------------------------------------
struct MountEntry {
    std::string special;
    std::string point;
    std::string fs;
    uint64_t    total = 0;
    uint64_t    used = 0;
    uint64_t    avail = 0;
    bool        readOnly = false;
};

bool IsPseudoFs(const std::string& fs)
{
    return fs == "devfs" || fs == "procfs" || fs == "linprocfs" ||
           fs == "linsysfs" || fs == "fdescfs" || fs == "autofs" ||
           fs == "tmpfs" || fs == "nullfs" || fs == "unionfs";
}

std::vector<MountEntry> ReadMounts()
{
    std::vector<MountEntry> entries;
    int count = getfsstat(nullptr, 0, MNT_NOWAIT);
    if (count <= 0) {
        return entries;
    }
    std::vector<struct statfs> table(static_cast<size_t>(count));
    count = getfsstat(table.data(),
                      static_cast<long>(table.size() * sizeof(struct statfs)),
                      MNT_NOWAIT);
    if (count <= 0) {
        return entries;
    }
    entries.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const struct statfs& fs = table[static_cast<size_t>(i)];
        if (IsPseudoFs(fs.f_fstypename)) {
            continue;
        }
        MountEntry entry;
        entry.special = fs.f_mntfromname;
        entry.point = fs.f_mntonname;
        entry.fs = fs.f_fstypename;
        const uint64_t block = fs.f_bsize;
        entry.total = static_cast<uint64_t>(fs.f_blocks) * block;
        entry.used = static_cast<uint64_t>(fs.f_blocks - fs.f_bfree) * block;
        entry.avail = static_cast<uint64_t>(fs.f_bavail) * block;
        entry.readOnly = (fs.f_flags & MNT_RDONLY) != 0;
        entries.push_back(std::move(entry));
    }
    return entries;
}

bool MountPointInUse(const std::string& path)
{
    for (const MountEntry& entry : ReadMounts()) {
        if (entry.point == path) {
            return true;
        }
    }
    return false;
}

std::string Basename(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// ---------------------------------------------------------------------------
// Reading one disk
// ---------------------------------------------------------------------------
void ReadDiskDescription(const std::string& name, Disk& disk)
{
    const CmdResult result = Run({ Tool("geom"), "disk", "list", name });
    if (!result.Ok()) {
        return;
    }
    for (const std::string& raw : SplitLines(result.output)) {
        const std::string line = Trim(raw);
        std::string key, value;
        if (!SplitKeyValue(line, key, value)) {
            continue;
        }
        if (key == "Mediasize") {
            disk.size = ParseU64(value);
        } else if (key == "Sectorsize") {
            disk.sectorSize = static_cast<int>(ParseU64(value));
        } else if (key == "descr") {
            disk.model = value;
        } else if (key == "ident") {
            disk.ident = value;
        } else if (key == "rotationrate") {
            if (value == "0" || value == "1" || value == "2") {
                disk.rotationKnown = true;
                disk.solidState = (value == "0");
            }
        }
    }
}

void ReadPartitionTable(const std::string& name, Disk& disk)
{
    const CmdResult result = Run({ Tool("gpart"), "list", name });
    if (!result.Ok()) {
        return;
    }

    bool inProviders = false;
    bool haveCurrent = false;
    Partition current;

    auto flush = [&]() {
        if (!haveCurrent) {
            return;
        }
        if (current.size == 0) {
            // A provider with no size is not a partition table entry.
            haveCurrent = false;
            return;
        }
        current.device = "/dev/" + current.name;
        if (!current.freeSpace) {
            disk.partitions.push_back(current);
        }
        haveCurrent = false;
    };

    for (const std::string& raw : SplitLines(result.output)) {
        const std::string line = Trim(raw);
        if (line == "Providers:") {
            inProviders = true;
            continue;
        }
        if (line == "Consumers:") {
            flush();
            break;
        }
        if (!inProviders) {
            std::string key, value;
            if (SplitKeyValue(line, key, value) && key == "scheme") {
                disk.scheme = value;
            }
            continue;
        }

        std::string key, value;
        if (!SplitKeyValue(StripItemNumber(line), key, value)) {
            continue;
        }
        if (key == "Name") {
            flush();
            current = Partition();
            current.name = value;
            haveCurrent = true;
            continue;
        }
        if (!haveCurrent) {
            continue;
        }
        if (key == "Mediasize" || key == "length") {
            current.size = ParseU64(value);
        } else if (key == "offset") {
            current.offset = ParseU64(value);
        } else if (key == "type") {
            current.type = value;
        } else if (key == "label") {
            if (value != "(null)") {
                current.label = value;
            }
        } else if (key == "index") {
            current.index = static_cast<int>(ParseU64(value));
        } else if (key == "attrib") {
            if (Contains(value, "active")) {
                current.bootable = true;
            }
        }
    }
    flush();

    disk.hasTable = !disk.scheme.empty();

    // Fill in the gaps between partitions, which the bar chart draws as free
    // space.  A table that starts at sector 40 leaves a 20 KB hole at the front
    // and the backup GPT leaves one at the end; they are part of the map.
    // A disk with no table has no gaps to speak of -- the whole-disk row that
    // DetectAllFilesystems() may add later covers it -- so skip the pass.
    if (!disk.hasTable) {
        return;
    }
    std::sort(disk.partitions.begin(), disk.partitions.end(),
              [](const Partition& a, const Partition& b) {
                  return a.offset < b.offset;
              });
    std::vector<Partition> gaps;
    uint64_t cursor = 0;
    for (const Partition& part : disk.partitions) {
        if (part.offset > cursor) {
            Partition gap;
            gap.freeSpace = true;
            gap.offset = cursor;
            gap.size = part.offset - cursor;
            gap.name = "- free -";
            gaps.push_back(std::move(gap));
        }
        cursor = (std::max)(cursor, part.offset + part.size);
    }
    if (disk.size > cursor) {
        Partition gap;
        gap.freeSpace = true;
        gap.offset = cursor;
        gap.size = disk.size - cursor;
        gap.name = "- free -";
        gaps.push_back(std::move(gap));
    }
    disk.partitions.insert(disk.partitions.end(), gaps.begin(), gaps.end());
    std::sort(disk.partitions.begin(), disk.partitions.end(),
              [](const Partition& a, const Partition& b) {
                  return a.offset < b.offset;
              });
}

std::string DetectFilesystem(const std::string& device)
{
    const CmdResult result = Run({ Tool("fstyp"), device });
    if (!result.Ok()) {
        return std::string();
    }
    std::string text = Trim(result.output);
    text = text.substr(0, text.find('\n'));
    if (text.empty() || Contains(text, "not recognized") ||
        Contains(text, "unknown")) {
        return std::string();
    }
    return text;
}

void DetectAllFilesystems(Disk& disk)
{
    bool hasTable = disk.hasTable && !disk.partitions.empty();
    for (Partition& part : disk.partitions) {
        if (part.freeSpace) {
            continue;
        }
        if (part.type == "freebsd-swap") {
            part.fsType = "swap";
            continue;
        }
        part.fsType = DetectFilesystem(part.device);
    }

    if (!hasTable) {
        // A disk without a table can still hold a filesystem directly (a
        // memory stick formatted as a whole-disk UFS volume, for example).
        Partition whole;
        whole.index = 0;
        whole.name = disk.name;
        whole.device = "/dev/" + disk.name;
        whole.size = disk.size;
        whole.offset = 0;
        whole.fsType = DetectFilesystem(whole.device);
        if (!whole.fsType.empty()) {
            disk.partitions.insert(disk.partitions.begin(), std::move(whole));
        }
    }
}

void AttachMounts(std::vector<Disk>& disks, const std::vector<MountEntry>& mounts)
{
    for (const MountEntry& mount : mounts) {
        if (mount.special.compare(0, 5, "/dev/") != 0) {
            continue;
        }
        const std::string base = Basename(mount.special);
        bool matched = false;
        // Provider names first: they are unique, while a GPT label is only a
        // name a person chose and Windows happily repeats ("Basic data
        // partition" appears twice on a factory disk).
        for (int pass = 0; pass < 2 && !matched; ++pass) {
            for (Disk& disk : disks) {
                for (Partition& part : disk.partitions) {
                    if (part.freeSpace || part.mounted) {
                        continue;
                    }
                    const bool hit = pass == 0
                        ? part.name == base
                        : (!part.label.empty() && part.label == base);
                    if (!hit) {
                        continue;
                    }
                    part.mounted = true;
                    part.mountPoint = mount.point;
                    part.mountFs = mount.fs;
                    part.used = mount.used;
                    part.avail = mount.avail;
                    part.readOnly = mount.readOnly;
                    matched = true;
                    break;
                }
                if (matched) {
                    break;
                }
            }
        }
        if (matched) {
            continue;
        }

        // The whole disk is mounted rather than one of its partitions.  That
        // is how a ZFS pool on a bare device presents itself.
        for (Disk& disk : disks) {
            if (disk.name != base) {
                continue;
            }
            Partition whole;
            whole.index = 0;
            whole.name = disk.name;
            whole.device = "/dev/" + disk.name;
            whole.size = disk.size;
            whole.fsType = mount.fs;
            whole.mounted = true;
            whole.mountPoint = mount.point;
            whole.mountFs = mount.fs;
            whole.used = mount.used;
            whole.avail = mount.avail;
            whole.readOnly = mount.readOnly;
            disk.partitions.push_back(std::move(whole));
            std::sort(disk.partitions.begin(), disk.partitions.end(),
                      [](const Partition& a, const Partition& b) {
                          return a.offset < b.offset;
                      });
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Action helpers
// ---------------------------------------------------------------------------
std::string Explain(const CmdResult& result, const char* verb)
{
    const std::string output = Lower(result.output);
    if (Contains(output, "permission denied") ||
        Contains(output, "operation not permitted") ||
        Contains(output, "not in the sudoers") ||
        Contains(output, "a terminal is required") ||
        Contains(output, "a password is required") ||
        Contains(output, "authentication required") ||
        Contains(output, "no password was provided")) {
        return "权限不足：此操作需要管理员权限（需要配置免密码的 sudo 或 doas）。";
    }
    if (result.status == 127) {
        return std::string(verb) + "失败：找不到所需的系统命令。";
    }
    const std::string line = FirstLine(result.output);
    if (line.empty()) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s失败（错误码 %d）。", verb,
                      result.status);
        return buf;
    }
    return std::string(verb) + "失败：" + line;
}

std::string SafeName(std::string text)
{
    for (char& ch : text) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        // Leave non-ASCII bytes alone: a UTF-8 label is a perfectly good
        // directory name, and replacing every byte of one with '_' would turn
        // "数据" into "______".
        if (byte < 0x80 && std::isalnum(byte) == 0 && ch != '.' && ch != '_' &&
            ch != '-') {
            ch = '_';
        }
    }
    while (!text.empty() && text.front() == '.') {
        text.erase(text.begin());
    }
    if (text.empty()) {
        text = "disk";
    }
    return text;
}

std::string MountPointFor(const Partition& part)
{
    std::string base = part.label.empty() ? part.name : part.label;
    if (base.empty()) {
        base = part.device;
    }
    base = SafeName(base);
    std::string candidate = "/media/" + base;
    for (int suffix = 2; MountPointInUse(candidate) && suffix < 100; ++suffix) {
        candidate = "/media/" + base + "-" + std::to_string(suffix);
    }
    return candidate;
}

std::string FsToMountType(const std::string& fs)
{
    if (fs == "ufs") return "ufs";
    if (fs == "msdosfs" || fs == "fat" || fs == "fat32") return "msdosfs";
    if (fs == "ntfs") return "ntfs";
    if (fs == "exfat") return "exfat";
    if (fs == "ext2fs" || fs == "ext2" || fs == "ext3" || fs == "ext4") {
        return "ext2fs";
    }
    if (fs == "cd9660" || fs == "iso9660") return "cd9660";
    if (fs == "udf") return "udf";
    if (fs == "hfs" || fs == "hfs+") return "hfs";
    return std::string();
}

}  // namespace

// ---------------------------------------------------------------------------
// Struct helpers
// ---------------------------------------------------------------------------
double Partition::UsedFraction() const
{
    if (!mounted || used == 0) {
        return 0.0;
    }
    const uint64_t total = used + avail;
    if (total == 0) {
        return 0.0;
    }
    const double fraction = static_cast<double>(used) /
                            static_cast<double>(total);
    return fraction < 0.0 ? 0.0 : (fraction > 1.0 ? 1.0 : fraction);
}

int Disk::PartitionCount() const
{
    int count = 0;
    for (const Partition& part : partitions) {
        if (!part.freeSpace) {
            ++count;
        }
    }
    return count;
}

int Disk::MountedCount() const
{
    int count = 0;
    for (const Partition& part : partitions) {
        if (!part.freeSpace && part.mounted) {
            ++count;
        }
    }
    return count;
}

uint64_t Disk::MountedCapacity() const
{
    uint64_t total = 0;
    for (const Partition& part : partitions) {
        if (!part.freeSpace && part.mounted) {
            total += part.used + part.avail;
        }
    }
    return total;
}

// ---------------------------------------------------------------------------
// Load
// ---------------------------------------------------------------------------
bool Load(Snapshot& out)
{
    out = Snapshot();

    char buffer[1024] = { 0 };
    size_t length = sizeof(buffer) - 1;
    if (sysctlbyname("kern.disks", buffer, &length, nullptr, 0) != 0) {
        out.error = "无法从内核读取磁盘列表。";
        return false;
    }
    buffer[sizeof(buffer) - 1] = '\0';

    std::vector<std::string> names;
    {
        std::string current;
        for (const char* p = buffer; *p != '\0'; ++p) {
            if (std::isspace(static_cast<unsigned char>(*p)) != 0) {
                if (!current.empty()) {
                    names.push_back(current);
                    current.clear();
                }
            } else {
                current.push_back(*p);
            }
        }
        if (!current.empty()) {
            names.push_back(current);
        }
    }
    if (names.empty()) {
        out.error = "未发现磁盘。";
        return false;
    }

    const std::vector<MountEntry> mounts = ReadMounts();

    std::vector<Disk> result;
    result.reserve(names.size());
    for (const std::string& name : names) {
        Disk disk;
        disk.name = name;
        ReadDiskDescription(name, disk);
        ReadPartitionTable(name, disk);
        if (disk.size == 0) {
            // geom did not answer; gpart still gives the table's extent.
            uint64_t end = 0;
            for (const Partition& part : disk.partitions) {
                end = (std::max)(end, part.offset + part.size);
            }
            disk.size = end;
        }
        DetectAllFilesystems(disk);
        result.push_back(std::move(disk));
    }

    AttachMounts(result, mounts);

    std::sort(result.begin(), result.end(),
              [](const Disk& a, const Disk& b) { return a.name < b.name; });

    out.disks = std::move(result);
    return true;
}

// ---------------------------------------------------------------------------
// Mount type / hint
// ---------------------------------------------------------------------------
std::string MountType(const Partition& part)
{
    if (part.mounted || part.freeSpace) {
        return std::string();
    }
    std::string fs = part.fsType;
    if (fs.empty()) {
        // fstyp could not name it; the partition type still can.
        if (part.type == "efi") {
            fs = "msdosfs";
        } else if (part.type == "freebsd-ufs") {
            fs = "ufs";
        } else if (part.type == "linux-data") {
            fs = "ext2fs";
        }
    }
    if (fs == "swap" || fs == "zfs") {
        return std::string();
    }
    return FsToMountType(fs);
}

std::string MountHint(const Partition& part)
{
    if (part.mounted) {
        return "分区已经装载。";
    }
    if (part.type == "freebsd-swap" || part.fsType == "swap") {
        return "交换空间不能装载。";
    }
    if (part.fsType == "zfs" || part.type == "freebsd-zfs") {
        return "ZFS 存储池需要先用 zpool 导入，无法直接装载。";
    }
    if (!MountType(part).empty()) {
        return std::string();
    }
    if (part.fsType.empty()) {
        return "无法识别此分区的文件系统。";
    }
    return "暂不支持装载 " + part.fsType + " 文件系统。";
}

// ---------------------------------------------------------------------------
// Mount / unmount
// ---------------------------------------------------------------------------
bool Mount(const Partition& part, std::string& mountPoint, std::string& error)
{
    mountPoint.clear();
    error.clear();

    if (part.mounted) {
        error = "分区已经装载。";
        return false;
    }
    const std::string type = MountType(part);
    if (type.empty()) {
        error = MountHint(part);
        return false;
    }

    const std::string point = MountPointFor(part);
    struct stat before;
    const bool existed = stat(point.c_str(), &before) == 0 &&
                         S_ISDIR(before.st_mode);
    // The mount point may already exist (a stick mounted before), in which
    // case no privilege at all is needed to prepare it.  Only ask for the
    // privileged create when the plain one cannot do it.
    CmdResult makeDir = Run({ Tool("mkdir"), "-p", point });
    if (!makeDir.Ok()) {
        makeDir = RunPrivileged({ Tool("mkdir"), "-p", point });
    }
    struct stat st;
    if (!makeDir.Ok() || stat(point.c_str(), &st) != 0 ||
        !S_ISDIR(st.st_mode)) {
        error = Explain(makeDir, "创建装载点");
        return false;
    }

    std::vector<std::string> args = { Tool("mount"), "-t", type };
    std::vector<std::string> options;
    if (type == "ntfs") {
        // The base ntfs driver is read-only; say so rather than letting the
        // mount option surprise the user later.
        options.push_back("ro");
    }
    if (type == "msdosfs" || type == "exfat") {
        // These filesystems have no on-disk owners.  Mounted as root they
        // would be root-owned and the person who plugged the stick in could
        // not write to it; mount them as the user who asked instead.
        options.push_back("uid=" + std::to_string(getuid()));
        options.push_back("gid=" + std::to_string(getgid()));
    }
    if (!options.empty()) {
        std::string joined;
        for (const std::string& option : options) {
            if (!joined.empty()) {
                joined += ',';
            }
            joined += option;
        }
        args.push_back("-o");
        args.push_back(joined);
    }
    args.push_back(part.device);
    args.push_back(point);

    const CmdResult result = RunPrivileged(args);
    if (!result.Ok()) {
        error = Explain(result, "装载");
        // Do not leave the empty directory the failed mount was aiming at:
        // /media would otherwise fill with folders for partitions that were
        // never mounted successfully.
        if (!existed) {
            RunPrivileged({ Tool("rmdir"), point });
        }
        return false;
    }
    mountPoint = point;
    return true;
}

bool Unmount(const Partition& part, std::string& error)
{
    error.clear();
    if (!part.mounted || part.mountPoint.empty()) {
        error = "分区尚未装载。";
        return false;
    }
    if (part.mountPoint == "/" || part.mountPoint == "/usr" ||
        part.mountPoint == "/var" || part.mountPoint == "/tmp" ||
        part.mountPoint == "/home") {
        error = "系统正在使用的宗卷无法卸载。";
        return false;
    }

    const CmdResult result =
        RunPrivileged({ Tool("umount"), part.mountPoint });
    if (!result.Ok()) {
        const std::string output = Lower(result.output);
        if (Contains(output, "busy") || Contains(output, "device busy")) {
            error = "该宗卷正在使用，无法卸载。";
        } else {
            error = Explain(result, "卸载");
        }
        return false;
    }
    // The directory the app created for the mount is only a mount point; once
    // nothing is mounted there, an empty one has no reason to stay behind.
    // rmdir refuses a non-empty directory, so a mount point the user pointed
    // at their own files is left alone.
    CmdResult clean = Run({ Tool("rmdir"), part.mountPoint });
    if (!clean.Ok()) {
        RunPrivileged({ Tool("rmdir"), part.mountPoint });
    }
    return true;
}

// ---------------------------------------------------------------------------
// Presentation
// ---------------------------------------------------------------------------
std::string SizeText(uint64_t bytes)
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

std::string TypeText(const Partition& part)
{
    if (part.freeSpace) {
        return "可用空间";
    }
    const std::string& type = part.type;
    if (type == "efi") return "EFI 系统分区";
    if (type == "freebsd-boot") return "FreeBSD 引导";
    if (type == "freebsd-swap") return "FreeBSD 交换空间";
    if (type == "freebsd-ufs") return "FreeBSD UFS";
    if (type == "freebsd-zfs") return "FreeBSD ZFS";
    if (type == "freebsd") return "FreeBSD";
    if (type == "ms-basic-data") return "Windows 基本数据";
    if (type == "ms-ldm-data") return "Windows 动态磁盘";
    if (type == "ms-reserved") return "Microsoft 保留";
    if (type == "ms-recovery") return "Windows 恢复";
    if (type == "linux-data") return "Linux 数据";
    if (type == "linux-swap") return "Linux 交换空间";
    if (type == "linux-lvm") return "Linux LVM";
    if (type == "apple-hfs") return "Apple HFS";
    if (type == "apple-apfs") return "Apple APFS";
    if (type == "bios-boot") return "BIOS 引导";
    if (type == "mbr") return "MBR";
    if (type.empty()) {
        // Synthetic whole-disk row: the filesystem is all there is to name.
        if (part.fsType == "ufs") return "FreeBSD UFS";
        if (part.fsType == "msdosfs") return "FAT";
        if (part.fsType == "ntfs") return "NTFS";
        if (part.fsType == "exfat") return "exFAT";
        if (part.fsType == "ext2fs" || part.fsType == "ext4") return "Linux ext";
        if (part.fsType == "zfs") return "ZFS 存储池";
        return "整盘";
    }
    return type;
}

std::string StatusText(const Partition& part)
{
    if (part.freeSpace) {
        return "可用空间";
    }
    if (part.mounted) {
        std::string text = "已装载 · " + part.mountPoint;
        if (part.readOnly) {
            text += "（只读）";
        }
        return text;
    }
    if (part.type == "freebsd-swap" || part.fsType == "swap") {
        return "交换空间";
    }
    return "未装载";
}

std::string SchemeText(const Disk& disk)
{
    if (disk.scheme.empty()) {
        return "无分区表";
    }
    if (disk.scheme == "GPT") return "GPT";
    if (disk.scheme == "MBR") return "MBR";
    if (disk.scheme == "BSD") return "BSD";
    if (disk.scheme == "APM") return "APM";
    if (disk.scheme == "VTOC8") return "VTOC8";
    return disk.scheme;
}

}  // namespace disks
