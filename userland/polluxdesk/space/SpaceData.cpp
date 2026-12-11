#include "SpaceData.h"

#include <fts.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <climits>
#include <cstdlib>
#include <unordered_set>

namespace space {
namespace {

const size_t kMaxRows = 1000;
// The budget is per walk.  A node is roughly 90 bytes plus the name, so this
// is tens of megabytes at worst; a walk of / that keeps going would otherwise
// pin the whole machine's directory tree in the window.
const size_t kMaxNodes = 500000;

// Entries read between two "live" publishes: small enough that the footer
// moves while a big subtree is being read, large enough that the mutex is not
// taken once per file.
const uint64_t kLiveEvery = 64;

uint64_t AllocatedBytes(const struct stat& st)
{
    // st_blocks is in 512-byte units on FreeBSD and already includes sparse
    // holes correctly, which is what "space used on disk" means.
    if (st.st_blocks > 0) {
        return static_cast<uint64_t>(st.st_blocks) * 512ULL;
    }
    return st.st_size > 0 ? static_cast<uint64_t>(st.st_size) : 0ULL;
}

struct FileId
{
    dev_t dev = 0;
    ino_t ino = 0;

    bool operator==(const FileId& other) const
    {
        return dev == other.dev && ino == other.ino;
    }
};

struct FileIdHash
{
    size_t operator()(const FileId& id) const
    {
        // dev/ino are both integers; mixing them is enough for a set whose
        // only job is to answer "was this link already counted".
        return static_cast<size_t>(id.ino) * 2654435761u ^
               static_cast<size_t>(id.dev);
    }
};

std::string ErrnoText()
{
    return std::strerror(errno);
}

/** Largest-first ordering, the way both DiskSweeper and `du | sort -n` show a
 *  directory.  A folder wins a tie against a file, then the name breaks it so
 *  the order is stable. */
bool LargerFirst(const Entry& a, const Entry& b)
{
    if (a.size != b.size) {
        return a.size > b.size;
    }
    if (a.isDir != b.isDir) {
        return a.isDir;
    }
    return a.name < b.name;
}

bool LargerFirstItem(const Item& a, const Item& b)
{
    if (a.size != b.size) {
        return a.size > b.size;
    }
    if (a.isDir != b.isDir) {
        return a.isDir;
    }
    return a.name < b.name;
}

/** Turn the build-time child lists (firstChild/nextSibling) into the immutable
 *  per-directory ranges the window reads: largest first, capped at MaxRows.
 *  Called once per published subtree, after every size is final. */
void FinalizeFolder(Folder& folder)
{
    std::vector<uint32_t> children;
    for (uint32_t node = 0; node < folder.entries.size(); ++node) {
        Entry& entry = folder.entries[node];
        if (!entry.isDir) {
            continue;
        }
        children.clear();
        for (uint32_t child = entry.firstChild; child != kNoNode;
             child = folder.entries[child].nextSibling) {
            children.push_back(child);
        }
        std::sort(children.begin(), children.end(),
                  [&folder](uint32_t a, uint32_t b) {
                      return LargerFirst(folder.entries[a],
                                         folder.entries[b]);
                  });
        entry.firstChild = static_cast<uint32_t>(folder.order.size());
        if (children.size() > kMaxRows) {
            children.resize(kMaxRows);
            entry.truncated = true;
        }
        entry.childCount = static_cast<uint32_t>(children.size());
        folder.order.insert(folder.order.end(), children.begin(),
                            children.end());
    }
}

}  // namespace

size_t MaxRows()
{
    return kMaxRows;
}

size_t MaxNodes()
{
    // The cap can be lowered for a test run (POLLUX_SPACE_MAX_NODES=2000) so
    // the "structure was dropped" path is reachable without walking a whole
    // filesystem first.
    if (const char* value = std::getenv("POLLUX_SPACE_MAX_NODES");
        value != nullptr && value[0] != '\0') {
        const long long parsed = std::strtoll(value, nullptr, 10);
        if (parsed > 0 && parsed < static_cast<long long>(kMaxNodes)) {
            return static_cast<size_t>(parsed);
        }
    }
    return kMaxNodes;
}

// ---------------------------------------------------------------------------
// Folder
// ---------------------------------------------------------------------------
size_t Folder::ChildCount(uint32_t node) const
{
    if (node >= entries.size()) {
        return 0;
    }
    return entries[node].childCount;
}

uint32_t Folder::ChildAt(uint32_t node, size_t index) const
{
    if (node >= entries.size()) {
        return kNoNode;
    }
    const Entry& entry = entries[node];
    if (index >= entry.childCount) {
        return kNoNode;
    }
    const size_t offset = static_cast<size_t>(entry.firstChild) + index;
    if (offset >= order.size()) {
        return kNoNode;
    }
    return order[offset];
}

std::string Folder::PathOf(uint32_t node) const
{
    if (node >= entries.size()) {
        return path;
    }
    std::string tail;
    uint32_t current = node;
    while (current != kNoNode && current != 0) {
        const Entry& entry = entries[current];
        tail = "/" + entry.name + tail;
        current = entry.parent;
    }
    return path + tail;
}

// ---------------------------------------------------------------------------
// Scanner
// ---------------------------------------------------------------------------
Scanner::~Scanner()
{
    Shutdown();
}

void Scanner::Start(const std::string& path)
{
    Cancel();
    if (m_thread.joinable()) {
        m_thread.join();
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_result.reset();
        m_hasResult = false;
        m_reading.clear();
        m_live = Live();
        m_completed.clear();
    }
    m_nodes.clear();
    m_dirStack.clear();
    m_nodeBudget = MaxNodes();
    m_detailsTruncated = false;
    m_truncatedSubtree = false;
    m_haveCurrent = false;
    m_currentPath.clear();
    m_cancel.store(false);
    m_files.store(0);
    m_dirs.store(0);
    m_bytes.store(0);
    m_running.store(true);
    m_thread = std::thread(&Scanner::ThreadMain, this, path);
}

void Scanner::Cancel()
{
    m_cancel.store(true);
}

void Scanner::Shutdown()
{
    Cancel();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

Progress Scanner::GetProgress() const
{
    Progress progress;
    progress.files = m_files.load();
    progress.dirs = m_dirs.load();
    progress.bytes = m_bytes.load();
    progress.running = m_running.load();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        progress.current = m_reading;
    }
    return progress;
}

Live Scanner::GetLive() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_live;
}

