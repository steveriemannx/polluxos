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
#include <unordered_set>

namespace space {
namespace {

const size_t   kMaxRows  = 1000;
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

}  // namespace

size_t MaxRows()
{
    return kMaxRows;
}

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
    m_all.clear();
    m_current = Item();
    m_haveCurrent = false;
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
    if (!m_haveCurrent) {
        return;
    }
    Item finished = std::move(m_current);
    m_current = Item();
    m_haveCurrent = false;

    // dirs counts the directory itself; a row's "N 项" means what is below it.
    if (finished.isDir) {
        if (finished.dirs > 0) {
            --finished.dirs;
        }
        finished.items = finished.files + finished.dirs;
    } else {
        finished.items = 0;
    }

    m_all.push_back(finished);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_completed.push_back(finished);
        m_live = Live();
        m_reading.clear();
    }
}

void Scanner::PublishLive(const std::string& reading)
{
    if (!m_haveCurrent) {
        return;
    }
    Live live;
    live.active = true;
    live.name = m_current.name;
    live.path = m_current.path;
    live.isDir = m_current.isDir;
    live.size = m_current.size;
    live.files = m_current.files;
    live.dirs = m_current.dirs;

    std::lock_guard<std::mutex> lock(m_mutex);
    m_live = std::move(live);
    m_reading = reading;
}

void Scanner::Finish(Result& result)
{
    std::sort(m_all.begin(), m_all.end(), LargerFirst);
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

        // A new top-level name means the previous child's subtree is complete
        // (fts walks depth-first), which is the point the window can show it.
        if (!m_haveCurrent || m_current.name != top) {
            PublishCurrent();
            m_current = Item();
            m_current.name = top;
            m_current.path = prefix + top;
            m_current.isDir = (info == FTS_D);
            m_current.isSymlink = (info == FTS_SL || info == FTS_SLNONE);
            m_current.mtime = static_cast<long long>(st->st_mtime);
            m_haveCurrent = true;
        }

        bool countBytes = true;
        if (S_ISREG(st->st_mode) && st->st_nlink > 1) {
            const FileId id{ st->st_dev, st->st_ino };
            if (!countedLinks.insert(id).second) {
                countBytes = false;
            }
        }
        const uint64_t bytes = countBytes ? AllocatedBytes(*st) : 0ULL;
        m_current.size += bytes;
        if (countBytes) {
            m_current.apparent +=
                static_cast<uint64_t>(st->st_size > 0 ? st->st_size : 0);
        }

        const bool isDir = S_ISDIR(st->st_mode);
        if (isDir) {
            ++m_current.dirs;
            ++result.dirs;
            m_dirs.fetch_add(1, std::memory_order_relaxed);
        } else {
            ++m_current.files;
            ++result.files;
            m_files.fetch_add(1, std::memory_order_relaxed);
        }
        if (static_cast<long long>(st->st_mtime) > m_current.mtime) {
            m_current.mtime = static_cast<long long>(st->st_mtime);
        }
        result.total += bytes;
        m_bytes.fetch_add(bytes, std::memory_order_relaxed);

        if (!isDir) {
            // A *top-level* file or symlink is its own subtree and is finished
            // on sight.  A file further down must NOT be published: its
            // top-level parent is still being accumulated, and publishing here
            // would turn every file in the tree into its own row.
            if (slash == std::string::npos) {
                PublishCurrent();
            }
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

bool LargerFirst(const Item& a, const Item& b)
{
    if (a.size != b.size) {
        return a.size > b.size;
    }
    if (a.isDir != b.isDir) {
        return a.isDir;
    }
    return a.name < b.name;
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
