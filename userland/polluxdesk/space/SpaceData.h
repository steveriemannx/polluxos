#ifndef EXAMPLES_POLLUXDESK_SPACE_SPACE_DATA_H_
#define EXAMPLES_POLLUXDESK_SPACE_SPACE_DATA_H_

// Directory-size walk for the PolluxOS file scanner.
//
// The scanner answers two questions with one walk:
//
//   * what is filling this folder, and
//   * what is filling *the folder inside it* -- without reading the disk again.
//
// The first version only published the scanned folder's immediate children, so
// clicking into one of them threw the walk away and started another.  A tree
// that takes a minute to read then took a minute per level.  This version keeps
// the tree it reads: every directory's children are recorded with the size of
// their whole subtree, ranked largest first.  Opening a folder is a lookup
// into the finished tree, not another walk.
//
// fts(3) walks depth-first, so a top-level child is complete exactly when the
// next top-level name appears (or when the walk ends).  Each completed child is
// published the moment it is finished, together with its whole subtree, which
// is what lets the window fill a column while the walk is still going and lets
// a column that is already on screen open at once.
//
// The scanner never follows symlinks and never crosses a mount point
// (FTS_PHYSICAL | FTS_XDEV), so scanning / does not wander into /tmp, /dev or
// any other filesystem.
//
// Memory is bounded twice: MaxRows() children are listed for any one folder
// (the rest are still counted in its size), and MaxNodes() tree nodes are kept
// per walk.  A folder past the node budget still reports its true size; only
// the structure below it is dropped, and the window says so.

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace space {

/** "No node": the parent of a tree root, a missing child link. */
constexpr uint32_t kNoNode = 0xFFFFFFFFu;

/** One entry of the tree: a file, a symlink or a directory.  A directory's
 *  @c size, @c files and @c dirs already include everything below it. */
struct Entry
{
    std::string name;
    uint64_t    size = 0;        // allocated bytes (st_blocks * 512), du-style
    uint64_t    apparent = 0;    // st_size sum, for the tooltip
    uint64_t    files = 0;       // regular files below a directory
    uint64_t    dirs = 0;        // directories below, including a directory itself
    long long   mtime = 0;
    uint32_t    parent = kNoNode;
    uint32_t    firstChild = kNoNode;  // build list, then offset into order
    uint32_t    childCount = 0;
    uint32_t    nextSibling = kNoNode; // build list only
    bool        isDir = false;
    bool        isSymlink = false;
    bool        truncated = false;     // more children than MaxRows()

    /** Entries below a directory, the way a row's "N 项" reads. */
    uint64_t Items() const
    {
        return files + (isDir && dirs > 0 ? dirs - 1 : 0);
    }
};

/** One scanned subtree.  entries[0] is the folder itself, and every directory
 *  points at a contiguous range of @c order that is its children, largest
 *  first.  The class is immutable once the Scanner has published it, so a
 *  window can keep a shared_ptr and open any level of it without locking. */
class Folder
{
public:
    typedef std::shared_ptr<const Folder> Ptr;

    const std::string& Path() const { return path; }
    size_t Count() const { return entries.size(); }
    /** The entry at @p node; the caller must keep it in range. */
    const Entry& At(uint32_t node) const { return entries[node]; }
    size_t ChildCount(uint32_t node) const;
    /** Index of the @p index'th child of @p node, or kNoNode when it is out of
     *  range.  The order is already sorted by size. */
    uint32_t ChildAt(uint32_t node, size_t index) const;
    /** Absolute path of @p node. */
    std::string PathOf(uint32_t node) const;
    /** The node budget or the row cap dropped part of this subtree. */
    bool Truncated() const { return truncated; }

    // Built by the Scanner; public so the walk does not need to be a friend of
    // the data it publishes.
    std::string           path;
    std::vector<Entry>    entries;
    std::vector<uint32_t> order;
    bool                  truncated = false;
};

/** One immediate child of the scanned folder, published as the walk finishes
 *  it.  A directory carries the whole subtree it owns, so the row can be
 *  opened at once. */
struct Item
{
    std::string                name;
    std::string                path;
    bool                       isDir = false;
    bool                       isSymlink = false;
    uint64_t                   size = 0;
    uint64_t                   apparent = 0;
    uint64_t                   items = 0;   // files + folders below
    uint64_t                   files = 0;
    uint64_t                   dirs = 0;
    long long                  mtime = 0;
    std::shared_ptr<const Folder> folder;   // directories only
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
 *  the window shows it in a footer line instead of in the ranked list. */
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
    bool              truncated = false;        // rows capped at MaxRows()
    bool              detailsTruncated = false; // tree capped at MaxNodes()
    std::string       error;
};

/** How many rows a folder lists at most.  A folder with 4000 children makes a
 *  column nobody scrolls; the count is still exact and the tail is folded into
 *  the folder's size, it is just not listed. */
size_t MaxRows();

/** How many tree nodes one walk keeps.  Past this the sizes stay exact, but the
 *  structure below the last recorded folder is dropped (see Folder::Truncated).
 *  This is what keeps a walk of / from pinning hundreds of megabytes. */
size_t MaxNodes();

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
    std::vector<Item>     m_all;         // every finished top-level child
    std::vector<Entry>    m_nodes;       // the subtree being finished
    std::vector<uint32_t> m_dirStack;    // recorded node per fts level
    size_t                m_nodeBudget = 0;
    bool                  m_detailsTruncated = false;
    bool                  m_truncatedSubtree = false;
    bool                  m_haveCurrent = false;
    std::string           m_currentPath;

    mutable std::mutex      m_mutex;
    std::string             m_reading;      // path of the entry being read
    Live                    m_live;
    std::vector<Item>       m_completed;    // finished, not yet taken
    std::unique_ptr<Result> m_result;
    bool                    m_hasResult = false;
};

/** A path with `//`, `/.` and a trailing slash removed; stays absolute. */
std::string NormalizePath(std::string path);

}  // namespace space

#endif  // EXAMPLES_POLLUXDESK_SPACE_SPACE_DATA_H_