size_t Scanner::TakeCompleted(std::vector<Item>& out)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_completed.empty()) {
        return 0;
    }
    const size_t count = m_completed.size();
    out.reserve(out.size() + count);
    for (Item& item : m_completed) {
        out.push_back(std::move(item));
    }
    m_completed.clear();
    return count;
}

bool Scanner::TakeResult(Result& out)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_hasResult || m_result == nullptr) {
        return false;
    }
    out = std::move(*m_result);
    m_result.reset();
    m_hasResult = false;
    return true;
}

void Scanner::PublishCurrent()
{
    if (!m_haveCurrent || m_nodes.empty()) {
        m_haveCurrent = false;
        return;
    }

    const Entry& root = m_nodes[0];
    Item item;
    item.name = root.name;
    item.path = m_currentPath;
    item.isDir = root.isDir;
    item.isSymlink = root.isSymlink;
    item.size = root.size;
    item.apparent = root.apparent;
    item.files = root.files;
    item.dirs = root.isDir && root.dirs > 0 ? root.dirs - 1 : 0;
    item.items = item.files + item.dirs;
    item.mtime = root.mtime;

    if (item.isDir) {
        auto folder = std::make_shared<Folder>();
        folder->path = item.path;
        folder->truncated = m_truncatedSubtree;
        folder->entries = std::move(m_nodes);
        FinalizeFolder(*folder);
        item.folder = std::move(folder);
        if (m_truncatedSubtree) {
            m_detailsTruncated = true;
        }
    } else {
        m_nodes.clear();
    }

    m_all.push_back(item);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_completed.push_back(std::move(item));
        m_live = Live();
        m_reading.clear();
    }

    m_nodes.clear();
    m_dirStack.clear();
    m_haveCurrent = false;
    m_currentPath.clear();
    m_truncatedSubtree = false;
}

void Scanner::PublishLive(const std::string& reading)
{
    if (!m_haveCurrent || m_nodes.empty()) {
        return;
    }
    const Entry& root = m_nodes[0];

    Live live;
    live.active = true;
    live.name = root.name;
    live.path = m_currentPath;
    live.isDir = root.isDir;
    live.size = root.size;
    live.files = root.files;
    live.dirs = root.isDir && root.dirs > 0 ? root.dirs - 1 : 0;

    std::lock_guard<std::mutex> lock(m_mutex);
    m_live = std::move(live);
    m_reading = reading;
}

