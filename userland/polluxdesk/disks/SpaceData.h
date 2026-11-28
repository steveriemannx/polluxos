#ifndef EXAMPLES_POLLUXDESK_DISKS_SPACE_DATA_H_
#define EXAMPLES_POLLUXDESK_DISKS_SPACE_DATA_H_

// Recursive directory sizes for the disk manager's file-space view.
//
// DiskSweeper-style: point it at a directory, walk the whole subtree once with
// fts(3), and report every immediate child with the total size of everything
// below it -- files and folders ranked by how much room they take.  That is
// what answers "what is filling this disk", which a plain file browser (and
// `ls`) cannot.
//
// The walk runs on its own thread: a directory like / can hold hundreds of
// thousands of entries, and the window must keep painting while it is read.
// The UI polls Progress() for the status line and TakeResult() once the walk
// finishes.  The scanner never follows symlinks and never crosses a mount
// point (FTS_XDEV), so a scan of / does not wander into /tmp, /dev or any
// other filesystem.
//
// No dui types here; the catalog can be exercised by a small standalone
// program the same way DisksData can.

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace space {

/** One immediate child of the scanned directory, with its whole subtree
 *  folded into @p size. */
struct Item
{
    std::string name;
    std::string path;
    bool        isDir = false;
    bool        isSymlink = false;
    uint64_t    size = 0;        // allocated bytes (st_blocks * 512), du-style
    uint64_t    apparent = 0;    // st_size sum, for the tooltip
    uint64_t    items = 0;       // files+directories below a directory
    uint64_t    files = 0;       // regular files below a directory
    uint64_t    dirs = 0;        // directories below a directory
    long long   mtime = 0;
};

struct Result
{
    std::string       path;
    std::vector<Item> items;     // sorted largest first
    uint64_t          total = 0; // allocated bytes under @p path
    uint64_t          files = 0;
    uint64_t          dirs = 0;
    uint64_t          denied = 0;
    bool              cancelled = false;
    bool              truncated = false;
    std::string       error;
};

struct Progress
{
    uint64_t    files = 0;
    uint64_t    dirs = 0;
    uint64_t    bytes = 0;
    std::string current;
    bool        running = false;
};

/** One walk at a time.  Start() while a walk is running cancels and joins it
 *  first; the destructor does the same, so a closing window never outlives the
 *  thread that is reading the disk. */
class Scanner
{
public:
    Scanner() = default;
    ~Scanner();

    Scanner(const Scanner&) = delete;
    Scanner& operator=(const Scanner&) = delete;

    void Start(const std::string& path);
    void Cancel();
    /** Cancel and join; safe to call more than once. */
    void Shutdown();

    bool Running() const { return m_running.load(); }

    Progress GetProgress() const;

    /** True exactly once per finished walk; @p out receives the result. */
    bool TakeResult(Result& out);

private:
    void ThreadMain(std::string path);
    void Finish(Result& result);

    std::thread          m_thread;
    std::atomic<bool>    m_cancel{ false };
    std::atomic<bool>    m_running{ false };
    std::atomic<uint64_t> m_files{ 0 };
    std::atomic<uint64_t> m_dirs{ 0 };
    std::atomic<uint64_t> m_bytes{ 0 };

    mutable std::mutex m_mutex;
    std::string        m_current;
    std::unique_ptr<Result> m_result;
    bool               m_hasResult = false;
};

/** Largest-first ordering, the way both DiskSweeper and `du | sort -n` show a
 *  directory.  Exposed so the window can sort a result it already owns. */
bool LargerFirst(const Item& a, const Item& b);

}  // namespace space

#endif  // EXAMPLES_POLLUXDESK_DISKS_SPACE_DATA_H_
