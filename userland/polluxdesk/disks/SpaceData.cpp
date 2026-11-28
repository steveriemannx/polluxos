#include "SpaceData.h"

#include <fts.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace space {
namespace {

// A cap on what the window has to build.  The walk still totals every entry;
// only the row list is shortened, and the window says when it was.
const size_t kMaxItems = 4000;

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
        m_current.clear();
    }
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
        progress.current = m_current;
    }
    return progress;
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

void Scanner::Finish(Result& result)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_result = std::make_unique<Result>(std::move(result));
        m_hasResult = true;
        m_current.clear();
    }
    m_running.store(false);
}

void Scanner::ThreadMain(std::string path)
{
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

    char* paths[2] = { const_cast<char*>(path.c_str()), nullptr };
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

    std::unordered_map<std::string, size_t> index;
    index.reserve(256);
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

        size_t itemIndex = 0;
        auto found = index.find(top);
        if (found == index.end()) {
            Item item;
            item.name = top;
            item.path = prefix + top;
            item.isDir = (info == FTS_D);
            item.isSymlink = (info == FTS_SL || info == FTS_SLNONE);
            item.mtime = static_cast<long long>(st->st_mtime);
            itemIndex = result.items.size();
            result.items.push_back(std::move(item));
            index.emplace(top, itemIndex);
        } else {
            itemIndex = found->second;
        }
        Item& item = result.items[itemIndex];

        bool countBytes = true;
        if (S_ISREG(st->st_mode) && st->st_nlink > 1) {
            const FileId id{ st->st_dev, st->st_ino };
            if (!countedLinks.insert(id).second) {
                countBytes = false;
            }
        }
        const uint64_t bytes = countBytes ? AllocatedBytes(*st) : 0ULL;
        item.size += bytes;
        if (countBytes) {
            item.apparent += static_cast<uint64_t>(st->st_size > 0 ? st->st_size : 0);
        }
        if (S_ISDIR(st->st_mode)) {
            ++item.dirs;
            ++result.dirs;
            m_dirs.fetch_add(1, std::memory_order_relaxed);
        } else {
            ++item.files;
            ++result.files;
            m_files.fetch_add(1, std::memory_order_relaxed);
        }
        if (static_cast<long long>(st->st_mtime) > item.mtime) {
            item.mtime = static_cast<long long>(st->st_mtime);
        }
        result.total += bytes;
        m_bytes.fetch_add(bytes, std::memory_order_relaxed);

        if ((++seen & 0xFF) == 0) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_current = full;
        }
    }
    fts_close(fts);

    if (!result.cancelled) {
        for (Item& item : result.items) {
            if (item.isDir) {
                // dirs counted the directory itself; the row's "N items" and
                // "N folders" mean what is below it.
                if (item.dirs > 0) {
                    --item.dirs;
                }
                item.items = item.files + item.dirs;
            } else {
                item.items = 0;
            }
        }
        std::sort(result.items.begin(), result.items.end(), LargerFirst);
        if (result.items.size() > kMaxItems) {
            result.items.resize(kMaxItems);
            result.truncated = true;
        }
    }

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

}  // namespace space
