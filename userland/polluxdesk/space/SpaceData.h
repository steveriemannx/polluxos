#ifndef EXAMPLES_POLLUXDESK_SPACE_SPACE_DATA_H_
#define EXAMPLES_POLLUXDESK_SPACE_SPACE_DATA_H_

// Progressive directory-size walk for the PolluxOS file scanner.
//
// The old file-space view in the disk manager only published a result once the
// whole tree had been read, so a scan of a big folder showed one grey line for
// minutes and then a table all at once.  This scanner is built the other way
// round: it hands the window every top-level child the moment that child's
// subtree is finished, plus a running "live" reading of the child it is
// currently inside.  The window can then fill its table while the walk is
// still going, which is what makes a slow scan look like work instead of a
// freeze.
//
// The walk still runs on its own thread: a folder like / can hold hundreds of
// thousands of entries and the window must keep painting while it is read.
// Nothing here has dui types, so the data path can be exercised by a small
// standalone program.
//
// fts(3) walks depth-first, so a top-level child is complete exactly when the
// next top-level child appears (or when the walk ends).  That is the boundary
// this file publishes on -- no guessing, no partial sizes in the finished
// rows.
//
// The scanner never follows symlinks and never crosses a mount point
// (FTS_PHYSICAL | FTS_XDEV), so scanning / does not wander into /tmp, /dev or
// any other filesystem.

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
    uint64_t    items = 0;       // files + folders below a directory
    uint64_t    files = 0;       // regular files below a directory
    uint64_t    dirs = 0;        // directories below a directory
    long long   mtime = 0;
};

/** Counters for the status bar. */
struct Progress
{
    uint64_t    files = 0;
    uint64_t    dirs = 0;
    uint64_t    bytes = 0;
    std::string current;         // entry being read
    bool        running = false;
};

/** The top-level child being walked right now: its row is not finished yet, so
 *  the window shows it in a footer line instead of in the ranked table. */
struct Live
{
    bool        active = false;
    std::string name;
    std::string path;
    bool        isDir = false;
    uint64_t    size = 0;
    uint64_t    files = 0;
    uint64_t    dirs = 0;
};

struct Result
{
    std::string       path;
    std::vector<Item> items;     // sorted largest first, capped at MaxRows()
    uint64_t          total = 0; // allocated bytes under @p path
    uint64_t          files = 0;
    uint64_t          dirs = 0;
    uint64_t          denied = 0;
    size_t            found = 0; // top-level children seen, before the cap
    double            seconds = 0.0;
    bool              cancelled = false;
    bool              truncated = false;
    std::string       error;
};

/** How many rows the window will ever build.  A folder with 4000 children
 *  makes a table nobody scrolls; the count is still exact, the tail is not
 *  listed.  Also keeps the one-shot table build small. */
size_t MaxRows();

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
    /** The child being walked, with numbers as of the last publish. */
    Live GetLive() const;

    /** Moves the children finished since the last call into @p out and returns
     *  how many were added.  Safe to call while the walk runs. */
    size_t TakeCompleted(std::vector<Item>& out);

    /** True exactly once per finished walk; @p out receives the result. */
    bool TakeResult(Result& out);

private:
    void ThreadMain(std::string path);
    void PublishCurrent();
    /** Publish the child being walked, with @p reading as the entry most
     *  recently read.  Called from the walk thread every kLiveEvery entries. */
    void PublishLive(const std::string& reading);
    void Finish(Result& result);

    std::thread           m_thread;
    std::atomic<bool>     m_cancel{ false };
    std::atomic<bool>     m_running{ false };
    std::atomic<uint64_t> m_files{ 0 };
    std::atomic<uint64_t> m_dirs{ 0 };
    std::atomic<uint64_t> m_bytes{ 0 };

    // Worker-only state (no lock needed: only the walk thread touches it).
    std::vector<Item> m_all;
    Item              m_current;
    bool              m_haveCurrent = false;

    mutable std::mutex      m_mutex;
    std::string             m_reading;      // path of the entry being read
    Live                    m_live;
    std::vector<Item>       m_completed;    // finished, not yet taken
    std::unique_ptr<Result> m_result;
    bool                    m_hasResult = false;
};

/** Largest-first ordering, the way both DiskSweeper and `du | sort -n` show a
 *  directory. */
bool LargerFirst(const Item& a, const Item& b);

/** A path with `//`, `/.` and a trailing slash removed; stays absolute. */
std::string NormalizePath(std::string path);

}  // namespace space

#endif  // EXAMPLES_POLLUXDESK_SPACE_SPACE_DATA_H_