void Scanner::Finish(Result& result)
{
    result.detailsTruncated = m_detailsTruncated;
    std::sort(m_all.begin(), m_all.end(), LargerFirstItem);
    result.found = m_all.size();
    if (m_all.size() > kMaxRows) {
        m_all.resize(kMaxRows);
        result.truncated = true;
    }
    result.items = std::move(m_all);
    m_all.clear();

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_result = std::make_unique<Result>(std::move(result));
        m_hasResult = true;
        m_reading.clear();
        m_live = Live();
    }
    m_running.store(false);
}

void Scanner::ThreadMain(std::string path)
{
    const auto began = std::chrono::steady_clock::now();
    Result result;
    result.path = path;

    struct stat rootStat;
    if (stat(path.c_str(), &rootStat) != 0) {
        result.error = "无法读取 " + path + "：" + ErrnoText();
        Finish(result);
        return;
    }
    if (!S_ISDIR(rootStat.st_mode)) {
        result.error = path + " 不是文件夹。";
        Finish(result);
        return;
    }

    char* paths[2] = { path.data(), nullptr };
    FTS* fts = fts_open(paths, FTS_PHYSICAL | FTS_XDEV | FTS_NOCHDIR, nullptr);
    if (fts == nullptr) {
        result.error = "无法遍历 " + path + "：" + ErrnoText();
        Finish(result);
        return;
    }

    std::string prefix = path;
    if (prefix.empty() || prefix.back() != '/') {
        prefix += '/';
    }

    // Start a new top-level item.  The node budget may already be exhausted;
    // the item itself is still recorded so its size and row stay exact, it
    // just has no structure below it.
    auto beginItem = [this, &prefix](const std::string& name, bool isDir,
                                     bool isSymlink, const struct stat& st) {
        m_nodes.clear();
        m_dirStack.clear();
        m_truncatedSubtree = false;

        Entry root;
        root.name = name;
        root.isDir = isDir;
        root.isSymlink = isSymlink;
        root.mtime = static_cast<long long>(st.st_mtime);
        m_nodes.push_back(std::move(root));
        if (m_nodeBudget > 0) {
            --m_nodeBudget;
        } else {
            m_truncatedSubtree = true;
        }

        m_haveCurrent = true;
        m_currentPath = prefix + name;
    };

    auto addNode = [this](uint32_t parent, const std::string& name, bool isDir,
                          bool isSymlink,
                          const struct stat& st) -> uint32_t {
        if (m_nodeBudget == 0) {
            m_truncatedSubtree = true;
            return kNoNode;
        }
        Entry entry;
        entry.name = name;
        entry.parent = parent;
        entry.isDir = isDir;
        entry.isSymlink = isSymlink;
        entry.mtime = static_cast<long long>(st.st_mtime);

        const uint32_t index = static_cast<uint32_t>(m_nodes.size());
        m_nodes.push_back(std::move(entry));
        --m_nodeBudget;
        if (parent != kNoNode && parent < index) {
            Entry& parentEntry = m_nodes[parent];
            m_nodes[index].nextSibling = parentEntry.firstChild;
            parentEntry.firstChild = index;
        }
        return index;
    };

    std::unordered_set<FileId, FileIdHash> countedLinks;
    uint64_t seen = 0;

    FTSENT* entry = nullptr;
    while ((entry = fts_read(fts)) != nullptr) {
        if (m_cancel.load()) {
            result.cancelled = true;
            break;
        }
        if (entry->fts_level == 0) {
            continue;   // the directory being scanned itself
        }
        const int info = entry->fts_info;
        if (info == FTS_DP || info == FTS_DOT || info == FTS_INIT) {
            continue;
        }
        if (info == FTS_DNR || info == FTS_ERR || info == FTS_NS) {
            ++result.denied;
            continue;
        }

        const struct stat* st = entry->fts_statp;
        if (st == nullptr || entry->fts_path == nullptr) {
            ++result.denied;
            continue;
        }

        const std::string full(entry->fts_path);
        if (full.size() <= prefix.size() ||
            full.compare(0, prefix.size(), prefix) != 0) {
            ++result.denied;
            continue;
        }
        const std::string relative = full.substr(prefix.size());
        const size_t slash = relative.find('/');
        const std::string top = slash == std::string::npos
                                    ? relative
                                    : relative.substr(0, slash);
        if (top.empty()) {
            continue;
        }

        const int level = entry->fts_level;
        const bool isDir = (info == FTS_D);
        const bool isSymlink = (info == FTS_SL || info == FTS_SLNONE);
        // A new top-level name means the previous child's subtree is complete
        // (fts walks depth-first), which is the point the window can show it
        // and everything below it.
        const bool newTop =
            !m_haveCurrent || m_nodes.empty() || m_nodes[0].name != top;
        if (newTop) {
            PublishCurrent();
            beginItem(top, isDir, isSymlink, *st);
        }

        uint32_t node = kNoNode;
        if (newTop) {
            node = 0;
        } else {
            // m_dirStack holds the recorded node of every ancestor.  A level
            // whose directory was not recorded (budget or read error) is
            // kNoNode and simply contributes nothing.
            if (m_dirStack.size() < static_cast<size_t>(level - 1)) {
                m_dirStack.resize(static_cast<size_t>(level - 1), kNoNode);
            } else {
                m_dirStack.resize(static_cast<size_t>(level - 1));
            }
            const uint32_t parent =
                m_dirStack.empty() ? kNoNode : m_dirStack.back();
            node = addNode(parent, entry->fts_name, isDir, isSymlink, *st);
        }

        bool countBytes = true;
        if (S_ISREG(st->st_mode) && st->st_nlink > 1) {
            const FileId id{ st->st_dev, st->st_ino };
            if (!countedLinks.insert(id).second) {
                countBytes = false;
            }
        }
        const uint64_t bytes = countBytes ? AllocatedBytes(*st) : 0ULL;
        const uint64_t apparent =
            countBytes && st->st_size > 0
                ? static_cast<uint64_t>(st->st_size)
                : 0ULL;
        const long long mtime = static_cast<long long>(st->st_mtime);

        if (node != kNoNode) {
            Entry& self = m_nodes[node];
            self.size += bytes;
            self.apparent += apparent;
            if (mtime > self.mtime) {
                self.mtime = mtime;
            }
            if (isDir) {
                // dirs counts the directory itself; the entry's Items() takes
                // it back out.
                ++self.dirs;
            }
        }
        // Every recorded ancestor on the path grows by this entry.  The stack
        // is the ancestor path only -- the entry itself is not in it yet.
        for (uint32_t ancestor : m_dirStack) {
            if (ancestor == kNoNode) {
                continue;
            }
            Entry& nodeEntry = m_nodes[ancestor];
            nodeEntry.size += bytes;
            nodeEntry.apparent += apparent;
            if (mtime > nodeEntry.mtime) {
                nodeEntry.mtime = mtime;
            }
            if (isDir) {
                ++nodeEntry.dirs;
            } else {
                ++nodeEntry.files;
            }
        }

        if (isDir) {
            m_dirStack.push_back(node);
        }

        if (isDir) {
            ++result.dirs;
            m_dirs.fetch_add(1, std::memory_order_relaxed);
        } else {
            // A hard link already counted elsewhere is still a file entry; it
            // just does not add to the byte total.
            ++result.files;
            m_files.fetch_add(1, std::memory_order_relaxed);
        }
        result.total += bytes;
        m_bytes.fetch_add(bytes, std::memory_order_relaxed);

        // A top-level file or symlink is its own subtree and is finished on
        // sight.  A file further down must not be published: its top-level
        // parent is still being accumulated.
        if (newTop && !isDir) {
            PublishCurrent();
        }
        if ((++seen % kLiveEvery) == 0) {
            PublishLive(full);
        }
    }
    fts_close(fts);
    PublishCurrent();

    result.seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - began)
            .count();
    Finish(result);
}

std::string NormalizePath(std::string path)
{
    if (path.empty()) {
        return "/";
    }
    if (path.front() != '/') {
        char cwd[PATH_MAX] = { 0 };
        if (getcwd(cwd, sizeof(cwd)) != nullptr) {
            path = std::string(cwd) + "/" + path;
        } else {
            path = "/" + path;
        }
    }

    // Collapse runs of '/', drop "/./", and trim a trailing '/'.
    std::string out;
    out.reserve(path.size());
    size_t i = 0;
    while (i < path.size()) {
        if (path[i] == '/') {
            while (i < path.size() && path[i] == '/') {
                ++i;
            }
            out += '/';
        } else if (path[i] == '.' &&
                   (i + 1 == path.size() || path[i + 1] == '/')) {
            ++i;
        } else {
            out += path[i++];
        }
    }
    while (out.size() > 1 && out.back() == '/') {
        out.pop_back();
    }
    return out.empty() ? "/" : out;
}

}  // namespace space
